/* KallistiOS ##version##
   The PC checks for nonfinite values. Dreamcast callers supply finite
   inputs and keep intermediate results in range. Use pure scalar expressions
   only. sizeof keeps them type checked without evaluating them on SH-4. */
#ifndef KOS_HOST_MATH_H
#define KOS_HOST_MATH_H

#include <math.h>

#ifdef __sh__
#define KOS_HOST_FINITE(value) ((void)sizeof(value), 1)
#else
#define KOS_HOST_FINITE(value) isfinite(value)
#endif

#endif
