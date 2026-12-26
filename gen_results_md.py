#!/usr/bin/env python3
#
# Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
#
# generates results/<tag>/RESULTS.md from results/<tag>/search.log and results/<tag>/benchmark.log
# (and a results/README.md comparing all versions)
#
#   usage (inside Linux/WSL, so that the processor model can be read): python3 gen_results_md.py
#

import os
import re
import sys
import hashlib
import platform
import subprocess

RESULTS = "results"
ORDER = ["cpu", "avx", "avx2", "avx512", "neon", "cuda", "openmp", "mpi", "server", "wasm"]
DESCRIPTION = {
    "cpu": ("CPU escalar (1 core, sem SIMD)", "a1_cpu", "make -f a1.mk a1_cpu"),
    "avx": ("AVX (1 core, 4 lanes de 32 bits)", "a1_avx", "make -f a1.mk a1_avx"),
    "avx2": ("AVX2 (1 core, 8 lanes de 32 bits)", "a1_avx2", "make -f a1.mk a1_avx2"),
    "avx512": ("AVX512F (1 core, 16 lanes de 32 bits)", "a1_avx512", "make -f a1.mk a1_avx512"),
    "neon": ("NEON (1 core, 4 lanes de 32 bits)", "a1_neon", "make -f a1.mk a1_neon"),
    "cuda": ("CUDA (GPU, nonce gerado no device)", "a1_cuda", "make -f a1.mk a1_cuda"),
    "omp": ("OpenMP + AVX2 (todos os cores)", "a1_omp", "make -f a1.mk a1_omp"),
    "socket": ("Servidor + clientes (sockets TCP + AVX2)", "a1_server", "make -f a1.mk a1_server a1_client"),
    "mpi": ("MPI + AVX2 (vários processos)", "a1_mpi", "make -f a1.mk a1_mpi"),
    "wasm": ("WebAssembly (node.js, escalar)", "a1_wasm.js", "make -f a1.mk a1_wasm a1_wasm_host"),
    "wasm_simd": ("WebAssembly + SIMD128 (node.js)", "a1_wasm_simd.js", "make -f a1.mk a1_wasm_simd"),
    "shani": ("SHA-NI (instruções SHA1 em hardware, 1 core)", "a1_shani", "make -f a1.mk a1_shani"),
    "opencl": ("OpenCL (PoCL, CPU)", "a1_opencl", "make -f a1.mk a1_opencl"),
    "ispc": ("Intel ISPC (CPU SIMD)", "a1_ispc", "make -f a1.mk a1_ispc"),
}
TYPE_DESC = {
    "PDF": "comentário `%<filler><nonce>` inserido antes de `startxref`",
    "PNG": "chunk `tEXt` (`Comment`) inserido antes de `IEND`, CRC recalculado em cada tentativa",
    "PPM": "bits menos significativos dos últimos bytes RGB usados como contador binário",
    "GIF": "bloco de comentário (`0x21 0xFE`) inserido antes do trailer `0x3B`",
}


def machine_info():
    cpu = platform.processor() or "?"
    try:
        with open("/proc/cpuinfo") as f:
            for line in f:
                if line.startswith("model name"):
                    cpu = line.split(":", 1)[1].strip()
                    break
    except OSError:
        pass
    try:
        gcc = subprocess.run(["gcc", "--version"], capture_output=True, text=True).stdout.splitlines()[0]
    except Exception:
        gcc = "?"
    osname = platform.system() + " " + platform.release()
    return cpu, gcc, osname


def parse_blocks(path):
    if not os.path.exists(path):
        return []
    text = open(path, encoding="utf-8", errors="replace").read()
    blocks = []
    for chunk in text.split("=== ")[1:]:
        lines = chunk.splitlines()
        b = {"header": lines[0].strip(), "raw": chunk}
        b["input"] = lines[0].split()[-1]
        for line in lines[1:]:
            m = re.match(r"^([a-zA-Z0-9/ ]+?) \.+ (.*)$", line)
            if m:
                b[m.group(1).strip()] = m.group(2).strip()
            m = re.match(r"^([0-9a-f]{40})  (\S+)$", line)
            if m:
                b["sha1sum"] = m.group(1)
                b["sha1sum_file"] = m.group(2)
        if "attempts" in b:
            m = re.match(r"(\d+) in ([\d.]+) s", b["attempts"])
            b["n_attempts"] = int(m.group(1))
            b["seconds"] = float(m.group(2))
        if "attempts/s" in b:
            b["aps"] = float(b["attempts/s"].split()[0])
        if "chunk updates/s" in b:
            b["cps"] = float(b["chunk updates/s"].split()[0])
        if "chunks/attempt" in b:
            b["tail"] = int(b["chunks/attempt"].split()[0])
        if "n_attempts" in b and "aps" in b:  # skip runs that are still in progress
            blocks.append(b)
    return blocks


def sci(x):
    m, e = f"{x:.3e}".split("e")
    return f"{float(m):.2f} × 10^{int(e)}"


def fmt_int(n):
    return f"{n:,}".replace(",", " ")


def file_sha1(path):
    try:
        return hashlib.sha1(open(path, "rb").read()).hexdigest()
    except OSError:
        return None


def benchmark_by_type(tag):
    return {b.get("file type"): b for b in parse_blocks(os.path.join(RESULTS, tag, "benchmark.log"))}


