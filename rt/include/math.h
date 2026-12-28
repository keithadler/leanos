/* Lean 4.36's inline min/max fallbacks include math.h on older Clang.
   The freestanding kernel has no libm. Both predicates are compiler builtins. */
#pragma once
#define isnan(x) __builtin_isnan(x)
#define signbit(x) __builtin_signbit(x)
