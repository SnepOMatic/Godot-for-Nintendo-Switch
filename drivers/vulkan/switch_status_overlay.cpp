/**************************************************************************/
/*  switch_status_overlay.cpp                                             */
/**************************************************************************/
/* Switch port: feedback while shaders compile, on Vulkan (Mesa NVK).     */
/*                                                                        */
/* The first time a scene is shown, its shaders compile (glslang, then    */
/* Mesa) for up to a minute, and the engine presents nothing. Same        */
/* pictures and behaviour as deko3d's (drivers/deko3d/                    */
/* deko3d_status_overlay.cpp, whose compile counters are used here too):  */
/*  - a "Loading..." screen until the engine's first frame;               */
/*  - a "Compiling shaders..." badge with a counter, added to the         */
/*    engine's frames, or, when it has been quiet for a while, shown by a */
/*    thread on a copy of the last frame.                                 */
/* The pictures are put together on the CPU, and only copy commands are   */
/* used: no shader has to compile for this.                               */
/**************************************************************************/

#include "switch_status_overlay.h"

#ifdef SWITCH_VULKAN_OVERLAY

#include "core/io/file_access.h"
#include "core/os/os.h"
#include "core/string/print_string.h"
#include "drivers/deko3d/deko3d_status_overlay.h"

// No engine frame for this long while compiling: the thread shows one.
static constexpr uint64_t HEARTBEAT_IDLE_MSEC = 600;
static constexpr uint64_t BADGE_FRAME_MSEC = 330;
// Characters in digits.png, and the width of one at 720p.
static const char DIGIT_CELLS[] = "0123456789/ ";
static constexpr int DIGIT_COUNT = sizeof(DIGIT_CELLS) - 1;
static constexpr uint32_t DIGIT_WIDTH = 13;

static SafeNumeric<int> s_pipelines_in_flight;

SwitchPipelineScope::SwitchPipelineScope() {
	s_pipelines_in_flight.increment();
}

SwitchPipelineScope::~SwitchPipelineScope() {
	s_pipelines_in_flight.decrement();
}

Ref<Image> SwitchVulkanOverlay::_load(const String &p_path) {
	const Vector<uint8_t> png = FileAccess::get_file_as_bytes(p_path);
	Ref<Image> image;
	image.instantiate();
	if (png.is_empty() || image->load_png_from_buffer(png) != OK || image->is_empty()) {
		return Ref<Image>();
	}
	image->convert(Image::FORMAT_RGBA8);
	return image;
}

bool SwitchVulkanOverlay::_create_buffer(VkDeviceSize p_size, Buffer &r_buffer) {
	VkBufferCreateInfo buffer_info = {};
	buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	buffer_info.size = p_size;
	buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
	if (vkCreateBuffer(device, &buffer_info, nullptr, &r_buffer.buffer) != VK_SUCCESS) {
		return false;
	}
	VkMemoryRequirements requirements;
	vkGetBufferMemoryRequirements(device, r_buffer.buffer, &requirements);
	VkPhysicalDeviceMemoryProperties properties;
	vkGetPhysicalDeviceMemoryProperties(physical_device, &properties);
	const VkMemoryPropertyFlags wanted = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	for (uint32_t i = 0; i < properties.memoryTypeCount; i++) {
		if (!(requirements.memoryTypeBits & (1u << i)) || (properties.memoryTypes[i].propertyFlags & wanted) != wanted) {
			continue;
		}
		VkMemoryAllocateInfo memory_info = {};
		memory_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
		memory_info.allocationSize = requirements.size;
		memory_info.memoryTypeIndex = i;
		void *data = nullptr;
		if (vkAllocateMemory(device, &memory_info, nullptr, &r_buffer.memory) == VK_SUCCESS &&
				vkBindBufferMemory(device, r_buffer.buffer, r_buffer.memory, 0) == VK_SUCCESS &&
				vkMapMemory(device, r_buffer.memory, 0, VK_WHOLE_SIZE, 0, &data) == VK_SUCCESS) {
			r_buffer.data = (uint8_t *)data;
			return true;
		}
		break;
	}
	_free_buffer(r_buffer);
	return false;
}

