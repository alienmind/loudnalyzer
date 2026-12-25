/* Build settings for LAME 3.100, for all compilers. The sources are fetched by CMake, unchanged. */
#ifndef LOUDNALYZER_LAME_CONFIG_H
#define LOUDNALYZER_LAME_CONFIG_H

#include <stdint.h>

#define STDC_HEADERS 1
#define HAVE_ERRNO_H 1
#define HAVE_FCNTL_H 1
#define HAVE_LIMITS_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_STRCHR 1
#define HAVE_MEMCPY 1
#define PROTOTYPES 1
#define PACKAGE "lame"
#define USE_FAST_LOG 1
#define LAME_LIBRARY_BUILD 1

typedef long double ieee854_float80_t;
typedef double ieee754_float64_t;
typedef float ieee754_float32_t;

#if defined(_M_X64) || defined(__x86_64__)
#define HAVE_XMMINTRIN_H 1
#endif

#endif
