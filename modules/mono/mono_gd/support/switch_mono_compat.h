/**************************************************************************/
/*  switch_mono_compat.h                                                  */
/**************************************************************************/
/* Switch: the .NET 9 Mono headers (mono-nx) no longer include each other */
/* the way Mono 6's do. Force-included into the module (mono_configure.py)*/
/* so its sources can stay as they are.                                   */
/**************************************************************************/

#ifndef SWITCH_MONO_COMPAT_H
#define SWITCH_MONO_COMPAT_H

#include <mono/jit/jit.h>
#include <mono/metadata/appdomain.h>
#include <mono/metadata/assembly.h>
#include <mono/metadata/class.h>
#include <mono/metadata/exception.h>
#include <mono/metadata/loader.h>
#include <mono/metadata/mono-gc.h>
#include <mono/metadata/object.h>
#include <mono/metadata/reflection.h>
#include <mono/metadata/threads.h>

#endif // SWITCH_MONO_COMPAT_H
