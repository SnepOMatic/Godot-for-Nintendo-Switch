/**************************************************************************/
/*  switch_android_lib.cpp                                                */
/**************************************************************************/
/* Loads the native libraries (GDExtensions) of Android games. They're    */
/* arm64 code, like the Switch's, and a GDExtension talks to the engine   */
/* through function pointers it's given, so all it needs from Android is  */
/* a C library: switch_android_libc.c.                                    */
/*                                                                        */
/* The library comes from lib/arm64-v8a in the game's .apk, or from a     */
/* file of that name next to the game or in sdmc:/godot/lib. It is        */
/* prepared in a block of the heap (switch_android_elf.c), which is then  */
/* mapped as code; the block itself can't be used until it's unmapped.    */
/*                                                                        */
/* Not supported: libraries that use Android itself (Java, windows,       */
/* OpenGL ES...). Functions the Switch lacks are listed in the log, and   */
/* only fail when they're called.                                         */
/**************************************************************************/

#include "switch_android_lib.h"

#include "switch_android_elf.h"

#include "core/io/file_access.h"
#include "core/io/zip_io.h"
#include "core/os/mutex.h"
#include "core/os/os.h"
#include "core/string/print_string.h"

#include <malloc.h>
#include <string.h>

#include "switch_wrapper.h"

