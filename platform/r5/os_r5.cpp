/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "os_r5.h"

#include "dir_access_r5.h"
#include "display_server_r5.h"
#include "joypad_r5.h"
#include "r5_system.h"

#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/os/main_loop.h"
#include "core/profiling/profiling.h"
#include "main/main.h"
#include "servers/display/display_server.h"

#include <sys/utsname.h>
#include <unistd.h>

#include <climits>
#include <cstring>

static String _r5_folder(R5PlatformFolder p_folder) {
	char path[PATH_MAX];
	if (!r5_platform_find_folder(p_folder, path, sizeof(path))) {
		return String();
	}
	return String::utf8(path);
}

void OS_R5::initialize() {
	OS_Unix::initialize_core();

	// Haiku's create_directory() for make_dir_recursive() (dir_access_r5.h).
	DirAccess::make_default<DirAccessR5>(DirAccess::ACCESS_RESOURCES);
	DirAccess::make_default<DirAccessR5>(DirAccess::ACCESS_USERDATA);
	DirAccess::make_default<DirAccessR5>(DirAccess::ACCESS_FILESYSTEM);
}

void OS_R5::initialize_joypads() {
	// R5's Game Kit (BGameController in libr5game), as JoypadSDL on the
	// other desktops.
	joypad = memnew(JoypadR5);
	if (joypad->initialize() != OK) {
		memdelete(joypad);
		joypad = nullptr;
	}
}

void OS_R5::finalize() {
	if (main_loop) {
		memdelete(main_loop);
	}
	main_loop = nullptr;
	if (joypad) {
		memdelete(joypad);
		joypad = nullptr;
	}
}

MainLoop *OS_R5::get_main_loop() const {
	return main_loop;
}

void OS_R5::delete_main_loop() {
	if (main_loop) {
		memdelete(main_loop);
	}
	main_loop = nullptr;
}

void OS_R5::set_main_loop(MainLoop *p_main_loop) {
	main_loop = p_main_loop;
}

String OS_R5::get_identifier() const {
	return "r5";
}

String OS_R5::get_name() const {
	return "R5";
}

String OS_R5::get_distribution_name() const {
	return "R5 Operating System";
}

String OS_R5::get_version() const {
	// The kernel's release as uname() gives it. R5's own version number is
	// not readable at run time yet.
	struct utsname uts;
	if (uname(&uts) != 0) {
		return String();
	}
	return String::utf8(uts.release);
}

bool OS_R5::_check_internal_feature_support(const String &p_feature) {
	// "r5" through get_name(); "haiku" because R5 runs Haiku programs and
	// a game may test for the family.
	return p_feature == "pc" || p_feature == "r5" || p_feature == "haiku";
}

uint64_t OS_R5::get_embedded_pck_offset() const {
	// R5 programs are ELF, like on Linux: find the "pck" section the
	// exporter fills (godot_r5.cpp declares it).
	Ref<FileAccess> f = FileAccess::open(get_executable_path(), FileAccess::READ);
	if (f.is_null()) {
		return 0;
	}

	if (f->get_32() != 0x464c457f) { // 0x7F + "ELF"
		return 0;
	}
	if (f->get_8() != 2) { // ELFCLASS64: R5 is 64-bit only.
		return 0;
	}

	const int64_t section_header_size = 64;
	f->seek(0x28);
	int64_t section_table_pos = f->get_64();
	f->seek(0x3c);
	int num_sections = f->get_16();
	int string_section_idx = f->get_16();

	f->seek(section_table_pos + string_section_idx * section_header_size + 0x18);
	int64_t string_data_pos = f->get_64();
	int64_t string_data_size = f->get_64();
	if (string_data_size <= 0 || string_data_size > 16 * 1024 * 1024) {
		return 0;
	}

	Vector<uint8_t> strings;
	strings.resize(string_data_size + 1);
	f->seek(string_data_pos);
	if (f->get_buffer(strings.ptrw(), string_data_size) != (uint64_t)string_data_size) {
		return 0;
	}
	strings.ptrw()[string_data_size] = 0;

	for (int i = 0; i < num_sections; i++) {
		int64_t section_header_pos = section_table_pos + i * section_header_size;
		f->seek(section_header_pos);
		uint32_t name_offset = f->get_32();
		if (name_offset >= (uint64_t)string_data_size) {
			continue;
		}
		if (strcmp((const char *)strings.ptr() + name_offset, "pck") == 0) {
			f->seek(section_header_pos + 0x18);
			return f->get_64();
		}
	}
	return 0;
}

