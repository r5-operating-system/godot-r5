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
	// Haiku's commands (trash, open, ...): /boot/system/bin.
	R5_PLATFORM_FOLDER_SYSTEM_BIN,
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

// The PATH that /system/boot/SetupEnvironment gives a desktop session, from
// find_directory() and without ".": the person's bin and apps folders,
// then the system's (only the system's in safe mode, as there). For a
// program started without PATH, so execvp() finds a bare command name
// (Haiku's execvp() has no default, libroot's __look_up_in_path()).
bool r5_platform_default_path(char *p_buffer, size_t p_size);

// Bytes of memory from get_system_info(): all, unused, and unused plus
// free swap.
bool r5_platform_memory(uint64_t *r_physical, uint64_t *r_free, uint64_t *r_available);
