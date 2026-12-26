/**************************************************************************/
/*  platform_config.h                                                     */
/**************************************************************************/

#pragma once

#include <alloca.h>
#include <malloc.h>

#define GODOT_MBEDTLS_INCLUDE_H "switch_mbedtls_config.h"

// newlib defines neither `unix` nor _POSIX_VERSION >= 199309L, so mbedTLS cannot pick a
// monotonic clock by itself; we provide mbedtls_ms_time() (switch_mbedtls_entropy.c).
#define MBEDTLS_PLATFORM_MS_TIME_ALT
