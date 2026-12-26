# Resultados — Servidor + clientes (sockets TCP + AVX2)

- **Implementação:** `server + clients (unit = 8000000 attempts)`
- **Executável:** `a1_server` (compilar com `make -f a1.mk a1_server a1_client`)
- **Máquina:** AMD Ryzen 7 5800HS with Radeon Graphics — Linux 6.18.58.1-microsoft-standard-WSL2
- **Compilador:** gcc (Ubuntu 15.2.0-16ubuntu1) 15.2.0
- **Objetivo:** SHA1 do ficheiro a terminar em 32 bits a zero (8 dígitos hexadecimais `00000000`)

## Pesquisa completa (32 bits a zero)

| Ficheiro | Tipo | Tentativas | Tempo | Tentativas/s | SHA1 do ficheiro final | Verificado |
|---|---|---:|---:|---:|---|:---:|
| `deti_4_2_37.pdf` | PDF | 2 497 224 480 | 7.1 s | 3.50 × 10^8 | `5a81c8cc14b4f97b56ca2140786e1df700000000` | ✅ |
| `example_frame_001.png` | PNG | 1 727 017 608 | 6.5 s | 2.65 × 10^8 | `7211de8a483687f3f5fa6631f50a0eef00000000` | ✅ |
| `example_frame_001.ppm` | PPM | 1 246 101 456 | 4.7 s | 2.64 × 10^8 | `c8577147ed9038976bfa23b9fba717f600000000` | ✅ |
| `example_frame_001.gif` | GIF | 9 059 016 624 | 23.0 s | 3.94 × 10^8 | `ac1a2f97bdc99151d305290c0e63040b00000000` | ✅ |

*Verificado* = o SHA1 do ficheiro guardado (recalculado de raiz por este script) coincide com o reportado pelo programa e termina em `00000000`.

O número de tentativas até à solução depende da sorte (distribuição geométrica com média 2^32 ≈ 4.29 × 10^9); o valor que mede o desempenho é o do benchmark.

## Benchmark de 1 minuto

| Tipo | Tentativas em 60 s | Tentativas/minuto | Blocos SHA1/minuto | Blocos/tentativa | Ganho vs CPU |
|---|---:|---:|---:|---:|---:|
| PDF | 2 513 224 480 | 2.31 × 10^10 | 2.31 × 10^10 | 1 | 29.12× |
| PNG | 1 711 017 608 | 1.79 × 10^10 | 1.79 × 10^10 | 1 | 23.84× |
| PPM | 1 238 101 456 | 1.84 × 10^10 | 1.84 × 10^10 | 1 | 23.06× |
| GIF | 9 067 016 624 | 2.42 × 10^10 | 2.42 × 10^10 | 1 | 30.17× |

*Tentativa* = um ficheiro candidato testado. *Bloco SHA1* = uma atualização de 64 bytes (`sha1_update`); como os blocos que não mudam são pré-calculados uma única vez, cada tentativa custa apenas os blocos indicados.

## Como cada ficheiro foi modificado

| Tipo | Modificação | Nonce | Tamanho final |
|---|---|---|---:|
| PDF | comentário `%<filler><nonce>` inserido antes de `startxref` | 12 characters at offset 8592 (filler of 0 bytes) | 8626 bytes |
| PNG | chunk `tEXt` (`Comment`) inserido antes de `IEND`, CRC recalculado em cada tentativa | 12 characters at offset 32256 (filler of 13 bytes) | 32284 bytes |
| PPM | bits menos significativos dos últimos bytes RGB usados como contador binário | 42 LSBs at offset 114048 (filler of 0 bytes) | 114090 bytes |
| GIF | bloco de comentário (`0x21 0xFE`) inserido antes do trailer `0x3B` | 12 characters at offset 33935 (filler of 0 bytes) | 33949 bytes |

## Reproduzir

```bash
make -f a1.mk a1_server a1_client
bash run_full.sh ./a1_server socket   # pesquisa completa + benchmark de 60 s
```
