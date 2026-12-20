<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright 2026 R5 Operating System Contributors -->

# R5 Operating System platform

The platform port of Godot for [R5 Operating System](https://github.com/r5-operating-system/r5os), a Haiku-based system. The design, the steps and the licence report are in `docs/design/GODOT.md` of the r5os repository. Branch `r5-4.8` is Godot `4.8-stable` plus this folder and the small changes listed below.

## Status

Step G0: Godot runs headless (`--headless`): GDScript, files, threads, sockets and Jolt physics, with the Dummy audio driver.

Step G1: one window, drawn with Vulkan.

Step G2: keyboard, mouse, cursor, clipboard, input methods and game controllers.

Step G3: sound and the microphone.

Step G5: the Compatibility renderer (OpenGL).

Step E1: the editor and the project manager with their own windows: each Godot window is a `BWindow`. `shell_open()`, the Trash, the system fonts, light or dark, and Haiku's Terminal for "Open in Terminal". QEMU round 6: E0 and E1 pass; the windows, popups, fonts, theme, Trash and `shell_open()` work, and the project manager and the editor start without errors or warnings.

Step E2: Play runs the project as a second program in its own window, with the debugger; Stop ends it. QEMU round 3: E2 passes.

Step E3: the R5 export preset. The editor, on any system, exports a game as an R5 package (`.hpkg`) or as a program with its `.pck`. Not yet tested in QEMU.

Step E0: the editor builds (`target=editor`) and imports and exports a project headless. Threads get a 1 MiB stack, files dropped from Tracker reach Godot, and Godot hears when the program becomes the active one.

## Build

From a Linux host with a Haiku x86_64 cross toolchain and R5's libraries (r5os: `scripts/build-godot.sh` does this):

```sh
scons platform=r5 target=template_debug arch=x86_64 \
	r5_cross_tools=<haiku>/generated.x86_64/cross-tools-x86_64 \
	r5_lib_path=<folder with libr5storage.so>:<folder with libr5game.so>:<folder with libr5power.so> \
	r5_include_path=<r5os>/distro/storage:<r5os>/distro/game/lib:<r5os>/distro/power/lib \
	r5_gl_include_path=<mesa package>/develop/headers/os/opengl \
	disable_path_overrides=no module_raycast_enabled=no
```

`r5_lib_path` also needs the folder with R5's `libGL.so` (libglvnd, from the image's Mesa package, `develop/lib`), and `r5_gl_include_path` the folder with `GLView.h`. Only `r5_window.cpp` gets that folder: it has its own `GL/` and `KHR/` headers, which must not meet Godot's glad headers. `opengl3=no` builds without OpenGL.

The build needs R5's `vulkan_r5.h` in `thirdparty/vulkan/include/vulkan/` next to `vulkan_core.h` (`scripts/build-godot.sh` copies it from r5os `distro/vulkan/include/vulkan/`). It is not committed here because R5 owns it.

`module_raycast_enabled=no`: Embree does not know Haiku yet (it sets its `__UNIX__` paths only for Linux, FreeBSD, Cygwin and macOS, `thirdparty/embree/common/sys/platform.h`). Without it occlusion culling is not available.

`production=yes` builds what R5 ships to people, as Godot's own release builds: no debug symbols and full link-time optimization (`lto=auto` is `full`, because R5's compiler is GCC; the archives go through GCC's `gcc-ar` and `gcc-ranlib`). `target=editor` and `target=template_debug` keep Godot's debug features (`DEBUG_ENABLED`, `SConstruct`), so a game run from the editor or exported with the debug template shows "(DEBUG)" after its name in the window title (`main/main.cpp`, `scene/main/window.cpp`), as on every platform; the release template does not.

## The windows

`DisplayServerR5` (`display_server_r5.h`) keeps a list of windows, as `DisplayServerX11` does: each Godot window is a `BWindow` with one `BView` and its own Vulkan surface (`FEATURE_SUBWINDOWS`). With OpenGL there is one window and Godot draws its sub-windows inside it, as on Android: each `BGLView` has its own context, and the Compatibility renderer wants one for all windows. `--single-window` and the project setting `display/window/subwindows/embed_subwindows` also keep everything in one window. The Haiku side is in `r5_window.cpp`.