def write_version_md(tag, machine, cpu_bench):
    d = os.path.join(RESULTS, tag)
    search = parse_blocks(os.path.join(d, "search.log"))
    bench = parse_blocks(os.path.join(d, "benchmark.log"))
    if not search and not bench:
        return None
    title, exe, build = DESCRIPTION.get(tag, (tag, tag, ""))
    impl = (search or bench)[0].get("implementation", "?")
    cpu, gcc, osname = machine
    out = []
    out.append(f"# Resultados — {title}\n")
    out.append(f"- **Implementação:** `{impl}`")
    out.append(f"- **Executável:** `{exe}` (compilar com `{build}`)" if build else f"- **Executável:** `{exe}`")
    out.append(f"- **Máquina:** {cpu} — {osname}")
    out.append(f"- **Compilador:** {gcc}")
    out.append(f"- **Objetivo:** SHA1 do ficheiro a terminar em 32 bits a zero (8 dígitos hexadecimais `00000000`)\n")

    if search:
        out.append("## Pesquisa completa (32 bits a zero)\n")
        out.append("| Ficheiro | Tipo | Tentativas | Tempo | Tentativas/s | SHA1 do ficheiro final | Verificado |")
        out.append("|---|---|---:|---:|---:|---|:---:|")
        for b in search:
            if "SHA1" not in b:
                continue
            f = b.get("written to", "?")
            real = file_sha1(f)
            ok = "✅" if real == b["SHA1"] and real.endswith("00000000") else "❌"
            out.append(f"| `{os.path.basename(f)}` | {b.get('file type','?')} | {fmt_int(b['n_attempts'])} | "
                       f"{b['seconds']:.1f} s | {sci(b['aps'])} | `{b['SHA1']}` | {ok} |")
        out.append("\n*Verificado* = o SHA1 do ficheiro guardado (recalculado de raiz por este script) coincide com o "
                   "reportado pelo programa e termina em `00000000`.\n")
        out.append("O número de tentativas até à solução depende da sorte (distribuição geométrica com média "
                   "2^32 ≈ 4.29 × 10^9); o valor que mede o desempenho é o do benchmark.\n")

    if bench:
        out.append("## Benchmark de 1 minuto\n")
        has_ref = cpu_bench and tag != "cpu"
        hdr = "| Tipo | Tentativas em 60 s | Tentativas/minuto | Blocos SHA1/minuto | Blocos/tentativa |"
        sep = "|---|---:|---:|---:|---:|"
        if has_ref:
            hdr += " Ganho vs CPU |"
            sep += "---:|"
        out.append(hdr)
        out.append(sep)
        for b in bench:
            row = (f"| {b.get('file type','?')} | {fmt_int(b['n_attempts'])} | {sci(60 * b['aps'])} | "
                   f"{sci(60 * b['cps'])} | {b.get('tail','?')} |")
            if has_ref:
                ref = cpu_bench.get(b.get("file type"))
                row += f" {b['aps'] / ref['aps']:.2f}× |" if ref else " — |"
            out.append(row)
        out.append("\n*Tentativa* = um ficheiro candidato testado. *Bloco SHA1* = uma atualização de 64 bytes "
                   "(`sha1_update`); como os blocos que não mudam são pré-calculados uma única vez, cada tentativa "
                   "custa apenas os blocos indicados.\n")

    if search:
        out.append("## Como cada ficheiro foi modificado\n")
        out.append("| Tipo | Modificação | Nonce | Tamanho final |")
        out.append("|---|---|---|---:|")
        for b in search:
            t = b.get("file type", "?")
            out.append(f"| {t} | {TYPE_DESC.get(t, '')} | {b.get('nonce','')} | {b.get('modified size','').split(' (')[0]} |")
        out.append("")

    out.append("## Reproduzir\n")
    out.append("```bash")
    if build:
        out.append(build)
    out.append(f"bash run_full.sh ./{exe} {tag}   # pesquisa completa + benchmark de 60 s")
    out.append("```\n")
    path = os.path.join(d, "RESULTS.md")
    open(path, "w", encoding="utf-8").write("\n".join(out))
    return path


def write_summary_md(tags, machine):
    cpu, gcc, osname = machine
    benches = {t: benchmark_by_type(t) for t in tags}
    types = ["PDF", "PNG", "PPM", "GIF"]
    out = ["# Resultados — comparação das versões\n",
           f"Máquina: {cpu} — {osname} — {gcc}\n",
           "## Tentativas por minuto (benchmark de 60 s)\n",
           "| Versão | " + " | ".join(types) + " | Ganho médio vs CPU |",
           "|---|" + "---:|" * len(types) + "---:|"]
    ref = benches.get("cpu", {})
    for t in tags:
        b = benches[t]
        if not b:
            continue
        cells, gains = [], []
        for ty in types:
            if ty in b:
                cells.append(sci(60 * b[ty]["aps"]))
                if ty in ref:
                    gains.append(b[ty]["aps"] / ref[ty]["aps"])
            else:
                cells.append("—")
        g = f"{sum(gains) / len(gains):.2f}×" if gains else "—"
        out.append(f"| [{DESCRIPTION.get(t, (t,))[0]}]({t}/RESULTS.md) | " + " | ".join(cells) + f" | {g} |")
    out.append("\nDetalhes de cada versão (pesquisa completa, SHA1 dos ficheiros finais, etc.) no `RESULTS.md` de cada pasta.\n")
    path = os.path.join(RESULTS, "README.md")
    open(path, "w", encoding="utf-8").write("\n".join(out))
    return path


def main():
    os.chdir(os.path.dirname(os.path.abspath(sys.argv[0])))
    machine = machine_info()
    tags = [t for t in ORDER if os.path.isdir(os.path.join(RESULTS, t))]
    tags += sorted(t for t in os.listdir(RESULTS) if os.path.isdir(os.path.join(RESULTS, t)) and t not in tags)
    cpu_bench = benchmark_by_type("cpu") if "cpu" in tags else {}
    for t in tags:
        p = write_version_md(t, machine, cpu_bench)
        if p:
            print("written", p)
    print("written", write_summary_md(tags, machine))


if __name__ == "__main__":
    main()
