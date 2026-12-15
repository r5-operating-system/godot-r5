/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "display_server_r5.h"

#include "key_mapping_r5.h"
#include "r5_input.h"
#include "r5_system.h"
#include "r5_window.h"

#include "core/config/project_settings.h"
#include "core/input/input.h"
#include "core/input/input_event.h"
#include "core/io/image.h"
#include "core/os/main_loop.h"
#include "core/templates/local_vector.h"
#include "core/os/os.h"
#include "core/os/thread.h"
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

#if defined(GLES3_ENABLED)
#include "drivers/gles3/rasterizer_gles3.h"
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
		case DisplayServerEnums::FEATURE_MOUSE:
		case DisplayServerEnums::FEATURE_MOUSE_WARP:
		case DisplayServerEnums::FEATURE_CLIPBOARD:
		case DisplayServerEnums::FEATURE_CURSOR_SHAPE:
		case DisplayServerEnums::FEATURE_CUSTOM_CURSOR_SHAPE:
		case DisplayServerEnums::FEATURE_IME: {
			return true;
		} break;
		case DisplayServerEnums::FEATURE_SUBWINDOWS: {
#if defined(GLES3_ENABLED)
			// Each BGLView has its own OpenGL context and Godot's
			// Compatibility renderer wants one context for every window:
			// with OpenGL, Godot draws its sub-windows inside the one window.
			return !gl_enabled;
#else
			return true;
#endif
		} break;
		default: {
			return false;
		}
	}
}

String DisplayServerR5::get_name() const {
	return "R5";
}

// Mouse modes, the way DisplayServerX11 does them: the base mode and the
// editor's override make the mode in effect; the window does the rest.
void DisplayServerR5::_mouse_update_mode() {
	const DisplayServerEnums::MouseMode wanted = mouse_mode_override_enabled ? mouse_mode_override : mouse_mode_base;
	if (wanted == mouse_mode) {
		return;
	}
	mouse_mode = wanted;
	// Every window: a window grabs the pointer only while it is the active
	// one (r5_window.cpp, apply_mouse_mode()).
	for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
		r5_platform::window_set_mouse_mode(E.value.window, r5_platform::MouseMode(wanted));
	}
	if (mouse_mode == DisplayServerEnums::MOUSE_MODE_CAPTURED) {
		const DisplayServerEnums::WindowID focused = _get_focused_window_or_popup();
		if (windows.has(focused)) {
			// The window keeps the pointer at the view's centre.
			const WindowData &wd = windows[focused];
			const Point2 centre = Point2(Math::floor((wd.rect.size.width - 1) / 2.0), Math::floor((wd.rect.size.height - 1) / 2.0));
			last_mouse_pos = Point2(wd.rect.position) + centre;
			last_mouse_pos_valid = true;
			Input::get_singleton()->set_mouse_position(centre);
		}
	}
}

void DisplayServerR5::mouse_set_mode(DisplayServerEnums::MouseMode p_mode) {
	ERR_FAIL_INDEX(p_mode, DisplayServerEnums::MOUSE_MODE_MAX);
	if (p_mode == mouse_mode_base) {
		return;
	}
	mouse_mode_base = p_mode;
	_mouse_update_mode();
}

DisplayServerEnums::MouseMode DisplayServerR5::mouse_get_mode() const {
	return mouse_mode;
}

void DisplayServerR5::mouse_set_mode_override(DisplayServerEnums::MouseMode p_mode) {
	ERR_FAIL_INDEX(p_mode, DisplayServerEnums::MOUSE_MODE_MAX);
	if (p_mode == mouse_mode_override) {
		return;
	}
	mouse_mode_override = p_mode;
	_mouse_update_mode();
}

DisplayServerEnums::MouseMode DisplayServerR5::mouse_get_mode_override() const {
	return mouse_mode_override;
}

void DisplayServerR5::mouse_set_mode_override_enabled(bool p_override_enabled) {
	if (p_override_enabled == mouse_mode_override_enabled) {
		return;
	}
	mouse_mode_override_enabled = p_override_enabled;
	_mouse_update_mode();
}

bool DisplayServerR5::mouse_is_mode_override_enabled() const {
	return mouse_mode_override_enabled;
}

void DisplayServerR5::warp_mouse(const Point2i &p_position) {
	if (mouse_mode == DisplayServerEnums::MOUSE_MODE_CAPTURED) {
		// The pointer stays at the centre; only Godot's idea of it moves
		// (DisplayServerX11::warp_mouse()).
		last_mouse_pos = p_position;
		return;
	}
	const DisplayServerEnums::WindowID window = _get_focused_window_or_popup();
	if (windows.has(window)) {
		r5_platform::window_warp_mouse(windows[window].window, p_position.x, p_position.y);
	}
}

Point2i DisplayServerR5::mouse_get_position() const {
	float x, y;
	uint32_t buttons;
	if (!r5_platform::mouse_screen_position(x, y, buttons)) {
		return Point2i();
	}
	return Point2i(int(Math::floor(x)), int(Math::floor(y)));
}

BitField<MouseButtonMask> DisplayServerR5::mouse_get_button_state() const {
	return last_button_state;
}

void DisplayServerR5::cursor_set_shape(DisplayServerEnums::CursorShape p_shape) {
	ERR_FAIL_INDEX(p_shape, DisplayServerEnums::CURSOR_MAX);
	cursor_shape = p_shape;
	for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
		r5_platform::window_set_cursor_shape(E.value.window, int(p_shape));
	}
}

DisplayServerEnums::CursorShape DisplayServerR5::cursor_get_shape() const {
	return cursor_shape;
}

void DisplayServerR5::cursor_set_custom_image(const Ref<Resource> &p_cursor, DisplayServerEnums::CursorShape p_shape, const Vector2 &p_hotspot) {
	ERR_FAIL_INDEX(p_shape, DisplayServerEnums::CURSOR_MAX);
	CustomCursor &custom = custom_cursors[p_shape];
	if (p_cursor.is_null()) {
		custom = CustomCursor();
		for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
			r5_platform::window_set_custom_cursor(E.value.window, int(p_shape), nullptr, 0, 0, 0, 0);
		}
		return;
	}
	if (custom.resource == p_cursor && custom.hotspot == p_hotspot) {
		return;
	}
	Ref<Image> image = _get_cursor_image_from_resource(p_cursor, p_hotspot);
	ERR_FAIL_COND(image.is_null());

	const int width = image->get_width();
	const int height = image->get_height();
	Vector<uint8_t> rgba;
	rgba.resize(width * height * 4);
	uint8_t *pixels = rgba.ptrw();
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			const Color color = image->get_pixel(x, y);
			uint8_t *pixel = pixels + (size_t(y) * width + x) * 4;
			pixel[0] = color.get_r8();
			pixel[1] = color.get_g8();
			pixel[2] = color.get_b8();
			pixel[3] = color.get_a8();
		}
	}
	for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
		r5_platform::window_set_custom_cursor(E.value.window, int(p_shape), rgba.ptr(), width, height, int(p_hotspot.x), int(p_hotspot.y));
	}
	custom.resource = p_cursor;
	custom.hotspot = p_hotspot;
}

// Light or dark from the panel background, as Haiku's own programs decide
// it (a dark panel colour: InterfaceDefs.h, ui_color()); the accent is the
// control highlight. R5 themes set both (docs/design/THEMING.md in r5os).
bool DisplayServerR5::is_dark_mode_supported() const {
	return true;
}

bool DisplayServerR5::is_dark_mode() const {
	return get_base_color().get_luminance() < 0.5;
}

Color DisplayServerR5::get_accent_color() const {
	uint8_t panel[4], accent[4];
	r5_platform::ui_colors(panel, accent);
	return Color::from_rgba8(accent[0], accent[1], accent[2], 255);
}

Color DisplayServerR5::get_base_color() const {
	uint8_t panel[4], accent[4];
	r5_platform::ui_colors(panel, accent);
	return Color::from_rgba8(panel[0], panel[1], panel[2], 255);
}

