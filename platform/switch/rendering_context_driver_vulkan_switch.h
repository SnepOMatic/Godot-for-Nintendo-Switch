// Vulkan (Mesa NVK) on the Switch: a surface for the console's native window.
// After bavvtm's godot-platform-switch (MIT).
#pragma once

#ifdef VULKAN_ENABLED

#include "drivers/vulkan/rendering_context_driver_vulkan.h"

class RenderingContextDriverVulkanSwitch : public RenderingContextDriverVulkan {
protected:
	virtual const char *_get_platform_surface_extension() const override;

public:
	struct WindowPlatformData {
		void *window; // NWindow *
	};

	virtual SurfaceID surface_create(const void *p_platform_data) override;
};

#endif // VULKAN_ENABLED
