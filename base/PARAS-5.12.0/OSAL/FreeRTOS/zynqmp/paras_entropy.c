/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file paras_entropy.c
 * @brief PARAS - entropy for TLS (Secure PVA) on the FreeRTOS ZynqMP image
 *
 * Mbed TLS asks for entropy through paras_spva_entropy() (PARAS
 * PVA/Spva/Tls/MbedPlatform.h). PARAS has only a weak default, which fails:
 * an image without a source here has no TLS, and says so at start-up.
 * Selected by the PARAS Makefile with ZYNQMP_ENTROPY:
 *
 *   jitter-test   CPU timing jitter (CNTPCT_EL0 around memory work).
 *                 For QEMU and bring-up ONLY: under QEMU the counter follows
 *                 the host clock, and on silicon the A53's jitter has not
 *                 been assessed. Prints a warning once.
 *   trng          a TRNG in the PL (ring-oscillator design) behind an
 *                 AXI-Lite register block at PARAS_TRNG_BASE. Its layout is
 *                 set at build time (ZYNQMP_TRNG_* in the TOP's CONFIG_SITE):
 *                   PARAS_TRNG_DATA       data register offset      (default 0x4)
 *                   PARAS_TRNG_READY      status offset, bit 0 = a new word is
 *                                         ready                     (default 0x0)
 *                   PARAS_TRNG_NO_READY   the core has no ready flag
 *                   PARAS_TRNG_ENABLE_OFFSET / _VALUE  written once before the
 *                                         first read (e.g. ring oscillators on),
 *                                         then 1 ms to settle
 *                   PARAS_TRNG_GAP_US     minimum time between two reads, for a
 *                                         core without a ready flag  (default 0)
 *                 entropyShow (IOC shell) reads raw words through the same code
 *                 and measures them: check a core there before trusting it.
 *   adc           noise from the RF-ADC least-significant bits: the board
 *                 code provides paras_adc_noise_word() (32 raw LSBs).
 *
 * The TLS layer (Mbed TLS CTR_DRBG) conditions and expands what is given
 * here; this file only has to deliver unpredictable bits, not uniform ones.
 * Mbed TLS counts every byte as full entropy, so for "adc" and "trng" the
 * raw words are folded (8 input words per output byte here).
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define PARAS_TRNG_STR2( x ) #x
#define PARAS_TRNG_STR( x ) PARAS_TRNG_STR2( x )

#ifndef PARAS_ENTROPY_SOURCE_JITTER
#ifndef PARAS_ENTROPY_SOURCE_TRNG
#ifndef PARAS_ENTROPY_SOURCE_ADC
#error "paras_entropy.c: define PARAS_ENTROPY_SOURCE_JITTER, _TRNG or _ADC (ZYNQMP_ENTROPY)"
#endif
#endif
#endif

#if defined( __aarch64__ )
/** @brief The ARM generic timer count (CNTPCT_EL0). */
static inline uint64_t paras_counter( void )
{
    uint64_t v;
    __asm__ volatile ( "isb; mrs %0, cntpct_el0" : "=r" ( v ) );
    return v;
}

/** @brief The ARM generic timer frequency (CNTFRQ_EL0), 100 MHz if unset. */
static inline uint64_t paras_counter_hz( void )
{
    uint64_t v;
    __asm__ volatile ( "mrs %0, cntfrq_el0" : "=r" ( v ) );
    return v != 0u ? v : 100000000u;
}
#else /* host build of the unit test only */
#include <time.h>
/** @brief Host build: the monotonic clock in nanoseconds. */
static inline uint64_t paras_counter( void )
{
    struct timespec t;
    clock_gettime( CLOCK_MONOTONIC, &t );
    return ( uint64_t ) t.tv_sec * 1000000000u + ( uint64_t ) t.tv_nsec;
}

/** @brief Host build: the counter runs at 1 GHz (nanoseconds). */
static inline uint64_t paras_counter_hz( void )
{
    return 1000000000u;
}
#endif

#if defined( PARAS_ENTROPY_SOURCE_JITTER )

/**
 * @brief One sample: the time a small, data-dependent amount of memory work
 *        takes; its low bits carry the jitter.
 */
static uint32_t paras_jitter_word( void )
{
    static volatile uint8_t pool[ 4096 ];
    static uint32_t walk = 0x9E3779B9u;
    const uint64_t t0 = paras_counter();
    uint32_t i;
    for( i = 0; i < 64u + ( walk & 63u ); i++ )
    {
        walk = walk * 1664525u + 1013904223u;
        pool[ walk & ( sizeof( pool ) - 1u ) ] ^= ( uint8_t ) ( walk >> 24 );
    }
    const uint64_t t1 = paras_counter();
    return ( uint32_t ) ( t1 - t0 ) ^ ( uint32_t ) t1;
}

#define PARAS_RAW_WORD() paras_jitter_word()

/**
 * @brief Which entropy source this build uses, for the start-up log (jitter:
 *        test only).
 */
const char * paras_entropy_source( void )
{
    return "jitter-test (CPU timing jitter: QEMU and bring-up only)";
}

#elif defined( PARAS_ENTROPY_SOURCE_TRNG )

#ifndef PARAS_TRNG_BASE
#error "PARAS_ENTROPY_SOURCE_TRNG needs PARAS_TRNG_BASE (AXI address of the TRNG core)"
#endif
#ifndef PARAS_TRNG_DATA
#define PARAS_TRNG_DATA 0x4
#endif
#if !defined( PARAS_TRNG_NO_READY ) && !defined( PARAS_TRNG_READY )
#define PARAS_TRNG_READY 0x0
#endif
#ifndef PARAS_TRNG_GAP_US
#define PARAS_TRNG_GAP_US 0
#endif

/** @brief Address of a TRNG register at `offset` from PARAS_TRNG_BASE. */
static inline volatile uint32_t * paras_trng_reg( uint32_t offset )
{
    return ( volatile uint32_t * ) ( uintptr_t ) ( ( uintptr_t ) ( PARAS_TRNG_BASE ) + offset );
}

static uint64_t paras_trng_gap_ticks = 0;

/**
 * @brief Writes the enable register once and waits 1 ms for the ring
 *        oscillators.
 */
static void paras_trng_start( void )
{
    static int started = 0;
    if( started )
    {
        return;
    }
    started = 1;
#if defined( PARAS_TRNG_ENABLE_OFFSET ) && defined( PARAS_TRNG_ENABLE_VALUE )
    *paras_trng_reg( PARAS_TRNG_ENABLE_OFFSET ) = ( uint32_t ) ( PARAS_TRNG_ENABLE_VALUE );
    {
        const uint64_t t0 = paras_counter();
        const uint64_t settle = paras_counter_hz() / 1000u;
        while( paras_counter() - t0 < settle )
        {
        }
    }
#endif
    paras_trng_gap_ticks = ( paras_counter_hz() / 1000000u ) * ( uint64_t ) ( PARAS_TRNG_GAP_US );
}

/**
 * @brief One data word, at least gapTicks after the previous read (and after
 *        the ready bit, when the core has one).
 */
static uint32_t paras_trng_read( uint64_t gapTicks )
{
    static uint64_t last = 0;
    static int first = 1;

    paras_trng_start();
    if( gapTicks != 0u && !first )
    {
        while( paras_counter() - last < gapTicks )
        {
        }
    }
    first = 0;
#if !defined( PARAS_TRNG_NO_READY )
    {
        uint32_t spins = 0;
        while( ( *paras_trng_reg( PARAS_TRNG_READY ) & 1u ) == 0u )
        {
            if( ++spins > 1000000u )
            {
                return 0u;       /* stuck: the health check rejects it */
            }
        }
    }
#endif
    last = paras_counter();
    return *paras_trng_reg( PARAS_TRNG_DATA );
}

/** @brief One word from the TRNG: start a conversion and read it. */
static uint32_t paras_trng_word( void )
{
    paras_trng_start();
    return paras_trng_read( paras_trng_gap_ticks );
}

/**
 * @brief Diagnostics for the trngReg and trngSample shell commands
 *        (Framework/ParasEntropyShow.cpp).
 *
 * Offsets are limited to the core's first 256 bytes and must be 4-aligned.
 */
int paras_trng_reg_access( uint32_t offset, int write, uint32_t * value )
{
    if( offset > 0xFCu || ( offset & 3u ) != 0u || value == 0 )
    {
        return -1;
    }
    if( write )
    {
        *paras_trng_reg( offset ) = *value;
    }
    else
    {
        *value = *paras_trng_reg( offset );
    }
    return 0;
}

/**
 * @brief Read count words from the entropy source, gap_us apart, with the time
 *        of each (the shell's entropy test uses this to show the source's
 *        quality).
 */
int paras_trng_sample( uint32_t * words, uint64_t * times_us, size_t count, uint32_t gap_us )
{
    const uint64_t hz = paras_counter_hz();
    uint64_t gapTicks;
    uint64_t t0;
    size_t i;

    paras_trng_start();
    /* 0xFFFFFFFF: the build's gap (ZYNQMP_TRNG_GAP_US), as TLS reads it */
    gapTicks = gap_us == 0xFFFFFFFFu ? paras_trng_gap_ticks : ( hz / 1000000u ) * ( uint64_t ) gap_us;
    t0 = paras_counter();
    for( i = 0; i < count; i++ )
    {
        words[ i ] = paras_trng_read( gapTicks );
        if( times_us != 0 )
        {
            times_us[ i ] = ( paras_counter() - t0 ) * 1000000u / hz;
        }
    }
    return ( int ) count;
}

/**
 * @brief Which entropy source this build uses (the TRNG and its registers), for
 *        the start-up log.
 */
const char * paras_entropy_source( void )
{
#if defined( PARAS_TRNG_NO_READY )
#define PARAS_TRNG_READY_TEXT "none"
#else
#define PARAS_TRNG_READY_TEXT "bit 0 of +" PARAS_TRNG_STR( PARAS_TRNG_READY )
#endif
    return "trng at " PARAS_TRNG_STR( PARAS_TRNG_BASE ) ": data +" PARAS_TRNG_STR( PARAS_TRNG_DATA )
           ", ready " PARAS_TRNG_READY_TEXT ", gap " PARAS_TRNG_STR( PARAS_TRNG_GAP_US ) " us"
#if defined( PARAS_TRNG_ENABLE_OFFSET ) && defined( PARAS_TRNG_ENABLE_VALUE )
           ", enable +" PARAS_TRNG_STR( PARAS_TRNG_ENABLE_OFFSET ) " = " PARAS_TRNG_STR( PARAS_TRNG_ENABLE_VALUE )
#endif
        ;
}

#define PARAS_RAW_WORD() paras_trng_word()

#else /* PARAS_ENTROPY_SOURCE_ADC */

/**
 * @brief Board code: 32 least-significant bits from an idle RF-ADC channel.
 */
extern uint32_t paras_adc_noise_word( void );
#define PARAS_RAW_WORD() paras_adc_noise_word()

/**
 * @brief Which entropy source this build uses (RF-ADC noise), for the start-up
 *        log.
 */
const char * paras_entropy_source( void )
{
    return "adc (RF-ADC noise, paras_adc_noise_word())";
}

#endif

/** @brief Crude health check (stuck output): too many equal words in a row. */
static int paras_entropy_failed = 0;

/**
 * @brief The entropy callback of mbedTLS: fills buffer from the board's entropy
 *        source, folding each raw word into a byte, and fails when the source
 *        is stuck (too many equal words in a row).
 *
 * The jitter source prints a warning once: it is for QEMU and bring-up only.
 */
int paras_spva_entropy( unsigned char * buffer, size_t size )
{
    static int warned = 0;
    uint32_t last = 0;
    unsigned repeats = 0;
    size_t i;

#if defined( PARAS_ENTROPY_SOURCE_JITTER )
    if( !warned )
    {
        warned = 1;
        printf( "PARAS: WARNING: TLS entropy from CPU timing jitter (ZYNQMP_ENTROPY=jitter-test):"
                " for QEMU and bring-up only, not for an accelerator network\r\n" );
    }
#else
    ( void ) warned;
#endif
    if( paras_entropy_failed )
    {
        return -1;
    }
    for( i = 0; i < size; i++ )
    {
        uint32_t acc = 0;
        unsigned k;
        for( k = 0; k < 8u; k++ )
        {
            const uint32_t w = PARAS_RAW_WORD();
            repeats = ( w == last ) ? repeats + 1u : 0u;
            last = w;
            if( repeats >= 16u )
            {
                paras_entropy_failed = 1;
                printf( "PARAS: entropy source stuck (0x%08lx 16 times in a row): TLS stopped; "
                        "check it with entropyShow, trngSample, trngReg\r\n",
                        ( unsigned long ) w );
                return -1;
            }
            /* Fold: rotate and mix so every raw bit reaches the byte. */
            acc = ( acc << 5 | acc >> 27 ) ^ w ^ ( w >> 8 ) ^ ( w >> 16 ) ^ ( w >> 24 );
        }
        buffer[ i ] = ( unsigned char ) ( acc ^ ( acc >> 8 ) ^ ( acc >> 16 ) ^ ( acc >> 24 ) );
    }
    return ( int ) size;
}

/**
 * @brief Raw words for entropyShow (Framework/ParasEntropyShow.cpp): the same
 *        reads TLS uses, before folding.
 *
 * Works after a stuck source too, for diagnosis; TLS stays stopped until the
 * board restarts.
 */
int paras_entropy_failed_check( void )
{
    return paras_entropy_failed;
}

/**
 * @brief Fill `words` with `count` raw (unconditioned) words from the source,
 *        for testing its quality.
 *
 * @return count
 */
int paras_entropy_raw( uint32_t * words, size_t count )
{
    size_t i;
    for( i = 0; i < count; i++ )
    {
        words[ i ] = PARAS_RAW_WORD();
    }
    return ( int ) count;
}
