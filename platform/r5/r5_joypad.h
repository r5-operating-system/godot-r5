/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include <cstdint>
#include <string>

// The Haiku side of JoypadR5: game controllers through R5's Game Kit
// (BGameController in libr5game, docs/LIBR5.md "Game controllers"). Only
// plain types cross this header (as r5_window.h).

namespace r5_platform {

// BGameController's standard layout has SDL's order, which is also
// Godot's (JoyButton, JoyAxis).
static const int kGamepadButtons = 21; // B_CONTROLLER_BUTTON_COUNT
static const int kGamepadAxes = 6; // B_CONTROLLER_AXIS_COUNT
// For a controller without a mapping, the raw values Godot can take.
static const int kRawAxesMax = 10; // JoyAxis::MAX
static const int kRawButtonsMax = 128; // JoyButton::MAX

struct GamepadInfo {
	std::string name; // the product name
	uint16_t vendor = 0;
	uint16_t product = 0;
	// 0x03 USB, 0x05 Bluetooth, 0 other: the bus as SDL's GUIDs number it.
	uint16_t bus = 0;
	bool mapped = false; // the standard layout below is filled
	bool rumble = false;
	bool motion = false;
};

struct GamepadState {
	// Mapped: bit i is button i of the standard layout; sticks -32768 to
	// 32767 (left and up negative), triggers 0 to 32767.
	uint32_t buttons = 0;
	int16_t axes[kGamepadAxes] = {};
	// Not mapped: what the controller reports, in the driver's order.
	int32_t raw_axis_count = 0;
	int16_t raw_axes[kRawAxesMax] = {};
	int32_t raw_button_count = 0;
	bool raw_buttons[kRawButtonsMax] = {};
	// The first hat: 0 centred, 1 up, 3 right, 5 down, 7 left, the even
	// numbers in between.
	uint8_t hat = 0;
	// The newest motion sample (acceleration in g, rotation in degrees per
	// second), when motion is on.
	bool has_motion = false;
	float acceleration[3] = {};
	float rotation[3] = {};
};

class Gamepad;

// Starts watching /dev/joystick (BGameController::StartWatching()).
bool gamepads_start();
void gamepads_stop();
// The controllers there now, by the device name Open() takes.
int gamepads_count();
std::string gamepads_device(int p_index);
// A controller that came (r_added true) or went since the last call. False
// when nothing changed.
bool gamepads_pop_change(std::string &r_device, bool &r_added);

Gamepad *gamepad_open(const std::string &p_device);
void gamepad_close(Gamepad *p_gamepad);
const std::string &gamepad_device(Gamepad *p_gamepad);
void gamepad_info(Gamepad *p_gamepad, GamepadInfo &r_info);
// Reads the controller once (BGameController::Update()). False when it is
// gone.
bool gamepad_update(Gamepad *p_gamepad, GamepadState &r_state);
// strong: the heavy motor, weak: the light one, each 0 to 1. p_duration in
// microseconds; 0 until the next call.
void gamepad_rumble(Gamepad *p_gamepad, float p_strong, float p_weak, int64_t p_duration);
void gamepad_set_motion(Gamepad *p_gamepad, bool p_enabled);

} // namespace r5_platform
