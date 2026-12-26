CC := cc
CFLAGS := -march=native -Wall -Wextra -Wshadow -Werror -O3 -I include
COMMON := include/common.h include/aad_data_types.h include/aad_sha1_cpu.h include/aad_png_crc.h
NVCC := nvcc
CUDA_DIR := /usr/local/cuda
CUDA_ARCH := sm_86
HIPCC := hipcc
SYCLCC := icpx
ISPC := ispc
ISPC_TARGET := avx2-i32x8
EMCC := emcc
EMCC_FLAGS := -O3 -sEXPORTED_FUNCTIONS=_wasm_search,_malloc,_free \
             -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,HEAPU8,HEAPU32 \
             -sALLOW_MEMORY_GROWTH -sMODULARIZE -sEXPORT_NAME=A1Module

UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)

COMMON_TARGETS := cpu opencl wasm_host server wasm wasm_simd omp mpi ispc

ifneq ($(filter $(UNAME_M),aarch64 arm64),)
    ARCH_TARGETS := neon
    SIMD_FLAG := -DUSE_NEON
    ISPC_TARGET := neon-i32x4
else
    ARCH_TARGETS := avx avx2 avx512 shani client
    SIMD_FLAG := -DUSE_AVX2
    ISPC_TARGET := avx2-i32x8
endif

ifeq ($(UNAME_S),Darwin)
    OPENCL_LDFLAGS := -framework OpenCL
    OS_TARGETS := metal
    LIBOMP_PREFIX := $(shell brew --prefix libomp 2>/dev/null)
    OMP_CFLAGS := -Xpreprocessor -fopenmp -I$(LIBOMP_PREFIX)/include
    OMP_LDFLAGS := -L$(LIBOMP_PREFIX)/lib -lomp
else
    OPENCL_LDFLAGS := -lOpenCL
    OS_TARGETS := cuda hip sycl
    OMP_CFLAGS := -fopenmp
    OMP_LDFLAGS :=
endif

.PHONY: all clean

all: $(COMMON_TARGETS) $(ARCH_TARGETS) $(OS_TARGETS)

clean:
	rm -f cpu avx avx2 avx512 neon omp mpi shani opencl ispc ispc_kernel.o \
	ispc.h hip sycl metal metal.metal wasm_host src/wasm.wasm src/wasm.js \
	src/wasm_simd.wasm src/wasm_simd.js server client cuda cuda_kernel.cubin

cpu:	src/cpu.c $(COMMON)
	$(CC) $(CFLAGS) -fno-tree-vectorize $(filter %.c,$^) -o $@

avx:	src/simd.c $(COMMON)
	$(CC) $(CFLAGS) -DUSE_AVX $(filter %.c,$^) -o $@

avx2:	src/simd.c $(COMMON)
	$(CC) $(CFLAGS) -DUSE_AVX2 $(filter %.c,$^) -o $@

avx512:	src/simd.c $(COMMON)
	$(CC) $(CFLAGS) -DUSE_AVX512 -mavx512f $(filter %.c,$^) -o $@

neon:	src/simd.c $(COMMON)
	$(CC) $(CFLAGS) -DUSE_NEON $(filter %.c,$^) -o $@

omp:	src/omp.c $(COMMON)
	$(CC) $(CFLAGS) $(OMP_CFLAGS) $(SIMD_FLAG) $(filter %.c,$^) -o $@ $(OMP_LDFLAGS)

mpi:	src/mpi.c $(COMMON)
	mpicc $(CFLAGS) $(SIMD_FLAG) $(filter %.c,$^) -o $@

shani:	src/shani.c $(COMMON)
	$(CC) $(CFLAGS) -msha $(filter %.c,$^) -o $@

opencl:	src/opencl.c src/opencl_kernel.cl $(COMMON)
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@ $(OPENCL_LDFLAGS)

ispc_kernel.o ispc.h&:	src/ispc.ispc
	$(ISPC) --target=$(ISPC_TARGET) -O3 --pic -h ispc.h -o ispc_kernel.o $(filter %.ispc,$^)

ispc:	src/ispc_host.c ispc_kernel.o ispc.h $(COMMON)
	$(CC) $(CFLAGS) src/ispc_host.c -I . ispc_kernel.o -o $@

hip:	src/hip.cpp $(COMMON)
	$(HIPCC) $(CFLAGS) $(filter %.cpp,$^) -o $@

sycl:	src/sycl.cpp $(COMMON)
	$(SYCLCC) -fsycl -O3 -I include $(filter %.cpp,$^) -o $@

metal:	src/metal.mm metal.metal $(COMMON)
	clang++ -O3 -std=c++17 -framework Metal -framework Foundation -I include $(filter %.mm,$^) -o $@

metal.metal: src/metal.metal
	cp -f src/metal.metal metal.metal

wasm_host:	src/wasm.c $(COMMON)
	$(CC) $(CFLAGS) -DA1_WASM_HOST $(filter %.c,$^) -o $@

wasm:	src/wasm.c
	$(EMCC) src/wasm.c $(EMCC_FLAGS) -o src/wasm.js

wasm_simd:	src/wasm.c
	$(EMCC) src/wasm.c $(EMCC_FLAGS) -msimd128 -o src/wasm_simd.js

server:	src/server.c $(COMMON) include/net.h include/net.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@

client:	src/client.c $(COMMON) include/net.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@

cuda_kernel.cubin:	src/cuda_kernel.cu include/aad_sha1.h
	$(NVCC) -arch=$(CUDA_ARCH) --compiler-options -O2,-Wall,-Wextra -I$(CUDA_DIR)/include -I include --cubin $(filter %.cu, $^) -o $@

cuda:	src/cuda.c cuda_kernel.cubin $(COMMON) include/aad_cuda_utilities.h
	$(CC) $(CFLAGS) -I$(CUDA_DIR)/include $(filter %.c,$^) -o $@ -lcuda
