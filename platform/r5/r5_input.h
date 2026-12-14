/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include <cstdint>
#include <string>

// The Haiku side of keyboard, clipboard and pointer for DisplayServerR5.
// Only plain types cross this header (as r5_window.h).

namespace r5_platform {

// Godot's modifier keys by the key that is down, not by Haiku's role for it
// (owner's choice, 14 Dec 2026): the Ctrl key is Ctrl, the Alt key (Haiku's
// Command by default) is Alt, the Windows key (Haiku's Option) is Meta,
// whatever the Keymap setting makes the shortcut key.
enum PhysicalModifier : uint32_t {
	MODIFIER_SHIFT = 1 << 0,
	MODIFIER_CTRL = 1 << 1,
	MODIFIER_ALT = 1 << 2,
	MODIFIER_META = 1 << 3,
};

// Reads the keymap (get_key_map()). Again after B_KEY_MAP_LOADED.
void keymap_load();
void keymap_free();
// The modifier keys down in a Haiku "modifiers" field, as PhysicalModifier
// bits: the keymap says which key holds each Haiku modifier.
uint32_t keymap_physical_modifiers(uint32_t p_haiku_modifiers);
// The character of a raw key without modifiers (the keymap's normal map),
// in UTF-8; empty when the key has none.
std::string keymap_normal_char(uint32_t p_code);

// be_clipboard, as "text/plain" in UTF-8 (the type Haiku's own programs
// use, BTextView among them).
void clipboard_set_text(const std::string &p_text);
std::string clipboard_get_text();
bool clipboard_has_text();

// The pointer on the screen (get_mouse()) and its buttons as Haiku gives
// them (B_PRIMARY_MOUSE_BUTTON, ...).
bool mouse_screen_position(float &r_x, float &r_y, uint32_t &r_buttons);
// Moves the pointer (set_mouse_position() of the Game Kit). input_server
// refuses it while R5's administrator prompt is open.
void mouse_warp_screen(int32_t p_x, int32_t p_y);

} // namespace r5_platform
