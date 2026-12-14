/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "display_server_r5.h"

#include "r5_window.h"

#include "core/config/project_settings.h"
#include "core/input/input.h"
#include "core/input/input_event.h"
#include "core/os/os.h"
#include "servers/display/accessibility_server.h"
#include "servers/display/native_menu.h"
#include "servers/rendering/dummy/rasterizer_dummy.h"

#if defined(RD_ENABLED)
#include "servers/rendering/renderer_rd/renderer_compositor_rd.h"
#include "servers/rendering/rendering_device.h"

#if defined(VULKAN_ENABLED)
#include "rendering_context_driver_vulkan_r5.h"
#endif
#endif

// Godot's own default when a platform does not know the screen's size
// (DisplayServerX11::screen_get_dpi()).
static const int kDefaultDpi = 96;

bool DisplayServerR5::has_feature(DisplayServerEnums::Feature p_feature) const {
	switch (p_feature) {
#ifndef DISABLE_DEPRECATED
		case DisplayServerEnums::FEATURE_GLOBAL_MENU: {
			return (native_menu && native_menu->has_feature(NativeMenu::FEATURE_GLOBAL_MENU));
		} break;
#endif
		case DisplayServerEnums::FEATURE_ACCESSIBILITY_SCREEN_READER: {
			return AccessibilityServer::get_singleton()->is_supported();
		} break;
		default: {
			// Mouse, keyboard, clipboard and cursors come with step G2 (input).
			return false;
		}
	}
}

String DisplayServerR5::get_name() const {
	return "R5";
}

void DisplayServerR5::_dispatch_input_events(const Ref<InputEvent> &p_event) {
	static_cast<DisplayServerR5 *>(get_singleton())->_dispatch_input_event(p_event);
}

void DisplayServerR5::_dispatch_input_event(const Ref<InputEvent> &p_event) {
	if (main_window.input_event_callback.is_valid()) {
		main_window.input_event_callback.call(p_event);
	}
}

void DisplayServerR5::_send_window_event(DisplayServerEnums::WindowEvent p_event) {
	if (main_window.window_event_callback.is_valid()) {
		Variant event = int(p_event);
		main_window.window_event_callback.call(event);
	}
}

void DisplayServerR5::_update_window_rect(const Rect2i &p_rect) {
	if (main_window.rect == p_rect) {
		return;
	}
	const bool resized = main_window.rect.size != p_rect.size;
	main_window.rect = p_rect;

#if defined(RD_ENABLED)
	if (resized && rendering_context) {
		rendering_context->window_set_size(DisplayServerEnums::MAIN_WINDOW_ID, p_rect.size.width, p_rect.size.height);
	}
#endif

	if (main_window.rect_changed_callback.is_valid()) {
		main_window.rect_changed_callback.call(main_window.rect);
	}
}

void DisplayServerR5::_apply_size_limits() {
	r5_platform::window_set_size_limits(main_window.window, main_window.min_size.width, main_window.min_size.height, main_window.max_size.width, main_window.max_size.height);
}

int DisplayServerR5::get_screen_count() const {
	return r5_platform::screen_count();
}

int DisplayServerR5::get_primary_screen() const {
	return 0; // B_MAIN_SCREEN_ID is the first BScreen.
}

Point2i DisplayServerR5::screen_get_position(int p_screen) const {
	p_screen = _get_screen_index(p_screen);
	int32_t x, y, width, height;
	ERR_FAIL_COND_V(!r5_platform::screen_frame(p_screen, x, y, width, height), Point2i());
	return Point2i(x, y);
}

Size2i DisplayServerR5::screen_get_size(int p_screen) const {
	p_screen = _get_screen_index(p_screen);
	int32_t x, y, width, height;
	ERR_FAIL_COND_V(!r5_platform::screen_frame(p_screen, x, y, width, height), Size2i());
	return Size2i(width, height);
}

