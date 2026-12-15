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
	// The active packages: /boot/system/packages and ~/config/packages
	// (step E3's exporter).
	R5_PLATFORM_FOLDER_SYSTEM_PACKAGES,
	R5_PLATFORM_FOLDER_USER_PACKAGES,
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

// Starts a program as execvp() would, without copying this one: with
// load_image(), suspended, then resume_thread(). A name without "/" is
// looked up in PATH as libroot's __look_up_in_path() does (a regular,
// executable file); load_image() then gets that path as argv[0], the other
// arguments as they are. The new team gets this program's environment and
// every descriptor that is not close-on-exec. p_own_group: setpgid() gives it
// a process group of its own before it runs; r_group_error is then the errno
// of a failed setpgid(), else 0. Returns the team id, or a negative Haiku
// error (strerror() reads it).
int32_t r5_platform_spawn(const char *const *p_argv, bool p_own_group, int *r_group_error);

// Bytes of memory from get_system_info(): all, unused, and unused plus
// free swap.
bool r5_platform_memory(uint64_t *r_physical, uint64_t *r_free, uint64_t *r_available);

// Keeps the screen on (no screen saver, no display off) while the hold
// lives: R5's Power Kit, BPowerKit::BPowerHold with B_HOLD_DISPLAY_ON
// (libr5power, <PowerRoster.h>). p_reason is the line Settings > Power
// shows. Returns the hold, or nullptr when the power service is not there
// (Safe mode) or refuses it (too many holds).
void *r5_platform_hold_screen_on(const char *p_reason);
// Ends a hold from r5_platform_hold_screen_on(); nullptr is fine.
void r5_platform_release_screen_on(void *p_hold);
