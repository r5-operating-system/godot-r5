/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include <alloca.h>

// Haiku's pthread_setname_np(pthread_t, const char*) is the GNU form
// (develop/headers/gnu/pthread.h), which thread_r5.cpp uses.

// Godot's Thread is the R5 one (platform_thread.h, thread_r5.cpp), which
// sets the stack size, as on Apple (step E0).
#define PLATFORM_THREAD_OVERRIDE
