/* DuBStatioN: the FM-1 has no libc headers. The decoder only needs NULL and the three memory calls, which the
 * compiler knows as built-ins. Host builds get the real header. */
#ifndef AUTOMIX_SHIM_STDLIB_H
#define AUTOMIX_SHIM_STDLIB_H
#ifndef NULL
#define NULL ((void *)0)
#endif
#ifdef __PI32V2__
#else
#include_next <stdlib.h>
#endif
#endif
