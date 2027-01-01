/**************************************************************************/
/*  switch_android_lib.h                                                  */
/**************************************************************************/
/* Native libraries (GDExtensions) of Android games, on the Switch: see   */
/* switch_android_lib.cpp.                                                */
/**************************************************************************/

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus

#include "core/string/ustring.h"

// p_path: the library's path in the .gdextension file; only its file name counts.
// A handle for the functions below, or nullptr (the reason is in the log).
void *switch_android_lib_open(const String &p_path);
bool switch_android_lib_is_handle(const void *p_handle);
void *switch_android_lib_symbol(void *p_handle, const String &p_name);

// Libraries load before the engine opens its log file: messages are kept until
// switch_android_report_flush(), and printed at once after that.
void switch_android_report(const String &p_text);
void switch_android_report_flush();

extern "C" {
#endif

// Gives the libraries' memory back. Last thing before the engine returns to the
// homebrew loader, with every other thread paused: the next program gets this heap.
void switch_android_libs_unmap(void);

// For the crash report: the library at an address and the offset in it.
const char *switch_android_lib_at(uint64_t p_address, uint64_t *r_offset);

// Between switch_android_lib.cpp and switch_android_libc.c.
void switch_android_log(const char *p_text);
void *switch_android_libc_symbol(const char *p_name);
int64_t switch_android_missing(const char *p_name);
int switch_android_iterate_phdr(int (*p_callback)(void *, size_t, void *), void *p_data);

#ifdef __cplusplus
}
#endif