void DisplayServerR5::set_system_theme_change_callback(const Callable &p_callable) {
	system_theme_changed = p_callable;
}

Point2i DisplayServerR5::ime_get_selection() const {
	return ime_selection;
}

String DisplayServerR5::ime_get_text() const {
	return ime_text;
}

// What a physical key types without modifiers in the keymap the person
// chose (Settings, Keymap).
static char32_t _normal_char(Key p_keycode) {
	const uint32_t code = KeyMappingR5::get_code(p_keycode & KeyModifierMask::CODE_MASK);
	if (code == 0) {
		return 0;
	}
	const String text = String::utf8(r5_platform::keymap_normal_char(code).c_str());
	return text.is_empty() ? 0 : text[0];
}

Key DisplayServerR5::keyboard_get_keycode_from_physical(Key p_keycode) const {
	const Key modifiers = p_keycode & KeyModifierMask::MODIFIER_MASK;
	const Key physical = p_keycode & KeyModifierMask::CODE_MASK;
	const char32_t c = _normal_char(physical);
	if (c == 0 || (physical & Key::SPECIAL) != Key::NONE) {
		return p_keycode;
	}
	return (Key)(fix_keycode(c, physical) | modifiers);
}

Key DisplayServerR5::keyboard_get_label_from_physical(Key p_keycode) const {
	const Key modifiers = p_keycode & KeyModifierMask::MODIFIER_MASK;
	const Key physical = p_keycode & KeyModifierMask::CODE_MASK;
	const char32_t c = _normal_char(physical);
	if (c == 0 || (physical & Key::SPECIAL) != Key::NONE) {
		return p_keycode;
	}
	return (Key)(fix_key_label(c, physical) | modifiers);
}

void DisplayServerR5::clipboard_set(const String &p_text) {
	const CharString utf8 = p_text.utf8();
	r5_platform::clipboard_set_text(std::string(utf8.get_data(), utf8.length()));
}

String DisplayServerR5::clipboard_get() const {
	const std::string text = r5_platform::clipboard_get_text();
	return String::utf8(text.data(), text.size());
}

bool DisplayServerR5::clipboard_has() const {
	return r5_platform::clipboard_has_text();
}

void DisplayServerR5::window_set_ime_active(const bool p_active, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	r5_platform::window_set_ime_active(wd.window, p_active);
	if (!p_active && (!ime_text.is_empty() || ime_selection != Vector2i())) {
		ime_text = String();
		ime_selection = Vector2i();
		OS::get_singleton()->get_main_loop()->notification(MainLoop::NOTIFICATION_OS_IME_UPDATE);
	}
}

void DisplayServerR5::window_set_ime_position(const Point2i &p_pos, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	r5_platform::window_set_ime_position(wd.window, p_pos.x, p_pos.y);
}

void DisplayServerR5::_set_modifiers(const Ref<InputEventWithModifiers> &p_event, uint32_t p_modifiers) const {
	p_event->set_shift_pressed(p_modifiers & r5_platform::MODIFIER_SHIFT);
	p_event->set_ctrl_pressed(p_modifiers & r5_platform::MODIFIER_CTRL);
	p_event->set_alt_pressed(p_modifiers & r5_platform::MODIFIER_ALT);
	p_event->set_meta_pressed(p_modifiers & r5_platform::MODIFIER_META);
}

// A key, as DisplayServerWayland makes one from xkb (wayland_thread.cpp,
// _seat_state_get_key_event()): the physical key from where it sits, the
// keycode from what it types without modifiers in the keymap (Haiku's
// normal map), the label and the character from what it typed.
void DisplayServerR5::_key_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event) {
	const Key physical = KeyMappingR5::get_physical_key(p_event.key);
	const String text = String::utf8(p_event.text.data(), p_event.text.size());
	const char32_t typed = text.is_empty() ? 0 : text[0];

	Key keycode = physical;
	if ((physical & Key::SPECIAL) == Key::NONE) {
		const String normal = String::utf8(r5_platform::keymap_normal_char(p_event.key).c_str());
		if (!normal.is_empty()) {
			keycode = fix_keycode(normal[0], physical);
		}
	}
	if (physical == Key::NONE && keycode == Key::NONE && typed == 0) {
		return;
	}

	Ref<InputEventKey> k;
	k.instantiate();
	k->set_window_id(p_window);
	_set_modifiers(k, p_event.modifiers);
	k->set_pressed(p_event.flag);
	k->set_echo(p_event.echo);
	k->set_keycode(keycode);
	k->set_physical_keycode(physical);
	k->set_location(KeyMappingR5::get_location(p_event.key));
	k->set_key_label(typed != 0 ? fix_key_label(typed, keycode) : keycode);
	if (p_event.flag) {
		k->set_unicode(fix_unicode(typed));
	}
	Input::get_singleton()->parse_input_event(k);

	// A key that typed more than one character (an input method typing for
	// a view that does not take input methods): one event for each of the
	// others, as DisplayServerWayland does for a composed string.
	for (int i = 1; p_event.flag && i < text.length(); i++) {
		Ref<InputEventKey> more = k->duplicate();
		more->set_unicode(fix_unicode(text[i]));
		more->set_key_label(fix_key_label(text[i], keycode));
		Input::get_singleton()->parse_input_event(more);
	}
}

// Haiku's buttons: 1 primary (left), 2 secondary (right), 4 tertiary
// (middle), then the side buttons (back, forward).
static BitField<MouseButtonMask> _button_mask(uint32_t p_buttons) {
	BitField<MouseButtonMask> mask = MouseButtonMask::NONE;
	if (p_buttons & 0x01) {
		mask.set_flag(MouseButtonMask::LEFT);
	}
	if (p_buttons & 0x02) {
		mask.set_flag(MouseButtonMask::RIGHT);
	}
	if (p_buttons & 0x04) {
		mask.set_flag(MouseButtonMask::MIDDLE);
	}
	if (p_buttons & 0x08) {
		mask.set_flag(MouseButtonMask::MB_XBUTTON1);
	}
	if (p_buttons & 0x10) {
		mask.set_flag(MouseButtonMask::MB_XBUTTON2);
	}
	return mask;
}

void DisplayServerR5::_mouse_button_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event) {
	static const struct {
		uint32_t bit;
		MouseButton button;
	} kButtons[] = {
		{ 0x01, MouseButton::LEFT },
		{ 0x02, MouseButton::RIGHT },
		{ 0x04, MouseButton::MIDDLE },
		{ 0x08, MouseButton::MB_XBUTTON1 },
		{ 0x10, MouseButton::MB_XBUTTON2 },
	};
	last_button_state = _button_mask(p_event.buttons);
	const Point2 position(p_event.fx, p_event.fy);
	for (const auto &entry : kButtons) {
		if ((p_event.changed & entry.bit) == 0) {
			continue;
		}
		Ref<InputEventMouseButton> mb;
		mb.instantiate();
		mb->set_window_id(p_window);
		_set_modifiers(mb, p_event.modifiers);
		mb->set_button_index(entry.button);
		mb->set_pressed((p_event.buttons & entry.bit) != 0);
		mb->set_button_mask(last_button_state);
		mb->set_position(position);
		mb->set_global_position(position);
		// Haiku counts the clicks within the person's double-click time.
		mb->set_double_click(mb->is_pressed() && p_event.clicks >= 2);
		Input::get_singleton()->parse_input_event(mb);
	}
}