Rect2i DisplayServerR5::screen_get_usable_rect(int p_screen) const {
	// The whole screen: Haiku's zoom (window_set_mode() MAXIMIZED) keeps
	// clear of the Deskbar by itself.
	p_screen = _get_screen_index(p_screen);
	int32_t x, y, width, height;
	ERR_FAIL_COND_V(!r5_platform::screen_frame(p_screen, x, y, width, height), Rect2i());
	return Rect2i(x, y, width, height);
}

int DisplayServerR5::screen_get_dpi(int p_screen) const {
	p_screen = _get_screen_index(p_screen);
	int dpi = r5_platform::screen_dpi(p_screen);
	return dpi > 0 ? dpi : kDefaultDpi;
}

float DisplayServerR5::screen_get_refresh_rate(int p_screen) const {
	p_screen = _get_screen_index(p_screen);
	float rate = r5_platform::screen_refresh_rate(p_screen);
	return rate > 0 ? rate : SCREEN_REFRESH_RATE_FALLBACK;
}

Vector<DisplayServerEnums::WindowID> DisplayServerR5::get_window_list() const {
	Vector<DisplayServerEnums::WindowID> list;
	list.push_back(DisplayServerEnums::MAIN_WINDOW_ID);
	return list;
}

DisplayServerEnums::WindowID DisplayServerR5::get_window_at_screen_position(const Point2i &p_position) const {
	return main_window.rect.has_point(p_position) ? DisplayServerEnums::MAIN_WINDOW_ID : DisplayServerEnums::INVALID_WINDOW_ID;
}

void DisplayServerR5::window_attach_instance_id(ObjectID p_instance, DisplayServerEnums::WindowID p_window) {
	main_window.instance_id = p_instance;
}

ObjectID DisplayServerR5::window_get_attached_instance_id(DisplayServerEnums::WindowID p_window) const {
	return main_window.instance_id;
}

void DisplayServerR5::window_set_rect_changed_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	main_window.rect_changed_callback = p_callable;
}

void DisplayServerR5::window_set_window_event_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	main_window.window_event_callback = p_callable;
}

void DisplayServerR5::window_set_input_event_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	main_window.input_event_callback = p_callable;
}

void DisplayServerR5::window_set_input_text_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	main_window.input_text_callback = p_callable;
}

void DisplayServerR5::window_set_drop_files_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	main_window.drop_files_callback = p_callable;
}

void DisplayServerR5::window_set_title(const String &p_title, DisplayServerEnums::WindowID p_window) {
	main_window.title = p_title;
	r5_platform::window_set_title(main_window.window, p_title.utf8().get_data());
}

int DisplayServerR5::window_get_current_screen(DisplayServerEnums::WindowID p_window) const {
	return r5_platform::window_screen(main_window.window);
}

void DisplayServerR5::window_set_current_screen(int p_screen, DisplayServerEnums::WindowID p_window) {
	p_screen = _get_screen_index(p_screen);
	int32_t x, y, width, height;
	ERR_FAIL_COND(!r5_platform::screen_frame(p_screen, x, y, width, height));
	if (window_get_current_screen(p_window) == p_screen) {
		return;
	}
	if (main_window.mode == DisplayServerEnums::WINDOW_MODE_FULLSCREEN || main_window.mode == DisplayServerEnums::WINDOW_MODE_EXCLUSIVE_FULLSCREEN) {
		// Leave the screen and fill the new one.
		r5_platform::window_set_fullscreen(main_window.window, false);
		r5_platform::window_move_to(main_window.window, x, y);
		r5_platform::window_set_fullscreen(main_window.window, true);
		return;
	}
	// Keep the window's place relative to the screen, as other platforms do.
	Point2i offset = main_window.rect.position - screen_get_position(window_get_current_screen(p_window));
	r5_platform::window_move_to(main_window.window, x + offset.x, y + offset.y);
}

Point2i DisplayServerR5::window_get_position(DisplayServerEnums::WindowID p_window) const {
	return main_window.rect.position;
}

Point2i DisplayServerR5::window_get_position_with_decorations(DisplayServerEnums::WindowID p_window) const {
	int32_t x, y, width, height;
	r5_platform::window_get_decorator_frame(main_window.window, x, y, width, height);
	return Point2i(x, y);
}

