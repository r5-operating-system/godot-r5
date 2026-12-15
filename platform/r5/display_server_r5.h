/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "core/templates/list.h"
#include "servers/display/display_server.h"

// The window events, held while the game stands at a breakpoint
// (held_events). Standard C++ only, no Haiku headers.
#include "r5_window.h"

class InputEvent;
class InputEventWithModifiers;
class NativeMenu;

#ifdef RD_ENABLED
class RenderingDevice;
class RenderingContextDriver;
#endif

// The display server of R5: each Godot window is a BWindow with one BView,
// drawn with Vulkan through VK_RFIVE_view_surface (FEATURE_SUBWINDOWS, step
// E1). With OpenGL there is one window and Godot draws its sub-windows
// inside it, as on Android. The Haiku side is in r5_window.cpp.
class DisplayServerR5 : public DisplayServer {
	GDSOFTCLASS(DisplayServerR5, DisplayServer);

	struct WindowData {
		r5_platform::Window *window = nullptr;
		Rect2i rect; // the content area, in screen coordinates
		Size2i min_size;
		Size2i max_size;
		DisplayServerEnums::WindowMode mode = DisplayServerEnums::WINDOW_MODE_WINDOWED;
		uint32_t flags = 0;
		String title;
		bool focused = false;
		bool minimized = false;
		bool visible = false; // on the current workspace and not minimised
		ObjectID instance_id;
		Callable rect_changed_callback;
		Callable window_event_callback;
		Callable input_event_callback;
		Callable input_text_callback;
		Callable drop_files_callback;

		// Step E1, as DisplayServerX11 keeps them.
		DisplayServerEnums::WindowID transient_parent = DisplayServerEnums::INVALID_WINDOW_ID;
		HashSet<DisplayServerEnums::WindowID> transient_children;
		bool exclusive = false;
		bool is_popup = false;
		bool no_focus = false;
		bool on_top = false;
		Rect2i parent_safe_rect;
	};

	HashMap<DisplayServerEnums::WindowID, WindowData> windows;
	DisplayServerEnums::WindowID window_id_counter = DisplayServerEnums::MAIN_WINDOW_ID;
	DisplayServerEnums::WindowID last_focused_window = DisplayServerEnums::MAIN_WINDOW_ID;

	// Popups (menus, tooltips, the completion list), newest last; a click
	// outside closes them (mouse_process_popups()), as on X11 and Windows.
	List<DisplayServerEnums::WindowID> popup_list;
	uint64_t time_since_popup = 0;
	uint32_t last_mouse_monitor_buttons = 0;

	String rendering_driver;
	NativeMenu *native_menu = nullptr;

	// Input (step G2), as DisplayServerX11 keeps it.
	DisplayServerEnums::MouseMode mouse_mode = DisplayServerEnums::MOUSE_MODE_VISIBLE;
	DisplayServerEnums::MouseMode mouse_mode_base = DisplayServerEnums::MOUSE_MODE_VISIBLE;
	DisplayServerEnums::MouseMode mouse_mode_override = DisplayServerEnums::MOUSE_MODE_VISIBLE;
	bool mouse_mode_override_enabled = false;
	DisplayServerEnums::CursorShape cursor_shape = DisplayServerEnums::CURSOR_ARROW;
	struct CustomCursor {
		Ref<Resource> resource;
		Vector2 hotspot;
	};
	CustomCursor custom_cursors[DisplayServerEnums::CURSOR_MAX];
	BitField<MouseButtonMask> last_button_state = MouseButtonMask::NONE;
	// The program is the active one: one of its windows has the focus
	// (_update_app_focus()), for NOTIFICATION_APPLICATION_FOCUS_IN and _OUT.
	bool app_focused = false;
	// When the last Godot window lost the focus (OS ticks, usec); 0 while
	// one has it.
	uint64_t app_focus_lost_usec = 0;
	void _update_app_focus();
	// In screen coordinates, so a move from one window into another is not
	// a jump.
	Point2 last_mouse_pos;
	bool last_mouse_pos_valid = false;
	String ime_text;
	Vector2i ime_selection;
	Callable system_theme_changed;

#ifdef GLES3_ENABLED
	// The Compatibility renderer: OpenGL in a BGLView (r5_window.cpp).
	bool gl_enabled = false;
	// R5's BGLView cannot wait for the screen yet (#5509): with v-sync on,
	// swap_buffers() waits for the screen itself, or keeps to its refresh
	// rate (owner's choice, 14 Dec 2026).
	bool gl_vsync = true;
#endif
#ifdef RD_ENABLED
	RenderingContextDriver *rendering_context = nullptr;
	RenderingDevice *rendering_device = nullptr;
#endif