void DisplayServerR5::_mouse_motion_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event) {
	last_button_state = _button_mask(p_event.buttons);
	const Point2 position(p_event.fx, p_event.fy);
	Point2 relative;
	if (mouse_mode == DisplayServerEnums::MOUSE_MODE_CAPTURED) {
		relative = Point2(p_event.dx, p_event.dy);
	}
	// The window's place on the screen: a move from one window into
	// another is not a jump.
	const Point2 screen_position = position + Point2(windows.has(p_window) ? windows[p_window].rect.position : Point2i());
	if (mouse_mode != DisplayServerEnums::MOUSE_MODE_CAPTURED) {
		if (!last_mouse_pos_valid) {
			last_mouse_pos = screen_position;
			last_mouse_pos_valid = true;
		}
		relative = screen_position - last_mouse_pos;
	}
	last_mouse_pos = screen_position;

	Ref<InputEventMouseMotion> mm;
	mm.instantiate();
	mm->set_window_id(p_window);
	_set_modifiers(mm, p_event.modifiers);
	mm->set_button_mask(last_button_state);
	// A pen's pressure; a mouse presses fully while its left button is down
	// (DisplayServerX11 without a pen).
	if (p_event.pressure >= 0) {
		mm->set_pressure(p_event.pressure);
	} else {
		mm->set_pressure(last_button_state.has_flag(MouseButtonMask::LEFT) ? 1.0f : 0.0f);
	}
	mm->set_position(position);
	mm->set_global_position(position);
	mm->set_velocity(Input::get_singleton()->get_last_mouse_velocity());
	mm->set_screen_velocity(mm->get_velocity());
	mm->set_relative(relative);
	mm->set_relative_screen_position(relative);
	Input::get_singleton()->parse_input_event(mm);
}

// Haiku's wheel deltas (positive y: down, positive x: right) as Godot's
// wheel buttons, pressed and released, with how far as the factor.
void DisplayServerR5::_mouse_wheel_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event) {
	const Point2 position(p_event.fx, p_event.fy);
	const struct {
		float delta;
		MouseButton negative;
		MouseButton positive;
	} kAxes[] = {
		{ p_event.dy, MouseButton::WHEEL_UP, MouseButton::WHEEL_DOWN },
		{ p_event.dx, MouseButton::WHEEL_LEFT, MouseButton::WHEEL_RIGHT },
	};
	for (const auto &axis : kAxes) {
		if (axis.delta == 0) {
			continue;
		}
		const MouseButton button = axis.delta > 0 ? axis.positive : axis.negative;
		for (int pressed = 1; pressed >= 0; pressed--) {
			Ref<InputEventMouseButton> mb;
			mb.instantiate();
			mb->set_window_id(p_window);
			_set_modifiers(mb, p_event.modifiers);
			mb->set_button_index(button);
			mb->set_factor(Math::abs(axis.delta));
			mb->set_pressed(pressed);
			BitField<MouseButtonMask> mask = _button_mask(p_event.buttons);
			if (pressed) {
				mask.set_flag(mouse_button_to_mask(button));
			}
			mb->set_button_mask(mask);
			mb->set_position(position);
			mb->set_global_position(position);
			Input::get_singleton()->parse_input_event(mb);
		}
	}
}

// Confirmed input method text, typed character by character
// (DisplayServerWayland, IMECommitEventMessage).
void DisplayServerR5::_ime_commit(DisplayServerEnums::WindowID p_window, const String &p_text) {
	for (int i = 0; i < p_text.length(); i++) {
		Ref<InputEventKey> k;
		k.instantiate();
		k->set_window_id(p_window);
		k->set_pressed(true);
		k->set_echo(false);
		k->set_keycode(Key::NONE);
		k->set_physical_keycode(Key::NONE);
		k->set_key_label(Key::NONE);
		k->set_unicode(p_text[i]);
		Input::get_singleton()->parse_input_event(k);
	}
}

void DisplayServerR5::_dispatch_input_events(const Ref<InputEvent> &p_event) {
	static_cast<DisplayServerR5 *>(get_singleton())->_dispatch_input_event(p_event);
}

void DisplayServerR5::_dispatch_input_event(const Ref<InputEvent> &p_event) {
	// As DisplayServerX11: keys go to the newest popup (popups never take
	// the focus, so the keys come to the window under them).
	{
		List<DisplayServerEnums::WindowID>::Element *E = popup_list.back();
		if (E && Object::cast_to<InputEventKey>(*p_event)) {
			if (windows.has(E->get())) {
				Callable callable = windows[E->get()].input_event_callback;
				if (callable.is_valid()) {
					callable.call(p_event);
				}
			}
			return;
		}
	}

	Ref<InputEventFromWindow> event_from_window = p_event;
	if (event_from_window.is_valid() && event_from_window->get_window_id() != DisplayServerEnums::INVALID_WINDOW_ID) {
		if (windows.has(event_from_window->get_window_id())) {
			Callable callable = windows[event_from_window->get_window_id()].input_event_callback;
			if (callable.is_valid()) {
				callable.call(p_event);
			}
		}
	} else {
		// Every window; a callback may close a window, so copy them first.
		Vector<Callable> callbacks;
		for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
			if (E.value.input_event_callback.is_valid()) {
				callbacks.push_back(E.value.input_event_callback);
			}
		}
		for (const Callable &callback : callbacks) {
			callback.call(p_event);
		}
	}
}

void DisplayServerR5::_send_window_event(const WindowData &p_wd, DisplayServerEnums::WindowEvent p_event) {
	if (p_wd.window_event_callback.is_valid()) {
		Variant event = int(p_event);
		p_wd.window_event_callback.call(event);
	}
}

void DisplayServerR5::_update_window_rect(DisplayServerEnums::WindowID p_window, const Rect2i &p_rect) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	if (wd.rect == p_rect) {
		return;
	}
	const bool resized = wd.rect.size != p_rect.size;
	wd.rect = p_rect;

#if defined(RD_ENABLED)
	if (resized && rendering_context) {
		rendering_context->window_set_size(p_window, p_rect.size.width, p_rect.size.height);
	}
#endif

	if (wd.rect_changed_callback.is_valid()) {
		wd.rect_changed_callback.call(wd.rect);
	}
}

void DisplayServerR5::_apply_size_limits(DisplayServerEnums::WindowID p_window) {
	const WindowData &wd = windows[p_window];
	r5_platform::window_set_size_limits(wd.window, wd.min_size.width, wd.min_size.height, wd.max_size.width, wd.max_size.height);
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
	for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
		list.push_back(E.key);
	}
	return list;
}

DisplayServerEnums::WindowID DisplayServerR5::get_window_at_screen_position(const Point2i &p_position) const {
	// Popups float over the rest: newest first, then the other windows.
	for (const List<DisplayServerEnums::WindowID>::Element *E = popup_list.back(); E; E = E->prev()) {
		if (windows.has(E->get()) && windows[E->get()].rect.has_point(p_position)) {
			return E->get();
		}
	}
	DisplayServerEnums::WindowID found = DisplayServerEnums::INVALID_WINDOW_ID;
	for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
		if (E.value.visible && E.value.rect.has_point(p_position)) {
			// The focused window is in front of the others.
			if (E.value.focused) {
				return E.key;
			}
			if (found == DisplayServerEnums::INVALID_WINDOW_ID) {
				found = E.key;
			}
		}
	}
	return found;
}

void DisplayServerR5::window_attach_instance_id(ObjectID p_instance, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	wd.instance_id = p_instance;
}

ObjectID DisplayServerR5::window_get_attached_instance_id(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), ObjectID());
	const WindowData &wd = windows[p_window];
	return wd.instance_id;
}

void DisplayServerR5::window_set_rect_changed_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	wd.rect_changed_callback = p_callable;
}

void DisplayServerR5::window_set_window_event_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	wd.window_event_callback = p_callable;
}

void DisplayServerR5::window_set_input_event_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	wd.input_event_callback = p_callable;
}

void DisplayServerR5::window_set_input_text_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	wd.input_text_callback = p_callable;
}

void DisplayServerR5::window_set_drop_files_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	wd.drop_files_callback = p_callable;
}

// Window::_make_window() sets the region of every new sub-window, most of
// them empty: an empty region is the normal window and needs nothing. A
// window that lets clicks through to what is below has no counterpart in
// app_server (no input region for a window, like X11's ShapeInput), so a
// real region is only reported, once.
void DisplayServerR5::window_set_mouse_passthrough(const Vector<Vector2> &p_region, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	if (!p_region.is_empty()) {
		WARN_PRINT_ONCE("R5: a mouse passthrough region is not supported; the whole window takes the mouse.");
	}
}

