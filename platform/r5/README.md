<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright 2026 R5 Operating System Contributors -->

# R5 Operating System platform

The platform port of Godot for [R5 Operating System](https://github.com/r5-operating-system/r5os), a Haiku-based system. The design, the steps and the licence report are in `docs/design/GODOT.md` of the r5os repository. Branch `r5-4.8` is Godot `4.8-stable` plus this folder and the small changes listed below.

## Status

Step G0: a headless build. Godot starts without a window (the headless display server, the Dummy audio driver), runs GDScript, and uses files, threads, sockets and Jolt physics. The window and Vulkan (`VK_RFIVE_view_surface`) come in step G1.

## Build

From a Linux host with a Haiku x86_64 cross toolchain and R5's libraries (r5os: `scripts/build-godot.sh` does this):

```sh
scons platform=r5 target=template_debug arch=x86_64 \
	r5_cross_tools=<haiku>/generated.x86_64/cross-tools-x86_64 \
	r5_lib_path=<folder with libr5storage.so> \
	r5_include_path=<r5os>/distro/storage \
	disable_path_overrides=no module_raycast_enabled=no
```

`module_raycast_enabled=no`: Embree does not know Haiku yet (it sets its `__UNIX__` paths only for Linux, FreeBSD, Cygwin and macOS, `thirdparty/embree/common/sys/platform.h`). Without it occlusion culling is not available.

## Folders

`DirAccessR5` (`dir_access_r5.h`) is Godot's Unix folder access with Haiku's own `create_directory()` for `make_dir_recursive()`, the way `platform/android` overrides that call. Godot's version calls `mkdir()` for every level from `/` and accepts only `EEXIST` for a level that exists, but Haiku's file systems check write permission on the parent first, so `mkdir("/boot/home/users")` gives `EACCES` to a normal user.

## Changes outside this folder

| File | Change | Why |
|---|---|---|
| `thirdparty/jolt_physics/Jolt/Core/Core.h` | `JPH_PLATFORM_HAIKU` for `__HAIKU__`, and in the list that defines `JPH_BREAKPOINT` | Jolt stops with "Unknown platform" otherwise. Its semaphore falls back to `std::mutex` and `std::condition_variable`. Recorded as `thirdparty/jolt_physics/patches/0002-r5-haiku-platform.patch` |
| `drivers/unix/dir_access_unix.cpp` | Under `R5_ENABLED`, `get_next()` always asks `stat()` whether an entry is a folder | Haiku's `struct dirent` has no `d_type` |
| `thirdparty/libogg/ogg/os_types.h` | The Haiku case uses `int16_t` … `uint64_t` from `stdint.h` | It said `long long`, but on x86_64 Haiku `int64_t` is `long`, and Godot's Theora code passes `int64_t*`. Recorded as `thirdparty/libogg/patches/0001-r5-haiku-stdint-types.patch` |
| `thirdparty/README.md` | Lists both patches | Godot's rule for third-party patches |

## Licence

New files in this folder: MIT, R5 Operating System Contributors. Godot and its third-party code keep their own licences (`LICENSE.txt`, `COPYRIGHT.txt`).
