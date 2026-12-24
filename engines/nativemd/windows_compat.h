/*
 * Included before nativemd-hedge's C on Windows (CMakeLists.txt), so that it builds there
 * unchanged. SPDX-License-Identifier: MIT (this file)
 */
#ifndef RSDKAIR_NATIVEMD_WINDOWS_COMPAT_H
#define RSDKAIR_NATIVEMD_WINDOWS_COMPAT_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _MSC_VER
#define __attribute__(x) /* noreturn and fallthrough: only warnings depend on them */
#endif

/* Paths are UTF-8; Windows' own fopen takes them in the system's code page.
 * In nativemd_module.cpp. */
FILE *rsdkair_nmd_fopen(const char *path, const char *mode);
#define fopen rsdkair_nmd_fopen

#endif