void DisplayServerR5::window_set_title(const String &p_title, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	wd.title = p_title;
	r5_platform::window_set_title(wd.window, p_title.utf8().get_data());
}

int DisplayServerR5::window_get_current_screen(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), 0);
	const WindowData &wd = windows[p_window];
	return r5_platform::window_screen(wd.window);
}

void DisplayServerR5::window_set_current_screen(int p_screen, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	p_screen = _get_screen_index(p_screen);
	int32_t x, y, width, height;
	ERR_FAIL_COND(!r5_platform::screen_frame(p_screen, x, y, width, height));
	if (window_get_current_screen(p_window) == p_screen) {
		return;
	}
	if (wd.mode == DisplayServerEnums::WINDOW_MODE_FULLSCREEN || wd.mode == DisplayServerEnums::WINDOW_MODE_EXCLUSIVE_FULLSCREEN) {
		// Leave the screen and fill the new one.
		r5_platform::window_set_fullscreen(wd.window, false);
		r5_platform::window_move_to(wd.window, x, y);
		r5_platform::window_set_fullscreen(wd.window, true);
		return;
	}
	// Keep the window's place relative to the screen, as other platforms do.
	Point2i offset = wd.rect.position - screen_get_position(window_get_current_screen(p_window));
	r5_platform::window_move_to(wd.window, x + offset.x, y + offset.y);
}

Point2i DisplayServerR5::window_get_position(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), Point2i());
	const WindowData &wd = windows[p_window];
	return wd.rect.position;
}

Point2i DisplayServerR5::window_get_position_with_decorations(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), Point2i());
	const WindowData &wd = windows[p_window];
	int32_t x, y, width, height;
	r5_platform::window_get_decorator_frame(wd.window, x, y, width, height);
	return Point2i(x, y);
}

void DisplayServerR5::window_set_position(const Point2i &p_position, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	r5_platform::window_move_to(wd.window, p_position.x, p_position.y);
}

void DisplayServerR5::window_set_transient(DisplayServerEnums::WindowID p_window, DisplayServerEnums::WindowID p_parent) {
	ERR_FAIL_COND(p_window == p_parent);
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	const DisplayServerEnums::WindowID prev_parent = wd.transient_parent;
	ERR_FAIL_COND(prev_parent == p_parent);
	ERR_FAIL_COND_MSG(wd.on_top, "Windows with the 'on top' can't become transient.");

	if (p_parent == DisplayServerEnums::INVALID_WINDOW_ID) {
		ERR_FAIL_COND(!windows.has(prev_parent));
		wd.transient_parent = DisplayServerEnums::INVALID_WINDOW_ID;
		windows[prev_parent].transient_children.erase(p_window);
		// Back to the parent, as on X11, so closing a sub-menu or a dialog
		// does not leave the program without an active window.
		if (!wd.no_focus && !wd.is_popup && wd.focused && windows[prev_parent].visible) {
			r5_platform::window_activate(windows[prev_parent].window);
		}
	} else {
		ERR_FAIL_COND(!windows.has(p_parent));
		ERR_FAIL_COND_MSG(prev_parent != DisplayServerEnums::INVALID_WINDOW_ID, "Window already has a transient parent");
		wd.transient_parent = p_parent;
		windows[p_parent].transient_children.insert(p_window);
	}
	_apply_feel(p_window);
}

// A transient window floats over its parent, an exclusive one is modal to
// it: Haiku's subset feels, with the nearest ancestors that have the normal
// feel as the subset (only those can be in one). A window that is on top
// floats over everything.
void DisplayServerR5::_apply_feel(DisplayServerEnums::WindowID p_window) {
	WindowData &wd = windows[p_window];
	r5_platform::WindowFeel feel = r5_platform::WINDOW_FEEL_NORMAL;
	LocalVector<r5_platform::Window *> subset;
	if (wd.transient_parent != DisplayServerEnums::INVALID_WINDOW_ID) {
		feel = (wd.exclusive && !wd.is_popup) ? r5_platform::WINDOW_FEEL_MODAL : r5_platform::WINDOW_FEEL_FLOATING;
		DisplayServerEnums::WindowID ancestor = wd.transient_parent;
		while (ancestor != DisplayServerEnums::INVALID_WINDOW_ID && windows.has(ancestor)) {
			const WindowData &ad = windows[ancestor];
			if (ad.transient_parent == DisplayServerEnums::INVALID_WINDOW_ID && !ad.on_top) {
				subset.push_back(ad.window);
				break;
			}
			ancestor = ad.transient_parent;
		}
	} else if (wd.on_top) {
		feel = r5_platform::WINDOW_FEEL_ON_TOP;
	}
	r5_platform::window_set_feel(wd.window, feel, subset.ptr(), subset.size());
	// The feel of the children follows (their subset may have changed).
	for (const DisplayServerEnums::WindowID child : wd.transient_children) {
		if (windows.has(child)) {
			_apply_feel(child);
		}
	}
}

void DisplayServerR5::window_set_exclusive(DisplayServerEnums::WindowID p_window, bool p_exclusive) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	if (wd.exclusive == p_exclusive) {
		return;
	}
	wd.exclusive = p_exclusive;
	_apply_feel(p_window);
}

DisplayServerEnums::WindowID DisplayServerR5::window_get_active_popup() const {
	const List<DisplayServerEnums::WindowID>::Element *E = popup_list.back();
	return E ? E->get() : DisplayServerEnums::INVALID_WINDOW_ID;
}

void DisplayServerR5::window_set_popup_safe_rect(DisplayServerEnums::WindowID p_window, const Rect2i &p_rect) {
	ERR_FAIL_COND(!windows.has(p_window));
	windows[p_window].parent_safe_rect = p_rect;
}

Rect2i DisplayServerR5::window_get_popup_safe_rect(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), Rect2i());
	return windows[p_window].parent_safe_rect;
}

DisplayServerEnums::WindowID DisplayServerR5::_get_focused_window_or_popup() const {
	const List<DisplayServerEnums::WindowID>::Element *E = popup_list.back();
	if (E) {
		return E->get();
	}
	return last_focused_window;
}

// DisplayServerX11::popup_open(): a new popup closes the popups that are
// not its ancestors.
void DisplayServerR5::popup_open(DisplayServerEnums::WindowID p_window) {
	bool has_popup_ancestor = false;
	DisplayServerEnums::WindowID transient_root = p_window;
	while (true) {
		const DisplayServerEnums::WindowID parent = windows[transient_root].transient_parent;
		if (parent == DisplayServerEnums::INVALID_WINDOW_ID) {
			break;
		}
		transient_root = parent;
		if (windows[parent].is_popup) {
			has_popup_ancestor = true;
			break;
		}
	}

	// Tooltips and the like do not block input to their parent.
	const bool ignores_input = window_get_flag(DisplayServerEnums::WINDOW_FLAG_NO_FOCUS, p_window) && window_get_flag(DisplayServerEnums::WINDOW_FLAG_MOUSE_PASSTHROUGH, p_window);

	WindowData &wd = windows[p_window];
	if (wd.is_popup || (has_popup_ancestor && !ignores_input)) {
		List<DisplayServerEnums::WindowID>::Element *C = nullptr;
		List<DisplayServerEnums::WindowID>::Element *E = popup_list.back();
		while (E) {
			if (wd.transient_parent != E->get() || wd.transient_parent == DisplayServerEnums::INVALID_WINDOW_ID) {
				C = E;
				E = E->prev();
			} else {
				break;
			}
		}
		if (C) {
			_send_window_event(windows[C->get()], DisplayServerEnums::WINDOW_EVENT_CLOSE_REQUEST);
		}
		time_since_popup = OS::get_singleton()->get_ticks_msec();
		popup_list.push_back(p_window);
	}
}