- A transient window (a floating dock, a dialog) has Haiku's `B_FLOATING_SUBSET_WINDOW_FEEL`, an exclusive one `B_MODAL_SUBSET_WINDOW_FEEL`, with its parent in its subset (`AddToSubset()`). Haiku takes only windows with the normal feel into a subset, so a sub-menu's subset is the first ancestor with the normal feel. Floating windows show while a window of their subset is the active one, like the tool windows of other Haiku programs.
- A popup (a menu, a tooltip, the completion list) has no border and never becomes the active window (`B_AVOID_FOCUS`, `B_WILL_ACCEPT_FIRST_CLICK`). The keys stay with the window under it and go to the newest popup, and a button pressed outside the popups closes them (the pointer anywhere on the screen, `get_mouse()`), as on X11. Popups also close when another program becomes the active one.
- Always on top is `B_FLOATING_ALL_WINDOW_FEEL`, as MediaPlayer does it. Only the `r5_*.cpp` files include Be headers, and their headers pass only plain types, so Godot's sources and the Be headers never meet in one file:

- The `BApplication` runs on a thread of its own, as in SDL's Haiku backend. Each `BWindow` runs on its own thread too. Neither calls into Godot: the window's hooks (`FrameMoved`, `FrameResized`, `WindowActivated`, `Minimize`, `Zoom`, `WorkspaceActivated`, `WorkspacesChanged`, `QuitRequested`) queue an event, and `process_events()` takes the events on Godot's main thread.
- The close button and Quit from the Deskbar are a close request; the game decides.
- Full screen is Haiku MediaPlayer's way (`MainWin::_ToggleFullscreen()`): the window's content area covers `BScreen::Frame()`, with the tab and border outside the screen. The screen's resolution never changes, also not for exclusive full screen. Maximised is Haiku's zoom (`BWindow::Zoom()`), which keeps clear of the Deskbar.
- Screens, their refresh rate and their DPI come from `BScreen` (`GetMode()`, `GetMonitorInfo()`).
- While the window is minimised or on another workspace, `window_can_draw()` is false and Godot does not draw.

`RenderingContextDriverVulkanR5` makes the surface with `vkCreateViewSurfaceRFIVE()` on the window's `BView`, looked up with `vkGetInstanceProcAddr()` as R5's VulkanTeapot does. Vulkan itself is R5's loader, `libvulkan.so.1`, which Godot's volk opens.

## OpenGL

