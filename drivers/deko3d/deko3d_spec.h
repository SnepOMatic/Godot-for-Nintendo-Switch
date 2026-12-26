/**************************************************************************/
/*  deko3d_spec.h                                                         */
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

// Pipeline specialization ("spec variants") shared by the on-device driver and
// the host shader baker, so a variant pre-built on a PC gets exactly the cache
// key, source and file the Switch would have produced itself.
//
// A baked stage carries the GLSL it was compiled from in a trailer:
//   [DKSH][GLSL utf8, padded to 4][u32 length][DEKO3D_SPEC_GLSL_MAGIC]
// A pipeline with specialization constants compiles that GLSL again with the
// constants #defined after the #version line, and the result is cached as
// sdmc:/switch/godot4/spec/<key>.dkspec:
//   [u32 stage count] then per stage [u32 size][DKSH] (size 0: base module).

#include "deko3d_cache_tag.h"

#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/math/math_funcs.h"
#include "core/string/ustring.h"
#include "core/templates/hash_map.h"
#include "core/templates/hashfuncs.h"
#include "core/templates/local_vector.h"
#include "servers/rendering/rendering_device_commons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static constexpr uint32_t DEKO3D_SPEC_GLSL_TRAILER_MAGIC = 0x4C474B44; // "DKGL"
#define DEKO3D_SPEC_CACHE_DIR "sdmc:/switch/godot4/spec"

// Strips a stage's GLSL trailer. On a hit: r_glsl gets the source, r_types the
// constant_id -> GLSL type of every `const <type> <name> = SPIRV_CROSS_CONSTANT_ID_<N>;`,
// r_hash folds this stage in (stages in container order), and the DKSH size
// without the trailer is returned. Otherwise p_size comes back unchanged.
static inline int64_t deko3d_spec_take_glsl(const uint8_t *p_dksh, int64_t p_size, HashMap<uint32_t, String> &r_types, uint64_t &r_hash, CharString &r_glsl) {
	if (p_size < 8) {
		return p_size;
	}
	uint32_t magic, len;
	memcpy(&magic, p_dksh + p_size - 4, 4);
	memcpy(&len, p_dksh + p_size - 8, 4);
	if (magic != DEKO3D_SPEC_GLSL_TRAILER_MAGIC) {
		return p_size;
	}
	const int64_t padded = ((int64_t)len + 3) & ~int64_t(3);
	if (padded + 8 > p_size) {
		return p_size;
	}
	const char *src = (const char *)(p_dksh + p_size - 8 - padded);
	r_glsl = String::utf8(src, (int)len).utf8();
	const char *p = r_glsl.get_data();
	while ((p = strstr(p, "= SPIRV_CROSS_CONSTANT_ID_")) != nullptr) {
		const char *line = p;
		while (line > r_glsl.get_data() && line[-1] != '\n') {
			line--;
		}
		const uint32_t id = (uint32_t)atoi(p + strlen("= SPIRV_CROSS_CONSTANT_ID_"));
		if (strncmp(line, "const ", 6) == 0) {
			const char *t = line + 6;
			const char *te = strchr(t, ' ');
			if (te && te < p) {
				r_types[id] = String::utf8(t, te - t);
			}
		}
		p += 26;
	}
	r_hash = hash_murmur3_buffer(r_glsl.get_data(), len, r_hash ? (uint32_t)r_hash : HASH_MURMUR3_SEED) | ((uint64_t)len << 32);
	return p_size - (padded + 8);
}

// Compiler switches that change the output must change the cache key too.
static inline String deko3d_spec_env_tag() {
	static const char *vars[] = { "DEKO3D_UAM_OPT", "DEKO3D_UAM_SKIP", "DEKO3D_UAM_NO_TEXS", "DEKO3D_UAM_NO_REUSE", "DEKO3D_UAM_SAFE_SCHED",
		"DEKO3D_UAM_MIN6", "DEKO3D_UAM_MIN_N", "DEKO3D_UAM_DIAG_STAGE", "DEKO3D_UAM_FRAG_MIN2", "DEKO3D_UAM_NO_WAR", "DEKO3D_UAM_OLD_SCHED_IDS", "DEKO3D_UAM_SSBO_BOUNDS",
		"DEKO3D_UAM_SSBO_CLAMP", "DEKO3D_UAM_SCHED", "DEKO3D_UAM_NO_INDIRECT_TEMP", "DEKO3D_UAM_IF_THRESHOLD", "DEKO3D_UAM_MAXREG" };
	String tag;
	for (const char *v : vars) {
		const char *e = getenv(v);
		if (e && *e) {
			tag += String(v) + "=" + e + ";";
		}
	}
	return tag;
}

