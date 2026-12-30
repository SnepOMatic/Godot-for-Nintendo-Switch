/**************************************************************************/
/*  switch_status_overlay.h                                               */
/**************************************************************************/
/* Switch port: the "Loading" screen and "Compiling shaders" badge of     */
/* drivers/deko3d/deko3d_status_overlay.*, for Vulkan. See the .cpp.      */
/**************************************************************************/

#pragma once

#if defined(HORIZON_ENABLED) && defined(DEKO3D_ENABLED)
#define SWITCH_VULKAN_OVERLAY

#include "core/io/image.h"
#include "core/os/mutex.h"
#include "core/os/thread.h"
#include "core/templates/local_vector.h"
#include "core/templates/safe_refcount.h"
#include "drivers/vulkan/godot_vulkan.h"

// While the driver builds a pipeline (Mesa compiles the GPU code then).
struct SwitchPipelineScope {
	SwitchPipelineScope();
	~SwitchPipelineScope();
};

class SwitchVulkanOverlay {
public:
	// Held while the engine acquires, presents or changes the swap chain, so that the
	// overlay's own frames never get in between. Taken before the queue's submit mutex.
	Mutex mutex;

	// Call these with the mutex held.
	void set_target(VkPhysicalDevice p_physical_device, VkDevice p_device, uint32_t p_queue_family, VkQueue p_queue, BinaryMutex *p_submit_mutex, VkSwapchainKHR p_swapchain, VkFormat p_format, const VkExtent2D &p_extent, const VkImage *p_images, uint32_t p_image_count);
	void clear_target();
	// The "Loading" screen, once per run.
	void present_boot();
	// The engine's frame is about to be submitted: commands to run after it that add the
	// badge, or null if nothing is compiling.
	VkCommandBuffer decorate_frame(uint32_t p_image);
	void note_present(uint32_t p_image);

	void finish(); // Before the device goes.

private:
	static constexpr int BADGE_FRAMES = 3;

	struct Buffer {
		VkBuffer buffer = VK_NULL_HANDLE;
		VkDeviceMemory memory = VK_NULL_HANDLE;
		uint8_t *data = nullptr;
	};

	VkPhysicalDevice physical_device = VK_NULL_HANDLE;
	VkDevice device = VK_NULL_HANDLE;
	VkQueue queue = VK_NULL_HANDLE;
	BinaryMutex *submit_mutex = nullptr;
	PFN_vkAcquireNextImageKHR acquire_next_image = nullptr;
	PFN_vkQueuePresentKHR queue_present = nullptr;
	VkCommandPool pool = VK_NULL_HANDLE;
	VkCommandBuffer cmd = VK_NULL_HANDLE;
	VkFence fence = VK_NULL_HANDLE;
	VkSemaphore acquire_semaphore = VK_NULL_HANDLE;

	// The current swap chain.
	VkSwapchainKHR swapchain = VK_NULL_HANDLE;
	VkExtent2D extent = {};
	bool bgra = false;
	LocalVector<VkImage> images;
	LocalVector<VkSemaphore> present_semaphores;
	int last_presented = -1;

	bool failed = false;
	bool boot_shown = false;
	Ref<Image> badge_source[BADGE_FRAMES];
	Ref<Image> digits_source;
	Ref<Image> badge[BADGE_FRAMES]; // At the size for this output.
	Ref<Image> digits;
	uint32_t digit_width = 0;
	Buffer badge_buffer;

	SafeNumeric<uint64_t> last_present_msec;
	SafeFlag last_present_by_heartbeat;
	Thread heartbeat;
	SafeFlag exit_heartbeat;

	static Ref<Image> _load(const String &p_path);
	bool _create_device_objects(uint32_t p_queue_family);
	bool _create_buffer(VkDeviceSize p_size, Buffer &r_buffer);
	void _free_buffer(Buffer &r_buffer);
	void _write_pixels(const Ref<Image> &p_image, uint8_t *r_data) const;
	bool _begin();
	void _barrier(VkImage p_image, VkImageLayout p_from, VkImageLayout p_to);
	void _copy_to_image(const Buffer &p_buffer, VkImage p_image, uint32_t p_x, uint32_t p_y, uint32_t p_width, uint32_t p_height);
	bool _record_badge(VkImage p_image);
	bool _acquire(uint32_t &r_image);
	void _submit_and_present(uint32_t p_image);
	void _heartbeat_tick();
	static void _heartbeat_func(void *p_self);
};

#endif // HORIZON_ENABLED && DEKO3D_ENABLED
