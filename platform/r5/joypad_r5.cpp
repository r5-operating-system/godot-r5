/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "joypad_r5.h"

#include "core/math/math_funcs.h"
#include "core/string/print_string.h"

// Standard gravity, to turn BGameController's g into SDL's m/s² (Godot's
// joypad drivers pass SDL's units on).
static const float kStandardGravity = 9.80665f;

// A stick from -32768..32767 to -1..1, the way JoypadSDL scales it.
static float _stick(int16_t p_value) {
	return ((p_value + 32768) / 65535.0f - 0.5f) * 2.0f;
}

// A trigger from 0..32767 to 0..1.
static float _trigger(int16_t p_value) {
	return p_value <= 0 ? 0.0f : p_value / 32767.0f;
}

// Haiku's hat value (BJoystick, libr5game: 0 centred, 1 up, then clockwise
// in eighths) as Godot's HatMask (SDL's bits).
static BitField<HatMask> _hat(uint8_t p_value) {
	BitField<HatMask> mask = HatMask::CENTER;
	switch (p_value) {
		case 1:
			mask.set_flag(HatMask::UP);
			break;
		case 2:
			mask.set_flag(HatMask::UP);
			mask.set_flag(HatMask::RIGHT);
			break;
		case 3:
			mask.set_flag(HatMask::RIGHT);
			break;
		case 4:
			mask.set_flag(HatMask::DOWN);
			mask.set_flag(HatMask::RIGHT);
			break;
		case 5:
			mask.set_flag(HatMask::DOWN);
			break;
		case 6:
			mask.set_flag(HatMask::DOWN);
			mask.set_flag(HatMask::LEFT);
			break;
		case 7:
			mask.set_flag(HatMask::LEFT);
			break;
		case 8:
			mask.set_flag(HatMask::UP);
			mask.set_flag(HatMask::LEFT);
			break;
		default:
			break;
	}
	return mask;
}

// SDL's GUID for a controller (bus, vendor and product, little-endian), the
// form Godot's mapping database uses; libr5game reads the same database
// with the same form.
static String _guid(const r5_platform::GamepadInfo &p_info) {
	if (p_info.vendor == 0 && p_info.product == 0) {
		return String();
	}
	return vformat("%02x000000%02x%02x0000%02x%02x000000000000",
			int(p_info.bus),
			int(p_info.vendor & 0xff), int(p_info.vendor >> 8),
			int(p_info.product & 0xff), int(p_info.product >> 8));
}

void JoypadR5::Joypad::set_joy_motion_sensors_enabled(bool p_enable) {
	if (gamepad) {
		r5_platform::gamepad_set_motion(gamepad, p_enable);
	}
}

int JoypadR5::_find(const std::string &p_device) const {
	for (int i = 0; i < Input::JOYPADS_MAX; i++) {
		if (joypads[i].gamepad && r5_platform::gamepad_device(joypads[i].gamepad) == p_device) {
			return i;
		}
	}
	return -1;
}

void JoypadR5::_open(const std::string &p_device) {
	if (_find(p_device) >= 0) {
		return;
	}
	const int id = Input::get_singleton()->get_unused_joy_id();
	if (id < 0) {
		print_error("A new game controller came, but Godot has no room for more.");
		return;
	}
	r5_platform::Gamepad *gamepad = r5_platform::gamepad_open(p_device);
	if (gamepad == nullptr) {
		print_verbose(vformat("R5: could not open the game controller %s.", String::utf8(p_device.c_str())));
		return;
	}
	Joypad &joypad = joypads[id];
	joypad.gamepad = gamepad;
	joypad.info = r5_platform::GamepadInfo();
	r5_platform::gamepad_info(gamepad, joypad.info);
	joypad.state = r5_platform::GamepadState();
	joypad.first = true;
	joypad.vibration_timestamp = 0;

	Dictionary joypad_info;
	joypad_info["mapping_handled"] = joypad.info.mapped;
	joypad_info["raw_name"] = String::utf8(joypad.info.name.c_str());
	joypad_info["vendor_id"] = itos(joypad.info.vendor);
	joypad_info["product_id"] = itos(joypad.info.product);

	String name = String::utf8(joypad.info.name.c_str());
	if (name.is_empty()) {
		name = String::utf8(p_device.c_str());
	}
	Input::get_singleton()->joy_connection_changed(id, true, name, _guid(joypad.info), joypad_info);
	Input::get_singleton()->set_joy_features(id, &joypad);
}