namespace {

struct Range {
	size_t offset, size;
	int flags;
};

struct Library {
	AndroidElf elf;
	void *heap = nullptr;
	Range ranges[32]; // Runs of pages with the same permissions.
	int range_count = 0;
	Library *deps[ANDROID_ELF_MAX_NEEDED] = {};
	int dep_count = 0;
	Library *next = nullptr;
};

Library *libraries = nullptr;

// Android's own libraries: what they have is in switch_android_libc.c, or missing.
bool _is_system_library(const String &p_name) {
	static const char *const names[] = { "libc.so", "libm.so", "libdl.so", "liblog.so", "libstdc++.so", "libandroid.so", "libz.so", "libEGL.so",
		"libGLESv1_CM.so", "libGLESv2.so", "libGLESv3.so", "libvulkan.so", "libOpenSLES.so", "libaaudio.so", "libjnigraphics.so", "libmediandk.so",
		"libgodot_android.so" };
	for (const char *name : names) {
		if (p_name == name) {
			return true;
		}
	}
	return false;
}

bool _read_from_apk(const String &p_apk, const String &p_name, Vector<uint8_t> &r_data) {
	Ref<FileAccess> io_file;
	zlib_filefunc_def io = zipio_create_io(&io_file);
	unzFile zip = unzOpen2(p_apk.utf8().get_data(), &io);
	if (!zip) {
		return false;
	}
	bool ok = false;
	unz_file_info64 info;
	if (unzLocateFile(zip, ("lib/arm64-v8a/" + p_name).utf8().get_data(), 1) == UNZ_OK && unzGetCurrentFileInfo64(zip, &info, nullptr, 0, nullptr, 0, nullptr, 0) == UNZ_OK && info.uncompressed_size > 0 && info.uncompressed_size < 512 * 1024 * 1024 && unzOpenCurrentFile(zip) == UNZ_OK) {
		r_data.resize(info.uncompressed_size);
		ok = unzReadCurrentFile(zip, r_data.ptrw(), r_data.size()) == (int)r_data.size();
		unzCloseCurrentFile(zip);
	}
	unzClose(zip);
	return ok;
}

bool _read(const String &p_name, Vector<uint8_t> &r_data, String &r_from) {
	const String game = OS::get_singleton()->get_environment("GODOT_SWITCH_MAIN_PACK");
	if (game.get_extension().to_lower() == "apk" && _read_from_apk(game, p_name, r_data)) {
		r_from = game.get_file();
		return true;
	}
	const String folders[] = { game.get_base_dir(), "sdmc:/godot/lib" };
	for (const String &folder : folders) {
		const String path = folder.path_join(p_name);
		if (!folder.is_empty() && FileAccess::exists(path)) {
			r_data = FileAccess::get_file_as_bytes(path);
			r_from = path;
			return !r_data.is_empty();
		}
	}
	return false;
}

struct LinkInfo {
	const Library *library;
	String missing;
};

uint64_t _resolve(const char *p_name, void *p_user) {
	const Library *library = ((const LinkInfo *)p_user)->library;
	for (int i = 0; i < library->dep_count; i++) {
		if (const uint64_t address = android_elf_symbol(&library->deps[i]->elf, p_name)) {
			return address;
		}
	}
	return (uint64_t)switch_android_libc_symbol(p_name);
}

void _report_missing(const char *p_name, void *p_user) {
	String &missing = ((LinkInfo *)p_user)->missing;
	missing += (missing.is_empty() ? "" : ", ") + String(p_name);
}

bool _find_ranges(Library *p_library) {
	const AndroidElf &elf = p_library->elf;
	size_t start = 0;
	int flags = android_elf_page_flags(&elf, 0);
	for (size_t at = ANDROID_ELF_PAGE; at <= elf.image_size; at += ANDROID_ELF_PAGE) {
		const int now = at < elf.image_size ? android_elf_page_flags(&elf, at) : -1;
		if (now != flags) {
			if (p_library->range_count == (int)(sizeof(p_library->ranges) / sizeof(p_library->ranges[0]))) {
				return false;
			}
			p_library->ranges[p_library->range_count++] = { start, at - start, flags };
			start = at;
			flags = now;
		}
	}
	return true;
}

// Returns false if some of it is still mapped: its heap block can't be used again then.
// Piece by piece: the kernel wants all pages of a call in the same state.
bool _unmap(const Library *p_library) {
	bool ok = true;
	for (int i = p_library->range_count - 1; i >= 0; i--) {
		const Range &range = p_library->ranges[i];
		ok = R_SUCCEEDED(svcUnmapProcessCodeMemory(envGetOwnProcessHandle(), p_library->elf.base + range.offset, (u64)p_library->heap + range.offset, range.size)) && ok;
	}
	return ok;
}

bool _set_permissions(const Library *p_library, Result &r_rc) {
	for (int i = 0; i < p_library->range_count; i++) {
		const Range &range = p_library->ranges[i];
		if (range.flags == 0) {
			continue; // A gap.
		}
		const u32 perm = (range.flags & ANDROID_ELF_W) ? Perm_Rw : ((range.flags & ANDROID_ELF_X) ? Perm_Rx : Perm_R);
		r_rc = svcSetProcessMemoryPermission(envGetOwnProcessHandle(), p_library->elf.base + range.offset, range.size, perm);
		if (R_FAILED(r_rc)) {
			return false;
		}
	}
	return true;
}

Library *_load(const String &p_name, int p_depth) {
	for (Library *library = libraries; library; library = library->next) {
		if (p_name == library->elf.name) {
			return library;
		}
	}
	if (envGetOwnProcessHandle() == INVALID_HANDLE || p_depth > 8) {
		switch_android_report("Android library " + p_name + ": the homebrew loader doesn't allow loading code.");
		return nullptr;
	}

	Vector<uint8_t> file;
	String from;
	if (!_read(p_name, file, from)) {
		switch_android_report("Android library " + p_name + ": not found. It's part of the game's Android version (.apk): run that one, or put the file next to the game.");
		return nullptr;
	}

	char error[200] = "";
	const size_t size = android_elf_measure(file.ptr(), file.size(), error, sizeof(error));
	if (size == 0) {
		switch_android_report(vformat("Android library %s: %s.", p_name, error));
		return nullptr;
	}
	Library *library = memnew(Library);
	library->heap = memalign(ANDROID_ELF_PAGE, size);
	if (!library->heap) {
		switch_android_report("Android library " + p_name + ": not enough memory.");
		memdelete(library);
		return nullptr;
	}
	memset(library->heap, 0, size);

	// Keep the address free until the library is mapped there.
	virtmemLock();
	void *address = virtmemFindCodeMemory(size, 0x1000);
	VirtmemReservation *reservation = address ? virtmemAddReservation(address, size) : nullptr;
	virtmemUnlock();

	LinkInfo link = { library, String() };
	Result rc = 0;
	bool ok = reservation && android_elf_load(&library->elf, p_name.utf8().get_data(), file.ptr(), file.size(), (uint8_t *)library->heap, (uint64_t)address, error, sizeof(error));
	file.clear();
	for (int i = 0; ok && i < library->elf.needed_count; i++) {
		const String needed = android_elf_needed(&library->elf, i);
		if (_is_system_library(needed)) {
			continue;
		}
		Library *dep = _load(needed, p_depth + 1);
		if (dep) {
			library->deps[library->dep_count++] = dep;
		} else {
			snprintf(error, sizeof(error), "it needs %s", needed.utf8().get_data());
			ok = false;
		}
	}
	ok = ok && android_elf_link(&library->elf, _resolve, _report_missing, &link, (uint64_t)&switch_android_missing, error, sizeof(error));

	if (ok && !_find_ranges(library)) {
		snprintf(error, sizeof(error), "too many segments");
		ok = false;
	}

	bool mapped = false;
	if (ok) {
		armDCacheFlush(library->heap, size);
		rc = svcMapProcessCodeMemory(envGetOwnProcessHandle(), (u64)address, (u64)library->heap, size);
		mapped = ok = R_SUCCEEDED(rc);
		if (!ok) {
			snprintf(error, sizeof(error), "mapping its code failed (0x%x)", rc);
		} else if (!_set_permissions(library, rc)) {
			snprintf(error, sizeof(error), "setting its permissions failed (0x%x)", rc);
			ok = false;
		}
	}
	virtmemLock();
	if (reservation) {
		virtmemRemoveReservation(reservation);
	}
	virtmemUnlock();

	if (!ok) {
		switch_android_report(vformat("Android library %s: can't be used: %s.", p_name, error[0] ? error : "no free address"));
		if (!mapped || _unmap(library)) {
			free(library->heap);
		}
		memdelete(library);
		return nullptr;
	}
	android_elf_moved(&library->elf);
	for (int i = 0; i < library->range_count; i++) {
		if (library->ranges[i].flags & ANDROID_ELF_X) {
			armICacheInvalidate((uint8_t *)address + library->ranges[i].offset, library->ranges[i].size);
		}
	}
	library->next = libraries;
	libraries = library;
	switch_android_report(vformat("Android library %s: loaded from %s at 0x%x (%d KB).", p_name, from, (uint64_t)address, (uint64_t)(library->elf.lib_size / 1024)));
	if (!link.missing.is_empty()) {
		switch_android_report(vformat("Android library %s: functions the Switch doesn't have: %s.", p_name, link.missing));
	}

	// Its global constructors.
	typedef void (*InitFunction)(int, char **, char **);
	static char *no_strings[] = { nullptr };
	if (library->elf.init) {
		((InitFunction)(library->elf.base + library->elf.init))(0, no_strings, no_strings);
	}
	const uint64_t *init_array = (const uint64_t *)(library->elf.base + library->elf.init_array);
	for (uint64_t i = 0; library->elf.init_array && i < library->elf.init_array_count; i++) {
		if (init_array[i] != 0 && init_array[i] != UINT64_MAX) {
			((InitFunction)init_array[i])(0, no_strings, no_strings);
		}
	}
	return library;
}

} // namespace