void DisplayServerR5::popup_close(DisplayServerEnums::WindowID p_window) {
	List<DisplayServerEnums::WindowID>::Element *E = popup_list.find(p_window);
	while (E) {
		List<DisplayServerEnums::WindowID>::Element *F = E->next();
		const DisplayServerEnums::WindowID id = E->get();
		popup_list.erase(E);
		if (id != p_window && windows.has(id)) {
			_send_window_event(windows[id], DisplayServerEnums::WINDOW_EVENT_CLOSE_REQUEST);
		}
		E = F;
	}
}

// DisplayServerX11::mouse_process_popups(): a button pressed outside the
// popups (and outside the place of the parent that opened them) closes
// them, also a press in another program's window. Haiku's get_mouse()
// gives the pointer anywhere on the screen.
bool DisplayServerR5::mouse_process_popups() {
	if (popup_list.is_empty()) {
		return false;
	}
	if (OS::get_singleton()->get_ticks_msec() - time_since_popup < 250) {
		return false;
	}
	float x, y;
	uint32_t buttons;
	if (!r5_platform::mouse_screen_position(x, y, buttons)) {
		return false;
	}
	bool closed = false;
	if (buttons != last_mouse_monitor_buttons && buttons != 0) {
		const Point2i position(int(Math::floor(x)), int(Math::floor(y)));
		List<DisplayServerEnums::WindowID>::Element *C = nullptr;
		List<DisplayServerEnums::WindowID>::Element *E = popup_list.back();
		while (E) {
			const Rect2i window_rect(window_get_position_with_decorations(E->get()), window_get_size_with_decorations(E->get()));
			const Rect2i safe_rect = window_get_popup_safe_rect(E->get());
			if (window_rect.has_point(position) || (safe_rect != Rect2i() && safe_rect.has_point(position))) {
				break;
			}
			C = E;
			E = E->prev();
		}
		if (C) {
			_send_window_event(windows[C->get()], DisplayServerEnums::WINDOW_EVENT_CLOSE_REQUEST);
			closed = true;
		}
	}
	last_mouse_monitor_buttons = buttons;
	return closed;
}

DisplayServerEnums::WindowID DisplayServerR5::_create_window(DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Rect2i &p_rect, Error &r_error) {
	r_error = ERR_CANT_CREATE;
	const DisplayServerEnums::WindowID id = window_id_counter++;
	WindowData &wd = windows[id];
	wd.title = "Godot";
	wd.window = r5_platform::window_create(wd.title.utf8().get_data(), p_rect.position.x, p_rect.position.y, p_rect.size.width, p_rect.size.height);
	wd.rect = p_rect;
	r5_platform::window_set_mouse_mode(wd.window, r5_platform::MouseMode(mouse_mode));
	r5_platform::window_set_cursor_shape(wd.window, int(cursor_shape));

	// Popups and the like before the window is shown (window_set_flag()
	// refuses WINDOW_FLAG_POPUP on a visible window, as on X11).
	for (int i = 0; i < DisplayServerEnums::WINDOW_FLAG_MAX; i++) {
		if (p_flags & (1u << i)) {
			window_set_flag(DisplayServerEnums::WindowFlags(i), true, id);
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
			wpd.vulkan.view = r5_platform::window_view(wd.window);
		}
#endif
		if (rendering_context->window_create(id, &wpd) != OK) {
			r5_platform::window_destroy(wd.window);
			windows.erase(id);
			ERR_FAIL_V_MSG(DisplayServerEnums::INVALID_WINDOW_ID, vformat("Can't create a %s window.", rendering_driver));
		}
		rendering_context->window_set_size(id, p_rect.size.width, p_rect.size.height);
		rendering_context->window_set_vsync_mode(id, p_vsync_mode);
	}
#endif

	if (!AccessibilityServer::get_singleton()->window_create(id, nullptr)) {
		if (OS::get_singleton()->is_stdout_verbose()) {
			ERR_PRINT("Can't create an accessibility adapter for window, accessibility support disabled!");
		}
	}

	r_error = OK;
	return id;
}

DisplayServerEnums::WindowID DisplayServerR5::create_sub_window(DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Rect2i &p_rect, bool p_exclusive, DisplayServerEnums::WindowID p_transient_parent) {
	ERR_FAIL_COND_V_MSG(!has_feature(DisplayServerEnums::FEATURE_SUBWINDOWS), DisplayServerEnums::INVALID_WINDOW_ID, "Sub-windows need Vulkan on R5.");
	Error error;
	const DisplayServerEnums::WindowID id = _create_window(p_mode, p_vsync_mode, p_flags, p_rect, error);
	ERR_FAIL_COND_V(error != OK, DisplayServerEnums::INVALID_WINDOW_ID);
#if defined(RD_ENABLED)
	if (rendering_device) {
		rendering_device->screen_create(id);
	}
#endif
	windows[id].exclusive = p_exclusive;
	if (p_transient_parent != DisplayServerEnums::INVALID_WINDOW_ID) {
		window_set_transient(id, p_transient_parent);
	} else if (p_exclusive) {
		_apply_feel(id);
	}
	// The mode once it is shown (show_window()): Haiku minimises and zooms
	// a window that is on the screen.
	windows[id].mode = p_mode;
	return id;
}

void DisplayServerR5::show_window(DisplayServerEnums::WindowID p_id) {
	ERR_FAIL_COND(!windows.has(p_id));
	popup_open(p_id);
	WindowData &wd = windows[p_id];
	r5_platform::window_show(wd.window);
	wd.visible = r5_platform::window_is_visible(wd.window);
	// Apply the mode Godot asked for before the window was shown.
	const DisplayServerEnums::WindowMode mode = wd.mode;
	wd.mode = DisplayServerEnums::WINDOW_MODE_WINDOWED;
	if (mode != DisplayServerEnums::WINDOW_MODE_WINDOWED) {
		window_set_mode(mode, p_id);
	}
	if (!wd.no_focus && !wd.is_popup) {
		r5_platform::window_activate(wd.window);
	}
}

void DisplayServerR5::delete_sub_window(DisplayServerEnums::WindowID p_id) {
	ERR_FAIL_COND(!windows.has(p_id));
	ERR_FAIL_COND_MSG(p_id == DisplayServerEnums::MAIN_WINDOW_ID, "Main window can't be deleted");

	popup_close(p_id);

	WindowData &wd = windows[p_id];
	while (wd.transient_children.size()) {
		window_set_transient(*wd.transient_children.begin(), DisplayServerEnums::INVALID_WINDOW_ID);
	}
	if (wd.transient_parent != DisplayServerEnums::INVALID_WINDOW_ID) {
		window_set_transient(p_id, DisplayServerEnums::INVALID_WINDOW_ID);
	}

	// Vulkan lets go of the BView before the BWindow closes.
#if defined(RD_ENABLED)
	if (rendering_device) {
		rendering_device->screen_free(p_id);
	}
	if (rendering_context) {
		rendering_context->window_destroy(p_id);
	}
#endif
	AccessibilityServer::get_singleton()->window_destroy(p_id);
	r5_platform::window_destroy(wd.window);
	if (last_focused_window == p_id) {
		last_focused_window = DisplayServerEnums::MAIN_WINDOW_ID;
	}
	windows.erase(p_id);
}

void DisplayServerR5::window_set_max_size(const Size2i p_size, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	wd.max_size = p_size;
	_apply_size_limits(p_window);
}

Size2i DisplayServerR5::window_get_max_size(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), Size2i());
	const WindowData &wd = windows[p_window];
	return wd.max_size;
}

void DisplayServerR5::window_set_min_size(const Size2i p_size, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	wd.min_size = p_size;
	_apply_size_limits(p_window);
}

Size2i DisplayServerR5::window_get_min_size(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), Size2i());
	const WindowData &wd = windows[p_window];
	return wd.min_size;
}

void DisplayServerR5::window_set_size(const Size2i p_size, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	r5_platform::window_resize_to(wd.window, p_size.width, p_size.height);
}

