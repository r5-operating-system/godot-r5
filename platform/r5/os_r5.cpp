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
#include "core/templates/hash_set.h"
#include "modules/modules_enabled.gen.h" // For freetype.

#ifdef MODULE_FREETYPE_ENABLED
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#endif

#include <sys/utsname.h>
#include <unistd.h>

#include <climits>
#include <cstdlib>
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

	// A program started without PATH (a launch_daemon job; on R5 also
	// Tracker and Deskbar for now, r5os issue #5530) gets the one
	// SetupEnvironment gives a desktop session, so execute() and
	// create_process() find a bare command name, as in a shell.
	const char *path = getenv("PATH");
	if (path == nullptr || path[0] == '\0') {
		char default_path[4096];
		if (r5_platform_default_path(default_path, sizeof(default_path))) {
			setenv("PATH", default_path, 1);
		}
	}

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

// Haiku's own `open` command (by its full path in the system's bin folder,
// not through PATH), as the Linux port runs xdg-open: a path or a
// file:// URL opens with the file's preferred program (a folder in
// Tracker), other URLs with the program for their scheme (src/bin/open.cpp).
// OS::shell_show_in_file_manager() passes "file://" and the path as it is.
Error OS_R5::shell_open(const String &p_uri) {
	String target = p_uri;
	if (target.begins_with("file://")) {
		target = target.substr(7);
		if (target.contains("%") && !FileAccess::exists(target) && !DirAccess::dir_exists_absolute(target)) {
			target = target.uri_file_decode();
		}
	}
	// Haiku's open has no options and no "--"; refuse what would read as one.
	ERR_FAIL_COND_V_MSG(target.is_empty() || target.begins_with("-"), ERR_INVALID_PARAMETER, vformat("Cannot open \"%s\".", p_uri));
	List<String> args;
	args.push_back(target);
	int exit_code = 0;
	const Error err = execute(_r5_folder(R5_PLATFORM_FOLDER_SYSTEM_BIN).path_join("open"), args, nullptr, &exit_code);
	ERR_FAIL_COND_V_MSG(err != OK, err, vformat("Cannot run open for \"%s\": error %d.", p_uri, err));
	ERR_FAIL_COND_V_MSG(exit_code != 0, FAILED, vformat("open \"%s\" exited with %d.", target, exit_code));
	return OK;
}

// Haiku's `trash` command (src/bin/trash.cpp, by its full path): into the
// volume's Trash, with the original place written down, so Tracker can
// put it back.
Error OS_R5::move_to_trash(const String &p_path) {
	// Haiku's trash reads --empty, --list and --restore as its first
	// argument; an absolute path never starts with "-".
	ERR_FAIL_COND_V_MSG(!p_path.is_absolute_path(), ERR_INVALID_PARAMETER, vformat("Not an absolute path: \"%s\".", p_path));
	String path = p_path;
	if (path.length() > 1 && path.ends_with("/")) {
		path = path.substr(0, path.length() - 1);
	}
	List<String> args;
	args.push_back(path);
	int exit_code = 0;
	const Error err = execute(_r5_folder(R5_PLATFORM_FOLDER_SYSTEM_BIN).path_join("trash"), args, nullptr, &exit_code);
	ERR_FAIL_COND_V_MSG(err != OK, err, vformat("Cannot run trash for \"%s\": error %d.", p_path, err));
	ERR_FAIL_COND_V_MSG(exit_code != 0, FAILED, vformat("trash \"%s\" exited with %d.", path, exit_code));
	return OK;
}

#ifdef MODULE_FREETYPE_ENABLED
// OS/2 usWidthClass (1-9) as a percentage of the normal width, the values
// of the OpenType specification (the "OS/2" table, usWidthClass).
static int _stretch_from_width_class(int p_class) {
	static const int kStretch[] = { 50, 62, 75, 87, 100, 112, 125, 150, 200 };
	return (p_class >= 1 && p_class <= 9) ? kStretch[p_class - 1] : 100;
}

