/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include "r5_joypad.h"

#include "core/input/input.h"

// Game controllers through R5's Game Kit, read once a frame on Godot's main
// thread (as JoypadSDL on Linux, Windows and macOS). A controller with a
// mapping (libr5game reads SDL's controller database and the user's own
// setups from Settings) reports the standard layout, which has Godot's
// order; one without reports its raw axes, buttons and first hat, and
// Godot's own mapping database may know it by its GUID.
class JoypadR5 {
	class Joypad : public Input::JoypadFeatures {
	public:
		r5_platform::Gamepad *gamepad = nullptr;
		r5_platform::GamepadInfo info;
		r5_platform::GamepadState state; // as last sent to Input
		bool first = true; // nothing sent yet
		uint64_t vibration_timestamp = 0;

		virtual bool has_joy_vibration() const override { return info.rumble; }
		virtual bool has_joy_motion_sensors() const override { return info.motion; }
		virtual void set_joy_motion_sensors_enabled(bool p_enable) override;
	};

	Joypad joypads[Input::JOYPADS_MAX];

	int _find(const std::string &p_device) const;
	void _open(const std::string &p_device);
	void _close(int p_id);
	void _send(int p_id, const r5_platform::GamepadState &p_state);

public:
	Error initialize();
	void process_events();

	~JoypadR5();
};