The Compatibility renderer (`--rendering-driver opengl3`, or a project made for Compatibility) draws with desktop OpenGL 3.3 in a `BGLView`, as Haiku's GLTeapot and the old Godot 3 Haiku port did. R5's `BGLView` (libglvnd's GL Kit) makes an EGL context on Mesa: llvmpipe without a GPU, Zink on a GPU's Vulkan driver. Mesa's EGL takes a window only through a private class of that GL Kit, so `BGLView` is the way in; Godot's glad loads the GL functions from `libGL.so.1`, as on Linux.

- The `BGLView` is a child of the Godot view with the same place and size, and follows its size (`B_FOLLOW_ALL`). The pointer's messages go to the view under the pointer, so the window hands the `BGLView`'s to the Godot view (`DispatchMessage()`); the cursor is set on both views.
- The thread that draws holds the context (`LockGL()`) until Godot lets it go (`release_rendering_thread()`).
- `BGLView::SwapBuffers()` does not wait for the screen yet (r5os issue #5509). With v-sync on, `swap_buffers()` waits after the swap the way R5's Vulkan swapchain does for FIFO: for the screen's retrace (`BScreen::WaitForRetrace()`) while the graphics driver has one, otherwise until one refresh period has passed since the last frame. `--disable-vsync` and the project's v-sync setting turn that off.
- When Vulkan cannot start and the project allows it (`rendering/rendering_device/fallback_to_opengl3`, on by default), Godot starts on OpenGL, as on Linux.

## Input

The view gets the input on its BWindow thread and queues it like the window's events (`r5_window.cpp`, `GodotView`); `r5_input.cpp` has the keymap, the clipboard and the pointer.

- Keys: the physical key comes from Haiku's raw key code, the place of the key whatever the keymap (`key_mapping_r5.cpp`, the codes of Haiku's HID keyboard table). The keycode is what the key types without modifiers in the person's keymap (`get_key_map()`, reloaded on `B_KEY_MAP_LOADED`), the label and the character are what it typed, and `be:key_repeat` makes a repeat an echo. Modifiers are the keys that are down: Ctrl is Ctrl, Alt (Haiku's Command) is Alt, the Windows key (Haiku's Option) is Meta, whatever the Keymap setting makes the shortcut key. The window takes the keys before BWindow does (`DispatchMessage()`, as SDL's Haiku backend), because BWindow eats every key pressed with Command; only the system's keys still go to BWindow and not to the game: Alt+Q and Alt+W ask the game to close, as in every Haiku program, Ctrl+Tab is the Deskbar's switcher, PrtScr takes a screenshot.
- Mouse: buttons (left, right, middle, back, forward), double clicks from Haiku's click count, the wheel (`B_MOUSE_WHEEL_CHANGED`, both directions, with its delta as the factor), a pen's pressure, entering and leaving the window. Captured: the cursor is hidden, the pointer is put back at the view's centre after every move (`set_mouse_position()`) and the event carries the move. Confined: a pointer that leaves is put back on the edge. Both only while the window is active, with `SetEventMask(B_POINTER_EVENTS)`, as SDL's relative mode on Haiku. R5's input_server refuses the move while the administrator prompt is open.
- Cursor shapes are Haiku's system cursors (`BCursor`, mapped as in SDL's Haiku backend); a custom cursor is a `BCursor` from a `B_RGBA32` bitmap. Both are the view's cursor (`SetViewCursor()`).
- Clipboard: `be_clipboard`, `text/plain` in UTF-8, as Haiku's own programs.
- Input methods: while Godot asks for one (a focused `LineEdit`), the view is `B_INPUT_METHOD_AWARE` and takes `B_INPUT_METHOD_EVENT` the way `BTextView` does: text not yet confirmed is `ime_get_text()`, confirmed text is typed, and a location request is answered with the place Godot gives. Otherwise input_server types for the view, dead keys included.
- Game controllers: `JoypadR5` (`joypad_r5.cpp`, the Be side in `r5_joypad.cpp`) uses R5's Game Kit, `BGameController` in libr5game, read once a frame on the main thread as `JoypadSDL` is on the other desktops. A controller with a mapping reports the standard layout, which has Godot's order; one without reports its raw axes, buttons and first hat, with SDL's GUID so Godot's own database can map it. Rumble, motion sensors and plugging in and out come from the same class.

## The program and its threads

- `shell_open()` runs Haiku's `open` (a path or `file://` URL opens with the file's preferred program, a folder in Tracker; another URL with the program for its scheme), as the Linux port runs `xdg-open`. `move_to_trash()` runs Haiku's `trash`, which writes the original place, so Tracker can put it back. Both run by their full path in the system's bin folder (`B_SYSTEM_BIN_DIRECTORY`). `move_to_trash()` takes only an absolute path, and `shell_open()` refuses a target that starts with `-`: `trash` reads `--empty`, `--list` and `--restore` as its first argument, and neither command knows `--`. A failure says whether the command could not be started or what it exited with.
- `PATH`: Haiku's `execvp()` has no default when `PATH` is not set, so a program started without it (a launch_daemon job, and on R5 for now Tracker and Deskbar, r5os issue #5530) could not start a command by its bare name. `OS_R5::initialize()` then sets the `PATH` that `/system/boot/SetupEnvironment` gives a desktop session, built with `find_directory()` and without `.`.
- Keeping the screen on: `screen_set_keep_on(true)` takes a hold of R5's Power Kit (`BPowerKit::BPowerHold` with `B_HOLD_DISPLAY_ON`, `libr5power.so`, through `r5_platform_hold_screen_on()` in `r5_system.cpp`), so the screen saver and display off wait while the game runs. Settings › Power shows the project's name as the reason. The display server starts with the project setting `display/window/energy_saving/keep_screen_on` (on by default), as on Linux and Windows. The editor and the project manager then apply their own setting `interface/editor/display/keep_screen_on` (off by default, `editor/editor_node.cpp`), so they hold only for the moment of their start, and only a running game keeps the screen on. Without the power service (Safe mode) the call does nothing and `screen_is_kept_on()` stays false. The power service drops the hold when the program quits.
- Upstream fix in `editor/editor_log.cpp`: an error or warning that reaches the Output panel before its first theme change added a null icon (`Condition "p_image.is_null()"` from `RichTextLabel::add_image()`). The icon is now skipped until the theme sets it. To be offered to Godot.
- Mouse passthrough: an empty region (every new sub-window gets one) is the normal window. A real region has no counterpart in app_server, which has no input region for a window; it is reported once and the whole window takes the mouse.
- System fonts: the faces in the four font folders app_server reads (`B_SYSTEM_FONTS_DIRECTORY` and the others), read once with Godot's own FreeType; Haiku has no public call that gives a font's file. `sans-serif`, `serif` and `monospace` are the Noto families, Haiku's defaults.
- Light or dark comes from the panel background (`ui_color(B_PANEL_BACKGROUND_COLOR)`), the accent colour from the control highlight; `B_COLORS_UPDATED` tells Godot when they change.

