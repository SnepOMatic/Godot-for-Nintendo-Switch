// How much memory is registered with the GPU, for --switch-perf. deko3d, Mesa's NVK and its older
// OpenGL driver all get theirs through libnx's nvMapCreate(), which is wrapped here (detect.py).

#include <stdatomic.h>
#include <stdint.h>
#include <switch.h>

static atomic_ullong gpu_bytes;
static atomic_uint gpu_maps;

Result __real_nvMapCreate(NvMap *m, void *cpu_addr, u32 size, u32 align, NvKind kind, bool is_cpu_cacheable);
void __real_nvMapClose(NvMap *m);

Result __wrap_nvMapCreate(NvMap *m, void *cpu_addr, u32 size, u32 align, NvKind kind, bool is_cpu_cacheable) {
	Result rc = __real_nvMapCreate(m, cpu_addr, size, align, kind, is_cpu_cacheable);
	if (R_SUCCEEDED(rc)) {
		atomic_fetch_add(&gpu_bytes, m->size);
		atomic_fetch_add(&gpu_maps, 1);
	}
	return rc;
}

void __wrap_nvMapClose(NvMap *m) {
	// One opened with nvMapLoadRemote() has no address, and was not counted.
	if (m->has_init && m->cpu_addr) {
		atomic_fetch_sub(&gpu_bytes, m->size);
		atomic_fetch_sub(&gpu_maps, 1);
	}
	__real_nvMapClose(m);
}

uint64_t switch_gpu_memory_bytes(void) {
	return atomic_load(&gpu_bytes);
}

uint32_t switch_gpu_memory_maps(void) {
	return atomic_load(&gpu_maps);
}