Size2i DisplayServerR5::window_get_size(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), Size2i());
	const WindowData &wd = windows[p_window];
	return wd.rect.size;
}

Size2i DisplayServerR5::window_get_size_with_decorations(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), Size2i());
	const WindowData &wd = windows[p_window];
	int32_t x, y, width, height;
	r5_platform::window_get_decorator_frame(wd.window, x, y, width, height);
	return Size2i(width, height);
}

void DisplayServerR5::window_set_mode(DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	r5_platform::Window *window = wd.window;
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
			wd.minimized = r5_platform::window_is_minimized(window);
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
			wd.minimized = r5_platform::window_is_minimized(window);
		} break;
		default: {
		} break;
	}
	wd.mode = p_mode;
}

DisplayServerEnums::WindowMode DisplayServerR5::window_get_mode(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), DisplayServerEnums::WINDOW_MODE_WINDOWED);
	const WindowData &wd = windows[p_window];
	if (wd.minimized) {
		return DisplayServerEnums::WINDOW_MODE_MINIMIZED;
	}
	if (wd.mode == DisplayServerEnums::WINDOW_MODE_FULLSCREEN || wd.mode == DisplayServerEnums::WINDOW_MODE_EXCLUSIVE_FULLSCREEN) {
		return wd.mode;
	}
	if (r5_platform::window_is_zoomed(wd.window)) {
		return DisplayServerEnums::WINDOW_MODE_MAXIMIZED;
	}
	return DisplayServerEnums::WINDOW_MODE_WINDOWED;
}

bool DisplayServerR5::window_is_maximize_allowed(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), false);
	const WindowData &wd = windows[p_window];
	return !(wd.flags & (DisplayServerEnums::WINDOW_FLAG_RESIZE_DISABLED_BIT | DisplayServerEnums::WINDOW_FLAG_MAXIMIZE_DISABLED_BIT));
}

void DisplayServerR5::window_set_flag(DisplayServerEnums::WindowFlags p_flag, bool p_enabled, DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	r5_platform::Window *window = wd.window;
	if (p_flag == DisplayServerEnums::WINDOW_FLAG_POPUP) {
		ERR_FAIL_COND_MSG(p_window == DisplayServerEnums::MAIN_WINDOW_ID, "Main window can't be popup.");
		ERR_FAIL_COND_MSG(wd.visible && p_enabled, "Popup flag can't changed while window is opened.");
	}
	const uint32_t bit = 1u << p_flag;
	if (p_enabled) {
		wd.flags |= bit;
	} else {
		wd.flags &= ~bit;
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
			ERR_FAIL_COND_MSG(wd.transient_parent != DisplayServerEnums::INVALID_WINDOW_ID && p_enabled, "Transient windows can't become on top.");
			wd.on_top = p_enabled;
			_apply_feel(p_window);
		} break;
		case DisplayServerEnums::WINDOW_FLAG_NO_FOCUS: {
			wd.no_focus = p_enabled;
			r5_platform::window_set_no_focus(window, p_enabled || wd.is_popup);
		} break;
		case DisplayServerEnums::WINDOW_FLAG_POPUP: {
			// A menu, a tooltip, the completion list: no border, never the
			// active window, over its parent (_apply_feel()).
			wd.is_popup = p_enabled;
			r5_platform::window_set_no_focus(window, p_enabled || wd.no_focus);
			_apply_feel(p_window);
		} break;
		default: {
			// Transparency, passthrough and the rest have no BWindow
			// counterpart yet; the flag is only remembered.
		} break;
	}
}

bool DisplayServerR5::window_get_flag(DisplayServerEnums::WindowFlags p_flag, DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), false);
	const WindowData &wd = windows[p_window];
	return (wd.flags & (1u << p_flag)) != 0;
}

void DisplayServerR5::window_request_attention(DisplayServerEnums::WindowID p_window) {
	// Haiku has no attention request for a window.
}

void DisplayServerR5::window_move_to_foreground(DisplayServerEnums::WindowID p_window) {
	ERR_FAIL_COND(!windows.has(p_window));
	WindowData &wd = windows[p_window];
	r5_platform::window_activate(wd.window);
}

bool DisplayServerR5::window_is_focused(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), false);
	const WindowData &wd = windows[p_window];
	return wd.focused;
}

bool DisplayServerR5::window_can_draw(DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), false);
	const WindowData &wd = windows[p_window];
	// Not while minimised or on another workspace: there is nothing to show,
	// and the swapchain would wait.
	return wd.visible;
}

bool DisplayServerR5::can_any_window_draw() const {
	for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
		if (E.value.visible) {
			return true;
		}
	}
	return false;
}

void DisplayServerR5::window_set_vsync_mode(DisplayServerEnums::VSyncMode p_vsync_mode, DisplayServerEnums::WindowID p_window) {
#if defined(GLES3_ENABLED)
	if (gl_enabled) {
		gl_vsync = p_vsync_mode != DisplayServerEnums::VSYNC_DISABLED;
	}
#endif
#if defined(RD_ENABLED)
	if (rendering_context) {
		rendering_context->window_set_vsync_mode(p_window, p_vsync_mode);
	}
#endif
}

DisplayServerEnums::VSyncMode DisplayServerR5::window_get_vsync_mode(DisplayServerEnums::WindowID p_window) const {
#if defined(GLES3_ENABLED)
	if (gl_enabled) {
		return gl_vsync ? DisplayServerEnums::VSYNC_ENABLED : DisplayServerEnums::VSYNC_DISABLED;
	}
#endif
#if defined(RD_ENABLED)
	if (rendering_context) {
		return rendering_context->window_get_vsync_mode(p_window);
	}
#endif
	return DisplayServerEnums::VSYNC_ENABLED;
}

int64_t DisplayServerR5::window_get_native_handle(DisplayServerEnums::HandleType p_handle_type, DisplayServerEnums::WindowID p_window) const {
	ERR_FAIL_COND_V(!windows.has(p_window), 0);
	switch (p_handle_type) {
		case DisplayServerEnums::WINDOW_VIEW: {
			return reinterpret_cast<int64_t>(r5_platform::window_view(windows[p_window].window)); // BView*
		}
		default: {
			return 0;
		}
	}
}

void DisplayServerR5::process_events() {
	if (drop_events) {
		// Called from force_process_and_drop_events(): only empty the
		// queues; nothing reaches the game.
		bool dropped_input = false;
		const Vector<DisplayServerEnums::WindowID> ids = get_window_list();
		for (const DisplayServerEnums::WindowID id : ids) {
			r5_platform::WindowEvent event;
			while (windows.has(id) && r5_platform::window_pop_event(windows[id].window, event)) {
				switch (event.type) {
					case r5_platform::WINDOW_EVENT_RECT:
					case r5_platform::WINDOW_EVENT_MOUSE_ENTER:
					case r5_platform::WINDOW_EVENT_MOUSE_EXIT: {
						// Only the last place, and whether the pointer is
						// over the window now: a window dragged or resized
						// during the breakpoint sends hundreds of places.
						_hold_window_event(id, event, true);
					} break;
					case r5_platform::WINDOW_EVENT_FOCUS_IN:
					case r5_platform::WINDOW_EVENT_FOCUS_OUT:
					case r5_platform::WINDOW_EVENT_CLOSE_REQUEST:
					case r5_platform::WINDOW_EVENT_MINIMIZED:
					case r5_platform::WINDOW_EVENT_VISIBLE: {
						_hold_window_event(id, event, false);
					} break;
					default: {
						dropped_input = true;
					} break;
				}
			}
		}
		if (dropped_input) {
			// A key or button let go while the game stood still would
			// otherwise stay down when it runs again.
			Input::get_singleton()->release_pressed_events();
			last_button_state = MouseButtonMask::NONE;
		}
		return;
	}

	if (r5_platform::app_pop_colors_changed() && system_theme_changed.is_valid()) {
		system_theme_changed.call();
	}

	mouse_process_popups();

	if (!held_events.is_empty()) {
		// The window state that came in while the game stood at a
		// breakpoint, in the order it came.
		const Vector<HeldEvent> held = held_events;
		held_events.clear();
		for (const HeldEvent &E : held) {
			if (windows.has(E.window)) {
				_handle_window_event(E.window, E.event);
			}
		}
	}

	// A callback may open or close windows: go by a copy of the list.
	const Vector<DisplayServerEnums::WindowID> ids = get_window_list();
	for (const DisplayServerEnums::WindowID id : ids) {
		_process_window_events(id);
	}
	_update_app_focus();

	Input::get_singleton()->flush_buffered_events();
}