// The constant's value as a GLSL literal of its declared type. Exactly the UBO
// path's semantics (see the baker's _spec_constants_to_ubo / _alloc_spec_block):
// the raw 32-bit word (bools 0/1), converted by the GLSL type -- bool: != 0,
// uint: as is, int: int(), float: uintBitsToFloat().
static inline String deko3d_spec_value(const String &p_glsl_type, const RenderingDeviceCommons::PipelineSpecializationConstant &p_c) {
	const uint32_t raw = (p_c.type == RenderingDeviceCommons::PIPELINE_SPECIALIZATION_CONSTANT_TYPE_BOOL) ? (p_c.bool_value ? 1u : 0u) : p_c.int_value;
	if (p_glsl_type == "bool") {
		return raw != 0 ? "true" : "false";
	} else if (p_glsl_type == "uint") {
		return vformat("%du", (int64_t)raw);
	} else if (p_glsl_type == "int") {
		return itos((int32_t)raw);
	} else if (p_glsl_type == "float") {
		float f;
		memcpy(&f, &raw, sizeof f);
		if (!Math::is_finite(f)) {
			return String(); // Leave the default rather than emit inf/nan literals.
		}
		char buf[64];
		snprintf(buf, sizeof buf, "%.9g", (double)f);
		String s = buf;
		if (!s.contains(".") && !s.contains("e")) {
			s += ".0";
		}
		return s;
	}
	return String();
}

// The #define block for a pipeline's values, sorted by constant_id (equal
// values, equal block). Constants no stage uses are left out.
static inline String deko3d_spec_defines(const HashMap<uint32_t, String> &p_types, VectorView<RenderingDeviceCommons::PipelineSpecializationConstant> p_constants) {
	LocalVector<uint32_t> order;
	for (uint32_t k = 0; k < p_constants.size(); k++) {
		uint32_t at = order.size();
		while (at > 0 && p_constants[order[at - 1]].constant_id > p_constants[k].constant_id) {
			at--;
		}
		order.insert(at, k);
	}
	String defines;
	for (uint32_t k : order) {
		const RenderingDeviceCommons::PipelineSpecializationConstant &c = p_constants[k];
		const String *type = p_types.getptr(c.constant_id);
		if (!type) {
			continue;
		}
		const String v = deko3d_spec_value(*type, c);
		if (!v.is_empty()) {
			defines += vformat("#define SPIRV_CROSS_CONSTANT_ID_%d %s\n", (int)c.constant_id, v);
		}
	}
	return defines;
}

// The cache file name (without directory) of one shader + define block.
static inline String deko3d_spec_key(const String &p_shader_name, uint64_t p_glsl_hash, const String &p_defines) {
	return (p_shader_name + "|" + itos((int64_t)p_glsl_hash) + "|" + p_defines + "|" + deko3d_spec_env_tag() + "|" DEKO3D_SPEC_TAG).md5_text();
}

// A stage's source with the define block after its #version line.
static inline String deko3d_spec_source(const CharString &p_glsl, const String &p_defines) {
	String src = String::utf8(p_glsl.get_data());
	const int nl = src.find("\n");
	return nl >= 0 ? src.substr(0, nl + 1) + p_defines + src.substr(nl + 1) : p_defines + src;
}

static inline bool deko3d_spec_store(const String &p_path, const LocalVector<Vector<uint8_t>> &p_blobs) {
	DirAccess::make_dir_recursive_absolute(p_path.get_base_dir());
	Ref<FileAccess> f = FileAccess::open(p_path + ".part", FileAccess::WRITE);
	if (f.is_null()) {
		return false;
	}
	f->store_32(p_blobs.size());
	for (const Vector<uint8_t> &b : p_blobs) {
		f->store_32(b.size());
		f->store_buffer(b.ptr(), b.size());
	}
	f.unref();
	return DirAccess::rename_absolute(p_path + ".part", p_path) == OK;
}
