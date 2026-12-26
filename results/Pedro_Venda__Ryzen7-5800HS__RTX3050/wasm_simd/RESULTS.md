# Resultados — WebAssembly + SIMD128 (node.js)

- **Implementação:** `wasm (node, simd128)`
- **Executável:** `a1_wasm_simd.js` (compilar com `make -f a1.mk a1_wasm_simd`)
- **Máquina:** AMD Ryzen 7 5800HS with Radeon Graphics — Linux 6.18.58.1-microsoft-standard-WSL2
- **Compilador:** gcc (Ubuntu 15.2.0-16ubuntu1) 15.2.0
- **Objetivo:** SHA1 do ficheiro a terminar em 32 bits a zero (8 dígitos hexadecimais `00000000`)

## Benchmark de 1 minuto

| Tipo | Tentativas em 60 s | Tentativas/minuto | Blocos SHA1/minuto | Blocos/tentativa | Ganho vs CPU |
|---|---:|---:|---:|---:|---:|
| PDF | 96 468 992 | 2.89 × 10^8 | 2.89 × 10^8 | 1 | 0.36× |
| PNG | 83 886 080 | 2.46 × 10^8 | 2.46 × 10^8 | 1 | 0.33× |
| PPM | 79 691 776 | 2.39 × 10^8 | 2.39 × 10^8 | 1 | 0.30× |
| GIF | 100 663 296 | 2.92 × 10^8 | 2.92 × 10^8 | 1 | 0.36× |

*Tentativa* = um ficheiro candidato testado. *Bloco SHA1* = uma atualização de 64 bytes (`sha1_update`); como os blocos que não mudam são pré-calculados uma única vez, cada tentativa custa apenas os blocos indicados.

## Reproduzir

```bash
make -f a1.mk a1_wasm_simd
bash run_full.sh ./a1_wasm_simd.js wasm_simd   # pesquisa completa + benchmark de 60 s
```