static Mutex report_mutex;
static String report;
static bool log_is_open = false;

void switch_android_report(const String &p_text) {
	{
		MutexLock lock(report_mutex);
		if (!log_is_open) {
			report += p_text + "\n";
			return;
		}
	}
	print_line(p_text);
}

void switch_android_report_flush() {
	String text;
	{
		MutexLock lock(report_mutex);
		log_is_open = true;
		text = report.strip_edges();
		report = String();
	}
	if (!text.is_empty()) {
		print_line(text);
	}
}

void *switch_android_lib_open(const String &p_path) {
	return _load(p_path.get_file(), 0);
}

bool switch_android_lib_is_handle(const void *p_handle) {
	for (const Library *library = libraries; library; library = library->next) {
		if (library == p_handle) {
			return true;
		}
	}
	return false;
}

void *switch_android_lib_symbol(void *p_handle, const String &p_name) {
	return (void *)android_elf_symbol(&((Library *)p_handle)->elf, p_name.utf8().get_data());
}

void switch_android_libs_unmap(void) {
	// Not freed: a paused thread may hold the heap's lock.
	for (const Library *library = libraries; library; library = library->next) {
		_unmap(library);
	}
	libraries = nullptr;
}

const char *switch_android_lib_at(uint64_t p_address, uint64_t *r_offset) {
	for (const Library *library = libraries; library; library = library->next) {
		if (p_address >= library->elf.base && p_address < library->elf.base + library->elf.image_size) {
			*r_offset = p_address - library->elf.base;
			return library->elf.name;
		}
	}
	return nullptr;
}

void switch_android_log(const char *p_text) {
	switch_android_report("Android library: " + String::utf8(p_text).strip_edges());
}

// For the C++ exceptions inside a library.
int switch_android_iterate_phdr(int (*p_callback)(void *, size_t, void *), void *p_data) {
	struct {
		uint64_t addr;
		const char *name;
		const void *phdr;
		uint16_t phnum;
		uint64_t adds, subs;
		uint64_t tls_modid;
		void *tls_data;
	} info;
	int result = 0;
	for (const Library *library = libraries; library && result == 0; library = library->next) {
		memset(&info, 0, sizeof(info));
		info.addr = library->elf.base;
		info.name = library->elf.name;
		info.phdr = library->elf.phdrs;
		info.phnum = library->elf.phnum;
		info.adds = 1;
		result = p_callback(&info, sizeof(info), p_data);
	}
	return result;
}