void DisplayServerR5::window_set_position(const Point2i &p_position, DisplayServerEnums::WindowID p_window) {
	r5_platform::window_move_to(main_window.window, p_position.x, p_position.y);
}

void DisplayServerR5::window_set_transient(DisplayServerEnums::WindowID p_window, DisplayServerEnums::WindowID p_parent) {
	// One window only: Godot draws its sub-windows inside it.
}

void DisplayServerR5::window_set_max_size(const Size2i p_size, DisplayServerEnums::WindowID p_window) {
	main_window.max_size = p_size;
	_apply_size_limits();
}

Size2i DisplayServerR5::window_get_max_size(DisplayServerEnums::WindowID p_window) const {
	return main_window.max_size;
}

void DisplayServerR5::window_set_min_size(const Size2i p_size, DisplayServerEnums::WindowID p_window) {
	main_window.min_size = p_size;
	_apply_size_limits();
}

Size2i DisplayServerR5::window_get_min_size(DisplayServerEnums::WindowID p_window) const {
	return main_window.min_size;
}

void DisplayServerR5::window_set_size(const Size2i p_size, DisplayServerEnums::WindowID p_window) {
	r5_platform::window_resize_to(main_window.window, p_size.width, p_size.height);
}

Size2i DisplayServerR5::window_get_size(DisplayServerEnums::WindowID p_window) const {
	return main_window.rect.size;
}

Size2i DisplayServerR5::window_get_size_with_decorations(DisplayServerEnums::WindowID p_window) const {
	int32_t x, y, width, height;
	r5_platform::window_get_decorator_frame(main_window.window, x, y, width, height);
	return Size2i(width, height);
}

void DisplayServerR5::window_set_mode(DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::WindowID p_window) {
	r5_platform::Window *window = main_window.window;
	const DisplayServerEnums::WindowMode old_mode = window_get_mode(p_window);
	if (old_mode == p_mode) {
		return;
	}

	// Back to an ordinary window first.
	switch (old_mode) {
		case DisplayServerEnums::WINDOW_MODE_FULLSCREEN:
		case DisplayServerEnums::WINDOW_MODE_EXCLUSIVE_FULLSCREEN: {
			r5_platform::window_set_fullscreen(window, false);
		} break;
		case DisplayServerEnums::WINDOW_MODE_MAXIMIZED: {
			r5_platform::window_zoom(window);
		} break;
		case DisplayServerEnums::WINDOW_MODE_MINIMIZED: {
			r5_platform::window_minimize(window, false);
			main_window.minimized = r5_platform::window_is_minimized(window);
		} break;
		default: {
		} break;
	}

	switch (p_mode) {
		case DisplayServerEnums::WINDOW_MODE_FULLSCREEN:
		case DisplayServerEnums::WINDOW_MODE_EXCLUSIVE_FULLSCREEN: {
			// Exclusive is the same window: R5 never changes the screen's
			// resolution for a game (MediaPlayer's way).
			r5_platform::window_set_fullscreen(window, true);
		} break;
		case DisplayServerEnums::WINDOW_MODE_MAXIMIZED: {
			r5_platform::window_zoom(window);
		} break;
		case DisplayServerEnums::WINDOW_MODE_MINIMIZED: {
			// BWindow::Minimize() takes effect at once; the event that
			// follows says the same.
			r5_platform::window_minimize(window, true);
			main_window.minimized = r5_platform::window_is_minimized(window);
		} break;
		default: {
		} break;
	}
	main_window.mode = p_mode;
}

DisplayServerEnums::WindowMode DisplayServerR5::window_get_mode(DisplayServerEnums::WindowID p_window) const {
	if (main_window.minimized) {
		return DisplayServerEnums::WINDOW_MODE_MINIMIZED;
	}
	if (main_window.mode == DisplayServerEnums::WINDOW_MODE_FULLSCREEN || main_window.mode == DisplayServerEnums::WINDOW_MODE_EXCLUSIVE_FULLSCREEN) {
		return main_window.mode;
	}
	if (r5_platform::window_is_zoomed(main_window.window)) {
		return DisplayServerEnums::WINDOW_MODE_MAXIMIZED;
	}
	return DisplayServerEnums::WINDOW_MODE_WINDOWED;
}

