/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

// The program's entry point on R5, shaped like platform/linuxbsd/godot_linuxbsd.cpp.

#include "os_r5.h"

#include "core/profiling/profiling.h"
#include "main/main.h"

#include <unistd.h>

#include <climits>
#include <clocale>
#include <cstdio>
#include <cstdlib>

#if defined(__x86_64) || defined(__x86_64__)
static void r5_cpuid(int *r_cpuinfo, int p_info) {
	__asm__ __volatile__(
			"xchgq %%rbx, %q1;"
			"cpuid;"
			"xchgq %%rbx, %q1;"
			: "=a"(r_cpuinfo[0]), "=r"(r_cpuinfo[1]), "=c"(r_cpuinfo[2]), "=d"(r_cpuinfo[3])
			: "0"(p_info));
}
#endif

// For export templates, add a section; the exporter will patch it to enclose
// the data appended to the executable (bundled PCK).
#if !defined(TOOLS_ENABLED) && defined(__GNUC__)
static const char dummy[8] __attribute__((section("pck"), used)) = { 0 };

// Dummy function to prevent LTO from discarding "pck" section.
extern "C" const char *pck_section_dummy_call() __attribute__((used));
extern "C" const char *pck_section_dummy_call() {
	return &dummy[0];
}
#endif

int main(int argc, char *argv[]) {
#if defined(__x86_64) || defined(__x86_64__)
	// Godot's x86_64 build uses SSE4.2 (SConstruct, -msse4.2).
	int cpuinfo[4];
	r5_cpuid(cpuinfo, 0x01);
	if (!(cpuinfo[2] & (1 << 20))) {
		fprintf(stderr, "A CPU with SSE4.2 instruction set support is required.\n");
		abort();
	}
#endif

	godot_init_profiler();

	OS_R5 os;

	setlocale(LC_CTYPE, "");

	// We must override main when testing is enabled
	TEST_MAIN_OVERRIDE

	char *cwd = (char *)malloc(PATH_MAX);
	ERR_FAIL_NULL_V(cwd, ERR_OUT_OF_MEMORY);
	char *ret = getcwd(cwd, PATH_MAX);

	Error err = Main::setup(argv[0], argc - 1, &argv[1]);

	if (err != OK) {
		free(cwd);
		if (err == ERR_HELP) { // Returned by --help and --version, so success.
			return EXIT_SUCCESS;
		}
		return EXIT_FAILURE;
	}

	if (Main::start() == EXIT_SUCCESS) {
		os.run();
	} else {
		os.set_exit_code(EXIT_FAILURE);
	}
	Main::cleanup();

	if (ret) { // Previous getcwd was successful
		if (chdir(cwd) != 0) {
			ERR_PRINT("Couldn't return to previous working directory.");
		}
	}
	free(cwd);

	godot_cleanup_profiler();
	return os.get_exit_code();
}
