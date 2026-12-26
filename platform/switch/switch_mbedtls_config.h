/**************************************************************************/
/*  switch_mbedtls_config.h                                               */
/*  mbedTLS configuration for Horizon: the default one, with the parts    */
/*  that need Unix or Windows replaced. (The crypto half uses Godot's own */
/*  godot_psa_config.h: entropy comes from OS_Switch::get_entropy().)     */
/**************************************************************************/

#pragma once

#include <mbedtls/mbedtls_config.h>

// Godot drives TLS through its own StreamPeer BIO callbacks; mbedTLS's own
// socket layer neither works nor is needed on Horizon.
#undef MBEDTLS_NET_C

// The timing module (DTLS retransmission timers) is Unix/Windows only. Provided in
// switch_mbedtls_entropy.c.
#define MBEDTLS_TIMING_ALT
