/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "key_mapping_r5.h"

// The codes are those of Haiku's keyboard drivers: the HID table in
// src/add-ons/kernel/drivers/input/hid_shared/KeyboardProtocolHandler.cpp
// and the constants of <InterfaceDefs.h> (B_F1_KEY, B_PRINT_KEY,
// B_CAPS_LOCK_KEY, B_NUMPAD_EQUAL_KEY, ...). SDL's Haiku table
// (src/video/haiku/SDL_bkeyboard.cc) has the same places.
struct R5Key {
	uint32_t code;
	Key key;
	KeyLocation location;
};

static const R5Key kKeys[] = {
	{ 0x01, Key::ESCAPE, KeyLocation::UNSPECIFIED },
	{ 0x02, Key::F1, KeyLocation::UNSPECIFIED },
	{ 0x03, Key::F2, KeyLocation::UNSPECIFIED },
	{ 0x04, Key::F3, KeyLocation::UNSPECIFIED },
	{ 0x05, Key::F4, KeyLocation::UNSPECIFIED },
	{ 0x06, Key::F5, KeyLocation::UNSPECIFIED },
	{ 0x07, Key::F6, KeyLocation::UNSPECIFIED },
	{ 0x08, Key::F7, KeyLocation::UNSPECIFIED },
	{ 0x09, Key::F8, KeyLocation::UNSPECIFIED },
	{ 0x0a, Key::F9, KeyLocation::UNSPECIFIED },
	{ 0x0b, Key::F10, KeyLocation::UNSPECIFIED },
	{ 0x0c, Key::F11, KeyLocation::UNSPECIFIED },
	{ 0x0d, Key::F12, KeyLocation::UNSPECIFIED },
	{ 0x0e, Key::PRINT, KeyLocation::UNSPECIFIED },
	{ 0x0f, Key::SCROLLLOCK, KeyLocation::UNSPECIFIED },
	{ 0x10, Key::PAUSE, KeyLocation::UNSPECIFIED },
	{ 0x11, Key::QUOTELEFT, KeyLocation::UNSPECIFIED },
	{ 0x12, Key::KEY_1, KeyLocation::UNSPECIFIED },
	{ 0x13, Key::KEY_2, KeyLocation::UNSPECIFIED },
	{ 0x14, Key::KEY_3, KeyLocation::UNSPECIFIED },
	{ 0x15, Key::KEY_4, KeyLocation::UNSPECIFIED },
	{ 0x16, Key::KEY_5, KeyLocation::UNSPECIFIED },
	{ 0x17, Key::KEY_6, KeyLocation::UNSPECIFIED },
	{ 0x18, Key::KEY_7, KeyLocation::UNSPECIFIED },
	{ 0x19, Key::KEY_8, KeyLocation::UNSPECIFIED },
	{ 0x1a, Key::KEY_9, KeyLocation::UNSPECIFIED },
	{ 0x1b, Key::KEY_0, KeyLocation::UNSPECIFIED },
	{ 0x1c, Key::MINUS, KeyLocation::UNSPECIFIED },
	{ 0x1d, Key::EQUAL, KeyLocation::UNSPECIFIED },
	{ 0x1e, Key::BACKSPACE, KeyLocation::UNSPECIFIED },
	{ 0x1f, Key::INSERT, KeyLocation::UNSPECIFIED },
	{ 0x20, Key::HOME, KeyLocation::UNSPECIFIED },
	{ 0x21, Key::PAGEUP, KeyLocation::UNSPECIFIED },
	{ 0x22, Key::NUMLOCK, KeyLocation::UNSPECIFIED },
	{ 0x23, Key::KP_DIVIDE, KeyLocation::UNSPECIFIED },
	{ 0x24, Key::KP_MULTIPLY, KeyLocation::UNSPECIFIED },
	{ 0x25, Key::KP_SUBTRACT, KeyLocation::UNSPECIFIED },
	{ 0x26, Key::TAB, KeyLocation::UNSPECIFIED },
	{ 0x27, Key::Q, KeyLocation::UNSPECIFIED },
	{ 0x28, Key::W, KeyLocation::UNSPECIFIED },
	{ 0x29, Key::E, KeyLocation::UNSPECIFIED },
	{ 0x2a, Key::R, KeyLocation::UNSPECIFIED },
	{ 0x2b, Key::T, KeyLocation::UNSPECIFIED },
	{ 0x2c, Key::Y, KeyLocation::UNSPECIFIED },
	{ 0x2d, Key::U, KeyLocation::UNSPECIFIED },
	{ 0x2e, Key::I, KeyLocation::UNSPECIFIED },
	{ 0x2f, Key::O, KeyLocation::UNSPECIFIED },
	{ 0x30, Key::P, KeyLocation::UNSPECIFIED },
	{ 0x31, Key::BRACKETLEFT, KeyLocation::UNSPECIFIED },
	{ 0x32, Key::BRACKETRIGHT, KeyLocation::UNSPECIFIED },
	{ 0x33, Key::BACKSLASH, KeyLocation::UNSPECIFIED },
	{ 0x34, Key::KEY_DELETE, KeyLocation::UNSPECIFIED },
	{ 0x35, Key::END, KeyLocation::UNSPECIFIED },
	{ 0x36, Key::PAGEDOWN, KeyLocation::UNSPECIFIED },
	{ 0x37, Key::KP_7, KeyLocation::UNSPECIFIED },
	{ 0x38, Key::KP_8, KeyLocation::UNSPECIFIED },
	{ 0x39, Key::KP_9, KeyLocation::UNSPECIFIED },
	{ 0x3a, Key::KP_ADD, KeyLocation::UNSPECIFIED },
	{ 0x3b, Key::CAPSLOCK, KeyLocation::UNSPECIFIED },
	{ 0x3c, Key::A, KeyLocation::UNSPECIFIED },
	{ 0x3d, Key::S, KeyLocation::UNSPECIFIED },
	{ 0x3e, Key::D, KeyLocation::UNSPECIFIED },
	{ 0x3f, Key::F, KeyLocation::UNSPECIFIED },
	{ 0x40, Key::G, KeyLocation::UNSPECIFIED },
	{ 0x41, Key::H, KeyLocation::UNSPECIFIED },
	{ 0x42, Key::J, KeyLocation::UNSPECIFIED },
	{ 0x43, Key::K, KeyLocation::UNSPECIFIED },
	{ 0x44, Key::L, KeyLocation::UNSPECIFIED },
	{ 0x45, Key::SEMICOLON, KeyLocation::UNSPECIFIED },
	{ 0x46, Key::APOSTROPHE, KeyLocation::UNSPECIFIED },
	{ 0x47, Key::ENTER, KeyLocation::UNSPECIFIED },
	{ 0x48, Key::KP_4, KeyLocation::UNSPECIFIED },
	{ 0x49, Key::KP_5, KeyLocation::UNSPECIFIED },
	{ 0x4a, Key::KP_6, KeyLocation::UNSPECIFIED },
	{ 0x4b, Key::SHIFT, KeyLocation::LEFT },
	{ 0x4c, Key::Z, KeyLocation::UNSPECIFIED },
	{ 0x4d, Key::X, KeyLocation::UNSPECIFIED },
	{ 0x4e, Key::C, KeyLocation::UNSPECIFIED },
	{ 0x4f, Key::V, KeyLocation::UNSPECIFIED },
	{ 0x50, Key::B, KeyLocation::UNSPECIFIED },
	{ 0x51, Key::N, KeyLocation::UNSPECIFIED },
	{ 0x52, Key::M, KeyLocation::UNSPECIFIED },
	{ 0x53, Key::COMMA, KeyLocation::UNSPECIFIED },
	{ 0x54, Key::PERIOD, KeyLocation::UNSPECIFIED },
	{ 0x55, Key::SLASH, KeyLocation::UNSPECIFIED },
	{ 0x56, Key::SHIFT, KeyLocation::RIGHT },
	{ 0x57, Key::UP, KeyLocation::UNSPECIFIED },
	{ 0x58, Key::KP_1, KeyLocation::UNSPECIFIED },
	{ 0x59, Key::KP_2, KeyLocation::UNSPECIFIED },
	{ 0x5a, Key::KP_3, KeyLocation::UNSPECIFIED },
	{ 0x5b, Key::KP_ENTER, KeyLocation::UNSPECIFIED },
	{ 0x5c, Key::CTRL, KeyLocation::LEFT },
	{ 0x5d, Key::ALT, KeyLocation::LEFT }, // Haiku's left Command key
	{ 0x5e, Key::SPACE, KeyLocation::UNSPECIFIED },
	{ 0x5f, Key::ALT, KeyLocation::RIGHT }, // the right Command key (AltGr)
	{ 0x60, Key::CTRL, KeyLocation::RIGHT },
	{ 0x61, Key::LEFT, KeyLocation::UNSPECIFIED },
	{ 0x62, Key::DOWN, KeyLocation::UNSPECIFIED },
	{ 0x63, Key::RIGHT, KeyLocation::UNSPECIFIED },
	{ 0x64, Key::KP_0, KeyLocation::UNSPECIFIED },
	{ 0x65, Key::KP_PERIOD, KeyLocation::UNSPECIFIED },
	{ 0x66, Key::META, KeyLocation::LEFT }, // Haiku's left Option key
	{ 0x67, Key::META, KeyLocation::RIGHT },
	{ 0x68, Key::MENU, KeyLocation::UNSPECIFIED }, // KEY_Menu
	// The extra key of a 105-key keyboard, left of Z: X11 calls the same
	// key (KEY_102ND) Key::SECTION.
	{ 0x69, Key::SECTION, KeyLocation::UNSPECIFIED },
	// B_NUMPAD_EQUAL_KEY. A Japanese keyboard's Yen key has the same code;
	// X11 maps KP_Equal to Key::EQUAL.
	{ 0x6a, Key::EQUAL, KeyLocation::UNSPECIFIED },
	// The keypad separator of a Brazilian ABNT2 keyboard; X11 maps
	// KP_Separator to Key::COMMA.
	{ 0x70, Key::COMMA, KeyLocation::UNSPECIFIED },
	// 0x6b (Ro), 0x6c (Muhenkan), 0x6d (Henkan), 0x6e (Katakana/Hiragana),
	// 0xf0 and 0xf1 (Hangul): Godot has no key for them (X11 leaves them out
	// too); their characters still come as text.
};

static const R5Key *_find(uint32_t p_code) {
	for (const R5Key &key : kKeys) {
		if (key.code == p_code) {
			return &key;
		}
	}
	return nullptr;
}

Key KeyMappingR5::get_physical_key(uint32_t p_code) {
	const R5Key *key = _find(p_code);
	return key ? key->key : Key::NONE;
}

KeyLocation KeyMappingR5::get_location(uint32_t p_code) {
	const R5Key *key = _find(p_code);
	return key ? key->location : KeyLocation::UNSPECIFIED;
}

uint32_t KeyMappingR5::get_code(Key p_physical) {
	for (const R5Key &key : kKeys) {
		if (key.key == p_physical) {
			return key.code;
		}
	}
	return 0;
}