void SwitchVulkanOverlay::_free_buffer(Buffer &r_buffer) {
	if (r_buffer.buffer != VK_NULL_HANDLE) {
		vkDestroyBuffer(device, r_buffer.buffer, nullptr);
	}
	if (r_buffer.memory != VK_NULL_HANDLE) {
		vkFreeMemory(device, r_buffer.memory, nullptr); // Unmaps it.
	}
	r_buffer = Buffer();
}

bool SwitchVulkanOverlay::_create_device_objects(uint32_t p_queue_family) {
	acquire_next_image = (PFN_vkAcquireNextImageKHR)vkGetDeviceProcAddr(device, "vkAcquireNextImageKHR");
	queue_present = (PFN_vkQueuePresentKHR)vkGetDeviceProcAddr(device, "vkQueuePresentKHR");
	if (!acquire_next_image || !queue_present) {
		return false;
	}
	VkCommandPoolCreateInfo pool_info = {};
	pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
	pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	pool_info.queueFamilyIndex = p_queue_family;
	if (vkCreateCommandPool(device, &pool_info, nullptr, &pool) != VK_SUCCESS) {
		return false;
	}
	VkCommandBufferAllocateInfo cmd_info = {};
	cmd_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
	cmd_info.commandPool = pool;
	cmd_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	cmd_info.commandBufferCount = 1;
	VkFenceCreateInfo fence_info = {};
	fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
	VkSemaphoreCreateInfo semaphore_info = {};
	semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
	return vkAllocateCommandBuffers(device, &cmd_info, &cmd) == VK_SUCCESS &&
			vkCreateFence(device, &fence_info, nullptr, &fence) == VK_SUCCESS &&
			vkCreateSemaphore(device, &semaphore_info, nullptr, &acquire_semaphore) == VK_SUCCESS;
}

void SwitchVulkanOverlay::set_target(VkPhysicalDevice p_physical_device, VkDevice p_device, uint32_t p_queue_family, VkQueue p_queue, BinaryMutex *p_submit_mutex, VkSwapchainKHR p_swapchain, VkFormat p_format, const VkExtent2D &p_extent, const VkImage *p_images, uint32_t p_image_count) {
	clear_target();
	if (failed) {
		return;
	}
	bgra = p_format == VK_FORMAT_B8G8R8A8_UNORM || p_format == VK_FORMAT_B8G8R8A8_SRGB;
	if (!bgra && p_format != VK_FORMAT_R8G8B8A8_UNORM && p_format != VK_FORMAT_R8G8B8A8_SRGB) {
		return;
	}
	if (device == VK_NULL_HANDLE) {
		physical_device = p_physical_device;
		device = p_device;
		queue = p_queue;
		submit_mutex = p_submit_mutex;
		bool ok = _create_device_objects(p_queue_family);
		for (int i = 0; i < BADGE_FRAMES; i++) {
			badge_source[i] = _load(vformat("romfs:/deko3d/badge_%d.png", i));
			ok = ok && badge_source[i].is_valid();
		}
		digits_source = _load("romfs:/deko3d/digits.png");
		if (!ok || digits_source.is_null()) {
			failed = true;
			WARN_PRINT("Switch: no \"Compiling shaders\" message on Vulkan (its pictures or Vulkan objects are missing).");
			return;
		}
	}

	extent = p_extent;
	const uint32_t bw = badge_source[0]->get_width() * extent.height / 720;
	const uint32_t bh = badge_source[0]->get_height() * extent.height / 720;
	const uint32_t margin = 24 * extent.height / 720;
	if (bw == 0 || bh == 0 || bw + margin > extent.width || bh + margin > extent.height) {
		return;
	}
	for (int i = 0; i < BADGE_FRAMES; i++) {
		badge[i] = badge_source[i]->duplicate();
		badge[i]->resize(bw, bh, Image::INTERPOLATE_BILINEAR);
	}
	digit_width = DIGIT_WIDTH * extent.height / 720;
	digits = digits_source->duplicate();
	digits->resize(digit_width * DIGIT_COUNT, bh, Image::INTERPOLATE_BILINEAR);
	if (!_create_buffer((VkDeviceSize)bw * bh * 4, badge_buffer)) {
		return;
	}

	VkSemaphoreCreateInfo semaphore_info = {};
	semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
	for (uint32_t i = 0; i < p_image_count; i++) {
		VkSemaphore semaphore = VK_NULL_HANDLE;
		if (vkCreateSemaphore(device, &semaphore_info, nullptr, &semaphore) != VK_SUCCESS) {
			clear_target();
			return;
		}
		present_semaphores.push_back(semaphore);
		images.push_back(p_images[i]);
	}
	swapchain = p_swapchain; // Last: from here on there is a target.

	if (!heartbeat.is_started()) {
		exit_heartbeat.clear();
		heartbeat.start(_heartbeat_func, this);
	}
}

