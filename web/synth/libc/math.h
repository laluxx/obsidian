/// math — the few functions the engine's own code needs, as WebAssembly has them
#pragma once
#define INFINITY __builtin_inff()
#define isfinite(x) __builtin_isfinite(x)
/* Under names of their own, or the compiler would take them for library calls
 * and forget where they come from. */
#define HOST(name) \
    __attribute__((import_module("math"), import_name(#name))) float host_##name
HOST(sin)(float);
HOST(cos)(float);
HOST(exp)(float);
HOST(exp2)(float);
HOST(log)(float);
HOST(log2)(float);
HOST(pow)(float, float);
#define sinf host_sin
#define cosf host_cos
#define expf host_exp
#define exp2f host_exp2
#define logf host_log
#define log2f host_log2
#define powf host_pow
static inline float sqrtf(float x) { return __builtin_sqrtf(x); }
static inline float fabsf(float x) { return __builtin_fabsf(x); }
static inline float floorf(float x) { return __builtin_floorf(x); }
static inline float fminf(float a, float b) { return b < a ? b : a; }
static inline float fmaxf(float a, float b) { return b > a ? b : a; }
