/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "dir_access_r5.h"

#include "r5_system.h"

#include "core/variant/variant.h"

Error DirAccessR5::make_dir_recursive(const String &p_dir) {
	if (p_dir.is_empty()) {
		return OK;
	}

	String path = p_dir;
	if (path.is_relative_path()) {
		path = get_current_dir().path_join(path);
	}
	path = fix_path(path);

	const R5PlatformCreateResult result = r5_platform_create_directory(path.utf8().get_data());
	if (result == R5_PLATFORM_CREATE_OK) {
		return OK;
	}
	if (result == R5_PLATFORM_CREATE_NOT_A_DIRECTORY) {
		ERR_PRINT(vformat("Could not create directory, a file is in the way: '%s'.", path));
		return ERR_ALREADY_EXISTS;
	}
	ERR_PRINT(vformat("Could not create directory: '%s'.", path));
	return ERR_CANT_CREATE;
}
