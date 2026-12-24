/* The Microsoft compiler's own functions the kit uses, for clang on Linux. The AVX-512 forms the nativised copies test for (xb_avx512) are compiled away:
 * the Linux build stays at AVX2, since clang takes such a form only in a function that needs AVX-512 as a whole. */
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <cpuid.h>
#include <x86intrin.h>
#define XB_NO_AVX512 1
#undef _mm_fpclass_ps_mask
#undef _mm_cmplt_epu32_mask
#undef _mm_ternarylogic_epi32
#define _mm_fpclass_ps_mask(a, b) ((void)(a), 0)
#define _mm_mask_and_epi32(s, m, a, b) (s)
#define _mm_cmplt_epu32_mask(a, b) ((void)(a), (void)(b), (__mmask8)0)
#define _mm_ternarylogic_epi32(a, b, c, i) ((void)(b), (void)(c), (a))
#undef __cpuid
#undef __cpuidex
#undef __cpuid_count
static inline void ms_cpuidex(int r[4], int leaf, int sub)
{
    __asm__ __volatile__("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "0"(leaf), "2"(sub));
}
#define __cpuidex(r, leaf, sub) ms_cpuidex((r), (leaf), (sub))
#define __cpuid(r, leaf) ms_cpuidex((r), (leaf), 0)
#undef _xgetbv
static inline unsigned long long ms_xgetbv(unsigned i)
{
    unsigned a, d;
    __asm__ __volatile__("xgetbv" : "=a"(a), "=d"(d) : "c"(i));
    return (unsigned long long)d << 32 | a;
}
#define _xgetbv(i) ms_xgetbv(i)
#define _byteswap_ushort(x) __builtin_bswap16(x)
#define _byteswap_ulong(x) __builtin_bswap32(x)
#define _byteswap_uint64(x) ((uint64_t)__builtin_bswap64(x))
#define __faststorefence() __sync_synchronize()
#define _ReadWriteBarrier() __asm__ __volatile__("" ::: "memory")
#define _ReadBarrier() _ReadWriteBarrier()
#define _WriteBarrier() _ReadWriteBarrier()
#define YieldProcessor() _mm_pause()
#define __nop() __asm__ __volatile__("nop")
#define __debugbreak() __builtin_trap()
#define _ReturnAddress() __builtin_return_address(0)
#define MemoryBarrier() __sync_synchronize()
#define ms_word32(p) ((volatile int32_t *)(p))
#define ms_word64(p) ((volatile int64_t *)(p))
#define _InterlockedCompareExchange(p, v, e) __sync_val_compare_and_swap(ms_word32(p), (int32_t)(e), (int32_t)(v))
#define _InterlockedCompareExchange64(p, v, e) ((long long)__sync_val_compare_and_swap(ms_word64(p), (int64_t)(e), (int64_t)(v)))
#define _InterlockedExchange(p, v) __atomic_exchange_n(ms_word32(p), (int32_t)(v), __ATOMIC_SEQ_CST)
#define _InterlockedExchange64(p, v) __atomic_exchange_n(ms_word64(p), (int64_t)(v), __ATOMIC_SEQ_CST)
#define _InterlockedIncrement(p) __sync_add_and_fetch(ms_word32(p), 1)
#define _InterlockedDecrement(p) __sync_sub_and_fetch(ms_word32(p), 1)
#define _InterlockedIncrement64(p) __sync_add_and_fetch(ms_word64(p), 1)
#define _InterlockedDecrement64(p) __sync_sub_and_fetch(ms_word64(p), 1)
#define _InterlockedExchangeAdd(p, v) __sync_fetch_and_add(ms_word32(p), (int32_t)(v))
#define _InterlockedExchangeAdd64(p, v) __sync_fetch_and_add(ms_word64(p), (int64_t)(v))
#define _InterlockedOr(p, v) __sync_fetch_and_or(ms_word32(p), (int32_t)(v))
#define _InterlockedAnd(p, v) __sync_fetch_and_and(ms_word32(p), (int32_t)(v))
#define _InterlockedOr64(p, v) __sync_fetch_and_or(ms_word64(p), (int64_t)(v))
#define _InterlockedAnd64(p, v) __sync_fetch_and_and(ms_word64(p), (int64_t)(v))
#define InterlockedCompareExchange _InterlockedCompareExchange
#define InterlockedCompareExchange64 _InterlockedCompareExchange64
#define InterlockedExchange _InterlockedExchange
#define InterlockedExchange64 _InterlockedExchange64
#define InterlockedIncrement _InterlockedIncrement
#define InterlockedDecrement _InterlockedDecrement
#define InterlockedIncrement64 _InterlockedIncrement64
#define InterlockedDecrement64 _InterlockedDecrement64
#define InterlockedExchangeAdd _InterlockedExchangeAdd
#define InterlockedExchangeAdd64 _InterlockedExchangeAdd64
#define InterlockedAdd(p, v) __sync_add_and_fetch(ms_word32(p), (int32_t)(v))
#define InterlockedAdd64(p, v) __sync_add_and_fetch(ms_word64(p), (int64_t)(v))
#define InterlockedOr _InterlockedOr
#define InterlockedAnd _InterlockedAnd
#define InterlockedOr64 _InterlockedOr64
#define InterlockedAnd64 _InterlockedAnd64
#define InterlockedCompareExchangePointer(p, v, e) __sync_val_compare_and_swap((void *volatile *)(p), (void *)(e), (void *)(v))
#define InterlockedExchangePointer(p, v) __atomic_exchange_n((void *volatile *)(p), (void *)(v), __ATOMIC_SEQ_CST)
static inline unsigned char ms_bsf(unsigned *i, unsigned m) { return m ? (*i = (unsigned)__builtin_ctz(m), 1) : 0; }
static inline unsigned char ms_bsr(unsigned *i, unsigned m) { return m ? (*i = 31u - (unsigned)__builtin_clz(m), 1) : 0; }
static inline unsigned char ms_bsf64(unsigned *i, unsigned long long m) { return m ? (*i = (unsigned)__builtin_ctzll(m), 1) : 0; }
#define _BitScanForward(i, m) ms_bsf((unsigned *)(i), (m))
#define _BitScanReverse(i, m) ms_bsr((unsigned *)(i), (m))
#define _BitScanForward64(i, m) ms_bsf64((unsigned *)(i), (m))
