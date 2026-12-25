/**************************************************************************/
/*  switch_dotnet.cpp                                                     */
/**************************************************************************/
/* Switch port: C# support through mono-nx (github.com/exelix11/mono-nx), */
/* a libnx port of the .NET 9 Mono runtime, statically linked. Built only */
/* with module_mono_enabled=yes (SWITCH_DOTNET_ENABLED). Shares its heap  */
/* split and native "dlopen" tables with the Godot 4 port's file.         */
/*                                                                        */
/* Godot 3's C# module uses Mono's classic embedding API, which the .NET 9*/
/* runtime still has, but with one app domain only: the module is built   */
/* as for iOS/web (GD_MONO_SINGLE_APPDOMAIN, no unmanaged method thunks).  */
/*                                                                        */
/* Games ship the old Mono class library (mscorlib.dll 4.x...). It can't  */
/* run on this runtime, so assemblies are looked up here first:           */
/*   romfs:/dotnet/                    GodotSharp.dll built for this      */
/*                                     engine, packed into the NRO (see   */
/*                                     modules/mono/                      */
/*                                     generate_glue_switch.sh)           */
/*   /switch/godot4/dotnet/framework/  .NET 9 class library, shared with  */
/*                                     Godot 4. Its mscorlib/System/...    */
/*                                     facades forward the old names.     */
/*   /switch/godot4/dotnet/etc/icudt77l.dat   ICU data (optional)         */
/**************************************************************************/

#ifdef SWITCH_DOTNET_ENABLED

#include "switch_dotnet.h"

#include "switch_wrapper.h" // <switch.h> without its Mutex/Thread/... names.

#include "core/error_macros.h"
#include "core/print_string.h"
#include "core/ustring.h"
#include "core/variant.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

extern "C" {
#include "core.h" // mono-nx native/shared: AppConfiguration, used by its dl_shim.c
#include "dl_shim.h"
#include "io_util.h"
}

#include <mono/jit/jit.h>
#include <mono/metadata/assembly.h>
#include <mono/metadata/exception.h>
#include <mono/metadata/object.h>
#include <mono/utils/mono-dl-fallback.h>
#include <mono/utils/mono-logger.h>

/* ---- mono-nx glue that normally lives in its core.c (not linked here) ---- */

extern "C" {
struct AppConfiguration g_config; // dl_shim*.c read g_config.mononx_logging.

void socket_esnure_init_thread_safe() {
	// The engine brings sockets up at startup (godot_switch.cpp) already.
}

void fatal_error(const char *message) {
	ERR_PRINT(vformat(".NET (mono-nx) fatal: %s", message ? message : "?"));
}

// dl_shim.c offers mono-nx's text console to C# programs; Godot owns the screen.
void console_ensure_init() {}
void console_dispose() {}
void console_update() {}

// Called by mono-nx's runtime for System.Environment.Exit(). Same exit as
// mono-nx (applet exit + process exit, without the error screen); the engine
// doesn't get to clean up, as with Environment.Exit on desktop.
extern u32 __nx_applet_exit_mode; // libnx applet.c; not in its public headers.

void mono_nx_exit(int code) {
	print_line(vformat(".NET: Environment.Exit(%d)", code));
	__nx_applet_exit_mode = 1;
	exit(code);
}
}

/* ---- Heap split ---------------------------------------------------------- */

// Mono's GC gets a fixed share of the application heap, the rest stays with
// newlib (the engine, deko3d/GL memory, audio...). mono-nx gives Mono half; a
// Godot game needs most memory on the engine side, so we give Mono less.
#ifndef SWITCH_DOTNET_HEAP_MB
#define SWITCH_DOTNET_HEAP_MB 768
#endif

static intptr_t mono_heap_start, mono_heap_end, libnx_heap_start, libnx_heap_end;

extern "C" void mono_nx_fakemmap_init(intptr_t memory_start, intptr_t memory_end);

// Replaces libnx's heap setup (same as mono-nx's heap.c, different split).
// Runs before anything else, so no malloc / printing here.
extern "C" void __libnx_initheap(void) {
	void *addr = nullptr;
	size_t size = 0;
	size_t mem_available = 0, mem_used = 0;
	extern size_t __nx_heap_size;

	if (envHasHeapOverride()) {
		addr = envGetHeapOverrideAddr();
		size = envGetHeapOverrideSize();
	} else {
		if (__nx_heap_size == 0) {
			svcGetInfo(&mem_available, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
			svcGetInfo(&mem_used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
			if (mem_available > mem_used + 0x200000) {
				size = (mem_available - mem_used - 0x200000) & ~0x1FFFFF;
			}
			if (size == 0) {
				size = 0x2000000 * 16;
			}
		} else {
			size = __nx_heap_size;
		}
		Result rc = svcSetHeapSize(&addr, size);
		if (R_FAILED(rc)) {
			diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_HeapAllocFailed));
		}
	}

	// Mono at the top, at most a quarter of the heap (applet mode is tiny).
	// One engine runs both GDScript and C# games: only C# games (the picker
	// passes --switch-dotnet) give Mono its share; everything else keeps the
	// whole heap. argv isn't parsed yet, so look at the loader's raw string.
	size_t mono_size = (size_t)SWITCH_DOTNET_HEAP_MB * 1024 * 1024;
	const char *raw_argv = (const char *)envGetArgv();
	if (!raw_argv || !strstr(raw_argv, "--switch-dotnet")) {
		mono_size = 0;
	}
	if (mono_size > size / 4) {
		mono_size = size / 4;
	}
	mono_heap_end = (intptr_t)addr + (intptr_t)size;
	if (mono_size > 0) {
		// 4 MB alignment: the largest granularity Mono's allocator asks for.
		mono_heap_start = (((intptr_t)addr + (intptr_t)(size - mono_size)) + (0x400000 - 1)) & ~(intptr_t)(0x400000 - 1);
	} else {
		// Not a C# game: no managed heap. (Rounding an empty region up to 4 MB
		// would push newlib's heap end past the mapped memory.)
		mono_heap_start = mono_heap_end;
	}
	libnx_heap_start = (intptr_t)addr;
	libnx_heap_end = mono_heap_start;

	extern char *fake_heap_start;
	extern char *fake_heap_end;
	fake_heap_start = (char *)libnx_heap_start;
	fake_heap_end = (char *)libnx_heap_end;

	if (mono_size > 0) {
		mono_nx_fakemmap_init(mono_heap_start, mono_heap_end);
	}
}

