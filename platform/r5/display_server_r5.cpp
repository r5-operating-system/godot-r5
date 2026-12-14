/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "display_server_r5.h"

#include "key_mapping_r5.h"
#include "r5_input.h"
#include "r5_window.h"

#include "core/config/project_settings.h"
#include "core/input/input.h"
#include "core/input/input_event.h"
#include "core/io/image.h"
#include "core/os/main_loop.h"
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
	r5_platform::window_set_mouse_mode(main_window.window, r5_platform::MouseMode(wanted));
	if (mouse_mode == DisplayServerEnums::MOUSE_MODE_CAPTURED) {
		// The window keeps the pointer at the view's centre.
		const Point2 centre = Point2(Math::floor((main_window.rect.size.width - 1) / 2.0), Math::floor((main_window.rect.size.height - 1) / 2.0));
		last_mouse_pos = centre;
		last_mouse_pos_valid = true;
		Input::get_singleton()->set_mouse_position(centre);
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
	r5_platform::window_warp_mouse(main_window.window, p_position.x, p_position.y);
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
	r5_platform::window_set_cursor_shape(main_window.window, int(p_shape));
}

DisplayServerEnums::CursorShape DisplayServerR5::cursor_get_shape() const {
	return cursor_shape;
}

void DisplayServerR5::cursor_set_custom_image(const Ref<Resource> &p_cursor, DisplayServerEnums::CursorShape p_shape, const Vector2 &p_hotspot) {
	ERR_FAIL_INDEX(p_shape, DisplayServerEnums::CURSOR_MAX);
	CustomCursor &custom = custom_cursors[p_shape];
	if (p_cursor.is_null()) {
		custom = CustomCursor();
		r5_platform::window_set_custom_cursor(main_window.window, int(p_shape), nullptr, 0, 0, 0, 0);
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
	r5_platform::window_set_custom_cursor(main_window.window, int(p_shape), rgba.ptr(), width, height, int(p_hotspot.x), int(p_hotspot.y));
	custom.resource = p_cursor;
	custom.hotspot = p_hotspot;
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
	r5_platform::window_set_ime_active(main_window.window, p_active);
	if (!p_active && (!ime_text.is_empty() || ime_selection != Vector2i())) {
		ime_text = String();
		ime_selection = Vector2i();
		OS::get_singleton()->get_main_loop()->notification(MainLoop::NOTIFICATION_OS_IME_UPDATE);
	}
}

void DisplayServerR5::window_set_ime_position(const Point2i &p_pos, DisplayServerEnums::WindowID p_window) {
	r5_platform::window_set_ime_position(main_window.window, p_pos.x, p_pos.y);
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
void DisplayServerR5::_key_event(const r5_platform::WindowEvent &p_event) {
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
	k->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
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

void DisplayServerR5::_mouse_button_event(const r5_platform::WindowEvent &p_event) {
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
		mb->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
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

void DisplayServerR5::_mouse_motion_event(const r5_platform::WindowEvent &p_event) {
	last_button_state = _button_mask(p_event.buttons);
	const Point2 position(p_event.fx, p_event.fy);
	Point2 relative;
	if (mouse_mode == DisplayServerEnums::MOUSE_MODE_CAPTURED) {
		relative = Point2(p_event.dx, p_event.dy);
	} else {
		if (!last_mouse_pos_valid) {
			last_mouse_pos = position;
			last_mouse_pos_valid = true;
		}
		relative = position - last_mouse_pos;
	}
	last_mouse_pos = position;

	Ref<InputEventMouseMotion> mm;
	mm.instantiate();
	mm->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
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
void DisplayServerR5::_mouse_wheel_event(const r5_platform::WindowEvent &p_event) {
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
			mb->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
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
void DisplayServerR5::_ime_commit(const String &p_text) {
	for (int i = 0; i < p_text.length(); i++) {
		Ref<InputEventKey> k;
		k.instantiate();
		k->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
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
	// The editor rescans its files when it comes back (EditorNode,
	// NOTIFICATION_APPLICATION_FOCUS_IN); a game may pause. Once per change,
	// as WM_ACTIVATEAPP in DisplayServerWindows.
	bool app_active;
	while (r5_platform::app_pop_activation(app_active)) {
		if (app_active == app_focused) {
			continue;
		}
		app_focused = app_active;
		if (OS::get_singleton()->get_main_loop()) {
			OS::get_singleton()->get_main_loop()->notification(app_focused ? MainLoop::NOTIFICATION_APPLICATION_FOCUS_IN : MainLoop::NOTIFICATION_APPLICATION_FOCUS_OUT);
		}
	}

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
				// Keys and buttons held when another window took over
				// would never be let go (DisplayServerX11, FocusOut).
				Input::get_singleton()->release_pressed_events();
				last_button_state = MouseButtonMask::NONE;
				_send_window_event(DisplayServerEnums::WINDOW_EVENT_FOCUS_OUT);
			} break;
			case r5_platform::WINDOW_EVENT_KEY: {
				_key_event(event);
			} break;
			case r5_platform::WINDOW_EVENT_MOUSE_MOTION: {
				_mouse_motion_event(event);
			} break;
			case r5_platform::WINDOW_EVENT_MOUSE_BUTTON: {
				_mouse_button_event(event);
			} break;
			case r5_platform::WINDOW_EVENT_MOUSE_WHEEL: {
				_mouse_wheel_event(event);
			} break;
			case r5_platform::WINDOW_EVENT_MOUSE_ENTER: {
				_send_window_event(DisplayServerEnums::WINDOW_EVENT_MOUSE_ENTER);
			} break;
			case r5_platform::WINDOW_EVENT_MOUSE_EXIT: {
				_send_window_event(DisplayServerEnums::WINDOW_EVENT_MOUSE_EXIT);
			} break;
			case r5_platform::WINDOW_EVENT_IME_UPDATE: {
				const String text = String::utf8(event.text.data(), event.text.size());
				const Vector2i selection(event.selection_start, event.selection_length);
				if (text != ime_text || selection != ime_selection) {
					ime_text = text;
					ime_selection = selection;
					OS::get_singleton()->get_main_loop()->notification(MainLoop::NOTIFICATION_OS_IME_UPDATE);
				}
			} break;
			case r5_platform::WINDOW_EVENT_IME_COMMIT: {
				_ime_commit(String::utf8(event.text.data(), event.text.size()));
			} break;
			case r5_platform::WINDOW_EVENT_CLOSE_REQUEST: {
				_send_window_event(DisplayServerEnums::WINDOW_EVENT_CLOSE_REQUEST);
			} break;
			case r5_platform::WINDOW_EVENT_DROP_FILES: {
				if (!main_window.drop_files_callback.is_valid()) {
					break;
				}
				Vector<String> files;
				for (const std::string &file : event.files) {
					files.push_back(String::utf8(file.data(), file.size()));
				}
				// As DisplayServerX11 calls it.
				Variant v_files = files;
				const Variant *v_args[1] = { &v_files };
				Variant ret;
				Callable::CallError ce;
				main_window.drop_files_callback.callp((const Variant **)&v_args, 1, ret, ce);
				if (ce.error != Callable::CallError::CALL_OK) {
					ERR_PRINT(vformat("Failed to execute drop files callback: %s.", Variant::get_callable_error_text(main_window.drop_files_callback, v_args, 1, ce)));
				}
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

void DisplayServerR5::gl_window_make_current(DisplayServerEnums::WindowID p_window_id) {
#if defined(GLES3_ENABLED)
	if (gl_enabled && main_window.window) {
		r5_platform::window_gl_make_current(main_window.window);
	}
#endif
}

void DisplayServerR5::release_rendering_thread() {
#if defined(GLES3_ENABLED)
	if (gl_enabled && main_window.window) {
		r5_platform::window_gl_release_current(main_window.window);
	}
#endif
}

void DisplayServerR5::swap_buffers() {
#if defined(GLES3_ENABLED)
	if (!gl_enabled || !main_window.window) {
		return;
	}
	r5_platform::window_gl_swap_buffers(main_window.window);
	if (gl_vsync) {
		// BGLView cannot swap on the screen's retrace yet (#5509); the
		// frame waits for it here instead.
		r5_platform::window_gl_wait_frame(main_window.window, screen_get_refresh_rate(window_get_current_screen()));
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

#if defined(GLES3_ENABLED)
	if (gl_enabled && main_window.window) {
		r5_platform::window_gl_destroy(main_window.window);
	}
#endif
	if (main_window.window) {
		r5_platform::window_destroy(main_window.window);
		main_window.window = nullptr;
	}
	r5_platform::app_stop();
}
