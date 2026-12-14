/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include <cstddef>
#include <cstdint>

// The calls into Haiku's and R5's own headers live in r5_system.cpp, so
// Godot's sources and the Be headers never meet in one file.

enum R5PlatformFolder {
	R5_PLATFORM_FOLDER_SETTINGS, // ~/config/settings
	R5_PLATFORM_FOLDER_DATA, // ~/config/data
	R5_PLATFORM_FOLDER_CACHE, // ~/config/cache
	R5_PLATFORM_FOLDER_SYSTEM_DATA, // /boot/system/data
	R5_PLATFORM_FOLDER_DESKTOP,
	R5_PLATFORM_FOLDER_DOCUMENTS,
	R5_PLATFORM_FOLDER_PICTURES,
	R5_PLATFORM_FOLDER_VIDEOS,
	R5_PLATFORM_FOLDER_DOWNLOADS,
	R5_PLATFORM_FOLDER_MUSIC,
	// The four font folders app_server reads (step E1).
	R5_PLATFORM_FOLDER_SYSTEM_FONTS,
	R5_PLATFORM_FOLDER_SYSTEM_NONPACKAGED_FONTS,
	R5_PLATFORM_FOLDER_USER_FONTS,
	R5_PLATFORM_FOLDER_USER_NONPACKAGED_FONTS,
};

// The folder's path, UTF-8, into p_buffer. False when the system does not
// know it. Folders that do not exist yet are not made.
bool r5_platform_find_folder(R5PlatformFolder p_folder, char *p_buffer, size_t p_size);

// The path of this program's executable (the team's application image).
bool r5_platform_executable_path(char *p_buffer, size_t p_size);

enum R5PlatformCreateResult {
	R5_PLATFORM_CREATE_OK, // made, or it was there already
	R5_PLATFORM_CREATE_NOT_A_DIRECTORY, // a part of the path is a file
	R5_PLATFORM_CREATE_FAILED,
};

// Haiku's create_directory() (Directory.h): makes p_path and every missing
// folder above it, mode 0775 like Godot's make_dir().
R5PlatformCreateResult r5_platform_create_directory(const char *p_path);

// Opens a file or folder (p_target starts with '/') the way Haiku's `open`
// does: Tracker opens it with its preferred program, a folder in a Tracker
// window. Anything else is a URL, opened with the program for its scheme
// (BUrl::OpenWithPreferredApplication()). A Haiku status, 0 on success.
int32_t r5_platform_open(const char *p_target);

// Moves p_path into the Trash of its volume the way Haiku's `trash` and
// Tracker do: the original place goes into the attribute
// "_trk/original_path", so Tracker can put it back. A Haiku status, 0 on
// success.
int32_t r5_platform_move_to_trash(const char *p_path);

// A Haiku status as text (strerror()).
const char *r5_platform_status_text(int32_t p_status);

// Bytes of memory from get_system_info(): all, unused, and unused plus
// free swap.
bool r5_platform_memory(uint64_t *r_physical, uint64_t *r_free, uint64_t *r_available);