/* ---- Runtime setup ------------------------------------------------------- */

extern "C" int monovm_initialize(int p_count, const char **p_keys, const char **p_values);

extern "C" void switch_log_flush(void); // os_switch.cpp

void switch_dotnet_trace(const char *p_step) {
	print_line(String(".NET: ") + p_step);
	switch_log_flush();
}

bool switch_dotnet_heap_reserved() {
	return mono_heap_end > mono_heap_start;
}

static bool _file_exists(const char *p_path) {
	struct stat st;
	return stat(p_path, &st) == 0 && S_ISREG(st.st_mode);
}

bool switch_dotnet_prepare_runtime() {
	static bool prepared = false;
	if (prepared) {
		return true;
	}
	prepared = true;

	if (mono_heap_end <= mono_heap_start) {
		ERR_PRINT(".NET: this is a C# game but no managed heap was reserved. Start it from the game picker, or add --switch-dotnet to its launch arguments.");
		return false;
	}

	const String fw = String(SWITCH_DOTNET_FRAMEWORK_DIR) + "System.Private.CoreLib.dll";
	if (!_file_exists(fw.utf8().get_data())) {
		ERR_PRINT(vformat(".NET: the .NET 9 class library is missing (%s). Copy mono-nx's sd_files mono/framework_net9.0 and mono/lib_net9.0 contents to %s.", fw, SWITCH_DOTNET_FRAMEWORK_DIR));
		return false;
	}

	memset(&g_config, 0, sizeof(g_config));
	g_config.mononx_logging = getenv("GODOT_SWITCH_DOTNET_LOG") != nullptr;
	g_config.mono_runtime_logging = g_config.mononx_logging;

	// No JIT pages on Horizon: run everything through Mono's interpreter.
	mono_jit_set_aot_mode(MONO_AOT_MODE_INTERP_ONLY);

	// P/Invokes from the class library (libSystem.Native, ...) resolve through
	// mono-nx's static symbol tables instead of dlopen.
	mono_dl_fallback_register(dlshim_loadLibrary, dlshim_getSymbol, dlshim_closeLibrary, nullptr);

	// Culture data. Without the ICU file, .NET runs in invariant-culture mode
	// (formatting/comparison as en-US-ish), which is fine for most games.
	const String icu = String(SWITCH_DOTNET_ICU_DATA);
	if (!_file_exists(icu.utf8().get_data()) || !io_init_libicu(icu.utf8().get_data(), g_config.mononx_logging)) {
		setenv("DOTNET_SYSTEM_GLOBALIZATION_INVARIANT", "1", 1);
		print_line(".NET: no ICU data, using invariant globalization.");
	}

	// Runtime properties, as coreclr_initialize() would set them. The assembly list
	// must exist, but only needs the core library: GDMonoAssembly's hook finds the
	// rest. (':' separates its entries, so paths here can't start with "sdmc:".)
	const CharString corelib = fw.utf8();
	// UseSystemResourceKeys: on this runtime, looking up the text of a class library
	// exception can itself throw, which is fatal (mono-nx notes/writeup.md; its own programs
	// all set this). Messages are resource names instead, e.g. "Arg_NullReferenceException".
	const char *keys[] = { "TRUSTED_PLATFORM_ASSEMBLIES", "APP_CONTEXT_BASE_DIRECTORY", "System.Resources.UseSystemResourceKeys" };
	const char *values[] = { corelib.get_data(), SWITCH_DOTNET_FRAMEWORK_DIR, "true" };
	switch_dotnet_trace("monovm_initialize...");
	const int rc = monovm_initialize(3, keys, values);
	if (rc != 0) {
		ERR_PRINT(vformat(".NET: monovm_initialize failed (%d).", rc));
		return false;
	}

	print_line(vformat(".NET: mono-nx runtime ready (interpreter; managed heap %d MB at 0x%x).",
			(int)((mono_heap_end - mono_heap_start) / (1024 * 1024)), (int64_t)mono_heap_start));
	return true;
}

#endif // SWITCH_DOTNET_ENABLED
