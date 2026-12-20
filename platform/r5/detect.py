# SPDX-License-Identifier: MIT
# Copyright 2026 R5 Operating System Contributors
#
# The R5 Operating System platform (docs/design/GODOT.md in
# r5-operating-system/r5os). R5 is Haiku-based; this builds with the Haiku
# cross compiler on a Linux build host (WSL), or natively on R5.
#
# Step G0 was headless; G1 added the window drawn with Vulkan, G2 input and
# game controllers (R5's own Game Kit, not SDL), G3 sound (Haiku's Media
# Kit), G5 the Compatibility renderer (OpenGL in a BGLView). AccessKit
# stays off.

import os
import sys
from typing import TYPE_CHECKING

from methods import print_error
from platform_methods import validate_arch

if TYPE_CHECKING:
    from SCons.Script.SConscript import SConsEnvironment


def get_name():
    return "R5"


def can_build():
    # A Haiku cross toolchain is named by r5_cross_tools; on R5 itself the
    # system compiler is used.
    return os.name == "posix" and sys.platform != "darwin"


def get_opts():
    return [
        (
            "r5_cross_tools",
            "Haiku cross toolchain: the folder with bin/x86_64-unknown-haiku-g++ and sysroot/ (empty on R5 itself)",
            os.environ.get("R5_CROSS_TOOLS", ""),
        ),
        (
            "r5_lib_path",
            "Folder(s) with R5's own libraries (libr5storage.so, libr5game.so, libr5power.so), separated by ':'",
            os.environ.get("R5_LIB_PATH", ""),
        ),
        (
            "r5_include_path",
            "Folder(s) with R5's own headers (R5Storage.h, GameController.h), separated by ':'",
            os.environ.get("R5_INCLUDE_PATH", ""),
        ),
        (
            "r5_gl_include_path",
            "The GL Kit's headers (mesa_devel: develop/headers/os/opengl, with GLView.h); only r5_window.cpp uses them",
            os.environ.get("R5_GL_INCLUDE_PATH", ""),
        ),
    ]


def get_doc_classes():
    return []


def get_doc_path():
    return "doc_classes"


def get_flags():
    return {
        "arch": "x86_64",
        "supported": [],
        # Vulkan through R5's loader (libvulkan.so.1, opened by volk) and
        # the VK_RFIVE_view_surface window extension.
        "vulkan": True,
        # The Compatibility renderer: desktop OpenGL through Haiku's BGLView
        # (libGL from libglvnd, Mesa's EGL driver: llvmpipe or Zink).
        "opengl3": True,
        # No EGL or GLES: BGLView makes the GL context (EGL_ENABLED would
        # come with ANGLE in drivers/gl_context/SCsub).
        "angle": False,
        "sdl": False,
        "accesskit": False,
    }


def configure(env: "SConsEnvironment"):
    validate_arch(env["arch"], get_name(), ["x86_64"])

    ## Compiler

    cross = env["r5_cross_tools"]
    if cross:
        prefix = os.path.join(cross, "bin", "x86_64-unknown-haiku-")
        for tool in ["g++", "gcc", "ar", "ranlib"]:
            if not os.path.isfile(prefix + tool):
                print_error(f"R5: {prefix + tool} not found (r5_cross_tools).")
                sys.exit(255)
        env["CXX"] = prefix + "g++"
        env["CC"] = prefix + "gcc"
        env["AR"] = prefix + "ar"
        env["RANLIB"] = prefix + "ranlib"
        env["LINK"] = prefix + "g++"

    for path in env["r5_include_path"].split(":"):
        if path:
            env.Append(CPPPATH=[path])
    for path in env["r5_lib_path"].split(":"):
        if path:
            env.Append(LIBPATH=[path])

    ## Flags

    env.Prepend(CPPPATH=["#platform/r5"])
    env.Append(
        CPPDEFINES=[
            "R5_ENABLED",
            "UNIX_ENABLED",
        ]
    )

    if env["vulkan"]:
        # Godot's bundled Vulkan headers do not have R5's extension:
        # build-godot.sh in R5 puts vulkan_r5.h next to them.
        env.Append(CPPDEFINES=["VULKAN_ENABLED"])
        if not env["use_volk"]:
            env.Append(LIBS=["vulkan"])

    # libroot holds libc, libm and pthreads. libnetwork: sockets and
    # getifaddrs(). libbsd and libgnu: the BSD and GNU extensions Godot's
    # Unix drivers use (headers in develop/headers/bsd and /gnu, which
    # Haiku's compiler searches by default). libbe: BPath, for
    # libr5storage, and the window (BApplication, BWindow, BView, BScreen). libr5storage: the person's standard folders.
    # libgame: set_mouse_position() (<WindowScreen.h>), for the captured
    # and confined pointer. libr5game: game controllers (BGameController).
    # libmedia: BSoundPlayer and BMediaRecorder (sound, step G3).
    # libr5power: the Power Kit's BPowerHold, which keeps the screen on.
    env.Append(LIBS=["network", "bsd", "gnu", "be", "game", "media", "r5storage", "r5game", "r5power"])

    if env["opengl3"]:
        # libGL: BGLView (step G5). Godot's glad loads the GL functions from
        # it with dlopen()/dlsym() (gladLoaderLoadGL()).
        env.Append(CPPDEFINES=["GLES3_ENABLED"])
        env.Append(LIBS=["GL"])

    ## Link-time optimization

    # production=yes asks for lto=auto, as Godot's own release builds do.
    # R5's compiler is GCC, so "auto" is full LTO, as in
    # platform/linuxbsd/detect.py; ThinLTO needs LLVM. The archives need
    # GCC's LTO-aware ar and ranlib.
    if env["lto"] == "auto":
        env["lto"] = "full"
    if env["lto"] == "thin":
        print_error("R5: ThinLTO needs LLVM; R5's compiler is GCC. Use lto=full.")
        sys.exit(255)
    if env["lto"] == "full":
        env.Append(CCFLAGS=["-flto"])
        if env.GetOption("num_jobs") > 1:
            env.Append(LINKFLAGS=["-flto=" + str(env.GetOption("num_jobs"))])
        else:
            env.Append(LINKFLAGS=["-flto"])
        tool_prefix = os.path.join(cross, "bin", "x86_64-unknown-haiku-") if cross else ""
        env["AR"] = tool_prefix + "gcc-ar"
        env["RANLIB"] = tool_prefix + "gcc-ranlib"
