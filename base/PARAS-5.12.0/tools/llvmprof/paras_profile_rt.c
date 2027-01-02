/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file paras_profile_rt.c
 * @brief Minimal LLVM 18 source-based-coverage runtime for PARAS coverage
 *        builds.
 *
 * Used only when the toolchain lacks compiler-rt's libclang_rt.profile
 * (Ubuntu packages it separately as libclang-rt-18-dev). At exit it writes
 * the raw profile (format version 9, LLVM 18): header, then the
 * __llvm_prf_data, __llvm_prf_cnts, __llvm_prf_bits (MC/DC bitmaps) and
 * __llvm_prf_names sections, unchanged. llvm-profdata merge validates the
 * file. No value profiling: build with -mllvm -disable-vp=true.
 *
 * File name: $LLVM_PROFILE_FILE with %p replaced by the process id, or
 * default-\<pid>.profraw.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SECTION_RANGE(name) \
    extern char __start_##name[] __attribute__((weak, visibility("hidden"))); \
    extern char __stop_##name[] __attribute__((weak, visibility("hidden")));
SECTION_RANGE(__llvm_prf_data)
SECTION_RANGE(__llvm_prf_cnts)
SECTION_RANGE(__llvm_prf_bits)
SECTION_RANGE(__llvm_prf_names)

extern uint64_t __llvm_profile_raw_version __attribute__((weak));
int __llvm_profile_runtime = 0;

#define DATA_RECORD_SIZE 64   /* sizeof(__llvm_profile_data) in LLVM 18 */

/** @brief Bytes of padding to the next multiple of 8. */
static uint64_t padTo8(uint64_t n) { return (8 - (n % 8)) % 8; }

/**
 * @brief Write the coverage profile at exit, to LLVM_PROFILE_FILE (%p: the
 *        process id), default default-%p.profraw.
 */
static void writeProfile(void)
{
    const char* pattern = getenv("LLVM_PROFILE_FILE");
    char path[4096];
    if (pattern == 0 || *pattern == 0)
        pattern = "default-%p.profraw";
    size_t o = 0;
    for (const char* p = pattern; *p && o < sizeof(path) - 32; ++p) {
        if (p[0] == '%' && p[1] == 'p') { o += snprintf(path + o, 32, "%ld", (long)getpid()); ++p; }
        else if (p[0] == '%' && p[1] >= '0' && p[1] <= '9') { /* %Nm: no pooling here */
            ++p; while (*p >= '0' && *p <= '9') ++p;
            if (*p == 'm') o += snprintf(path + o, 32, "%ld", (long)getpid());
        }
        else if (p[0] == '%' && p[1] == 'm') { o += snprintf(path + o, 32, "%ld", (long)getpid()); ++p; }
        else path[o++] = *p;
    }
    path[o] = 0;

    const char* data = __start___llvm_prf_data;
    const char* cnts = __start___llvm_prf_cnts;
    const char* bits = __start___llvm_prf_bits;
    const char* names = __start___llvm_prf_names;
    uint64_t dataSize = (uint64_t)(__stop___llvm_prf_data - data);
    uint64_t cntsSize = (uint64_t)(__stop___llvm_prf_cnts - cnts);
    uint64_t bitsSize = bits ? (uint64_t)(__stop___llvm_prf_bits - bits) : 0;
    uint64_t namesSize = (uint64_t)(__stop___llvm_prf_names - names);
    if (data == 0 || dataSize == 0)
        return;

    uint64_t header[14];
    header[0] = ((uint64_t)255 << 56) | ((uint64_t)'l' << 48) | ((uint64_t)'p' << 40) |
                ((uint64_t)'r' << 32) | ((uint64_t)'o' << 24) | ((uint64_t)'f' << 16) |
                ((uint64_t)'r' << 8) | 129;
    header[1] = &__llvm_profile_raw_version ? __llvm_profile_raw_version : 9;
    header[2] = 0;                                 /* BinaryIdsSize */
    header[3] = dataSize / DATA_RECORD_SIZE;       /* NumData */
    header[4] = 0;                                 /* PaddingBytesBeforeCounters */
    header[5] = cntsSize / 8;                      /* NumCounters (64-bit) */
    header[6] = padTo8(cntsSize);                  /* PaddingBytesAfterCounters */
    header[7] = bitsSize;                          /* NumBitmapBytes */
    header[8] = padTo8(bitsSize);                  /* PaddingBytesAfterBitmapBytes */
    header[9] = namesSize;                         /* NamesSize */
    header[10] = (uint64_t)(uintptr_t)cnts - (uint64_t)(uintptr_t)data;   /* CountersDelta */
    header[11] = (uint64_t)(uintptr_t)bits - (uint64_t)(uintptr_t)data;   /* BitmapDelta */
    header[12] = (uint64_t)(uintptr_t)names;       /* NamesDelta */
    header[13] = 1;                                /* ValueKindLast (IPVK_MemOPSize) */
    if (!bits) header[11] = 0;

    FILE* f = fopen(path, "wb");
    if (f == 0)
        return;
    static const char zero[8] = {0};
    fwrite(header, sizeof(header), 1, f);
    fwrite(data, 1, dataSize, f);
    fwrite(cnts, 1, cntsSize, f);   fwrite(zero, 1, header[6], f);
    if (bitsSize) fwrite(bits, 1, bitsSize, f);
    fwrite(zero, 1, header[8], f);
    fwrite(names, 1, namesSize, f); fwrite(zero, 1, padTo8(namesSize), f);
    fclose(f);
}

__attribute__((constructor)) static void registerWriter(void) { atexit(writeProfile); }

/**
 * @brief Value-profiling entry point, in case a translation unit was built
 *        without -mllvm -disable-vp=true: ignore the samples.
 */
void __llvm_profile_instrument_target(uint64_t v, void* d, uint32_t i) { (void)v; (void)d; (void)i; }
/**
 * @brief Value profiling of memory operations: not collected (an empty hook, so
 *        instrumented code links).
 */
void __llvm_profile_instrument_memop(uint64_t v, void* d, uint32_t i) { (void)v; (void)d; (void)i; }
