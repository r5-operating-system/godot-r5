/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include "core/os/keyboard.h"

#include <cstdint>

// Haiku's raw key codes (the "key" field of B_KEY_DOWN, the place of the key
// on the keyboard, the same for every keymap) and Godot's physical keys. As
// key_mapping_x11.h and key_mapping_windows.h do for their platforms.
class KeyMappingR5 {
	KeyMappingR5() {}

public:
	// Key::NONE for a code Godot has no key for.
	static Key get_physical_key(uint32_t p_code);
	static KeyLocation get_location(uint32_t p_code);
	// The raw code of a physical key; 0 when none.
	static uint32_t get_code(Key p_physical);
};
