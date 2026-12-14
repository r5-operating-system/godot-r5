/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include <alloca.h>

// Haiku's pthread_setname_np(pthread_t, const char*) is the GNU form
// (develop/headers/gnu/pthread.h), which thread_posix.cpp uses by default.