	static void _dispatch_input_events(const Ref<InputEvent> &p_event);
	void _dispatch_input_event(const Ref<InputEvent> &p_event);
	void _send_window_event(const WindowData &p_wd, DisplayServerEnums::WindowEvent p_event);
	void _update_window_rect(DisplayServerEnums::WindowID p_window, const Rect2i &p_rect);
	void _apply_size_limits(DisplayServerEnums::WindowID p_window);
	void _apply_feel(DisplayServerEnums::WindowID p_window);
	DisplayServerEnums::WindowID _create_window(DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Rect2i &p_rect, Error &r_error);
	DisplayServerEnums::WindowID _get_focused_window_or_popup() const;
	void _process_window_events(DisplayServerEnums::WindowID p_window);
	void _handle_window_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event);
	// force_process_and_drop_events(): while the game stands at a breakpoint
	// the debugger empties the queues; input is thrown away, and the window
	// state (the last place, whether the pointer is over it, focus, close,
	// minimised, shown) waits in held_events until the game runs again.
	bool drop_events = false;
	struct HeldEvent {
		DisplayServerEnums::WindowID window = DisplayServerEnums::INVALID_WINDOW_ID;
		r5_platform::WindowEvent event;
	};
	Vector<HeldEvent> held_events;
	void _hold_window_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event, bool p_last_only);

	bool mouse_process_popups();
	void popup_open(DisplayServerEnums::WindowID p_window);
	void popup_close(DisplayServerEnums::WindowID p_window);

	void _mouse_update_mode();
	void _set_modifiers(const Ref<InputEventWithModifiers> &p_event, uint32_t p_modifiers) const;
	void _key_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event);
	void _mouse_button_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event);
	void _mouse_motion_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event);
	void _mouse_wheel_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event);
	void _ime_commit(DisplayServerEnums::WindowID p_window, const String &p_text);