void JoypadR5::_close(int p_id) {
	Joypad &joypad = joypads[p_id];
	if (joypad.gamepad == nullptr) {
		return;
	}
	Input::get_singleton()->joy_connection_changed(p_id, false, "");
	r5_platform::gamepad_close(joypad.gamepad);
	joypad.gamepad = nullptr;
}

void JoypadR5::_send(int p_id, const r5_platform::GamepadState &p_state) {
	Joypad &joypad = joypads[p_id];
	Input *input = Input::get_singleton();
	const r5_platform::GamepadState &old = joypad.state;
	const bool all = joypad.first;

	if (joypad.info.mapped) {
		for (int i = 0; i < r5_platform::kGamepadButtons; i++) {
			const bool down = (p_state.buttons >> i) & 1;
			if (all ? down : down != bool((old.buttons >> i) & 1)) {
				input->joy_button(p_id, JoyButton(i), down);
			}
		}
		for (int i = 0; i < r5_platform::kGamepadAxes; i++) {
			if (!all && p_state.axes[i] == old.axes[i]) {
				continue;
			}
			const bool trigger = i == int(JoyAxis::TRIGGER_LEFT) || i == int(JoyAxis::TRIGGER_RIGHT);
			input->joy_axis(p_id, JoyAxis(i), trigger ? _trigger(p_state.axes[i]) : _stick(p_state.axes[i]));
		}
	} else {
		for (int i = 0; i < p_state.raw_button_count; i++) {
			if (all ? p_state.raw_buttons[i] : p_state.raw_buttons[i] != old.raw_buttons[i]) {
				input->joy_button(p_id, JoyButton(i), p_state.raw_buttons[i]);
			}
		}
		for (int i = 0; i < p_state.raw_axis_count; i++) {
			if (all || p_state.raw_axes[i] != old.raw_axes[i]) {
				input->joy_axis(p_id, JoyAxis(i), _stick(p_state.raw_axes[i]));
			}
		}
		if (all || p_state.hat != old.hat) {
			input->joy_hat(p_id, _hat(p_state.hat));
		}
	}

	if (p_state.has_motion) {
		// As JoypadSDL: acceleration turned round, in m/s²; rotation in
		// radians per second.
		input->joy_motion_sensors(p_id,
				Vector3(-p_state.acceleration[0], -p_state.acceleration[1], -p_state.acceleration[2]) * kStandardGravity,
				Vector3(Math::deg_to_rad(p_state.rotation[0]), Math::deg_to_rad(p_state.rotation[1]), Math::deg_to_rad(p_state.rotation[2])));
	}

	joypad.state = p_state;
	joypad.first = false;
}

Error JoypadR5::initialize() {
	r5_platform::gamepads_start();
	// The controllers that are already there; StartWatching() reports only
	// the ones that come and go after it.
	const int count = r5_platform::gamepads_count();
	for (int i = 0; i < count; i++) {
		_open(r5_platform::gamepads_device(i));
	}
	return OK;
}

void JoypadR5::process_events() {
	std::string device;
	bool added;
	while (r5_platform::gamepads_pop_change(device, added)) {
		if (added) {
			_open(device);
		} else {
			const int id = _find(device);
			if (id >= 0) {
				_close(id);
			}
		}
	}

	Input *input = Input::get_singleton();
	for (int i = 0; i < Input::JOYPADS_MAX; i++) {
		Joypad &joypad = joypads[i];
		if (joypad.gamepad == nullptr) {
			continue;
		}

		if (joypad.info.rumble) {
			// A new request from Input.start_joy_vibration() or
			// stop_joy_vibration(), as JoypadSDL checks it.
			const uint64_t timestamp = input->get_joy_vibration_timestamp(i);
			if (timestamp > joypad.vibration_timestamp) {
				joypad.vibration_timestamp = timestamp;
				const Vector2 strength = input->get_joy_vibration_strength(i);
				const float duration = input->get_joy_vibration_duration(i);
				if (duration >= 0.0f) {
					// x is the weak (fast) motor, y the strong one; 0 s
					// means until the next request, as in BGameController.
					r5_platform::gamepad_rumble(joypad.gamepad, strength.y, strength.x, int64_t(duration * 1000000.0f));
				}
			}
		}

		r5_platform::GamepadState state;
		if (!r5_platform::gamepad_update(joypad.gamepad, state)) {
			// Unplugged before the watcher said so.
			_close(i);
			continue;
		}
		_send(i, state);
	}
}

JoypadR5::~JoypadR5() {
	for (int i = 0; i < Input::JOYPADS_MAX; i++) {
		if (joypads[i].gamepad) {
			r5_platform::gamepad_close(joypads[i].gamepad);
			joypads[i].gamepad = nullptr;
		}
	}
	r5_platform::gamepads_stop();
}
