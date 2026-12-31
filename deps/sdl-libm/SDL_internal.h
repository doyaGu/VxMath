/* Standalone build shim for the unmodified SDL libm subset. */
#include <assert.h>
#include <stdint.h>
#include <string.h>

/* This subset is built only for 32-bit x86. Keep it independent of SDL3. */
#if !defined(_M_IX86)
#error Check the double word order before enabling this libm subset on another architecture.
#endif
#define SDL_BIG_ENDIAN 4321
#define SDL_FLOATWORDORDER 1234
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_memset memset
#define SDL_zero(a) memset(&(a), 0, sizeof(a))
#define SDL_assert assert

#define SDL_uclibc_sin VxLibmSin
#define SDL_uclibc_cos VxLibmCos
#define SDL_uclibc_fabs VxLibmFabs
#define SDL_uclibc_floor VxLibmFloor
#define SDL_uclibc_scalbn VxLibmScalbn
#define SDL_uclibc_scalbln VxLibmScalbln
#define SDL_uclibc_copysign VxLibmCopySign
#define __kernel_sin VxLibmKernelSin
#define __kernel_cos VxLibmKernelCos
#define __ieee754_rem_pio2 VxLibmRemPiOver2
#define __kernel_rem_pio2 VxLibmKernelRemPiOver2
