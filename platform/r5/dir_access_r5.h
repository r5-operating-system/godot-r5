/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include "drivers/unix/dir_access_unix.h"

// Godot's Unix folder access, with Haiku's own create_directory() for
// make_dir_recursive(). Godot's version calls mkdir() for every level from
// "/" and accepts only EEXIST for one that exists; Haiku's file systems
// check write permission on the parent first (BFS: bfs_create_dir()), so
// mkdir("/boot/home/users") gives EACCES to a normal user. Haiku's
// create_directory() looks whether each level exists before it creates it.
// Shaped like platform/android's DirAccessJAndroid, which overrides the
// same call.
class DirAccessR5 : public DirAccessUnix {
	GDSOFTCLASS(DirAccessR5, DirAccessUnix);

public:
	virtual Error make_dir_recursive(const String &p_dir) override;
};