void SwitchVulkanOverlay::clear_target() {
	if (device == VK_NULL_HANDLE) {
		return;
	}
	if (!present_semaphores.is_empty() || badge_buffer.buffer != VK_NULL_HANDLE) {
		submit_mutex->lock();
		vkQueueWaitIdle(queue);
		submit_mutex->unlock();
	}
	swapchain = VK_NULL_HANDLE;
	images.clear();
	for (VkSemaphore semaphore : present_semaphores) {
		vkDestroySemaphore(device, semaphore, nullptr);
	}
	present_semaphores.clear();
	_free_buffer(badge_buffer);
	last_presented = -1;
}

// The image's pixels as the swap chain has them.
void SwitchVulkanOverlay::_write_pixels(const Ref<Image> &p_image, uint8_t *r_data) const {
	const Vector<uint8_t> pixels = p_image->get_data();
	const uint8_t *src = pixels.ptr();
	const int64_t size = pixels.size();
	if (!bgra) {
		memcpy(r_data, src, size);
		return;
	}
	for (int64_t i = 0; i + 3 < size; i += 4) {
		r_data[i] = src[i + 2];
		r_data[i + 1] = src[i + 1];
		r_data[i + 2] = src[i];
		r_data[i + 3] = src[i + 3];
	}
}

// There is one command buffer and one picture buffer. This is rare: wait for the GPU to be
// done with everything, theirs included.
bool SwitchVulkanOverlay::_begin() {
	submit_mutex->lock();
	const VkResult err = vkQueueWaitIdle(queue);
	submit_mutex->unlock();
	if (err != VK_SUCCESS) {
		return false;
	}
	VkCommandBufferBeginInfo begin_info = {};
	begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	return vkBeginCommandBuffer(cmd, &begin_info) == VK_SUCCESS; // Also resets it.
}