bool DisplayServerR5::window_is_maximize_allowed(DisplayServerEnums::WindowID p_window) const {
	return !(main_window.flags & (DisplayServerEnums::WINDOW_FLAG_RESIZE_DISABLED_BIT | DisplayServerEnums::WINDOW_FLAG_MAXIMIZE_DISABLED_BIT));
}

void DisplayServerR5::window_set_flag(DisplayServerEnums::WindowFlags p_flag, bool p_enabled, DisplayServerEnums::WindowID p_window) {
	r5_platform::Window *window = main_window.window;
	const uint32_t bit = 1u << p_flag;
	if (p_enabled) {
		main_window.flags |= bit;
	} else {
		main_window.flags &= ~bit;
	}

	switch (p_flag) {
		case DisplayServerEnums::WINDOW_FLAG_RESIZE_DISABLED: {
			r5_platform::window_set_resizable(window, !p_enabled);
			r5_platform::window_set_zoomable(window, window_is_maximize_allowed(p_window));
		} break;
		case DisplayServerEnums::WINDOW_FLAG_MAXIMIZE_DISABLED: {
			r5_platform::window_set_zoomable(window, window_is_maximize_allowed(p_window));
		} break;
		case DisplayServerEnums::WINDOW_FLAG_MINIMIZE_DISABLED: {
			r5_platform::window_set_minimizable(window, !p_enabled);
		} break;
		case DisplayServerEnums::WINDOW_FLAG_BORDERLESS: {
			r5_platform::window_set_borderless(window, p_enabled);
		} break;
		case DisplayServerEnums::WINDOW_FLAG_ALWAYS_ON_TOP: {
			r5_platform::window_set_always_on_top(window, p_enabled);
		} break;
		default: {
			// Transparency, passthrough, popups and the rest have no BWindow
			// counterpart yet; the flag is only remembered.
		} break;
	}
}

bool DisplayServerR5::window_get_flag(DisplayServerEnums::WindowFlags p_flag, DisplayServerEnums::WindowID p_window) const {
	return (main_window.flags & (1u << p_flag)) != 0;
}

void DisplayServerR5::window_request_attention(DisplayServerEnums::WindowID p_window) {
	// Haiku has no attention request for a window.
}

void DisplayServerR5::window_move_to_foreground(DisplayServerEnums::WindowID p_window) {
	r5_platform::window_activate(main_window.window);
}

bool DisplayServerR5::window_is_focused(DisplayServerEnums::WindowID p_window) const {
	return main_window.focused;
}

bool DisplayServerR5::window_can_draw(DisplayServerEnums::WindowID p_window) const {
	// Not while minimised or on another workspace: there is nothing to show,
	// and the swapchain would wait.
	return main_window.visible;
}

bool DisplayServerR5::can_any_window_draw() const {
	return main_window.visible;
}

void DisplayServerR5::window_set_vsync_mode(DisplayServerEnums::VSyncMode p_vsync_mode, DisplayServerEnums::WindowID p_window) {
#if defined(RD_ENABLED)
	if (rendering_context) {
		rendering_context->window_set_vsync_mode(p_window, p_vsync_mode);
	}
#endif
}

DisplayServerEnums::VSyncMode DisplayServerR5::window_get_vsync_mode(DisplayServerEnums::WindowID p_window) const {
#if defined(RD_ENABLED)
	if (rendering_context) {
		return rendering_context->window_get_vsync_mode(p_window);
	}
#endif
	return DisplayServerEnums::VSYNC_ENABLED;
}

int64_t DisplayServerR5::window_get_native_handle(DisplayServerEnums::HandleType p_handle_type, DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(p_window != DisplayServerEnums::MAIN_WINDOW_ID, 0);
	switch (p_handle_type) {
		case DisplayServerEnums::WINDOW_VIEW: {
			return reinterpret_cast<int64_t>(r5_platform::window_view(main_window.window)); // BView*
		}
		default: {
			return 0;
		}
	}
}

