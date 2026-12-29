#include "rendering_context_driver_vulkan_switch.h"

#ifdef VULKAN_ENABLED

#include "core/variant/variant.h"
#include "drivers/vulkan/godot_vulkan.h"

const char *RenderingContextDriverVulkanSwitch::_get_platform_surface_extension() const {
	return VK_NN_VI_SURFACE_EXTENSION_NAME;
}

RenderingContextDriver::SurfaceID RenderingContextDriverVulkanSwitch::surface_create(const void *p_platform_data) {
	const WindowPlatformData *wpd = (const WindowPlatformData *)p_platform_data;
	ERR_FAIL_NULL_V(wpd, SurfaceID());

	PFN_vkCreateViSurfaceNN create_vi_surface = (PFN_vkCreateViSurfaceNN)vkGetInstanceProcAddr(instance_get(), "vkCreateViSurfaceNN");
	ERR_FAIL_NULL_V_MSG(create_vi_surface, SurfaceID(), "Switch: the Vulkan driver has no vkCreateViSurfaceNN.");

	VkViSurfaceCreateInfoNN create_info = {};
	create_info.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN;
	create_info.window = wpd->window;

	VkSurfaceKHR vk_surface = VK_NULL_HANDLE;
	const VkResult err = create_vi_surface(instance_get(), &create_info, get_allocation_callbacks(VK_OBJECT_TYPE_SURFACE_KHR), &vk_surface);
	ERR_FAIL_COND_V_MSG(err != VK_SUCCESS, SurfaceID(), vformat("Switch: vkCreateViSurfaceNN failed (%d).", (int)err));

	Surface *surface = memnew(Surface);
	surface->vk_surface = vk_surface;
	return SurfaceID(surface);
}

// Mesa's own threads compile shaders, and the default stack (128 KB) is too small for that.
extern "C" {
int __real___syscall_thread_create(void **r_thread, void *(*p_func)(void *), void *p_arg, void *p_stack, size_t p_size);
int __wrap___syscall_thread_create(void **r_thread, void *(*p_func)(void *), void *p_arg, void *p_stack, size_t p_size) {
	if (p_stack == nullptr && p_size < 2 * 1024 * 1024) {
		p_size = 2 * 1024 * 1024;
	}
	return __real___syscall_thread_create(r_thread, p_func, p_arg, p_stack, p_size);
}
}

#endif // VULKAN_ENABLED