// A window event that came while the game stood at a breakpoint, for
// process_events() once it runs again. p_last_only: an earlier event of the
// same kind for that window is replaced (the place; the pointer entering or
// leaving).
void DisplayServerR5::_hold_window_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event, bool p_last_only) {
	if (p_last_only) {
		const bool hover = p_event.type == r5_platform::WINDOW_EVENT_MOUSE_ENTER || p_event.type == r5_platform::WINDOW_EVENT_MOUSE_EXIT;
		for (int i = held_events.size() - 1; i >= 0; i--) {
			const HeldEvent &E = held_events[i];
			if (E.window != p_window) {
				continue;
			}
			const bool E_hover = E.event.type == r5_platform::WINDOW_EVENT_MOUSE_ENTER || E.event.type == r5_platform::WINDOW_EVENT_MOUSE_EXIT;
			if (hover ? E_hover : E.event.type == p_event.type) {
				held_events.remove_at(i);
			}
		}
	}
	HeldEvent held;
	held.window = p_window;
	held.event = p_event;
	held_events.push_back(held);
}

// The game's main thread at a breakpoint (RemoteDebugger::debug()), as in
// DisplayServerWindows. A BWindow keeps its own thread, so the window still
// draws and answers app_server; this only keeps the clicks and keys made
// meanwhile from all arriving at once when the game runs again.
void DisplayServerR5::force_process_and_drop_events() {
	ERR_FAIL_COND(!Thread::is_main_thread());

	drop_events = true;
	process_events();
	drop_events = false;
}

// The program is the active one while one of its windows is the active
// window (BWindow::WindowActivated()), as DisplayServerX11 decides it from
// its windows' FocusIn and FocusOut. When the focus goes from one Godot
// window to another, the old one hears it first: the program counts as
// left only when no Godot window has had the focus for 100 ms. (Step E0
// first used BApplication::AppActivated(); in QEMU Godot heard no
// B_APP_ACTIVATED at all, while its windows' activation arrived. The cause
// was not found; the windows are what Godot itself goes by on X11.)
void DisplayServerR5::_update_app_focus() {
	bool any_focused = false;
	for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
		if (E.value.focused) {
			any_focused = true;
			break;
		}
	}
	if (any_focused) {
		app_focus_lost_usec = 0;
		if (app_focused) {
			return;
		}
		app_focused = true;
	} else {
		if (!app_focused) {
			return;
		}
		const uint64_t now = OS::get_singleton()->get_ticks_usec();
		if (app_focus_lost_usec == 0) {
			app_focus_lost_usec = now;
			return;
		}
		if (now - app_focus_lost_usec < 100000) {
			return;
		}
		app_focus_lost_usec = 0;
		app_focused = false;
		if (!popup_list.is_empty() && windows.has(popup_list.front()->get())) {
			// Another program took over: the popups close, as a click
			// outside them would close them.
			_send_window_event(windows[popup_list.front()->get()], DisplayServerEnums::WINDOW_EVENT_CLOSE_REQUEST);
		}
	}
	// NOTIFICATION_APPLICATION_FOCUS_IN and _OUT once per change, as
	// WM_ACTIVATEAPP in DisplayServerWindows. The editor rescans its files
	// when it comes back (EditorNode); a game may pause.
	if (OS::get_singleton()->get_main_loop()) {
		OS::get_singleton()->get_main_loop()->notification(app_focused ? MainLoop::NOTIFICATION_APPLICATION_FOCUS_IN : MainLoop::NOTIFICATION_APPLICATION_FOCUS_OUT);
	}
}

void DisplayServerR5::_process_window_events(DisplayServerEnums::WindowID p_window) {
	r5_platform::WindowEvent event;
	while (windows.has(p_window) && r5_platform::window_pop_event(windows[p_window].window, event)) {
		_handle_window_event(p_window, event);
	}
}

void DisplayServerR5::_handle_window_event(DisplayServerEnums::WindowID p_window, const r5_platform::WindowEvent &p_event) {
	WindowData &wd = windows[p_window];
	switch (p_event.type) {
		case r5_platform::WINDOW_EVENT_RECT: {
			_update_window_rect(p_window, Rect2i(p_event.x, p_event.y, p_event.width, p_event.height));
		} break;
		case r5_platform::WINDOW_EVENT_FOCUS_IN: {
			wd.focused = true;
			last_focused_window = p_window;
			_send_window_event(wd, DisplayServerEnums::WINDOW_EVENT_FOCUS_IN);
		} break;
		case r5_platform::WINDOW_EVENT_FOCUS_OUT: {
			wd.focused = false;
			// Keys and buttons held when another window took over
			// would never be let go (DisplayServerX11, FocusOut).
			Input::get_singleton()->release_pressed_events();
			last_button_state = MouseButtonMask::NONE;
			_send_window_event(wd, DisplayServerEnums::WINDOW_EVENT_FOCUS_OUT);
		} break;
		case r5_platform::WINDOW_EVENT_KEY: {
			_key_event(p_window, p_event);
		} break;
		case r5_platform::WINDOW_EVENT_MOUSE_MOTION: {
			_mouse_motion_event(p_window, p_event);
		} break;
		case r5_platform::WINDOW_EVENT_MOUSE_BUTTON: {
			_mouse_button_event(p_window, p_event);
		} break;
		case r5_platform::WINDOW_EVENT_MOUSE_WHEEL: {
			_mouse_wheel_event(p_window, p_event);
		} break;
		case r5_platform::WINDOW_EVENT_MOUSE_ENTER: {
			_send_window_event(wd, DisplayServerEnums::WINDOW_EVENT_MOUSE_ENTER);
		} break;
		case r5_platform::WINDOW_EVENT_MOUSE_EXIT: {
			_send_window_event(wd, DisplayServerEnums::WINDOW_EVENT_MOUSE_EXIT);
		} break;
		case r5_platform::WINDOW_EVENT_IME_UPDATE: {
			const String text = String::utf8(p_event.text.data(), p_event.text.size());
			const Vector2i selection(p_event.selection_start, p_event.selection_length);
			if (text != ime_text || selection != ime_selection) {
				ime_text = text;
				ime_selection = selection;
				OS::get_singleton()->get_main_loop()->notification(MainLoop::NOTIFICATION_OS_IME_UPDATE);
			}
		} break;
		case r5_platform::WINDOW_EVENT_IME_COMMIT: {
			_ime_commit(p_window, String::utf8(p_event.text.data(), p_event.text.size()));
		} break;
		case r5_platform::WINDOW_EVENT_CLOSE_REQUEST: {
			_send_window_event(wd, DisplayServerEnums::WINDOW_EVENT_CLOSE_REQUEST);
		} break;
		case r5_platform::WINDOW_EVENT_DROP_FILES: {
			// A copy: the callback may close the window.
			const Callable callback = wd.drop_files_callback;
			if (!callback.is_valid()) {
				break;
			}
			Vector<String> files;
			for (const std::string &file : p_event.files) {
				files.push_back(String::utf8(file.data(), file.size()));
			}
			// As DisplayServerX11 calls it.
			Variant v_files = files;
			const Variant *v_args[1] = { &v_files };
			Variant ret;
			Callable::CallError ce;
			callback.callp((const Variant **)&v_args, 1, ret, ce);
			if (ce.error != Callable::CallError::CALL_OK) {
				ERR_PRINT(vformat("Failed to execute drop files callback: %s.", Variant::get_callable_error_text(callback, v_args, 1, ce)));
			}
		} break;
		case r5_platform::WINDOW_EVENT_MINIMIZED: {
			wd.minimized = p_event.flag;
			if (!p_event.flag && wd.mode == DisplayServerEnums::WINDOW_MODE_MINIMIZED) {
				// Restored from the Deskbar: the mode before is no longer known.
				wd.mode = DisplayServerEnums::WINDOW_MODE_WINDOWED;
			}
		} break;
		case r5_platform::WINDOW_EVENT_VISIBLE: {
			wd.visible = p_event.flag;
		} break;
	}
}