void DisplayServerR5::process_events() {
	r5_platform::WindowEvent event;
	while (r5_platform::window_pop_event(main_window.window, event)) {
		switch (event.type) {
			case r5_platform::WINDOW_EVENT_RECT: {
				_update_window_rect(Rect2i(event.x, event.y, event.width, event.height));
			} break;
			case r5_platform::WINDOW_EVENT_FOCUS_IN: {
				main_window.focused = true;
				_send_window_event(DisplayServerEnums::WINDOW_EVENT_FOCUS_IN);
			} break;
			case r5_platform::WINDOW_EVENT_FOCUS_OUT: {
				main_window.focused = false;
				_send_window_event(DisplayServerEnums::WINDOW_EVENT_FOCUS_OUT);
			} break;
			case r5_platform::WINDOW_EVENT_CLOSE_REQUEST: {
				_send_window_event(DisplayServerEnums::WINDOW_EVENT_CLOSE_REQUEST);
			} break;
			case r5_platform::WINDOW_EVENT_MINIMIZED: {
				main_window.minimized = event.flag;
				if (!event.flag && main_window.mode == DisplayServerEnums::WINDOW_MODE_MINIMIZED) {
					// Restored from the Deskbar: the mode before is no longer known.
					main_window.mode = DisplayServerEnums::WINDOW_MODE_WINDOWED;
				}
			} break;
			case r5_platform::WINDOW_EVENT_VISIBLE: {
				main_window.visible = event.flag;
			} break;
		}
	}

	Input::get_singleton()->flush_buffered_events();
}

Vector<String> DisplayServerR5::get_rendering_drivers_func() {
	Vector<String> drivers;
#ifdef VULKAN_ENABLED
	drivers.push_back("vulkan");
#endif
	drivers.push_back("dummy");
	return drivers;
}

DisplayServer *DisplayServerR5::create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Point2i *p_position, const Size2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error) {
	DisplayServer *ds = memnew(DisplayServerR5(p_rendering_driver, p_mode, p_vsync_mode, p_flags, p_position, p_resolution, p_screen, r_error));
	if (r_error != OK) {
		ERR_PRINT("Can't create the R5 display server.");
		memdelete(ds);
		return nullptr;
	}
	return ds;
}

void DisplayServerR5::register_r5_driver() {
	register_create_function("r5", create_func, get_rendering_drivers_func);
}

