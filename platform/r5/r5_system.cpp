/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "r5_system.h"

#include <app/AppDefs.h>
#include <app/Message.h>
#include <app/Messenger.h>
#include <app/Roster.h>
#include <kernel/OS.h>
#include <kernel/image.h>
#include <storage/Directory.h>
#include <storage/Entry.h>
#include <storage/FindDirectory.h>
#include <storage/Node.h>
#include <storage/Path.h>
#include <support/String.h>
#include <support/TypeConstants.h>
#include <support/Url.h>

#include <R5Storage.h>

#include <sys/stat.h>

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>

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

// Tracker's signature and the attribute it reads to put a file back
// (Haiku's src/bin/open.cpp and src/bin/trash.cpp, both MIT).
static const char *kTrackerSignature = "application/x-vnd.Be-TRAK";
static const char *kAttrOriginalPath = "_trk/original_path";

int32_t r5_platform_open(const char *p_target) {
	if (p_target == nullptr || p_target[0] == '\0') {
		return B_BAD_VALUE;
	}
	if (p_target[0] == '/') {
		// As open.cpp's open_file(): Tracker opens the entry, or the
		// roster when Tracker does not run.
		BEntry entry(p_target);
		if (entry.InitCheck() != B_OK || !entry.Exists()) {
			return B_ENTRY_NOT_FOUND;
		}
		entry_ref ref;
		status_t status = entry.GetRef(&ref);
		if (status != B_OK) {
			return status;
		}
		BMessenger tracker(kTrackerSignature);
		if (!tracker.IsValid()) {
			status = be_roster->Launch(&ref);
			return status == B_ALREADY_RUNNING ? B_OK : status;
		}
		BMessage message(B_REFS_RECEIVED);
		message.AddRef("refs", &ref);
		return tracker.SendMessage(&message);
	}
	// As open.cpp: BUrl's encode flag does not encode a space, so it is
	// encoded here.
	BString text(p_target);
	text.ReplaceAll(" ", "%20");
	BUrl url(text.String(), true);
	if (!url.IsValid()) {
		return B_BAD_VALUE;
	}
	const status_t status = url.OpenWithPreferredApplication();
	return status == B_ALREADY_RUNNING ? B_OK : status;
}

int32_t r5_platform_move_to_trash(const char *p_path) {
	// As trash.cpp's trash(): the Trash of the entry's own volume (of a
	// link, not of what it points to), a free name in it, the move, then
	// the original place in the attribute.
	entry_ref ref;
	status_t status = get_ref_for_path(p_path, &ref);
	if (status != B_OK) {
		return status;
	}
	BPath original(&ref);
	if ((status = original.InitCheck()) != B_OK) {
		return status;
	}
	char trash_dir[B_PATH_NAME_LENGTH];
	// Made when it is not there yet, as Tracker does.
	status = find_directory(B_TRASH_DIRECTORY, ref.device, true, trash_dir, sizeof(trash_dir));
	if (status != B_OK) {
		return status;
	}
	const size_t trash_length = strlen(trash_dir);
	if (strncmp(original.Path(), trash_dir, trash_length) == 0
			&& (original.Path()[trash_length] == '/' || original.Path()[trash_length] == '\0')) {
		return B_NOT_ALLOWED;
	}
	BDirectory trash(trash_dir);
	if ((status = trash.InitCheck()) != B_OK) {
		return status;
	}
	char target[B_PATH_NAME_LENGTH];
	for (int32 number = 0;; number++) {
		if (number == INT32_MAX) {
			return B_ERROR;
		}
		if (number == 0) {
			snprintf(target, sizeof(target), "%s/%s", trash_dir, ref.name);
		} else {
			snprintf(target, sizeof(target), "%s/%s %" B_PRId32, trash_dir, ref.name, number);
		}
		if (!trash.Contains(target)) {
			break;
		}
	}
	BNode node(&ref);
	if ((status = node.InitCheck()) != B_OK) {
		return status;
	}
	if (rename(original.Path(), target) != 0) {
		return errno;
	}
	const ssize_t written = node.WriteAttr(kAttrOriginalPath, B_STRING_TYPE, 0, original.Path(), strlen(original.Path()) + 1);
	return written < 0 ? (status_t)written : B_OK;
}

const char *r5_platform_status_text(int32_t p_status) {
	return strerror(p_status);
}
