/**************************************************************************/
/*  deko3d_shader_bake.cpp                                                */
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

#ifdef DEKO3D_SHADER_BAKER

#include "deko3d_shader_bake.h"

#include "deko3d_cache_tag.h"
#include "deko3d_spec.h"
#include "deko3d_uam.h"
#include "rendering_shader_container_deko3d.h"

#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/pck_packer.h"
#include "core/io/resource_loader.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/os/mutex.h"
#include "core/os/time.h"
#include "core/templates/hash_set.h"
#include "core/object/message_queue.h"
#include "scene/main/node.h"
#include "scene/resources/material.h"
#include "scene/resources/packed_scene.h"
#include "servers/rendering/renderer_rd/renderer_scene_render_rd.h"
#include "servers/rendering/renderer_rd/shader_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/rendering_shader_library.h"

// The deko3d driver name plus the compiler version, matched by
// ShaderRD::_get_cache_file_path so the on-device loader looks up the same path
// (and ignores packs baked by an older compiler).
static const char *DEKO3D_API_NAME = "deko3d-" DEKO3D_COMPILER_TAG;

// Where the on-device engine looks for the read-only baked cache.
static const String SHADER_CACHE_RES_ROOT = "res://.godot/shader_cache";

// Recursively load every material/mesh/scene resource under res:// so that
// game-authored materials register their SceneForwardMobile shader versions
// with MaterialStorage. The bake enumerates MaterialStorage afterwards; without
// this pass only the engine's built-in/default materials are baked and the
// device cache-misses (and then fails to runtime-compile) every material the
// game itself ships. Requires the game project/pck to be mounted, e.g.
// `--main-pack game.pck --deko3d-bake out.dksh`.
static void _deko3d_preload_project_resources(List<Node *> &r_kept_instances) {
	// Resource extensions worth loading. Loading a PackedScene or Mesh also loads
	// its embedded sub-resource materials, which is what registers the shaders;
	// we do NOT instantiate anything.
	static const char *kExts[] = { "material", "tres", "res", "mesh", "scn", "tscn", "obj", "gltf", "glb", "gdshader", "shader", nullptr };
	auto is_wanted = [](const String &p_ext) {
		for (int i = 0; kExts[i] != nullptr; i++) {
			if (p_ext == kExts[i]) {
				return true;
			}
		}
		return false;
	};

	HashSet<String> to_load;
	List<String> dirs;
	dirs.push_back("res://");
	while (!dirs.is_empty()) {
		const String dir = dirs.front()->get();
		dirs.pop_front();
		Ref<DirAccess> d = DirAccess::open(dir);
		if (d.is_null()) {
			continue;
		}
		d->list_dir_begin();
		for (String name = d->get_next(); !name.is_empty(); name = d->get_next()) {
			if (name == "." || name == "..") {
				continue;
			}
			String full = dir.path_join(name);
			if (d->current_is_dir()) {
				// Skip the engine's own generated cache/import trees.
				if (name == ".godot" || name == ".import") {
					continue;
				}
				dirs.push_back(full);
				continue;
			}
			// Exported projects ship imported assets as remaps/import sidecars;
			// the loadable resource path is the sidecar's base name.
			String ext = full.get_extension().to_lower();
			bool sidecar = false;
			if (ext == "remap" || ext == "import") {
				full = full.get_basename();
				ext = full.get_extension().to_lower();
				sidecar = true;
			}
			if (is_wanted(ext)) {
				to_load.insert(full);
			} else if (sidecar) {
				// Imported 3D models (.blend, .fbx, .dae, ...) and anything else
				// that imports as a scene, mesh, material or shader: what it
				// imports as decides, not the source file's extension.
				const String type = ResourceLoader::get_resource_type(full);
				if (!type.is_empty() && (ClassDB::is_parent_class(type, "PackedScene") || ClassDB::is_parent_class(type, "Mesh") ||
												ClassDB::is_parent_class(type, "Material") || ClassDB::is_parent_class(type, "Shader"))) {
					to_load.insert(full);
				}
			}
		}
		d->list_dir_end();
	}

	uint32_t loaded = 0;
	for (const String &path : to_load) {
		if (!ResourceLoader::exists(path)) {
			continue;
		}
		Ref<Resource> r = ResourceLoader::load(path, "", ResourceFormatLoader::CACHE_MODE_REUSE);
		if (r.is_valid()) {
			loaded++;
		}
		// A PackedScene stores its materials in packed form; merely loading it does
		// NOT create the live StandardMaterial3D/ShaderMaterial instances, so their
		// SceneForwardMobile shader versions never register and go unbaked (the
		// device then cache-misses every scene material). Instantiate the scene so
		// its materials come alive and register, then free it. GEN_EDIT_STATE_DISABLED
		// keeps it lightweight. (Scenes whose scripts crash on _init are a separate
		// concern; script-less scenes instantiate safely.)
		Ref<PackedScene> ps = r;
		if (ps.is_valid()) {
			Node *inst = ps->instantiate(PackedScene::GEN_EDIT_STATE_DISABLED);
			if (inst) {
				// Keep the instance ALIVE (do not free): freeing it would release the
				// last reference to its materials, which destroys their ShaderRD
				// versions (e.g. the cube's 8c726129) before we enumerate and bake
				// them. The bake process exits immediately after baking, so leaking
				// these instances for the lifetime of the tool is harmless.
				r_kept_instances.push_back(inst);
			}
		}
	}
	// The materials created during instantiation register their shaders lazily: the
	// StandardMaterial3D/BaseMaterial3D queues a shader (re)build via a deferred
	// call, and the actual compile+register happens in flush_changes(). With no main
	// loop running during the bake, drain the message queue (to process the deferred
	// dirty-list adds) then flush material changes, so every used material's
	// SceneForwardMobile version is registered before we enumerate and bake.
	if (MessageQueue::get_singleton()) {
		MessageQueue::get_singleton()->flush();
	}
	BaseMaterial3D::flush_changes();
	if (MessageQueue::get_singleton()) {
		MessageQueue::get_singleton()->flush();
	}

	print_line(vformat("deko3d bake: preloaded %d of %d candidate project resource(s) to register materials.", loaded, (int)to_load.size()));
}