void DisplayServerR5::gl_window_make_current(DisplayServerEnums::WindowID p_window_id) {
#if defined(GLES3_ENABLED)
	if (gl_enabled && windows.has(DisplayServerEnums::MAIN_WINDOW_ID)) {
		r5_platform::window_gl_make_current(windows[DisplayServerEnums::MAIN_WINDOW_ID].window);
	}
#endif
}

void DisplayServerR5::release_rendering_thread() {
#if defined(GLES3_ENABLED)
	if (gl_enabled && windows.has(DisplayServerEnums::MAIN_WINDOW_ID)) {
		r5_platform::window_gl_release_current(windows[DisplayServerEnums::MAIN_WINDOW_ID].window);
	}
#endif
}

void DisplayServerR5::swap_buffers() {
#if defined(GLES3_ENABLED)
	if (!gl_enabled || !windows.has(DisplayServerEnums::MAIN_WINDOW_ID)) {
		return;
	}
	r5_platform::window_gl_swap_buffers(windows[DisplayServerEnums::MAIN_WINDOW_ID].window);
	if (gl_vsync) {
		// BGLView cannot swap on the screen's retrace yet (#5509); the
		// frame waits for it here instead.
		r5_platform::window_gl_wait_frame(windows[DisplayServerEnums::MAIN_WINDOW_ID].window, screen_get_refresh_rate(window_get_current_screen()));
	}
#endif
}

Vector<String> DisplayServerR5::get_rendering_drivers_func() {
	Vector<String> drivers;
#ifdef VULKAN_ENABLED
	drivers.push_back("vulkan");
#endif
#ifdef GLES3_ENABLED
	drivers.push_back("opengl3");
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
#if defined(GLES3_ENABLED)
			// As DisplayServerX11: the project may allow OpenGL instead.
			bool fallback_to_opengl3 = GLOBAL_GET("rendering/rendering_device/fallback_to_opengl3");
			if (fallback_to_opengl3 && rendering_driver != "opengl3") {
				WARN_PRINT("Vulkan could not start, switching to OpenGL 3.");
				rendering_driver = "opengl3";
				OS::get_singleton()->set_current_rendering_method("gl_compatibility", OS::RENDERING_SOURCE_FALLBACK);
				OS::get_singleton()->set_current_rendering_driver_name(rendering_driver, OS::RENDERING_SOURCE_FALLBACK);
			} else
#endif
			{
				if (rendering_driver == "vulkan") {
					OS::get_singleton()->alert(
							"Your video card drivers seem not to support the required Vulkan version.\n\n"
							"If possible, consider updating your video card drivers or using the OpenGL 3 driver.",
							"Unable to initialize Vulkan video driver");
				}
				r_error = ERR_CANT_CREATE;
				ERR_FAIL_MSG(vformat("Could not initialize %s.", rendering_driver));
			}
		}
		driver_found = true;
	}
#endif

#if defined(GLES3_ENABLED)
	if (rendering_driver == "opengl3") {
		// The OpenGL context comes with the window (window_gl_create()).
		gl_enabled = true;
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

	Error window_error;
	const DisplayServerEnums::WindowID main_id = _create_window(p_mode, p_vsync_mode, p_flags, Rect2i(position, p_resolution), window_error);
	if (window_error != OK || main_id != DisplayServerEnums::MAIN_WINDOW_ID) {
		r_error = ERR_CANT_CREATE;
		ERR_FAIL_MSG(vformat("Can't create a %s window.", rendering_driver));
	}
	WindowData &main_window = windows[DisplayServerEnums::MAIN_WINDOW_ID];

	r5_platform::window_show(main_window.window);
	main_window.visible = r5_platform::window_is_visible(main_window.window);

#if defined(RD_ENABLED)
	if (rendering_context) {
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

#if defined(GLES3_ENABLED)
	if (gl_enabled) {
		if (!r5_platform::window_gl_create(main_window.window)) {
			r_error = ERR_UNAVAILABLE;
			OS::get_singleton()->alert("OpenGL could not start (no EGL renderer).", "Unable to initialize OpenGL video driver");
			ERR_FAIL_MSG("Could not initialize OpenGL.");
		}
		r5_platform::window_gl_make_current(main_window.window);
		gl_vsync = p_vsync_mode != DisplayServerEnums::VSYNC_DISABLED;
		// Desktop OpenGL, not ES (BGLView binds EGL_OPENGL_API).
		RasterizerGLES3::make_current(true);
	}
#endif

	window_set_mode(p_mode);
	screen_set_keep_on(GLOBAL_GET("display/window/energy_saving/keep_screen_on"));

	r_error = OK;
}

void DisplayServerR5::screen_set_keep_on(bool p_enable) {
	if (p_enable == (keep_on_hold != nullptr)) {
		return;
	}
	if (p_enable) {
		// The line Settings > Power shows beside the program.
		String reason = GLOBAL_GET("application/config/name");
		if (reason.is_empty()) {
			reason = "Godot";
		}
		keep_on_hold = r5_platform_hold_screen_on(reason.utf8().get_data());
	} else {
		r5_platform_release_screen_on(keep_on_hold);
		keep_on_hold = nullptr;
	}
}

bool DisplayServerR5::screen_is_kept_on() const {
	return keep_on_hold != nullptr;
}

DisplayServerR5::~DisplayServerR5() {
	r5_platform_release_screen_on(keep_on_hold);
	keep_on_hold = nullptr;

	if (native_menu) {
		memdelete(native_menu);
		native_menu = nullptr;
	}

	// Vulkan lets go of every BView before its BWindow closes.
	for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
		AccessibilityServer::get_singleton()->window_destroy(E.key);
#if defined(RD_ENABLED)
		if (rendering_device) {
			rendering_device->screen_free(E.key);
		}
		if (rendering_context) {
			rendering_context->window_destroy(E.key);
		}
#endif
	}
#if defined(RD_ENABLED)
	if (rendering_device) {
		memdelete(rendering_device);
		rendering_device = nullptr;
	}
	if (rendering_context) {
		memdelete(rendering_context);
		rendering_context = nullptr;
	}
#endif

#if defined(GLES3_ENABLED)
	if (gl_enabled && windows.has(DisplayServerEnums::MAIN_WINDOW_ID)) {
		r5_platform::window_gl_destroy(windows[DisplayServerEnums::MAIN_WINDOW_ID].window);
	}
#endif
	// The children before their parents, so a child leaves its parent's
	// subset first. A transient child is always made after its parent, and
	// the HashMap keeps insertion order, so newest first does that.
	Vector<DisplayServerEnums::WindowID> sub_windows;
	for (const KeyValue<DisplayServerEnums::WindowID, WindowData> &E : windows) {
		if (E.key != DisplayServerEnums::MAIN_WINDOW_ID) {
			sub_windows.push_back(E.key);
		}
	}
	for (int i = sub_windows.size() - 1; i >= 0; i--) {
		r5_platform::window_destroy(windows[sub_windows[i]].window);
	}
	if (windows.has(DisplayServerEnums::MAIN_WINDOW_ID)) {
		r5_platform::window_destroy(windows[DisplayServerEnums::MAIN_WINDOW_ID].window);
	}
	windows.clear();
	r5_platform::app_stop();
}
