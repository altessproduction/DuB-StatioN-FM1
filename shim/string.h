/* DuBStatioN: see stdlib.h beside it. */
#ifndef AUTOMIX_SHIM_STRING_H
#define AUTOMIX_SHIM_STRING_H
#ifdef __PI32V2__
#else
#include_next <string.h>
#endif
#endif