void SwitchVulkanOverlay::_barrier(VkImage p_image, VkImageLayout p_from, VkImageLayout p_to) {
	VkImageMemoryBarrier barrier = {};
	barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
	barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
	barrier.oldLayout = p_from;
	barrier.newLayout = p_to;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = p_image;
	barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
	vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

void SwitchVulkanOverlay::_copy_to_image(const Buffer &p_buffer, VkImage p_image, uint32_t p_x, uint32_t p_y, uint32_t p_width, uint32_t p_height) {
	VkBufferImageCopy region = {};
	region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
	region.imageOffset = { (int32_t)p_x, (int32_t)p_y, 0 };
	region.imageExtent = { p_width, p_height, 1 };
	vkCmdCopyBufferToImage(cmd, p_buffer.buffer, p_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

// The image must be in TRANSFER_DST_OPTIMAL.
bool SwitchVulkanOverlay::_record_badge(VkImage p_image) {
	Ref<Image> picture = badge[(OS::get_singleton()->get_ticks_msec() / BADGE_FRAME_MSEC) % BADGE_FRAMES];
	if (picture.is_null() || !badge_buffer.data) {
		return false;
	}
	const int bw = picture->get_width();
	const int bh = picture->get_height();
	uint32_t done, queued;
	deko3d_shader_progress_get(done, queued);
	if (queued > 0) {
		// "done / queued", right-aligned.
		picture = picture->duplicate();
		const String text = vformat("%d / %d", MIN(done, queued), queued);
		int x = bw - (int)(14 * extent.height / 720) - text.length() * (int)digit_width;
		for (int i = 0; i < text.length(); i++, x += digit_width) {
			const char *cell = strchr(DIGIT_CELLS, (char)text[i]);
			if (cell && *cell && x >= 0) {
				picture->blit_rect(digits, Rect2i((int)(cell - DIGIT_CELLS) * digit_width, 0, digit_width, bh), Point2i(x, 0));
			}
		}
	}
	_write_pixels(picture, badge_buffer.data);
	const uint32_t margin = 24 * extent.height / 720;
	_copy_to_image(badge_buffer, p_image, extent.width - bw - margin, extent.height - bh - margin, bw, bh);
	return true;
}

// Not while the engine has an image: the console's window gives out one at a time, and Mesa
// says "not ready" then.
bool SwitchVulkanOverlay::_acquire(uint32_t &r_image) {
	const VkResult err = acquire_next_image(device, swapchain, 50000000ULL, acquire_semaphore, VK_NULL_HANDLE, &r_image);
	return (err == VK_SUCCESS || err == VK_SUBOPTIMAL_KHR) && r_image < images.size();
}

void SwitchVulkanOverlay::_submit_and_present(uint32_t p_image) {
	vkEndCommandBuffer(cmd);

	const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
	VkSubmitInfo submit_info = {};
	submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submit_info.waitSemaphoreCount = 1;
	submit_info.pWaitSemaphores = &acquire_semaphore;
	submit_info.pWaitDstStageMask = &wait_stage;
	submit_info.commandBufferCount = 1;
	submit_info.pCommandBuffers = &cmd;
	submit_info.signalSemaphoreCount = 1;
	submit_info.pSignalSemaphores = &present_semaphores[p_image];

	VkPresentInfoKHR present_info = {};
	present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
	present_info.waitSemaphoreCount = 1;
	present_info.pWaitSemaphores = &present_semaphores[p_image];
	present_info.swapchainCount = 1;
	present_info.pSwapchains = &swapchain;
	present_info.pImageIndices = &p_image;

	submit_mutex->lock();
	const VkResult err = vkQueueSubmit(queue, 1, &submit_info, fence);
	if (err == VK_SUCCESS) {
		queue_present(queue, &present_info); // Out of date: the engine finds out by itself.
	}
	submit_mutex->unlock();
	if (err != VK_SUCCESS) {
		swapchain = VK_NULL_HANDLE; // Don't try again.
		return;
	}
	vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
	vkResetFences(device, 1, &fence);
	note_present(p_image);
}

void SwitchVulkanOverlay::present_boot() {
	if (boot_shown || swapchain == VK_NULL_HANDLE) {
		return;
	}
	boot_shown = true;
	Ref<Image> boot = _load("romfs:/deko3d/boot.png");
	Buffer buffer;
	if (boot.is_null() || !_create_buffer((VkDeviceSize)extent.width * extent.height * 4, buffer)) {
		return;
	}
	if (boot->get_width() != (int)extent.width || boot->get_height() != (int)extent.height) {
		boot->resize(extent.width, extent.height, Image::INTERPOLATE_BILINEAR);
	}
	_write_pixels(boot, buffer.data);
	uint32_t image = 0;
	if (_begin()) {
		if (_acquire(image)) {
			_barrier(images[image], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
			_copy_to_image(buffer, images[image], 0, 0, extent.width, extent.height);
			_barrier(images[image], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
			_submit_and_present(image);
		} else {
			vkEndCommandBuffer(cmd);
		}
	}
	_free_buffer(buffer);
}

VkCommandBuffer SwitchVulkanOverlay::decorate_frame(uint32_t p_image) {
	if (swapchain == VK_NULL_HANDLE || p_image >= images.size() || !deko3d_shader_compile_active() || !_begin()) {
		return VK_NULL_HANDLE;
	}
	_barrier(images[p_image], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
	_record_badge(images[p_image]);
	_barrier(images[p_image], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
	return vkEndCommandBuffer(cmd) == VK_SUCCESS ? cmd : VK_NULL_HANDLE;
}

void SwitchVulkanOverlay::note_present(uint32_t p_image) {
	last_presented = (int)p_image;
	last_present_msec.set(OS::get_singleton()->get_ticks_msec());
	last_present_by_heartbeat.clear(); // Set again by the thread after its own.
}

// The engine is waiting for a compile and shows nothing: repeat its last frame with the badge.
void SwitchVulkanOverlay::_heartbeat_tick() {
	if (!deko3d_shader_compile_active() && s_pipelines_in_flight.get() == 0) {
		return;
	}
	const uint64_t quiet = OS::get_singleton()->get_ticks_msec() - last_present_msec.get();
	if (quiet < (last_present_by_heartbeat.is_set() ? BADGE_FRAME_MSEC - 30 : HEARTBEAT_IDLE_MSEC)) {
		return;
	}
	if (!mutex.try_lock()) {
		return; // The engine is presenting right now.
	}
	uint32_t image = 0;
	if (swapchain != VK_NULL_HANDLE && last_presented >= 0 && _begin()) {
		if (_acquire(image)) {
			const VkImage target = images[image];
			if ((uint32_t)last_presented != image) {
				const VkImage last = images[last_presented];
				_barrier(target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
				_barrier(last, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
				VkImageCopy region = {};
				region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
				region.dstSubresource = region.srcSubresource;
				region.extent = { extent.width, extent.height, 1 };
				vkCmdCopyImage(cmd, last, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
				_barrier(last, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
				_barrier(target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
			} else {
				_barrier(target, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
			}
			_record_badge(target);
			_barrier(target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
			_submit_and_present(image);
			last_present_by_heartbeat.set();
		} else {
			vkEndCommandBuffer(cmd);
		}
	}
	mutex.unlock();
}

void SwitchVulkanOverlay::_heartbeat_func(void *p_self) {
	SwitchVulkanOverlay *self = (SwitchVulkanOverlay *)p_self;
	while (!self->exit_heartbeat.is_set()) {
		self->_heartbeat_tick();
		OS::get_singleton()->delay_usec(BADGE_FRAME_MSEC * 1000);
	}
}

void SwitchVulkanOverlay::finish() {
	if (heartbeat.is_started()) {
		exit_heartbeat.set();
		heartbeat.wait_to_finish();
	}
	if (device == VK_NULL_HANDLE) {
		return;
	}
	clear_target();
	if (acquire_semaphore != VK_NULL_HANDLE) {
		vkDestroySemaphore(device, acquire_semaphore, nullptr);
		acquire_semaphore = VK_NULL_HANDLE;
	}
	if (fence != VK_NULL_HANDLE) {
		vkDestroyFence(device, fence, nullptr);
		fence = VK_NULL_HANDLE;
	}
	if (pool != VK_NULL_HANDLE) {
		vkDestroyCommandPool(device, pool, nullptr);
		pool = VK_NULL_HANDLE;
	}
	device = VK_NULL_HANDLE;
	failed = true;
}

#endif // SWITCH_VULKAN_OVERLAY