public:
	virtual bool has_feature(DisplayServerEnums::Feature p_feature) const override;
	virtual String get_name() const override;

	virtual void mouse_set_mode(DisplayServerEnums::MouseMode p_mode) override;
	virtual DisplayServerEnums::MouseMode mouse_get_mode() const override;
	virtual void mouse_set_mode_override(DisplayServerEnums::MouseMode p_mode) override;
	virtual DisplayServerEnums::MouseMode mouse_get_mode_override() const override;
	virtual void mouse_set_mode_override_enabled(bool p_override_enabled) override;
	virtual bool mouse_is_mode_override_enabled() const override;

	virtual void warp_mouse(const Point2i &p_position) override;
	virtual Point2i mouse_get_position() const override;
	virtual BitField<MouseButtonMask> mouse_get_button_state() const override;

	virtual void cursor_set_shape(DisplayServerEnums::CursorShape p_shape) override;
	virtual DisplayServerEnums::CursorShape cursor_get_shape() const override;
	virtual void cursor_set_custom_image(const Ref<Resource> &p_cursor, DisplayServerEnums::CursorShape p_shape = DisplayServerEnums::CURSOR_ARROW, const Vector2 &p_hotspot = Vector2()) override;

	virtual bool is_dark_mode_supported() const override;
	virtual bool is_dark_mode() const override;
	virtual Color get_accent_color() const override;
	virtual Color get_base_color() const override;
	virtual void set_system_theme_change_callback(const Callable &p_callable) override;

	virtual Point2i ime_get_selection() const override;
	virtual String ime_get_text() const override;

	virtual Key keyboard_get_keycode_from_physical(Key p_keycode) const override;
	virtual Key keyboard_get_label_from_physical(Key p_keycode) const override;

	virtual void clipboard_set(const String &p_text) override;
	virtual String clipboard_get() const override;
	virtual bool clipboard_has() const override;

	virtual void window_set_ime_active(const bool p_active, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual void window_set_ime_position(const Point2i &p_pos, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;

	virtual int get_screen_count() const override;
	virtual int get_primary_screen() const override;
	virtual Point2i screen_get_position(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override;
	virtual Size2i screen_get_size(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override;
	virtual Rect2i screen_get_usable_rect(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override;
	virtual int screen_get_dpi(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override;
	virtual float screen_get_refresh_rate(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override;

	virtual Vector<DisplayServerEnums::WindowID> get_window_list() const override;

	virtual DisplayServerEnums::WindowID create_sub_window(DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Rect2i &p_rect = Rect2i(), bool p_exclusive = false, DisplayServerEnums::WindowID p_transient_parent = DisplayServerEnums::INVALID_WINDOW_ID) override;
	virtual void show_window(DisplayServerEnums::WindowID p_id) override;
	virtual void delete_sub_window(DisplayServerEnums::WindowID p_id) override;

	virtual DisplayServerEnums::WindowID window_get_active_popup() const override;
	virtual void window_set_popup_safe_rect(DisplayServerEnums::WindowID p_window, const Rect2i &p_rect) override;
	virtual Rect2i window_get_popup_safe_rect(DisplayServerEnums::WindowID p_window) const override;
	virtual void window_set_exclusive(DisplayServerEnums::WindowID p_window, bool p_exclusive) override;
	virtual DisplayServerEnums::WindowID get_window_at_screen_position(const Point2i &p_position) const override;

	virtual void window_attach_instance_id(ObjectID p_instance, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual ObjectID window_get_attached_instance_id(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;

	virtual void window_set_rect_changed_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual void window_set_window_event_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual void window_set_input_event_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual void window_set_input_text_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual void window_set_drop_files_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;

	virtual void window_set_title(const String &p_title, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	// Haiku and R5 have no call for a program to hold off the screen saver
	// (r5os issue #5531); a quiet no-op, like the web
	// and headless display servers.
	virtual void screen_set_keep_on(bool p_enable) override {}
	virtual bool screen_is_kept_on() const override { return false; }
	virtual void window_set_mouse_passthrough(const Vector<Vector2> &p_region, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;

	virtual int window_get_current_screen(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;
	virtual void window_set_current_screen(int p_screen, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;

	virtual Point2i window_get_position(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;
	virtual Point2i window_get_position_with_decorations(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;
	virtual void window_set_position(const Point2i &p_position, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;

	virtual void window_set_transient(DisplayServerEnums::WindowID p_window, DisplayServerEnums::WindowID p_parent) override;

	virtual void window_set_max_size(const Size2i p_size, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual Size2i window_get_max_size(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;
	virtual void window_set_min_size(const Size2i p_size, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual Size2i window_get_min_size(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;
	virtual void window_set_size(const Size2i p_size, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual Size2i window_get_size(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;
	virtual Size2i window_get_size_with_decorations(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;

	virtual void window_set_mode(DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual DisplayServerEnums::WindowMode window_get_mode(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;
	virtual bool window_is_maximize_allowed(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;

	virtual void window_set_flag(DisplayServerEnums::WindowFlags p_flag, bool p_enabled, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual bool window_get_flag(DisplayServerEnums::WindowFlags p_flag, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;

	virtual void window_request_attention(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual void window_move_to_foreground(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual bool window_is_focused(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;

	virtual bool window_can_draw(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;
	virtual bool can_any_window_draw() const override;

	virtual void window_set_vsync_mode(DisplayServerEnums::VSyncMode p_vsync_mode, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	virtual DisplayServerEnums::VSyncMode window_get_vsync_mode(DisplayServerEnums::WindowID p_window) const override;

	virtual int64_t window_get_native_handle(DisplayServerEnums::HandleType p_handle_type, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override;

	virtual void process_events() override;
	virtual void force_process_and_drop_events() override;

	virtual void gl_window_make_current(DisplayServerEnums::WindowID p_window_id) override;
	virtual void release_rendering_thread() override;
	virtual void swap_buffers() override;

	static DisplayServer *create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Point2i *p_position, const Size2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error);
	static Vector<String> get_rendering_drivers_func();
	static void register_r5_driver();

	DisplayServerR5(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Point2i *p_position, const Size2i &p_resolution, int p_screen, Error &r_error);
	~DisplayServerR5();
};
