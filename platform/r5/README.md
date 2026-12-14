<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright 2026 R5 Operating System Contributors -->

# R5 Operating System platform

The platform port of Godot for [R5 Operating System](https://github.com/r5-operating-system/r5os), a Haiku-based system. The design, the steps and the licence report are in `docs/design/GODOT.md` of the r5os repository. Branch `r5-4.8` is Godot `4.8-stable` plus this folder and the small changes listed below.

## Status

Step G0: Godot runs headless (`--headless`): GDScript, files, threads, sockets and Jolt physics, with the Dummy audio driver.

Step G1: one window, drawn with Vulkan. Input (keyboard, mouse, gamepads) comes in step G2 and sound in G3.

## Build

From a Linux host with a Haiku x86_64 cross toolchain and R5's libraries (r5os: `scripts/build-godot.sh` does this):

```sh
scons platform=r5 target=template_debug arch=x86_64 \
	r5_cross_tools=<haiku>/generated.x86_64/cross-tools-x86_64 \
	r5_lib_path=<folder with libr5storage.so> \
	r5_include_path=<r5os>/distro/storage \
	disable_path_overrides=no module_raycast_enabled=no
```

The build needs R5's `vulkan_r5.h` in `thirdparty/vulkan/include/vulkan/` next to `vulkan_core.h` (`scripts/build-godot.sh` copies it from r5os `distro/vulkan/include/vulkan/`). It is not committed here because R5 owns it.

`module_raycast_enabled=no`: Embree does not know Haiku yet (it sets its `__UNIX__` paths only for Linux, FreeBSD, Cygwin and macOS, `thirdparty/embree/common/sys/platform.h`). Without it occlusion culling is not available.

## The window

`DisplayServerR5` (`display_server_r5.h`) has one window; Godot draws its own sub-windows inside it, as on Android. The Haiku side is in `r5_window.cpp`, the only file here besides `r5_system.cpp` that includes Be headers:

- The `BApplication` runs on a thread of its own, as in SDL's Haiku backend. Each `BWindow` runs on its own thread too. Neither calls into Godot: the window's hooks (`FrameMoved`, `FrameResized`, `WindowActivated`, `Minimize`, `Zoom`, `WorkspaceActivated`, `WorkspacesChanged`, `QuitRequested`) queue an event, and `process_events()` takes the events on Godot's main thread.
- The close button and Quit from the Deskbar are a close request; the game decides.
- Full screen is Haiku MediaPlayer's way (`MainWin::_ToggleFullscreen()`): the window's content area covers `BScreen::Frame()`, with the tab and border outside the screen. The screen's resolution never changes, also not for exclusive full screen. Maximised is Haiku's zoom (`BWindow::Zoom()`), which keeps clear of the Deskbar.
- Screens, their refresh rate and their DPI come from `BScreen` (`GetMode()`, `GetMonitorInfo()`).
- While the window is minimised or on another workspace, `window_can_draw()` is false and Godot does not draw.

`RenderingContextDriverVulkanR5` makes the surface with `vkCreateViewSurfaceRFIVE()` on the window's `BView`, looked up with `vkGetInstanceProcAddr()` as R5's VulkanTeapot does. Vulkan itself is R5's loader, `libvulkan.so.1`, which Godot's volk opens.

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
