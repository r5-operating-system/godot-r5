/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#ifdef VULKAN_ENABLED

#include "rendering_context_driver_vulkan_r5.h"

#include "drivers/vulkan/godot_vulkan.h"

#include <vulkan/vulkan_r5.h>

const char *RenderingContextDriverVulkanR5::_get_platform_surface_extension() const {
	return VK_RFIVE_VIEW_SURFACE_EXTENSION_NAME;
}

RenderingContextDriver::SurfaceID RenderingContextDriverVulkanR5::surface_create(const void *p_platform_data) {
	const WindowPlatformData *wpd = (const WindowPlatformData *)(p_platform_data);
	ERR_FAIL_NULL_V(wpd->view, SurfaceID());

	// Not a core or Khronos-registered platform call in volk, so it is
	// looked up the way VulkanTeapot does.
	PFN_vkCreateViewSurfaceRFIVE create_view_surface = (PFN_vkCreateViewSurfaceRFIVE)vkGetInstanceProcAddr(instance_get(), "vkCreateViewSurfaceRFIVE");
	ERR_FAIL_NULL_V_MSG(create_view_surface, SurfaceID(), "vkCreateViewSurfaceRFIVE is missing from the Vulkan loader.");

	VkViewSurfaceCreateInfoRFIVE create_info = {};
	create_info.sType = VK_STRUCTURE_TYPE_VIEW_SURFACE_CREATE_INFO_RFIVE;
	create_info.view = static_cast<BView *>(wpd->view);

	VkSurfaceKHR vk_surface = VK_NULL_HANDLE;
	VkResult err = create_view_surface(instance_get(), &create_info, get_allocation_callbacks(VK_OBJECT_TYPE_SURFACE_KHR), &vk_surface);
	ERR_FAIL_COND_V(err != VK_SUCCESS, SurfaceID());

	Surface *surface = memnew(Surface);
	surface->vk_surface = vk_surface;
	return SurfaceID(surface);
}

RenderingContextDriverVulkanR5::RenderingContextDriverVulkanR5() {
	// Does nothing.
}

RenderingContextDriverVulkanR5::~RenderingContextDriverVulkanR5() {
	// Does nothing.
}

#endif // VULKAN_ENABLED