static void _read_faces_in(FT_Library p_library, const String &p_folder, Vector<String> &r_paths) {
	Ref<DirAccess> da = DirAccess::open(p_folder);
	if (da.is_null()) {
		return;
	}
	da->set_include_hidden(false);
	for (const String &dir : da->get_directories()) {
		_read_faces_in(p_library, p_folder.path_join(dir), r_paths);
	}
	for (const String &file : da->get_files()) {
		const String ext = file.get_extension().to_lower();
		if (ext == "ttf" || ext == "otf" || ext == "ttc" || ext == "otc") {
			r_paths.push_back(p_folder.path_join(file));
		}
	}
}
#endif

// The faces in app_server's four font folders, read with Godot's own
// FreeType: Haiku has no public call that gives a font's file (Font.h).
void OS_R5::_read_font_faces() const {
	MutexLock lock(font_faces_mutex);
	if (font_faces_read) {
		return;
	}
	font_faces_read = true;
#ifdef MODULE_FREETYPE_ENABLED
	FT_Library library;
	if (FT_Init_FreeType(&library) != 0) {
		return;
	}
	Vector<String> paths;
	const R5PlatformFolder kFolders[] = {
		R5_PLATFORM_FOLDER_USER_NONPACKAGED_FONTS,
		R5_PLATFORM_FOLDER_USER_FONTS,
		R5_PLATFORM_FOLDER_SYSTEM_NONPACKAGED_FONTS,
		R5_PLATFORM_FOLDER_SYSTEM_FONTS,
	};
	for (const R5PlatformFolder folder : kFolders) {
		const String path = _r5_folder(folder);
		if (!path.is_empty()) {
			_read_faces_in(library, path, paths);
		}
	}
	for (const String &path : paths) {
		const CharString utf8 = path.utf8();
		FT_Face face;
		if (FT_New_Face(library, utf8.get_data(), -1, &face) != 0) {
			continue;
		}
		const FT_Long count = face->num_faces;
		FT_Done_Face(face);
		for (FT_Long i = 0; i < count; i++) {
			if (FT_New_Face(library, utf8.get_data(), i, &face) != 0) {
				continue;
			}
			if (face->family_name != nullptr) {
				FontFace info;
				info.family = String::utf8(face->family_name);
				info.path = path;
				info.italic = (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
				info.weight = (face->style_flags & FT_STYLE_FLAG_BOLD) ? 700 : 400;
				const TT_OS2 *os2 = static_cast<const TT_OS2 *>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
				if (os2 != nullptr) {
					if (os2->usWeightClass >= 1 && os2->usWeightClass <= 1000) {
						info.weight = os2->usWeightClass;
					}
					info.stretch = _stretch_from_width_class(os2->usWidthClass);
				}
				font_faces.push_back(info);
			}
			FT_Done_Face(face);
		}
	}
	FT_Done_FreeType(library);
#endif
}

Vector<String> OS_R5::get_system_fonts() const {
	_read_font_faces();
	HashSet<String> seen;
	Vector<String> families;
	for (const FontFace &face : font_faces) {
		if (!seen.has(face.family)) {
			seen.insert(face.family);
			families.push_back(face.family);
		}
	}
	families.sort();
	return families;
}

String OS_R5::get_system_font_path(const String &p_font_name, int p_weight, int p_stretch, bool p_italic) const {
	_read_font_faces();
	// The generic names, as Haiku's default fonts (Settings, Appearance,
	// Fonts) are the Noto families.
	String name = p_font_name.to_lower();
	if (name == "sans-serif") {
		name = "noto sans";
	} else if (name == "serif") {
		name = "noto serif";
	} else if (name == "monospace") {
		name = "noto sans mono";
	}
	// The face closest in style, scored as Godot's own font matching does:
	// italic first, then weight, then width.
	String best;
	int best_score = INT_MAX;
	for (const FontFace &face : font_faces) {
		if (face.family.to_lower() != name) {
			continue;
		}
		const int score = (face.italic != p_italic ? 10000 : 0) + Math::abs(face.weight - p_weight) + Math::abs(face.stretch - p_stretch);
		if (score < best_score) {
			best_score = score;
			best = face.path;
		}
	}
	return best;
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
