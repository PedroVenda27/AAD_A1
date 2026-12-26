# Resultados — comparação das versões

Máquina: AMD Ryzen 7 5800HS with Radeon Graphics — Linux 6.18.58.1-microsoft-standard-WSL2 — gcc (Ubuntu 15.2.0-16ubuntu1) 15.2.0

## Tentativas por minuto (benchmark de 60 s)

| Versão | PDF | PNG | PPM | GIF | Ganho médio vs CPU |
|---|---:|---:|---:|---:|---:|
| [CPU escalar (1 core, sem SIMD)](cpu/RESULTS.md) | 7.93 × 10^8 | 7.50 × 10^8 | 7.97 × 10^8 | 8.04 × 10^8 | 1.00× |
| [AVX (1 core, 4 lanes de 32 bits)](avx/RESULTS.md) | 1.55 × 10^9 | 1.42 × 10^9 | 1.50 × 10^9 | 1.53 × 10^9 | 1.91× |
| [AVX2 (1 core, 8 lanes de 32 bits)](avx2/RESULTS.md) | 2.80 × 10^9 | 2.34 × 10^9 | 2.60 × 10^9 | 2.77 × 10^9 | 3.34× |
| [CUDA (GPU, nonce gerado no device)](cuda/RESULTS.md) | 6.77 × 10^10 | 6.74 × 10^10 | 4.57 × 10^10 | 8.29 × 10^10 | 83.92× |
| [MPI + AVX2 (vários processos)](mpi/RESULTS.md) | 1.88 × 10^10 | 8.78 × 10^9 | 1.70 × 10^10 | 1.86 × 10^10 | 19.97× |
| [WebAssembly (node.js, escalar)](wasm/RESULTS.md) | 3.00 × 10^8 | 2.59 × 10^8 | 2.48 × 10^8 | 2.88 × 10^8 | 0.35× |
| [Intel ISPC (CPU SIMD)](ispc/RESULTS.md) | 8.09 × 10^8 | 5.41 × 10^8 | 7.63 × 10^8 | 8.54 × 10^8 | 0.94× |
| [OpenMP + AVX2 (todos os cores)](omp/RESULTS.md) | 2.28 × 10^10 | 9.74 × 10^9 | 1.53 × 10^10 | 1.59 × 10^10 | 20.18× |
| [OpenCL (PoCL, CPU)](opencl/RESULTS.md) | 7.46 × 10^8 | 7.82 × 10^8 | 8.98 × 10^8 | 1.02 × 10^9 | 1.09× |
| [SHA-NI (instruções SHA1 em hardware, 1 core)](shani/RESULTS.md) | 7.06 × 10^8 | 6.39 × 10^8 | 7.33 × 10^8 | 7.06 × 10^8 | 0.89× |
| [Servidor + clientes (sockets TCP + AVX2)](socket/RESULTS.md) | 2.31 × 10^10 | 1.79 × 10^10 | 1.84 × 10^10 | 2.42 × 10^10 | 26.55× |
| [WebAssembly + SIMD128 (node.js)](wasm_simd/RESULTS.md) | 2.89 × 10^8 | 2.46 × 10^8 | 2.39 × 10^8 | 2.92 × 10^8 | 0.34× |

Detalhes de cada versão (pesquisa completa, SHA1 dos ficheiros finais, etc.) no `RESULTS.md` de cada pasta.
