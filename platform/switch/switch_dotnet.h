/**************************************************************************/
/*  switch_dotnet.h                                                       */
/**************************************************************************/
/* Switch port: C# via mono-nx. See switch_dotnet.cpp.                    */
/**************************************************************************/

#ifndef SWITCH_DOTNET_H
#define SWITCH_DOTNET_H

#ifdef SWITCH_DOTNET_ENABLED

// No "sdmc:" prefix: Mono splits path lists at ':'.
#define SWITCH_DOTNET_FRAMEWORK_DIR "/switch/godot4/dotnet/framework/"
#define SWITCH_DOTNET_ROMFS_DIR "romfs:/dotnet/" // GodotSharp.dll, must match the engine.
#define SWITCH_DOTNET_ICU_DATA "/switch/godot4/dotnet/etc/icudt77l.dat"

// True if this run was started with --switch-dotnet (the picker does for C# games).
bool switch_dotnet_heap_reserved();

// Interpreter mode, native library tables, ICU, runtime properties. Call once,
// before mono_jit_init_version(). False (with an error printed) if C# can't run.
bool switch_dotnet_prepare_runtime();

// Log line written to the SD card at once: the last one before a crash is the step
// that failed.
void switch_dotnet_trace(const char *p_step);

#endif // SWITCH_DOTNET_ENABLED

#endif // SWITCH_DOTNET_H
