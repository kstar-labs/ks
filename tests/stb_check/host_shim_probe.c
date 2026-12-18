/* SPDX-License-Identifier: MIT */
/* Compile-only probe for the advanced KS_HOST_SHIM mode. */
#define KS_HOST_SHIM
#include "ktypes.h"
#include "arch.h"
#include "exception.h"
#define KS_IMPLEMENTATION
#include "ks.h"
