# src_base — ficheiros fornecidos pelo professor

Código base do enunciado, **não modificado**. O nosso código (em `src/common`, `src/cpu`,
`src/simd`, `src/cuda`) usa estes headers; o `a1.mk` encontra-os através de `-Isrc/src_base`.

| Ficheiro | O que é |
|---|---|
| `aad_sha1.h` | macro `SHA1_UPDATE` (cálculo de um bloco SHA1) — o ficheiro central |
| `aad_sha1_cpu.h` | SHA1 na CPU: escalar, AVX, AVX2, AVX512, NEON |
| `aad_data_types.h` | tipos inteiros e tipos vetoriais do SIMD |
| `aad_utilities.h` | medição de tempos e gerador pseudo-aleatório |
| `aad_png_crc.h` | cálculo do CRC dos chunks PNG |
| `aad_ppm.h` | ler/escrever ficheiros PPM |
| `aad_cuda_utilities.h` | driver API do CUDA |
| `aad_sha1_cpu_tests.c` | programa de teste do SHA1 na CPU |
| `aad_sha1_cuda_kernel.cu` | kernel CUDA de referência do professor |
| `aad_sha1_cuda_test.c` | programa de teste do kernel CUDA de referência |
| `parse_png.c` | lista os chunks de um ficheiro PNG |
| `makefile` | makefile original do professor (compila os programas de teste acima) |

O `makefile` do professor assume que estes ficheiros estão todos na mesma pasta, por isso corre-se
a partir de aqui:

```bash
cd src/src_base && make sha1_cpu_tests sha1_cuda_test parse_png
```

O nosso trabalho usa o `a1.mk` na pasta `A1/`, não este makefile.
A documentação do SHA1 (`rfc3174.txt`) e os exemplos ficam em `A1/documentation/` e `A1/examples/`.
