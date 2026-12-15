/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "r5_system.h"

#include <kernel/OS.h>
#include <kernel/image.h>
#include <storage/Directory.h>
#include <storage/FindDirectory.h>
#include <storage/Path.h>

#include <PowerRoster.h>
#include <R5Storage.h>

#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <new>

static bool _copy_path(const char *p_path, char *p_buffer, size_t p_size) {
	if (p_path == nullptr || p_size == 0) {
		return false;
	}
	size_t length = strlen(p_path);
	if (length == 0 || length >= p_size) {
		return false;
	}
	memcpy(p_buffer, p_path, length + 1);
	return true;
}

static bool _find_directory(directory_which p_which, char *p_buffer, size_t p_size) {
	BPath path;
	if (find_directory(p_which, &path) != B_OK) {
		return false;
	}
	return _copy_path(path.Path(), p_buffer, p_size);
}

static bool _find_user_folder(r5_user_folder p_folder, char *p_buffer, size_t p_size) {
	// libr5storage (docs/LIBR5.md, "Storage calls"): the standard folders
	// of the person this program runs as.
	BPath path;
	if (r5_find_user_folder(p_folder, &path) != B_OK) {
		return false;
	}
	return _copy_path(path.Path(), p_buffer, p_size);
}

bool r5_platform_find_folder(R5PlatformFolder p_folder, char *p_buffer, size_t p_size) {
	switch (p_folder) {
		case R5_PLATFORM_FOLDER_SETTINGS:
			return _find_directory(B_USER_SETTINGS_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_DATA:
			return _find_directory(B_USER_DATA_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_CACHE:
			return _find_directory(B_USER_CACHE_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_SYSTEM_DATA:
			return _find_directory(B_SYSTEM_DATA_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_DESKTOP:
			return _find_directory(B_DESKTOP_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_DOCUMENTS:
			return _find_user_folder(R5_USER_DOCUMENTS_FOLDER, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_PICTURES:
			return _find_user_folder(R5_USER_PICTURES_FOLDER, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_VIDEOS:
			return _find_user_folder(R5_USER_VIDEOS_FOLDER, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_DOWNLOADS:
			return _find_user_folder(R5_USER_DOWNLOADS_FOLDER, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_MUSIC:
			return _find_user_folder(R5_USER_MUSIC_FOLDER, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_SYSTEM_FONTS:
			return _find_directory(B_SYSTEM_FONTS_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_SYSTEM_NONPACKAGED_FONTS:
			return _find_directory(B_SYSTEM_NONPACKAGED_FONTS_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_USER_FONTS:
			return _find_directory(B_USER_FONTS_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_USER_NONPACKAGED_FONTS:
			return _find_directory(B_USER_NONPACKAGED_FONTS_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_SYSTEM_BIN:
			return _find_directory(B_SYSTEM_BIN_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_SYSTEM_PACKAGES:
			return _find_directory(B_SYSTEM_PACKAGES_DIRECTORY, p_buffer, p_size);
		case R5_PLATFORM_FOLDER_USER_PACKAGES:
			return _find_directory(B_USER_PACKAGES_DIRECTORY, p_buffer, p_size);
	}
	return false;
}

bool r5_platform_executable_path(char *p_buffer, size_t p_size) {
	image_info info;
	int32 cookie = 0;
	while (get_next_image_info(B_CURRENT_TEAM, &cookie, &info) == B_OK) {
		if (info.type == B_APP_IMAGE) {
			return _copy_path(info.name, p_buffer, p_size);
		}
	}
	return false;
}

bool r5_platform_memory(uint64_t *r_physical, uint64_t *r_free, uint64_t *r_available) {
	system_info info;
	if (get_system_info(&info) != B_OK) {
		return false;
	}
	const uint64_t page = B_PAGE_SIZE;
	*r_physical = info.max_pages * page;
	*r_free = info.used_pages < info.max_pages ? (info.max_pages - info.used_pages) * page : 0;
	*r_available = *r_free + info.free_swap_pages * page;
	return true;
}

R5PlatformCreateResult r5_platform_create_directory(const char *p_path) {
	switch (create_directory(p_path, S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH)) {
		case B_OK:
			return R5_PLATFORM_CREATE_OK;
		case B_NOT_A_DIRECTORY:
			return R5_PLATFORM_CREATE_NOT_A_DIRECTORY;
		default:
			return R5_PLATFORM_CREATE_FAILED;
	}
}

bool r5_platform_default_path(char *p_buffer, size_t p_size) {
	// The order of SetupEnvironment's PATH.
	static const directory_which kUser[] = {
		B_USER_NONPACKAGED_BIN_DIRECTORY,
		B_USER_BIN_DIRECTORY,
		B_USER_APPS_DIRECTORY,
	};
	static const directory_which kSystem[] = {
		B_SYSTEM_NONPACKAGED_BIN_DIRECTORY,
		B_SYSTEM_BIN_DIRECTORY,
		B_SYSTEM_APPS_DIRECTORY,
		B_SYSTEM_PREFERENCES_DIRECTORY,
	};
	if (p_buffer == nullptr || p_size == 0) {
		return false;
	}
	p_buffer[0] = '\0';
	size_t length = 0;
	auto append = [&](directory_which p_which) {
		BPath path;
		if (find_directory(p_which, &path) != B_OK) {
			return;
		}
		const size_t add = strlen(path.Path()) + (length > 0 ? 1 : 0);
		if (length + add + 1 > p_size) {
			return;
		}
		if (length > 0) {
			p_buffer[length++] = ':';
		}
		strcpy(p_buffer + length, path.Path());
		length += strlen(path.Path());
	};
	const char *safemode = getenv("SAFEMODE");
	if (safemode == nullptr || strcmp(safemode, "yes") != 0) {
		for (const directory_which which : kUser) {
			append(which);
		}
	}
	for (const directory_which which : kSystem) {
		append(which);
	}
	return length > 0;
}

// libroot's __look_up_in_path() (src/system/libroot/os/image.cpp), which is
// private: the first regular, executable file of that name in PATH.
static status_t _look_up_in_path(const char *p_file, char *r_path) {
	const char *paths = getenv("PATH");
	if (paths == nullptr) {
		return B_ENTRY_NOT_FOUND;
	}
	const size_t file_length = strlen(p_file);
	const char *end = paths - 1;
	while (end != nullptr) {
		paths = end + 1;
		end = strchr(paths, ':');
		const size_t length = end ? size_t(end - paths) : strlen(paths);
		if (length == 0 || length + 1 + file_length >= B_PATH_NAME_LENGTH) {
			continue;
		}
		char path[B_PATH_NAME_LENGTH];
		memcpy(path, paths, length);
		path[length] = '\0';
		if (path[length - 1] != '/') {
			strcat(path, "/");
		}
		strcat(path, p_file);
		struct stat st;
		if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
			continue;
		}
		if (access(path, X_OK) == 0) {
			strlcpy(r_path, path, B_PATH_NAME_LENGTH);
			return B_OK;
		}
	}
	return B_ENTRY_NOT_FOUND;
}

int32_t r5_platform_spawn(const char *const *p_argv, bool p_own_group, int *r_group_error) {
	*r_group_error = 0;
	if (p_argv == nullptr || p_argv[0] == nullptr) {
		return B_BAD_VALUE;
	}
	char path[B_PATH_NAME_LENGTH];
	if (strchr(p_argv[0], '/') != nullptr) {
		if (strlcpy(path, p_argv[0], sizeof(path)) >= sizeof(path)) {
			return B_NAME_TOO_LONG;
		}
	} else {
		const status_t status = _look_up_in_path(p_argv[0], path);
		if (status != B_OK) {
			return status;
		}
	}

	int32 count = 0;
	while (p_argv[count] != nullptr) {
		count++;
	}
	// load_image() loads argv[0].
	const char **args = new const char *[count + 1];
	args[0] = path;
	for (int32 i = 1; i <= count; i++) {
		args[i] = p_argv[i];
	}
	const thread_id team = load_image(count, args, const_cast<const char **>(environ));
	delete[] args;
	if (team < 0) {
		return team;
	}
	// The team's main thread has the team's id, and waits until resumed.
	if (p_own_group && setpgid(team, team) != 0) {
		*r_group_error = errno;
	}
	const status_t status = resume_thread(team);
	if (status != B_OK) {
		kill_thread(team);
		return status;
	}
	return team;
}

void *r5_platform_hold_screen_on(const char *p_reason) {
	BPowerKit::BPowerHold *hold = new (std::nothrow) BPowerKit::BPowerHold(B_HOLD_DISPLAY_ON, p_reason);
	if (hold == nullptr) {
		return nullptr;
	}
	if (hold->InitCheck() != B_OK) {
		delete hold;
		return nullptr;
	}
	return hold;
}

void r5_platform_release_screen_on(void *p_hold) {
	delete static_cast<BPowerKit::BPowerHold *>(p_hold);
}