// --- Pipeline specialization variants (--deko3d-capture) --------------------
// While a capture runs, every pipeline created with specialization constants is
// recorded (RD shader + values). At bake time each recorded RD shader is matched
// to its (ShaderRD, version, variant), and the variant's baked container gives
// the stage GLSL the Switch would specialize; compiling it with the same defines
// yields the .dkspec file the Switch would otherwise compile on first use.

struct Deko3dCapturedSpec {
	RID shader;
	Vector<RenderingDeviceCommons::PipelineSpecializationConstant> constants;
};
static Mutex s_capture_mutex;
static LocalVector<Deko3dCapturedSpec> s_captured_specs;
static HashSet<String> s_captured_spec_keys;

void deko3d_capture_note_pipeline(RID p_shader, const Vector<RenderingDeviceCommons::PipelineSpecializationConstant> &p_constants) {
	if (!ShaderRD::keep_versions_for_capture || p_constants.is_empty() || !p_shader.is_valid()) {
		return;
	}
	String key = itos((int64_t)p_shader.get_id());
	for (const RenderingDeviceCommons::PipelineSpecializationConstant &c : p_constants) {
		key += vformat("|%d:%d:%d", (int64_t)c.constant_id, (int)c.type, (int64_t)c.int_value);
	}
	MutexLock lock(s_capture_mutex);
	if (s_captured_spec_keys.has(key)) {
		return;
	}
	s_captured_spec_keys.insert(key);
	s_captured_specs.push_back({ p_shader, p_constants });
}

static Deko3dUamStage _deko3d_uam_stage(RenderingDeviceCommons::ShaderStage p_stage) {
	switch (p_stage) {
		case RenderingDeviceCommons::SHADER_STAGE_FRAGMENT:
			return DEKO3D_UAM_FRAGMENT;
		case RenderingDeviceCommons::SHADER_STAGE_COMPUTE:
			return DEKO3D_UAM_COMPUTE;
		default:
			return DEKO3D_UAM_VERTEX; // As the driver does (only vertex/fragment/compute specialize).
	}
}

