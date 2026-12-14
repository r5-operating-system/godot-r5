/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "r5_input.h"

#include <app/Clipboard.h>
#include <app/Message.h>
#include <game/WindowScreen.h>
#include <interface/InterfaceDefs.h>
#include <support/Autolock.h>
#include <support/Locker.h>

#include <stdlib.h>
#include <string.h>

namespace r5_platform {

static BLocker sKeymapLock("godot keymap");
static key_map *sKeymap = nullptr;
static char *sKeymapChars = nullptr;

void keymap_load() {
	key_map *map = nullptr;
	char *chars = nullptr;
	get_key_map(&map, &chars);
	BAutolock lock(sKeymapLock);
	free(sKeymap);
	free(sKeymapChars);
	sKeymap = map;
	sKeymapChars = chars;
}

void keymap_free() {
	BAutolock lock(sKeymapLock);
	free(sKeymap);
	free(sKeymapChars);
	sKeymap = nullptr;
	sKeymapChars = nullptr;
}

// What the key with this raw code is on the keyboard, for a modifier: the
// codes of Haiku's keyboard drivers (key_mapping_r5.cpp has the same).
static uint32_t _physical_of_code(uint32_t p_code) {
	switch (p_code) {
		case 0x4b: // left Shift
		case 0x56: // right Shift
			return MODIFIER_SHIFT;
		case 0x5c: // left Ctrl
		case 0x60: // right Ctrl
			return MODIFIER_CTRL;
		case 0x5d: // left Alt
		case 0x5f: // right Alt
			return MODIFIER_ALT;
		case 0x66: // left Windows key
		case 0x67: // right Windows key
			return MODIFIER_META;
		default:
			return 0;
	}
}

uint32_t keymap_physical_modifiers(uint32_t p_haiku_modifiers) {
	// Each Haiku modifier, its key in the keymap, and what to report when
	// that key is not one of the usual modifier keys (Caps Lock made into
	// Control, for example): Haiku's role for it.
	struct Side {
		uint32_t bit;
		uint32 key_map::*key;
		uint32_t role;
	};
	static const Side kSides[] = {
		{ B_LEFT_SHIFT_KEY, &key_map::left_shift_key, MODIFIER_SHIFT },
		{ B_RIGHT_SHIFT_KEY, &key_map::right_shift_key, MODIFIER_SHIFT },
		{ B_LEFT_CONTROL_KEY, &key_map::left_control_key, MODIFIER_CTRL },
		{ B_RIGHT_CONTROL_KEY, &key_map::right_control_key, MODIFIER_CTRL },
		{ B_LEFT_COMMAND_KEY, &key_map::left_command_key, MODIFIER_ALT },
		{ B_RIGHT_COMMAND_KEY, &key_map::right_command_key, MODIFIER_ALT },
		{ B_LEFT_OPTION_KEY, &key_map::left_option_key, MODIFIER_META },
		{ B_RIGHT_OPTION_KEY, &key_map::right_option_key, MODIFIER_META },
	};

	BAutolock lock(sKeymapLock);
	uint32_t result = 0;
	for (const Side &side : kSides) {
		if ((p_haiku_modifiers & side.bit) == 0) {
			continue;
		}
		uint32_t physical = sKeymap ? _physical_of_code(sKeymap->*side.key) : 0;
		result |= physical ? physical : side.role;
	}
	return result;
}

std::string keymap_normal_char(uint32_t p_code) {
	BAutolock lock(sKeymapLock);
	if (sKeymap == nullptr || sKeymapChars == nullptr || p_code >= 128) {
		return std::string();
	}
	// The keymap's characters: a length byte, then that many UTF-8 bytes
	// (the Be Book, get_key_map()).
	const int32 offset = sKeymap->normal_map[p_code];
	if (offset < 0) {
		return std::string();
	}
	const uint8 length = (uint8)sKeymapChars[offset];
	if (length == 0) {
		return std::string();
	}
	return std::string(sKeymapChars + offset + 1, length);
}

void clipboard_set_text(const std::string &p_text) {
	if (be_clipboard == nullptr || !be_clipboard->Lock()) {
		return;
	}
	be_clipboard->Clear();
	BMessage *data = be_clipboard->Data();
	if (data != nullptr) {
		data->AddData("text/plain", B_MIME_TYPE, p_text.data(), p_text.size());
		be_clipboard->Commit();
	}
	be_clipboard->Unlock();
}

std::string clipboard_get_text() {
	std::string text;
	if (be_clipboard == nullptr || !be_clipboard->Lock()) {
		return text;
	}
	BMessage *data = be_clipboard->Data();
	const void *bytes = nullptr;
	ssize_t size = 0;
	if (data != nullptr && data->FindData("text/plain", B_MIME_TYPE, &bytes, &size) == B_OK && size > 0) {
		text.assign(static_cast<const char *>(bytes), size);
		// Some programs put the closing zero on the clipboard as well.
		while (!text.empty() && text.back() == '\0') {
			text.pop_back();
		}
	}
	be_clipboard->Unlock();
	return text;
}

bool clipboard_has_text() {
	if (be_clipboard == nullptr || !be_clipboard->Lock()) {
		return false;
	}
	BMessage *data = be_clipboard->Data();
	bool has = data != nullptr && data->HasData("text/plain", B_MIME_TYPE);
	be_clipboard->Unlock();
	return has;
}

bool mouse_screen_position(float &r_x, float &r_y, uint32_t &r_buttons) {
	BPoint where;
	uint32 buttons = 0;
	if (get_mouse(&where, &buttons) != B_OK) {
		return false;
	}
	r_x = where.x;
	r_y = where.y;
	r_buttons = buttons;
	return true;
}

void mouse_warp_screen(int32_t p_x, int32_t p_y) {
	set_mouse_position(p_x, p_y);
}

} // namespace r5_platform
