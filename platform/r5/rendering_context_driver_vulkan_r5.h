/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#ifdef VULKAN_ENABLED

#include "drivers/vulkan/rendering_context_driver_vulkan.h"

// The Vulkan surface of an R5 window: R5's own window-system extension,
// VK_RFIVE_view_surface (distro/vulkan/include/vulkan/vulkan_r5.h in R5),
// which draws into a BView. Shaped like Godot's Wayland driver.
class RenderingContextDriverVulkanR5 : public RenderingContextDriverVulkan {
private:
	virtual const char *_get_platform_surface_extension() const override final;

protected:
	SurfaceID surface_create(const void *p_platform_data) override final;

public:
	struct WindowPlatformData {
		void *view; // BView*
	};

	RenderingContextDriverVulkanR5();
	~RenderingContextDriverVulkanR5();
};

#endif // VULKAN_ENABLED