- The program is the active one while one of its windows is the active window (`BWindow::WindowActivated()`), as `DisplayServerX11` decides it from its windows. Godot gets `NOTIFICATION_APPLICATION_FOCUS_IN` and `_OUT` once per change, as from `WM_ACTIVATEAPP` on Windows; the focus going from one Godot window to another is not a change (100 ms grace). The editor rescans its files then; a game may pause. `BApplication::AppActivated()` was the first way (step E0), but in QEMU Godot heard no `B_APP_ACTIVATED`.
- Play and Stop: the editor starts the project with its own binary (`OS::create_instance()`) and ends it with `SIGKILL`, waiting for it, as on Linux. The game cannot run inside the editor: app_server cannot put another program's window in a window (no `FEATURE_WINDOW_EMBEDDING`), so the Game view says embedding is not available, as on Android.
- Child processes start without `fork()` (`drivers/unix/os_unix.cpp`, `_r5_spawn()`, and `r5_platform_spawn()` in `r5_system.cpp`): Haiku commits memory without overcommit, so a fork of the editor (about 2 GB with Lavapipe) asks for a second copy of all of it until `exec()`, and in QEMU with 4 GB R5's out-of-memory handler closed the editor at Play. The program is loaded with `load_image()`, which copies nothing, after the same `PATH` search as `execvp()` (libroot's `__look_up_in_path()`); it gets the environment and every descriptor that is not close-on-exec. Haiku's own `posix_spawn()` does this only without file actions and attributes, and calls `vfork()` (a real fork on Haiku) otherwise. This covers `create_process()` (Play, `OS.create_process()`), `execute()` with and without output, and `execute_with_pipe()`. Where standard input, output or error must go elsewhere, `/bin/sh -c 'exec -- "$@" 1>&11 …'` does the redirection and becomes the program; the copies it gets are made, handed over and closed under one lock, and every other pipe end is close-on-exec from the start (`pipe2()`), so a second start at the same moment inherits none of them. Differences from the `fork()` version:
  - A new process (`create_process()`, `execute_with_pipe()`) gets its own process group from the parent (`setpgid()` while it is still suspended) instead of a new session (`setsid()`, which only the child itself can call). It stays in the editor's session; a Ctrl+C in the editor's Terminal still does not reach it. A failed `setpgid()` is reported as a warning.
  - A program that cannot be started is an error at once (`ERR_CANT_FORK`, "Could not create child process") instead of a child that kills itself, except where the output is redirected: there `/bin/sh` starts and exits with 126 or 127, and the call returns `OK` with that exit code, as `popen()` did.
  - `execute()` with output gives the arguments to the program as they are. It no longer goes through a shell command line, so `$`, backticks and wildcards in an argument are not expanded.
  - A bare command name reaches the program as its full path in `argv[0]` (`load_image()` loads `argv[0]`).
