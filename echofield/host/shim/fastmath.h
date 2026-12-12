/* host shim of fm1-base's fastmath.h (libm), to build the FM-1 engine on the PC as a reference */
#pragma once
#include <math.h>
static inline float fm_exp2f(float x) { return exp2f(x); }
static inline float fm_expf(float x) { return expf(x); }
static inline float fm_powf(float a, float b) { return powf(a, b); }
static inline float fm_sinf(float x) { return sinf(x); }
static inline float fm_cosf(float x) { return cosf(x); }
static inline float fm_tanf(float x) { return tanf(x); }
static inline float fm_log2f(float x) { return log2f(x); }
static inline float fm_sqrtf(float x) { return sqrtf(x); }
static inline float fm_rsqrtf(float x) { return 1.0f / sqrtf(x); }
static inline float fm_fabsf(float x) { return fabsf(x); }
static inline float fm_floorf(float x) { return floorf(x); }
static inline float fm_minf(float a, float b) { return a < b ? a : b; }
static inline float fm_maxf(float a, float b) { return a > b ? a : b; }
static inline float fm_flush(float x) { return fabsf(x) < 1e-20f ? 0.0f : x; }
static inline float fm_sin_turns(float t) { return sinf(6.28318531f * t); }
