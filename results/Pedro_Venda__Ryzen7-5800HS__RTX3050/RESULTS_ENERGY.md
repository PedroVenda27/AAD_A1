# AAD A1 — Tentativas por minuto e consumo de energia

Máquina: **AMD Ryzen 7 5800HS** (8 cores / 16 threads, TDP nominal 45 W) + **NVIDIA RTX 3050 Laptop** — WSL Ubuntu.
Alvo: SHA1 do ficheiro a terminar em **32 bits a zero**. Benchmark de 60 s por versão.

## Como foi medida a potência (valores reais)

- **GPU (CUDA):** `nvidia-smi --query-gpu=power.draw` amostrado durante o benchmark → **média 34,5 W** (máx 39,2 W; idle 4,2 W).
- **CPU:** **HWiNFO**, sensor *CPU Package Power* ("Potência total da CPU"), durante os benchmarks. Medido em
  dois modos de energia (ver secção seguinte): **~25 W em bateria** (poupança) e **~60 W ligado à corrente**
  (modo desempenho). A tabela principal usa o modo **bateria (~25 W)**.

## Modo de energia: bateria vs corrente (medido no HWiNFO, PPM, 60 s)

O portátil regula a potência da CPU conforme o modo de energia.

| Carga | Modo | Clocks | Potência CPU | Temp. | Tentativas/min | Eficiência (tent./J) |
|---|---|---:|---:|---:|---:|---:|
| **Todos os cores** (OpenMP) | Bateria | ~2,2 GHz | ~25 W | 72 °C | 1,53 × 10¹⁰ | **1,0 × 10⁷** |
| **Todos os cores** (OpenMP) | Corrente/desempenho | ~3,5 GHz | ~60 W (pico 65) | 95 °C* | 1,94 × 10¹⁰ | 5,4 × 10⁶ |
| **1 core** (CPU escalar) | Bateria | ~3,8 GHz | ~25 W | — | 8,0 × 10⁸ | 5,3 × 10⁵ |
| **1 core** (CPU escalar) | Corrente/desempenho | ~4,0 GHz | ~42 W | — | 7,6 × 10⁸ | 3,0 × 10⁵ |

*\* a 95 °C a CPU faz throttling térmico.*

**Conclusões:**
- **Todos os cores:** o modo desempenho é só **+27% mais rápido** mas gasta **~2,5× mais energia** → **~2× menos
  eficiente**. A CPU bate no limite térmico (95 °C) e subir a frequência no topo é ineficiente (potência ∝ tensão²).
- **1 core:** o modo desempenho **não acelera** (um core já dava boost a ~4 GHz em bateria) e ainda gasta
  **~42 W em vez de ~25 W** — só desperdício, porque o SoC/uncore passa a correr a toda a potência.
- **Para este problema, mais watts não dão mais velocidade.** O caminho eficiente é a **GPU (CUDA)** ou usar
  **todos os cores em modo poupança**.

## Tabela

| Versão | Dispositivo | Tentativas/min | Potência (medida) | Eficiência (tentativas/J) |
|---|---|---:|---:|---:|
| CPU escalar (sem SIMD) | CPU 1 core | 8,0 × 10⁸ | ~25 W | 5,3 × 10⁵ |
| AVX (4 lanes) | CPU 1 core | 1,5 × 10⁹ | ~25 W | 1,0 × 10⁶ |
| AVX2 (8 lanes) | CPU 1 core | 2,6 × 10⁹ | ~25 W | 1,7 × 10⁶ |
| SHA-NI (hardware SHA1) | CPU 1 core | 7,3 × 10⁸ | ~25 W | 4,9 × 10⁵ |
| ISPC (CPU SIMD) | CPU 1 core | 7,6 × 10⁸ | ~25 W | 5,1 × 10⁵ |
| OpenMP + AVX2 | CPU todos os cores | 1,5 × 10¹⁰ | ~25 W | 1,0 × 10⁷ |
| MPI + AVX2 | CPU todos os cores | 1,7 × 10¹⁰ | ~25 W | 1,1 × 10⁷ |
| Servidor + clientes (sockets) | CPU todos os cores | 1,8 × 10¹⁰ | ~25 W | 1,2 × 10⁷ |
| OpenCL (PoCL) | CPU todos os cores | 9,0 × 10⁸ | ~25 W | 6,0 × 10⁵ |
| **CUDA** | **GPU** | **7,4 × 10¹⁰** | **34,5 W** | **3,6 × 10⁷** |
| WebAssembly (Node) | CPU 1 core | 2,5 × 10⁸ | ~25 W | 1,7 × 10⁵ |
| WebAssembly + SIMD128 (Node) | CPU 1 core | 2,4 × 10⁸ | ~25 W | 1,6 × 10⁵ |

*Eficiência = (tentativas por segundo) ÷ (watts) = tentativas por joule.*
*A CPU usa o mesmo ~25 W com 1 core ou com todos (limite PPT do portátil), por isso a eficiência salta ~20× ao usar todos os cores.*

Versões escritas mas **não testadas nesta máquina** (precisam do hardware/toolchain dos colegas):
HIP/ROCm (GPU AMD), SYCL/oneAPI (Intel), Metal (Mac).

## Conclusões

- O **CUDA** é o mais rápido (**~7,4 × 10¹⁰ tentativas/min**) **e** o mais eficiente em energia
  (**3,6 × 10⁷ tentativas/J**, ~35 W reais) — ~3× mais eficiente que a melhor solução na CPU.
- Como a CPU está **limitada a ~25 W quer use 1 ou 16 threads**, usar **todos os cores**
  (OpenMP / MPI / sockets) é **~20× mais eficiente em energia** que 1 core — mesma potência, ~20× o débito.
- Entre as versões de 1 core, o **AVX2** é a mais eficiente; **SHA-NI** empata com o escalar (preso à
  latência do `sha1rnds4` com uma mensagem de cada vez) e **WASM/OpenCL-em-CPU** ficam abaixo.

## Notas

- Potência da CPU medida com HWiNFO (*CPU Package Power* / *CPU PPT*); da GPU com `nvidia-smi`.
- O TDP nominal do 5800HS é 45 W, mas o portátil opera a ~25 W PPT no modo atual — num modo de
  desempenho mais alto (MyASUS) os valores e as tentativas/min seriam maiores.
- Medido a 2026-11-29.