// Writes the .dkspec files of one baked variant for the recorded constant sets,
// exactly as RenderingDeviceDriverDeko3d::_specialize_pipeline would on device.
// Returns the number of files written.
static uint32_t _deko3d_bake_spec_variants(const Ref<RenderingShaderContainer> &p_container, const LocalVector<uint32_t> &p_specs, const String &p_out_dir, uint32_t &r_failed) {
	HashMap<uint32_t, String> types;
	uint64_t glsl_hash = 0;
	LocalVector<CharString> glsl;
	LocalVector<RenderingDeviceCommons::ShaderStage> kinds;
	bool any_glsl = false;
	for (const RenderingShaderContainer::Shader &cs : p_container->shaders) {
		Vector<uint8_t> dksh;
		dksh.resize(cs.code_decompressed_size);
		if (!p_container->decompress_code(cs.code_compressed_bytes.ptr(), cs.code_compressed_bytes.size(), cs.code_compression_flags, dksh.ptrw(), cs.code_decompressed_size)) {
			return 0;
		}
		CharString g;
		deko3d_spec_take_glsl(dksh.ptr(), dksh.size(), types, glsl_hash, g);
		any_glsl |= g.length() > 0;
		glsl.push_back(g);
		kinds.push_back(cs.shader_stage);
	}
	if (types.is_empty() || !any_glsl) {
		return 0;
	}
	const String name = String(p_container->shader_name.get_data());

	uint32_t written = 0;
	HashSet<String> done;
	for (uint32_t idx : p_specs) {
		const Deko3dCapturedSpec &spec = s_captured_specs[idx];
		const String defines = deko3d_spec_defines(types, spec.constants);
		if (done.has(defines)) {
			continue;
		}
		done.insert(defines);
		const String path = p_out_dir.path_join(deko3d_spec_key(name, glsl_hash, defines) + ".dkspec");
		if (FileAccess::exists(path)) {
			continue;
		}
		LocalVector<Vector<uint8_t>> blobs;
		bool ok = true;
		for (uint32_t s = 0; s < glsl.size() && ok; s++) {
			Vector<uint8_t> b;
			if (glsl[s].length() > 0) {
				const CharString src = deko3d_spec_source(glsl[s], defines).utf8();
				Deko3dUamResult res = deko3d_uam_compile(_deko3d_uam_stage(kinds[s]), src.get_data());
				if (res.ok) {
					b.resize(res.dksh_size);
					memcpy(b.ptrw(), res.dksh, res.dksh_size);
				} else {
					// The Switch would log this and keep the general shader: same here.
					print_line(vformat("deko3d bake: specialization of '%s' stage %d failed to compile; the Switch will use the general shader.", name, (int)s));
					ok = false;
				}
				deko3d_uam_free(res);
			}
			blobs.push_back(b);
		}
		if (!ok) {
			r_failed++;
			continue;
		}
		if (deko3d_spec_store(path, blobs)) {
			written++;
		}
	}
	return written;
}