DisplayServerR5::DisplayServerR5(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Point2i *p_position, const Size2i &p_resolution, int p_screen, Error &r_error) {
	r_error = ERR_UNAVAILABLE;
	rendering_driver = p_rendering_driver;

	Input::get_singleton()->set_event_dispatch_function(_dispatch_input_events);
	native_menu = memnew(NativeMenu);

	if (!r5_platform::app_start()) {
		ERR_PRINT("Can't start the BApplication: is app_server running?");
		return;
	}

	bool driver_found = false;
	if (rendering_driver == "dummy") {
		RasterizerDummy::make_current();
		driver_found = true;
	}

#if defined(RD_ENABLED)
#if defined(VULKAN_ENABLED)
	if (rendering_driver == "vulkan") {
		rendering_context = memnew(RenderingContextDriverVulkanR5);
	}
#endif
	if (rendering_context) {
		if (rendering_context->initialize() != OK) {
			memdelete(rendering_context);
			rendering_context = nullptr;
			if (rendering_driver == "vulkan") {
				OS::get_singleton()->alert(
						"Your video card drivers seem not to support the required Vulkan version.\n\n"
						"If possible, consider updating your video card drivers or using the OpenGL 3 driver.",
						"Unable to initialize Vulkan video driver");
			}
			r_error = ERR_CANT_CREATE;
			ERR_FAIL_MSG(vformat("Could not initialize %s.", rendering_driver));
		}
		driver_found = true;
	}
#endif

	if (!driver_found) {
		r_error = ERR_UNAVAILABLE;
		ERR_FAIL_MSG("Video driver not found.");
	}

	// The window: centred on its screen unless Godot gives a place, the
	// content area p_resolution big.
	int screen = _get_screen_index(p_screen);
	if (screen < 0 || screen >= get_screen_count()) {
		screen = get_primary_screen();
	}
	int32_t screen_x = 0, screen_y = 0, screen_width = 0, screen_height = 0;
	r5_platform::screen_frame(screen, screen_x, screen_y, screen_width, screen_height);
	Point2i position;
	if (p_position) {
		position = *p_position;
	} else {
		position = Point2i(screen_x + (screen_width - p_resolution.width) / 2, screen_y + (screen_height - p_resolution.height) / 2);
	}

	main_window.title = "Godot";
	main_window.window = r5_platform::window_create(main_window.title.utf8().get_data(), position.x, position.y, p_resolution.width, p_resolution.height);
	main_window.rect = Rect2i(position, p_resolution);

	for (int i = 0; i < DisplayServerEnums::WINDOW_FLAG_MAX; i++) {
		if (p_flags & (1u << i)) {
			window_set_flag(DisplayServerEnums::WindowFlags(i), true);
		}
	}

	r5_platform::window_show(main_window.window);
	main_window.visible = r5_platform::window_is_visible(main_window.window);

	if (!AccessibilityServer::get_singleton()->window_create(DisplayServerEnums::MAIN_WINDOW_ID, nullptr)) {
		if (OS::get_singleton()->is_stdout_verbose()) {
			ERR_PRINT("Can't create an accessibility adapter for window, accessibility support disabled!");
		}
	}

#if defined(RD_ENABLED)
	if (rendering_context) {
		union {
#ifdef VULKAN_ENABLED
			RenderingContextDriverVulkanR5::WindowPlatformData vulkan;
#endif
		} wpd;
#ifdef VULKAN_ENABLED
		if (rendering_driver == "vulkan") {
			wpd.vulkan.view = r5_platform::window_view(main_window.window);
		}
#endif
		if (rendering_context->window_create(DisplayServerEnums::MAIN_WINDOW_ID, &wpd) != OK) {
			r_error = ERR_CANT_CREATE;
			ERR_FAIL_MSG(vformat("Can't create a %s window.", rendering_driver));
		}
		rendering_context->window_set_size(DisplayServerEnums::MAIN_WINDOW_ID, p_resolution.width, p_resolution.height);
		// Before screen_create(), as on Wayland.
		rendering_context->window_set_vsync_mode(DisplayServerEnums::MAIN_WINDOW_ID, p_vsync_mode);

		rendering_device = memnew(RenderingDevice);
		if (rendering_device->initialize(rendering_context, DisplayServerEnums::MAIN_WINDOW_ID) != OK) {
			memdelete(rendering_device);
			rendering_device = nullptr;
			rendering_context->window_destroy(DisplayServerEnums::MAIN_WINDOW_ID);
			memdelete(rendering_context);
			rendering_context = nullptr;
			r_error = ERR_UNAVAILABLE;
			return;
		}
		rendering_device->screen_create(DisplayServerEnums::MAIN_WINDOW_ID);

		RendererCompositorRD::make_current();
	}
#endif

	window_set_mode(p_mode);

	r_error = OK;
}

DisplayServerR5::~DisplayServerR5() {
	if (native_menu) {
		memdelete(native_menu);
		native_menu = nullptr;
	}

	AccessibilityServer::get_singleton()->window_destroy(DisplayServerEnums::MAIN_WINDOW_ID);

	// Vulkan lets go of the BView before the BWindow closes.
#if defined(RD_ENABLED)
	if (rendering_device) {
		rendering_device->screen_free(DisplayServerEnums::MAIN_WINDOW_ID);
		memdelete(rendering_device);
		rendering_device = nullptr;
	}
	if (rendering_context) {
		rendering_context->window_destroy(DisplayServerEnums::MAIN_WINDOW_ID);
		memdelete(rendering_context);
		rendering_context = nullptr;
	}
#endif

	if (main_window.window) {
		r5_platform::window_destroy(main_window.window);
		main_window.window = nullptr;
	}
	r5_platform::app_stop();
}