String OS_R5::get_executable_path() const {
	char path[PATH_MAX];
	if (r5_platform_executable_path(path, sizeof(path))) {
		return String::utf8(path);
	}
	return OS::get_executable_path();
}

Dictionary OS_R5::get_memory_info() const {
	Dictionary meminfo = OS_Unix::get_memory_info();
	uint64_t physical = 0;
	uint64_t unused = 0;
	uint64_t available = 0;
	if (r5_platform_memory(&physical, &unused, &available)) {
		meminfo["physical"] = (int64_t)physical;
		meminfo["free"] = (int64_t)unused;
		meminfo["available"] = (int64_t)available;
	}
	return meminfo;
}

String OS_R5::get_config_path() const {
	String path = _r5_folder(R5_PLATFORM_FOLDER_SETTINGS);
	return path.is_empty() ? String(".") : path;
}

String OS_R5::get_data_path() const {
	String path = _r5_folder(R5_PLATFORM_FOLDER_DATA);
	return path.is_empty() ? get_config_path() : path;
}

String OS_R5::get_cache_path() const {
	String path = _r5_folder(R5_PLATFORM_FOLDER_CACHE);
	return path.is_empty() ? get_config_path() : path;
}

String OS_R5::get_system_dir(SystemDir p_dir, bool p_shared_storage) const {
	R5PlatformFolder folder;
	switch (p_dir) {
		case SYSTEM_DIR_DESKTOP:
			folder = R5_PLATFORM_FOLDER_DESKTOP;
			break;
		case SYSTEM_DIR_DOCUMENTS:
			folder = R5_PLATFORM_FOLDER_DOCUMENTS;
			break;
		case SYSTEM_DIR_DOWNLOADS:
			folder = R5_PLATFORM_FOLDER_DOWNLOADS;
			break;
		case SYSTEM_DIR_MOVIES:
			folder = R5_PLATFORM_FOLDER_VIDEOS;
			break;
		case SYSTEM_DIR_MUSIC:
		case SYSTEM_DIR_RINGTONES:
			folder = R5_PLATFORM_FOLDER_MUSIC;
			break;
		case SYSTEM_DIR_DCIM:
		case SYSTEM_DIR_PICTURES:
			folder = R5_PLATFORM_FOLDER_PICTURES;
			break;
		default:
			return ".";
	}
	String path = _r5_folder(folder);
	return path.is_empty() ? String(".") : path;
}

String OS_R5::get_system_ca_certificates() {
	// The system's bundle, from the ca_root_certificates package.
	String data = _r5_folder(R5_PLATFORM_FOLDER_SYSTEM_DATA);
	if (data.is_empty()) {
		return "";
	}
	String certfile = data.path_join("ssl/CARootCertificates.pem");
	Ref<FileAccess> f = FileAccess::open(certfile, FileAccess::READ);
	if (f.is_null()) {
		return "";
	}
	return f->get_as_text();
}

Error OS_R5::get_entropy(uint8_t *r_buffer, int p_bytes) {
	// getentropy() is in libroot; it gives at most 256 bytes per call.
	int left = p_bytes;
	int ofs = 0;
	while (left > 0) {
		int chunk = MIN(left, 256);
		ERR_FAIL_COND_V(getentropy(r_buffer + ofs, chunk) != 0, FAILED);
		left -= chunk;
		ofs += chunk;
	}
	return OK;
}

void OS_R5::run() {
	if (!main_loop) {
		return;
	}

	main_loop->initialize();

	while (true) {
		GodotProfileFrameMark;
		GodotProfileZone("OS_R5::run");
		DisplayServer::get_singleton()->process_events();
		if (joypad) {
			joypad->process_events();
		}
		if (Main::iteration()) {
			break;
		}
	}

	main_loop->finalize();
}

OS_R5::OS_R5() {
	main_loop = nullptr;

	DisplayServerR5::register_r5_driver();
	AudioDriverManager::add_driver(&driver_media_kit);
}