Error deko3d_bake_shaders(const String &p_output_pck) {
	RenderingShaderContainerFormatDeko3d format;

	// Scratch dir to stage the cache files before packing.
	const String stage_dir = OS::get_singleton()->get_cache_path().path_join(
			vformat("deko3d_bake_stage_%d", (int)Time::get_singleton()->get_ticks_usec()));
	Error derr = DirAccess::make_dir_recursive_absolute(stage_dir);
	ERR_FAIL_COND_V_MSG(derr != OK, derr, "deko3d bake: cannot create staging dir " + stage_dir);

	Ref<PCKPacker> packer;
	packer.instantiate();
	Error perr = packer->pck_start(p_output_pck);
	ERR_FAIL_COND_V_MSG(perr != OK, perr, "deko3d bake: cannot start pck " + p_output_pck);

	uint32_t baked_groups = 0;
	uint32_t failed_variants = 0;
	uint32_t skipped_multiview = 0;

	// Force the scene renderer to register its shader versions (SceneForwardMobile,
	// sky, etc.). They're created lazily, so without this the bake enumerates only
	// the shaders already registered at startup and misses the main scene shaders.
	if (RendererSceneRenderRD::get_singleton() != nullptr) {
		BitField<RenderingShaderLibrary::FeatureBits> features;
		features.clear(); // BitField's default constructor leaves it uninitialised.
		features.set_flag(RenderingShaderLibrary::FEATURE_ADVANCED_BIT);
		features.set_flag(RenderingShaderLibrary::FEATURE_FP32_BIT);
		// Multiview and FP16 are intentionally NOT enabled. The Switch build sets
		// disable_xr, so the on-device mobile renderer keeps xr_enabled=false and
		// never builds the multiview shader groups; multiview GLSL (gl_ViewIndex)
		// also does not compile under uam. FP16 has no Maxwell hardware support.
		// Baking only ADVANCED+FP32 keeps the pack aligned with what the device
		// actually requests.
		RendererSceneRenderRD::get_singleton()->enable_features(features);
	}

	// Load the game's own resources so their materials register shader versions
	// (no-op if nothing but the engine defaults is mounted). Instantiated scenes are
	// kept alive in kept_instances through baking so their material shader versions
	// aren't freed before we enumerate them; they leak until the tool exits (fine).
	List<Node *> kept_instances;
	_deko3d_preload_project_resources(kept_instances);

	// Spec variants recorded during a capture, by RD shader.
	HashMap<RID, LocalVector<uint32_t>> specs_by_shader;
	{
		MutexLock lock(s_capture_mutex);
		for (uint32_t i = 0; i < s_captured_specs.size(); i++) {
			specs_by_shader[s_captured_specs[i].shader].push_back(i);
		}
	}
	const String spec_dir = p_output_pck + ".spec";
	uint32_t spec_written = 0;
	uint32_t spec_failed = 0;
	if (!specs_by_shader.is_empty()) {
		DirAccess::make_dir_recursive_absolute(spec_dir);
		print_line(vformat("deko3d bake: %d pipeline specialization(s) recorded during play, on %d shader(s).", (int)s_captured_specs.size(), (int)specs_by_shader.size()));
	}

	// Bakes every enabled group/variant of one (shader, version) pair into the pack.
	auto bake_version = [&](ShaderRD *shader, RID version) {
		if (shader == nullptr || !version.is_valid()) {
			return;
		}
		const int64_t variant_count = shader->get_variant_count();
		const int64_t group_count = shader->get_group_count();

		for (int64_t g = 0; g < group_count; g++) {
			if (!shader->is_group_enabled(g)) {
				continue;
			}

			const String cache_path = shader->version_get_cache_file_relative_path(version, g, DEKO3D_API_NAME);
			const LocalVector<int> &group_variants = shader->get_group_to_variants(g);

			Vector<Vector<uint8_t>> variant_data;
			variant_data.resize(variant_count);

			uint32_t group_baked = 0;
			uint32_t group_total = 0;
			for (int64_t v = 0; v < variant_count; v++) {
				if (!shader->is_variant_enabled(v) || shader->get_variant_to_group(v) != g) {
					continue;
				}

				Vector<String> stage_sources = shader->version_build_variant_stage_sources(version, v);
				// Multiview (single-pass stereo XR) variants can't run on Switch (XR is
				// disabled in the device build) and uam has no GL_OVR_multiview2 support,
				// so skip them rather than counting them as failures. Projects with XR
				// enabled (e.g. VR games) generate these for many shaders.
				bool is_multiview = false;
				for (const String &src : stage_sources) {
					if (src.contains("#define USE_MULTIVIEW")) {
						is_multiview = true;
						break;
					}
				}
				if (is_multiview) {
					skipped_multiview++;
					continue;
				}
				group_total++;
				Vector<RD::ShaderStageSPIRVData> spirv = ShaderRD::compile_stages(stage_sources, shader->get_dynamic_buffers());
				if (spirv.is_empty()) {
					failed_variants++;
					continue;
				}

				Ref<RenderingShaderContainer> container = format.create_container();
				if (!container->set_code_from_spirv(shader->get_name(), spirv)) {
					failed_variants++;
					continue;
				}
				variant_data.write[v] = container->to_bytes();
				group_baked++;

				if (!specs_by_shader.is_empty()) {
					// The RD shader this variant got on the PC: what the recorded pipelines name.
					const RID rd_shader = shader->version_get_shader(version, v);
					const LocalVector<uint32_t> *specs = specs_by_shader.getptr(rd_shader);
					if (specs) {
						spec_written += _deko3d_bake_spec_variants(container, *specs, spec_dir, spec_failed);
					}
				}
			}

			print_line(vformat("deko3d bake:   %s group %d: %d/%d variants baked. [%s]", String(shader->get_name()), (int)g, group_baked, group_total, cache_path));

			PackedByteArray cache_bytes = ShaderRD::save_shader_cache_bytes(group_variants, variant_data);
			if (cache_bytes.is_empty()) {
				continue;
			}

			const String disk_path = stage_dir.path_join(cache_path);
			DirAccess::make_dir_recursive_absolute(disk_path.get_base_dir());
			Ref<FileAccess> f = FileAccess::open(disk_path, FileAccess::WRITE);
			if (f.is_null()) {
				WARN_PRINT("deko3d bake: cannot stage cache file " + disk_path);
				continue;
			}
			f->store_buffer(cache_bytes);
			f.unref();

			packer->add_file(SHADER_CACHE_RES_ROOT.path_join(cache_path), disk_path);
			baked_groups++;
		}
	};

	// Collect the distinct native ShaderRD objects in play, from both the embedded
	// set (effects/canvas/etc. registered at renderer init) and the live material
	// shaders (which pull in SceneForwardMobile etc.). We then bake EVERY version
	// each ShaderRD owns -- not just the versions reachable via a material's
	// get_native_shader_and_version(), which returns only base versions and misses
	// the specialized material versions (e.g. a StandardMaterial3D's SPECULAR_...
	// version) that already exist at bake time but are owned directly by the shader.
	HashSet<ShaderRD *> shaders;

	ShaderRD::shaders_embedded_set_lock();
	const ShaderRD::ShaderVersionPairSet &pairs = ShaderRD::shaders_embedded_set_get();
	print_line(vformat("deko3d bake: scene renderer singleton %s; %d embedded shader version(s) registered.",
			RendererSceneRenderRD::get_singleton() != nullptr ? "present" : "ABSENT", (int)pairs.size()));
	for (const Pair<ShaderRD *, RID> &pair : pairs) {
		if (pair.first != nullptr) {
			shaders.insert(pair.first);
		}
	}
	ShaderRD::shaders_embedded_set_unlock();

	RendererRD::MaterialStorage *material_storage = RendererRD::MaterialStorage::get_singleton();
	if (material_storage != nullptr) {
		LocalVector<RID> all_shaders = material_storage->get_shader_list();
		print_line(vformat("deko3d bake: %d live material shader(s).", (int)all_shaders.size()));
		for (const RID &rid : all_shaders) {
			RendererRD::MaterialStorage::ShaderData *shader_data = material_storage->shader_get_data(rid);
			if (shader_data != nullptr) {
				Pair<ShaderRD *, RID> nv = shader_data->get_native_shader_and_version();
				if (nv.first != nullptr) {
					shaders.insert(nv.first);
				}
			}
		}
	}

	// Bake every version owned by each collected shader.
	uint32_t total_versions = 0;
	for (ShaderRD *shader : shaders) {
		LocalVector<RID> versions = shader->get_version_list();
		total_versions += versions.size();
		for (const RID &ver : versions) {
			bake_version(shader, ver);
		}
	}
	print_line(vformat("deko3d bake: %d shader(s), %d total version(s) enumerated for baking.", (int)shaders.size(), (int)total_versions));

	Error ferr = packer->flush();
	ERR_FAIL_COND_V_MSG(ferr != OK, ferr, "deko3d bake: failed to flush pck " + p_output_pck);

	print_line(vformat("deko3d bake: wrote %d shader group(s) to %s (%d variant(s) failed, %d XR multiview variant(s) skipped).", baked_groups, p_output_pck, failed_variants, skipped_multiview));
	if (!specs_by_shader.is_empty()) {
		print_line(vformat("deko3d bake: wrote %d specialization variant(s) to %s (%d failed to compile).", spec_written, spec_dir, spec_failed));
	}
	return baked_groups > 0 ? OK : ERR_CANT_CREATE;
}

#endif // DEKO3D_SHADER_BAKER
