//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// node.js driver for the WebAssembly search module (a1_wasm.js / a1_wasm.wasm)
//
// usage:
//   node run_wasm.js <module.js> search <jobfile> <filetype>            --- full search, prints the winning counter
//   node run_wasm.js <module.js> bench  <jobfile> <filetype> <seconds>  --- benchmark, prints attempts per second
//
// the output uses the same "field ..... value" format as the native programs, so gen_results_md.py parses it
//

const fs = require('fs');
const path = require('path');
const A1Module = require(process.argv[2].startsWith('.') ? process.argv[2] : './' + process.argv[2]);

const mode = process.argv[3];
const jobfile = process.argv[4];
const filetype = process.argv[5] || '?';
const seconds = parseFloat(process.argv[6] || '60');
const CHUNK = 1 << 22; // counters per wasm_search call (~4 million)

function now() { return Number(process.hrtime.bigint()) / 1e9; }

A1Module().then((M) => {
  const jobBytes = fs.readFileSync(jobfile);
  const nWords = jobBytes.length >> 2;
  const nTail = new Uint32Array(jobBytes.buffer, jobBytes.byteOffset, 1)[0];

  // copy the job description into the wasm heap
  const jobPtr = M._malloc(jobBytes.length);
  M.HEAPU8.set(jobBytes, jobPtr);
  const loPtr = M._malloc(4), hiPtr = M._malloc(4);
  const search = M.cwrap('wasm_search', 'number', ['number', 'bigint', 'bigint', 'number', 'number']);

  const variant = process.env.VARIANT ? `, ${process.env.VARIANT}` : '';
  console.log(`implementation ... wasm (node${variant})`);
  console.log(`file type ........ ${filetype}`);
  console.log(`chunks/attempt ... ${nTail} (only the tail chunks are recomputed)`);

  let attempts = 0n;
  let base = 0n;
  let found = -1n;
  const t0 = now();

  if (mode === 'search') {
    for (;;) {
      const hit = search(jobPtr, base, BigInt(CHUNK), loPtr, hiPtr);
      attempts += BigInt(CHUNK);
      if (hit) {
        const lo = BigInt(M.HEAPU32[loPtr >> 2]);
        const hi = BigInt(M.HEAPU32[hiPtr >> 2]);
        found = lo | (hi << 32n);
        break;
      }
      base += BigInt(CHUNK);
    }
  } else { // bench
    while (now() - t0 < seconds) {
      search(jobPtr, base, BigInt(CHUNK), loPtr, hiPtr);
      attempts += BigInt(CHUNK);
      base += BigInt(CHUNK);
    }
  }
  const dt = now() - t0;
  const aps = Number(attempts) / dt;
  console.log(`attempts ......... ${attempts} in ${dt.toFixed(3)} s`);
  console.log(`attempts/s ....... ${aps.toFixed(0)} (${(60 * aps).toExponential(3)} per minute)`);
  console.log(`chunk updates/s .. ${(aps * nTail).toFixed(0)} (${(60 * aps * nTail).toExponential(3)} per minute)`);
  console.log(`solutions ........ ${found >= 0n ? 1 : 0}`);
  if (found >= 0n)
    console.log(`counter .......... ${found}`);

  M._free(jobPtr); M._free(loPtr); M._free(hiPtr);
  void path; void nWords;
});