- At a breakpoint the game's main thread waits in the debugger and calls `force_process_and_drop_events()`, as on Windows. A `BWindow` has its own thread, so the window keeps drawing and answering app_server; the clicks and keys made meanwhile are thrown away (held keys and buttons are let go), and the window's last place, whether the pointer is over it, focus, close, minimise and show wait until the game runs again.
- A `project.godot` opened from Tracker (the type `application/x-godot-project` of r5os's `godot` package names the editor) comes as a `B_REFS_RECEIVED` message, not in `argv`: `BRoster::ArgVector::Init()` adds the document only after other arguments. The roster sends it before `B_READY_TO_RUN`, and both arrive after `Main::setup()` has chosen a project. So the editor, when it starts without arguments, starts the `BApplication` first (`app_start()` in `godot_r5.cpp`) and, when it was launched for a file ending in `/project.godot`, runs as if that path were its argument.
- Files dropped from Tracker arrive as a dropped message with `refs` (`B_SIMPLE_DATA`), the way Haiku's own programs take them; their paths go to the window's drop-files callback. With OpenGL a drop on the `BGLView` goes to the Godot view.
- Godot's `Thread` is the R5 one (`platform_thread.h`, `thread_r5.cpp`, `PLATFORM_THREAD_OVERRIDE`): Apple's `drivers/apple/thread_apple.cpp` without its QoS classes. A new thread on Haiku gets 256 KiB of stack (`USER_STACK_SIZE`); Godot's get 1 MiB, 2 MiB in a build without optimisation, as on Apple, where Godot found 512 KiB too small for SPIRV-Cross.

## Sound

`AudioDriverMediaKit` (`audio_driver_media_kit.cpp`, the Haiku side in `r5_audio.cpp`) is Haiku's Media Kit, in the shape of Godot's CoreAudio driver, which the system also calls back:

- Out: a `BSoundPlayer` connected to the system mixer, as the old Godot 3 Haiku port and SDL's Haiku backend do. It asks for the project's mix rate (`audio/driver/mix_rate`), stereo 32-bit integers (Godot's own samples) and buffers of the project's output latency; the mixer may take another format, and each buffer is filled in the one it comes in. The mixer mixes the game with the other programs, converts to what the output plays and shows the game under its project name, with its own volume. `get_latency()` is `BSoundPlayer::Latency()`: the way from the player's node through the mixer and the sound card's driver, plus the node's own share of a buffer. Godot's own buffer is the project's latency (15 ms by default: 512 frames at 44.1 kHz); the rest is the Media Kit chain below it, which the person's Media settings decide. While Godot holds the driver's lock, a buffer stays silent rather than waiting (as CoreAudio).
- One output, "Default": the person picks the speakers or headphones in Settings, Media, as for every Haiku program.
- In (Godot's audio capture, `AudioStreamMicrophone`): a `BMediaRecorder` on the system's audio input, connected the way Haiku's SoundRecorder does, in the input's own format. The samples go to Godot's input buffer as stereo; Godot resamples from `get_input_mix_rate()`. The project setting `audio/driver/enable_input` turns it on, as on the other platforms.
- Without a media_server Godot falls back to its Dummy driver.

## Folders

`DirAccessR5` (`dir_access_r5.h`) is Godot's Unix folder access with Haiku's own `create_directory()` for `make_dir_recursive()`, the way `platform/android` overrides that call. Godot's version calls `mkdir()` for every level from `/` and accepts only `EEXIST` for a level that exists, but Haiku's file systems check write permission on the parent first, so `mkdir("/boot/home/users")` gives `EACCES` to a normal user.

## Export

`export/` is the R5 export preset (`EditorExportPlatformR5`), built into every editor like the other platforms' exporters. It exports either a folder (the program and its `.pck`, as the Linux preset does) or, for a path that ends in `.hpkg`, an R5 package:

- `apps/<Game>/<Game>`, the `.pck` beside it (or in the program, with "Embed PCK") and any GDExtension libraries; `data/deskbar/menu/Applications/<Game>`, a link to the program, so the game is in the Deskbar menu; and `.PackageInfo`, as Haiku's packages have it.
- The program gets `BEOS:APP_SIG`, `BEOS:TYPE`, `BEOS:APP_FLAGS` and `BEOS:APP_VERSION` as file attributes in the package, which `BAppFileInfo` reads like resources, so the program file stays the template byte for byte. The signature defaults to `application/x-vnd.<vendor>-<name>` (a name with no letters or digits gets one made from a hash of the project's name) and must be a valid MIME type shorter than `B_MIME_TYPE_LENGTH` that does not start like the system's own programs (`x-vnd.Be-`, `x-vnd.Haiku-`, `x-vnd.r5-`); the template's window code uses it (`r5_window.cpp`). The program's name is cut, between characters, so that `<Game>.pck` fits in a 255-byte file name.
- The package attributes come from the preset (name, version, summary, description, vendor, packager, copyright, licence, requires), with the project's name, version and description where a field is empty. A package needs a vendor, a copyright and a licence (Haiku's `BPackageInfo::InitCheck()`); the preset warns while they are empty. It provides `<name> = <version>` and `app:<name>`. It requires `haiku >= r1~beta6_r5_10103` (the R5 the template's libraries come from), `lib:libGL` (the template links it) and `lib:libvulkan` (it loads it), unless the preset says otherwise. A package name has only letters, digits, `_`, `.` and `+` and does not start with `.`; names that start with `haiku`, `godot` or `r5` belong to the system and are refused, and on R5 the preset warns when a package of that name is installed in the system's or the person's packages folder. A version like `1.0.0-beta` becomes the pre-release `1.0.0~beta` (a `-` in a package version is the revision); the preset shows the version the package gets.
- `hpkg_writer.cpp` writes the package itself (owner's choice 3, `docs/design/GODOT-EDITOR.md`), so the editor on Windows, Linux, macOS and R5 writes the same package. It is written from Haiku's description of the format (`docs/develop/packages/FileFormat.rst`, format 2.1) and checked against Haiku's reader (`src/kits/package/hpkg`), with no Haiku code in it: a header, a heap of 64 KiB chunks compressed with zlib where that is smaller, the file data, then the table of contents and the package attributes, inline strings only. It writes `<path>.part` and renames it when the package is complete, so a failed export leaves an older package as it was.
- Templates: `r5_debug.<arch>` and `r5_release.<arch>`. On R5 the exporter looks in `godot/export_templates/<version>/` in the system's data folder (`find_directory(B_SYSTEM_DATA_DIRECTORY)`, where the templates package will put them) before the person's own export templates folder.
- The game is first exported to a new folder of the export's own (made like `mkdtemp()`, mode 0700, under the editor's temporary folder), and only that folder is removed afterwards.
- When the editor runs on R5, the preset's "Run on this computer" exports the game to such a folder and starts it with the debugger; Stop removes the folder.
- Not done: the game's icon (a project's icon is a PNG or SVG, R5 program icons are HVIF; until a converter exists the package uses the system's program icon), debug symbols and a console wrapper (both options are hidden).

## Changes outside this folder

| File | Change | Why |
|---|---|---|
| `thirdparty/jolt_physics/Jolt/Core/Core.h` | `JPH_PLATFORM_HAIKU` for `__HAIKU__`, and in the list that defines `JPH_BREAKPOINT` | Jolt stops with "Unknown platform" otherwise. Its semaphore falls back to `std::mutex` and `std::condition_variable`. Recorded as `thirdparty/jolt_physics/patches/0002-r5-haiku-platform.patch` |
| `drivers/unix/os_unix.cpp` | Under `R5_ENABLED`, `execute()`, `execute_with_pipe()` and `create_process()` start the program with `load_image()` (`_r5_spawn()`, `r5_platform_spawn()`) instead of `fork()` and `popen()` | `fork()` of the editor commits a second copy of its memory (see "The program and its threads") |
| `drivers/unix/dir_access_unix.cpp` | Under `R5_ENABLED`, `get_next()` always asks `stat()` whether an entry is a folder | Haiku's `struct dirent` has no `d_type` |
| `thirdparty/libogg/ogg/os_types.h` | The Haiku case uses `int16_t` … `uint64_t` from `stdint.h` | It said `long long`, but on x86_64 Haiku `int64_t` is `long`, and Godot's Theora code passes `int64_t*`. Recorded as `thirdparty/libogg/patches/0001-r5-haiku-stdint-types.patch` |
| `thirdparty/README.md` | Lists both patches | Godot's rule for third-party patches |
| `drivers/gl_context/SCsub` | `r5` in the list of platforms that build glad's `gl.c` with `GLAD_ENABLED` | The Compatibility renderer loads OpenGL through glad (step G5) |
| `editor/docks/filesystem_dock.cpp` | Under `R5_ENABLED`, "Open in Terminal" starts Haiku's Terminal (`Terminal -w <folder>`, found through `PATH`) when no terminal is set | Godot knows only the Linux, macOS and Windows terminals |
| `editor/editor_log.cpp` | The error and warning icon is added only when it is set | A message that reaches the Output panel before the first theme change added a null icon (`Condition "p_image.is_null()"`); an upstream bug, to be offered to Godot |
| `drivers/unix/thread_posix.cpp` | Its empty `init_thread_posix()` also for `R5_ENABLED` with `PLATFORM_THREAD_OVERRIDE`, not only for Apple | R5 has its own `Thread` (step E0); Godot's POSIX one would set functions on a class that has none |

## Licence

New files in this folder: MIT, R5 Operating System Contributors. Godot and its third-party code keep their own licences (`LICENSE.txt`, `COPYRIGHT.txt`).
