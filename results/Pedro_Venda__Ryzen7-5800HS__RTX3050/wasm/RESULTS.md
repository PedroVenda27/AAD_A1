# Resultados — WebAssembly (node.js, escalar)

- **Implementação:** `wasm (node)`
- **Executável:** `a1_wasm.js` (compilar com `make -f a1.mk a1_wasm a1_wasm_host`)
- **Máquina:** AMD Ryzen 7 5800HS with Radeon Graphics — Linux 6.18.58.1-microsoft-standard-WSL2
- **Compilador:** gcc (Ubuntu 15.2.0-16ubuntu1) 15.2.0
- **Objetivo:** SHA1 do ficheiro a terminar em 32 bits a zero (8 dígitos hexadecimais `00000000`)

## Benchmark de 1 minuto

| Tipo | Tentativas em 60 s | Tentativas/minuto | Blocos SHA1/minuto | Blocos/tentativa | Ganho vs CPU |
|---|---:|---:|---:|---:|---:|
| PDF | 100 663 296 | 3.00 × 10^8 | 3.00 × 10^8 | 1 | 0.38× |
| PNG | 88 080 384 | 2.59 × 10^8 | 2.59 × 10^8 | 1 | 0.35× |
| PPM | 83 886 080 | 2.48 × 10^8 | 2.48 × 10^8 | 1 | 0.31× |
| GIF | 96 468 992 | 2.88 × 10^8 | 2.88 × 10^8 | 1 | 0.36× |

*Tentativa* = um ficheiro candidato testado. *Bloco SHA1* = uma atualização de 64 bytes (`sha1_update`); como os blocos que não mudam são pré-calculados uma única vez, cada tentativa custa apenas os blocos indicados.

## Reproduzir

```bash
make -f a1.mk a1_wasm a1_wasm_host
bash run_full.sh ./a1_wasm.js wasm   # pesquisa completa + benchmark de 60 s
```
