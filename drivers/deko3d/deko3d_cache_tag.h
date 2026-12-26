/**************************************************************************/
/*  deko3d_cache_tag.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

// Versions of compiled deko3d shaders. Bump when the compiler's output changes
// (uam fixes, baker GLSL changes): every older cache entry then misses and the
// shader is compiled again, on the Switch or by the next PC bake.
//
// DEKO3D_COMPILER_TAG: the on-device ShaderRD cache directory
// (sdmc:/switch/godot4/<tag>) and the file names inside a baked .dksh pack, so a
// pack baked by an older engine is ignored rather than used.
// DEKO3D_SPEC_TAG: part of every spec-variant (.dkspec) key, see deko3d_spec.h.
// Older values: uam6 (before the Ounce2NX uam fixes); spec2: SSBO bounds checks;
// spec3: scheduler etc. by default; spec4: dead uint loops removed.
// uam7g48: same compiler, but Godot 4.8 changed the shader container's layout, so files from
// 4.7 can't be read.
#define DEKO3D_COMPILER_TAG "uam7g48" // uam7: uam fixes from Ounce2NX (negative multiplies, NaN compares, dropped blocks, spill ordering).
#define DEKO3D_SPEC_TAG "spec5" // The same uam fixes.
