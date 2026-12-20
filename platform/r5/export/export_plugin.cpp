/**************************************************************************/
/*  export_plugin.cpp                                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

// The R5 export preset (R5 Operating System). Adapted from Godot's
// platform/linuxbsd/export/export_plugin.cpp (options, templates, the
// embedded .pck and "Run on this computer"); the parts written for R5 are
// marked as SPDX snippets, MIT.

#include "export_plugin.h"

#include "logo_svg.gen.h"

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/math/random_pcg.h"
#include "core/os/os.h"
#include "core/version.h"
#include "editor/editor_node.h"
#include "editor/editor_string_names.h"
#include "editor/export/editor_export.h"
#include "editor/file_system/editor_paths.h"
#include "editor/themes/editor_scale.h"

#include "modules/svg/image_loader_svg.h"

#ifdef R5_ENABLED
#include "platform/r5/r5_system.h"

#include <climits>
#endif

#ifdef UNIX_ENABLED
#include <cerrno>
#include <sys/stat.h>
#endif

// SPDX-SnippetBegin
// SPDX-SnippetCopyrightText: 2026 R5 Operating System Contributors
// SPDX-License-Identifier: MIT
namespace {

#ifdef R5_ENABLED
// Where the R5 templates package (step E4) puts the templates, under the
// system's data folder; looked at before the person's own
// export_templates folder, and only on R5.
const char *R5_PACKAGE_TEMPLATES = "godot/export_templates";
#endif

// The R5 the template's libraries (libbe, libr5storage, libr5game) are
// from, OpenGL (the template links libGL.so.1) and the Vulkan loader (the
// template loads libvulkan.so.1); the person can change it in the preset.
const char *R5_DEFAULT_REQUIRES = "haiku >= r1~beta6_r5_10103\nlib:libGL\nlib:libvulkan";

// Package names that belong to the system: a game must not replace them.
const char *const RESERVED_NAME_PREFIXES[] = { "haiku", "godot", "r5", nullptr };

// Haiku's B_MIME_TYPE_LENGTH, with the end byte.
const int MIME_TYPE_LENGTH = 240;

// What a file name may take: B_FILE_NAME_LENGTH with its end byte.
const int FILE_NAME_BYTES = 255;

// Haiku's type codes (TypeConstants.h, AppFileInfo.cpp).
const uint32_t TYPE_MIME_STRING = 0x4d494d53; // 'MIMS'
const uint32_t TYPE_APP_FLAGS = 0x41505046; // 'APPF'
const uint32_t TYPE_VERSION_INFO = 0x41505056; // 'APPV'
const uint32_t APPV_FINAL = 5; // B_APPV_FINAL

const uint32_t ELF_MAGIC = 0x464c457f; // 0x7F + "ELF"

Vector<uint8_t> string_bytes(const String &p_text) {
	CharString utf8 = p_text.utf8();
	Vector<uint8_t> bytes;
	bytes.resize(utf8.length() + 1);
	memcpy(bytes.ptrw(), utf8.get_data(), utf8.length() + 1);
	return bytes;
}

// R5 runs on little-endian processors only (x86_64, arm64, riscv64), and
// BAppFileInfo reads these attributes in the processor's order.
void put_le32(uint8_t *p_out, uint32_t p_value) {
	for (int i = 0; i < 4; i++) {
		p_out[i] = (p_value >> (8 * i)) & 0xff;
	}
}

Vector<String> lines(const String &p_text) {
	Vector<String> result;
	for (const String &line : p_text.split("\n", false)) {
		String text = line.strip_edges();
		if (!text.is_empty()) {
			result.push_back(text);
		}
	}
	return result;
}

// The longest start of p_text that is at most p_bytes in UTF-8, cut
// between characters.
String cut_utf8(const String &p_text, int p_bytes) {
	String result;
	int bytes = 0;
	for (int i = 0; i < p_text.length(); i++) {
		char32_t c = p_text[i];
		int size = c < 0x80 ? 1 : (c < 0x800 ? 2 : (c < 0x10000 ? 3 : 4));
		if (bytes + size > p_bytes) {
			break;
		}
		bytes += size;
		result += c;
	}
	return result;
}

// BMimeType::IsValid() (Haiku's MimeType.cpp): "supertype/subtype", one
// '/', no white space or control characters, none of the separators, and
// shorter than B_MIME_TYPE_LENGTH. A program's signature is
// "application/...".
bool is_valid_signature(const String &p_signature) {
	if (!p_signature.begins_with("application/") || p_signature.utf8().length() >= MIME_TYPE_LENGTH || p_signature.length() <= 12) {
		return false;
	}
	for (int i = 12; i < p_signature.length(); i++) {
		char32_t c = p_signature[i];
		if (c <= ' ' || c >= 0x7f || String("/<>@,;:\"()[]?=\\").contains_char(c)) {
			return false;
		}
	}
	return true;
}

// Signatures of the system's own programs: Be's, Haiku's and R5's.
const char *RESERVED_SIGNATURE_PREFIXES[] = { "application/x-vnd.be-", "application/x-vnd.be.", "application/x-vnd.haiku-", "application/x-vnd.haiku.", "application/x-vnd.r5-", "application/x-vnd.r5.", nullptr };

bool is_reserved_signature(const String &p_signature) {
	String signature = p_signature.to_lower();
	for (int i = 0; RESERVED_SIGNATURE_PREFIXES[i]; i++) {
		if (signature.begins_with(RESERVED_SIGNATURE_PREFIXES[i])) {
			return true;
		}
	}
	return false;
}

#ifdef R5_ENABLED
// A folder the system names (find_directory()), or an empty string.
String r5_folder(R5PlatformFolder p_folder) {
	char path[PATH_MAX];
	return r5_platform_find_folder(p_folder, path, sizeof(path)) ? String::utf8(path) : String();
}
#endif

bool is_reserved_name(const String &p_name) {
	String name = p_name.to_lower();
	for (int i = 0; RESERVED_NAME_PREFIXES[i]; i++) {
		if (name.begins_with(RESERVED_NAME_PREFIXES[i])) {
			return true;
		}
	}
	return false;
}

// A new folder of its own under p_base, made only by this call (like
// mkdtemp()): never one that was there, so removing it later removes
// nothing of anyone else's. Only this account may enter it.
String make_unique_dir(const String &p_base, const String &p_prefix) {
	Ref<DirAccess> da = DirAccess::create(DirAccess::ACCESS_FILESYSTEM);
	if (da->make_dir_recursive(p_base) != OK) {
		return String();
	}
	RandomPCG rng(OS::get_singleton()->get_ticks_usec() ^ (uint64_t(OS::get_singleton()->get_process_id()) << 32) ^ uint64_t(OS::get_singleton()->get_unix_time()));
	for (int attempt = 0; attempt < 16; attempt++) {
		String dir = p_base.path_join(p_prefix + String::num_uint64(rng.rand(), 16) + String::num_uint64(rng.rand(), 16));
#ifdef UNIX_ENABLED
		// Made with mode 0700 (the umask only takes bits away), so there is
		// no moment in which others may enter it.
		if (::mkdir(dir.utf8().get_data(), 0700) == 0) {
			return dir;
		}
		if (errno != EEXIST) {
			return String();
		}
#else
		if (da->make_dir(dir) == OK) {
			return dir;
		}
#endif
	}
	return String();
}

void remove_dir(const String &p_dir) {
	if (p_dir.is_empty()) {
		return;
	}
	Ref<DirAccess> da = DirAccess::open(p_dir);
	if (da.is_valid()) {
		da->erase_contents_recursive();
		da.unref();
		DirAccess::remove_absolute(p_dir);
	}
}

uint32_t version_number(const String &p_part) {
	String digits;
	for (int i = 0; i < p_part.length() && p_part[i] >= '0' && p_part[i] <= '9'; i++) {
		digits += p_part[i];
	}
	return digits.is_empty() ? 0 : digits.to_int();
}

} // namespace
// SPDX-SnippetEnd

// Options

void EditorExportPlatformR5::get_export_options(List<ExportOption> *r_options) const {
	EditorExportPlatformPC::get_export_options(r_options);

	// R5 has no console wrapper (a program started from Terminal writes to
	// it), and debug symbols are not split off for R5 yet.
	for (List<ExportOption>::Element *E = r_options->front(); E;) {
		List<ExportOption>::Element *next = E->next();
		const String option_name = E->get().option.name;
		if (option_name == "debug/export_console_wrapper" || option_name == "debug/export_debug_symbols") {
			r_options->erase(E);
		}
		E = next;
	}

	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "binary_format/architecture", PROPERTY_HINT_ENUM, "x86_64,arm64,rv64"), "x86_64"));

	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "application/signature", PROPERTY_HINT_PLACEHOLDER_TEXT, "application/x-vnd.<vendor>-<name>"), ""));
	r_options->push_back(ExportOption(PropertyInfo(Variant::INT, "application/launch", PROPERTY_HINT_ENUM, "Single,Multiple,Exclusive"), 0));
	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "application/version", PROPERTY_HINT_PLACEHOLDER_TEXT, "Leave empty to use project version"), ""));

	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "package/name", PROPERTY_HINT_PLACEHOLDER_TEXT, "Leave empty to use the project name"), ""));
	r_options->push_back(ExportOption(PropertyInfo(Variant::INT, "package/revision", PROPERTY_HINT_RANGE, "1,1000,1"), 1));
	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "package/summary", PROPERTY_HINT_PLACEHOLDER_TEXT, "Leave empty to use the project description"), ""));
	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "package/description", PROPERTY_HINT_MULTILINE_TEXT), ""));
	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "package/vendor"), "", false, true));
	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "package/packager", PROPERTY_HINT_PLACEHOLDER_TEXT, "Leave empty to use the vendor"), ""));
	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "package/copyright", PROPERTY_HINT_MULTILINE_TEXT), "", false, true));
	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "package/license", PROPERTY_HINT_MULTILINE_TEXT), "", false, true));
	r_options->push_back(ExportOption(PropertyInfo(Variant::STRING, "package/requires", PROPERTY_HINT_MULTILINE_TEXT, "monospace,no_wrap"), R5_DEFAULT_REQUIRES));
}

bool EditorExportPlatformR5::get_export_option_visibility(const EditorExportPreset *p_preset, const String &p_option) const {
	if (p_preset == nullptr) {
		return true;
	}
	if (p_option == "dotnet/embed_build_outputs" || p_option == "custom_template/debug" || p_option == "custom_template/release") {
		return p_preset->are_advanced_options_enabled();
	}
	return true;
}

String EditorExportPlatformR5::get_export_option_warning(const EditorExportPreset *p_preset, const StringName &p_name) const {
	String warning = EditorExportPlatformPC::get_export_option_warning(p_preset, p_name);
	if (!warning.is_empty() || p_preset == nullptr) {
		return warning;
	}

	const String option = p_name;
	const String value = String(p_preset->get(p_name)).strip_edges();
	if (option == "package/vendor" && value.is_empty()) {
		return TTR("A package needs a vendor: the person or group that publishes the game.");
	}
	if (option == "package/copyright" && value.is_empty()) {
		return TTR("A package needs at least one copyright line, one per line.");
	}
	if (option == "package/license" && value.is_empty()) {
		return TTR("A package needs at least one licence, one per line.");
	}
	if (option == "package/name" && !value.is_empty() && !R5HpkgWriter::is_valid_name(value)) {
		return TTR("A package name has only letters, digits, '_', '.' and '+', and does not start with '.'.");
	}
	if (option == "package/name") {
		Ref<EditorExportPreset> preset(const_cast<EditorExportPreset *>(p_preset));
		String error;
		String package_name = _package_name(preset, error);
		if (package_name.is_empty()) {
			return error;
		}
		if (OS::get_singleton()->get_name() == "R5" && _installed(package_name)) {
			return vformat(TTR("A package named \"%s\" is installed on this computer; installing this one replaces it."), package_name);
		}
	}
	if (option == "application/version" && !value.is_empty()) {
		R5HpkgWriter::Version version;
		String error;
		if (!R5HpkgWriter::Version::parse(value, version, error)) {
			return error;
		}
		if (version.to_string() != value) {
			return vformat(TTR("The package version is %s."), version.to_string());
		}
	}
	if (option == "application/signature" && !value.is_empty() && !is_valid_signature(value)) {
		return vformat(TTR("A signature is a MIME type that starts with \"application/\", shorter than %d bytes, with no spaces and none of / < > @ , ; : \" ( ) [ ] ? = \\ after it, for example \"application/x-vnd.studio-game\"."), MIME_TYPE_LENGTH);
	}
	if (option == "application/signature" && !value.is_empty() && is_reserved_signature(value)) {
		return TTR("Signatures that start with application/x-vnd.Be-, x-vnd.Haiku- or x-vnd.r5- belong to the system's own programs.");
	}
	if (option == "package/requires") {
		for (const String &line : lines(value)) {
			R5HpkgWriter::Resolvable resolvable;
			String error;
			if (!R5HpkgWriter::Resolvable::parse(line, resolvable, error)) {
				return error;
			}
		}
	}
	return String();
}

List<String> EditorExportPlatformR5::get_binary_extensions(const Ref<EditorExportPreset> &p_preset) const {
	List<String> list;
	list.push_back("hpkg");
	list.push_back(p_preset->get("binary_format/architecture"));
	return list;
}

String EditorExportPlatformR5::get_template_file_name(const String &p_target, const String &p_arch) const {
	return "r5_" + p_target + "." + p_arch;
}

void EditorExportPlatformR5::get_platform_features(List<String> *r_features) const {
	EditorExportPlatformPC::get_platform_features(r_features);
	r_features->push_back("r5");
	r_features->push_back("haiku");
}

// SPDX-SnippetBegin
// SPDX-SnippetCopyrightText: 2026 R5 Operating System Contributors
// SPDX-License-Identifier: MIT
// Templates

String EditorExportPlatformR5::_find_template(const String &p_file_name, String *r_error) const {
#ifdef R5_ENABLED
	String system_data = r5_folder(R5_PLATFORM_FOLDER_SYSTEM_DATA);
	if (!system_data.is_empty()) {
		String packaged = system_data.path_join(R5_PACKAGE_TEMPLATES).path_join(GODOT_VERSION_FULL_CONFIG).path_join(p_file_name);
		if (FileAccess::exists(packaged)) {
			return packaged;
		}
	}
#endif
	return find_export_template(p_file_name, r_error);
}

String EditorExportPlatformR5::_template_path(const Ref<EditorExportPreset> &p_preset, bool p_debug, String *r_error) const {
	String custom = String(p_preset->get(p_debug ? "custom_template/debug" : "custom_template/release")).strip_edges();
	if (!custom.is_empty()) {
		if (!FileAccess::exists(custom)) {
			if (r_error) {
				*r_error += vformat(TTR("Template file not found: \"%s\"."), custom) + "\n";
			}
			return String();
		}
		return custom;
	}
	return _find_template(get_template_file_name(p_debug ? "debug" : "release", p_preset->get("binary_format/architecture")), r_error);
}
// SPDX-SnippetEnd

bool EditorExportPlatformR5::has_valid_export_configuration(const Ref<EditorExportPreset> &p_preset, String &r_error, bool &r_missing_templates, bool p_debug) const {
	String error;
	bool debug_found = !_template_path(p_preset, true, &error).is_empty();
	bool release_found = !_template_path(p_preset, false, &error).is_empty();

	r_missing_templates = !debug_found && !release_found;
	bool valid = p_debug ? debug_found : (debug_found || release_found);

	if (!error.is_empty()) {
		r_error = error;
	}
	return valid;
}

Error EditorExportPlatformR5::prepare_template(const Ref<EditorExportPreset> &p_preset, bool p_debug, const String &p_path, BitField<EditorExportPlatform::DebugFlags> p_flags) {
	if (!DirAccess::exists(p_path.get_base_dir())) {
		add_message(EXPORT_MESSAGE_ERROR, TTR("Prepare Template"), TTR("The given export path doesn't exist."));
		return ERR_FILE_BAD_PATH;
	}

	String error;
	String template_path = _template_path(p_preset, p_debug, &error);
	if (template_path.is_empty()) {
		add_message(EXPORT_MESSAGE_ERROR, TTR("Prepare Template"), error.strip_edges());
		return ERR_FILE_NOT_FOUND;
	}

	Ref<DirAccess> da = DirAccess::create(DirAccess::ACCESS_FILESYSTEM);
	Error err = da->copy(template_path, p_path, get_chmod_flags());
	if (err != OK) {
		add_message(EXPORT_MESSAGE_ERROR, TTR("Prepare Template"), TTR("Failed to copy export template."));
	}
	return err;
}

bool EditorExportPlatformR5::_is_elf(const String &p_path) {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ);
	return f.is_valid() && f->get_length() >= 4 && f->get_32() == ELF_MAGIC;
}

bool EditorExportPlatformR5::is_executable(const String &p_path) const {
	return _is_elf(p_path);
}

Error EditorExportPlatformR5::fixup_embedded_pck(const String &p_path, int64_t p_embedded_start, int64_t p_embedded_size) {
	// Point the "pck" section of the ELF file (godot_r5.cpp declares it) at
	// the embedded data, as the Linux exporter does; R5 is 64-bit only.
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ_WRITE);
	if (f.is_null()) {
		add_message(EXPORT_MESSAGE_ERROR, TTR("PCK Embedding"), vformat(TTR("Failed to open executable file \"%s\"."), p_path));
		return ERR_CANT_OPEN;
	}
	if (f->get_32() != ELF_MAGIC || f->get_8() != 2) {
		add_message(EXPORT_MESSAGE_ERROR, TTR("PCK Embedding"), TTR("The template is not a 64-bit ELF program."));
		return ERR_FILE_CORRUPT;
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
		add_message(EXPORT_MESSAGE_ERROR, TTR("PCK Embedding"), TTR("Executable file header corrupted."));
		return ERR_FILE_CORRUPT;
	}

	Vector<uint8_t> strings;
	strings.resize(string_data_size + 1);
	f->seek(string_data_pos);
	if (f->get_buffer(strings.ptrw(), string_data_size) != (uint64_t)string_data_size) {
		return ERR_FILE_CORRUPT;
	}
	strings.write[string_data_size] = 0;

	for (int i = 0; i < num_sections; i++) {
		int64_t section_header_pos = section_table_pos + i * section_header_size;
		f->seek(section_header_pos);
		uint32_t name_offset = f->get_32();
		if (name_offset < (uint64_t)string_data_size && strcmp((const char *)strings.ptr() + name_offset, "pck") == 0) {
			f->seek(section_header_pos + 0x18);
			f->store_64(p_embedded_start);
			f->store_64(p_embedded_size);
			return OK;
		}
	}

	add_message(EXPORT_MESSAGE_ERROR, TTR("PCK Embedding"), TTR("Executable \"pck\" section not found."));
	return ERR_FILE_CORRUPT;
}

// SPDX-SnippetBegin
// SPDX-SnippetCopyrightText: 2026 R5 Operating System Contributors
// SPDX-License-Identifier: MIT
// The package

String EditorExportPlatformR5::_app_name(const Ref<EditorExportPreset> &p_preset) const {
	String app = OS::get_singleton()->get_safe_dir_name(String(get_project_setting(p_preset, "application/config/name")).strip_edges());
	// A dot would cut the .pck name short (it is the program's name
	// without its extension).
	app = app.replace(".", " ").strip_edges();
	// "<Game>.pck" must fit in a file name.
	app = cut_utf8(app, FILE_NAME_BYTES - 4).strip_edges();
	return app.is_empty() ? String("Unnamed") : app;
}

String EditorExportPlatformR5::_signature(const Ref<EditorExportPreset> &p_preset) const {
	String signature = String(p_preset->get("application/signature")).strip_edges();
	if (!signature.is_empty()) {
		return signature;
	}
	// application/x-vnd.<vendor>-<game>, so two vendors' games of the same
	// name differ. A name with no letters or digits left gets one made
	// from the project's name.
	String vendor = R5HpkgWriter::make_name(String(p_preset->get("package/vendor"))).replace("_", "-");
	String subtype = R5HpkgWriter::make_name(_app_name(p_preset)).replace("_", "-");
	if (subtype.is_empty()) {
		subtype = "game-" + String::num_uint64(String(get_project_setting(p_preset, "application/config/name")).hash(), 16);
	}
	signature = "application/x-vnd." + (vendor.is_empty() ? String("godot") : vendor) + "-" + subtype;
	return cut_utf8(signature, MIME_TYPE_LENGTH - 1).trim_suffix("-");
}

String EditorExportPlatformR5::_package_name(const Ref<EditorExportPreset> &p_preset, String &r_error) const {
	String package_name = String(p_preset->get("package/name")).strip_edges();
	if (package_name.is_empty()) {
		package_name = R5HpkgWriter::make_name(_app_name(p_preset)).left(R5HpkgWriter::MAX_NAME_LENGTH).trim_suffix("_");
	}
	if (package_name.is_empty()) {
		package_name = "game_" + String::num_uint64(String(get_project_setting(p_preset, "application/config/name")).hash(), 16);
	}
	if (!R5HpkgWriter::is_valid_name(package_name)) {
		r_error = vformat(TTR("The package name \"%s\" may only have letters, digits, '_', '.' and '+', and may not start with '.'."), package_name);
		return String();
	}
	if (is_reserved_name(package_name)) {
		r_error = vformat(TTR("The package name \"%s\" starts like a system package (haiku, godot, r5); choose another in Package > Name."), package_name);
		return String();
	}
	return package_name;
}

bool EditorExportPlatformR5::_installed(const String &p_name) {
#ifdef R5_ENABLED
	const R5PlatformFolder folders[] = { R5_PLATFORM_FOLDER_SYSTEM_PACKAGES, R5_PLATFORM_FOLDER_USER_PACKAGES };
	for (R5PlatformFolder folder : folders) {
		String path = r5_folder(folder);
		Ref<DirAccess> da = path.is_empty() ? Ref<DirAccess>() : DirAccess::open(path);
		if (da.is_null()) {
			continue;
		}
		for (const String &file : da->get_files()) {
			if (file.begins_with(p_name + "-") && file.ends_with(".hpkg")) {
				return true;
			}
		}
	}
#endif
	return false;
}

String EditorExportPlatformR5::_version(const Ref<EditorExportPreset> &p_preset) const {
	String version = String(p_preset->get("application/version")).strip_edges();
	if (version.is_empty()) {
		version = String(get_project_setting(p_preset, "application/config/version")).strip_edges();
	}
	return version.is_empty() ? String("1.0") : version;
}

bool EditorExportPlatformR5::_make_package_info(const Ref<EditorExportPreset> &p_preset, R5HpkgWriter::PackageInfo &r_info, String &r_error) const {
	String app = _app_name(p_preset);

	r_info.name = _package_name(p_preset, r_error);
	if (r_info.name.is_empty()) {
		return false;
	}
	String signature = _signature(p_preset);
	if (!is_valid_signature(signature)) {
		r_error = vformat(TTR("The signature \"%s\" is not a valid program signature."), signature);
		return false;
	}
	if (is_reserved_signature(signature)) {
		r_error = vformat(TTR("The signature \"%s\" is one of the system's own (x-vnd.Be-, x-vnd.Haiku-, x-vnd.r5-); choose another in Application > Signature or another vendor."), signature);
		return false;
	}

	String version = _version(p_preset);
	if (!R5HpkgWriter::Version::parse(version, r_info.version, r_error)) {
		r_error = vformat(TTR("Version \"%s\": %s"), version, r_error);
		return false;
	}
	// The package revision is the preset's; a revision in the version
	// text itself is the person's choice and wins.
	if (r_info.version.revision == 0) {
		r_info.version.revision = MAX(1, int(p_preset->get("package/revision")));
	}

	String description = String(get_project_setting(p_preset, "application/config/description")).strip_edges();
	r_info.summary = String(p_preset->get("package/summary")).strip_edges();
	if (r_info.summary.is_empty()) {
		r_info.summary = description.get_slicec('\n', 0).strip_edges();
	}
	if (r_info.summary.is_empty()) {
		r_info.summary = app;
	}
	r_info.description = String(p_preset->get("package/description")).strip_edges();
	if (r_info.description.is_empty()) {
		r_info.description = description.is_empty() ? r_info.summary : description;
	}

	r_info.vendor = String(p_preset->get("package/vendor")).strip_edges();
	r_info.packager = String(p_preset->get("package/packager")).strip_edges();
	if (r_info.packager.is_empty()) {
		r_info.packager = r_info.vendor;
	}
	r_info.copyrights = lines(p_preset->get("package/copyright"));
	r_info.licenses = lines(p_preset->get("package/license"));

	String arch = p_preset->get("binary_format/architecture");
	if (arch == "arm64") {
		r_info.architecture = R5HpkgWriter::ARCHITECTURE_ARM64;
	} else if (arch == "rv64") {
		r_info.architecture = R5HpkgWriter::ARCHITECTURE_RISCV64;
	} else {
		r_info.architecture = R5HpkgWriter::ARCHITECTURE_X86_64;
	}

	R5HpkgWriter::Resolvable self;
	self.name = r_info.name;
	self.op = R5HpkgWriter::OP_EQUAL;
	self.version = r_info.version;
	r_info.provides.push_back(self);
	String app_entity = R5HpkgWriter::make_name(app);
	if (!app_entity.is_empty()) {
		R5HpkgWriter::Resolvable app_provides = self;
		app_provides.name = "app:" + app_entity;
		r_info.provides.push_back(app_provides);
	}

	for (const String &line : lines(p_preset->get("package/requires"))) {
		R5HpkgWriter::Resolvable requirement;
		if (!R5HpkgWriter::Resolvable::parse(line, requirement, r_error)) {
			return false;
		}
		r_info.requirements.push_back(requirement);
	}

	r_error = r_info.validate().strip_edges();
	return r_error.is_empty();
}

Error EditorExportPlatformR5::_add_app_attributes(R5HpkgWriter &p_writer, int p_entry, const Ref<EditorExportPreset> &p_preset) {
	// What BAppFileInfo reads (Haiku's AppFileInfo.cpp). In the package
	// they are file attributes, so the program file itself is unchanged.
	Error err = p_writer.add_attribute(p_entry, "BEOS:TYPE", TYPE_MIME_STRING, string_bytes("application/x-vnd.Be-elfexecutable"));
	if (err == OK) {
		err = p_writer.add_attribute(p_entry, "BEOS:APP_SIG", TYPE_MIME_STRING, string_bytes(_signature(p_preset)));
	}
	if (err != OK) {
		return err;
	}

	// B_SINGLE_LAUNCH 0, B_MULTIPLE_LAUNCH 1, B_EXCLUSIVE_LAUNCH 2.
	Vector<uint8_t> flags;
	flags.resize(4);
	put_le32(flags.ptrw(), CLAMP(int(p_preset->get("application/launch")), 0, 2));
	err = p_writer.add_attribute(p_entry, "BEOS:APP_FLAGS", TYPE_APP_FLAGS, flags);
	if (err != OK) {
		return err;
	}

	// One version_info: major, middle, minor, variety, internal, then
	// short_info[64] and long_info[256].
	R5HpkgWriter::Version version;
	String error;
	if (!R5HpkgWriter::Version::parse(_version(p_preset), version, error)) {
		return ERR_INVALID_PARAMETER;
	}
	String text = version.to_string();

	Vector<uint8_t> info;
	info.resize(5 * 4 + 64 + 256);
	memset(info.ptrw(), 0, info.size());
	put_le32(info.ptrw() + 0, version_number(version.major));
	put_le32(info.ptrw() + 4, version_number(version.minor));
	put_le32(info.ptrw() + 8, version_number(version.micro));
	put_le32(info.ptrw() + 12, APPV_FINAL);
	put_le32(info.ptrw() + 16, version.revision);
	CharString short_info = text.utf8();
	memcpy(info.ptrw() + 20, short_info.get_data(), MIN(short_info.length(), 63));
	CharString long_info = (_app_name(p_preset) + " " + text).utf8();
	memcpy(info.ptrw() + 84, long_info.get_data(), MIN(long_info.length(), 255));
	return p_writer.add_attribute(p_entry, "BEOS:APP_VERSION", TYPE_VERSION_INFO, info);
}

Error EditorExportPlatformR5::_add_folder(R5HpkgWriter &p_writer, int p_parent, const String &p_folder, const String &p_executable, int *r_executable) {
	Ref<DirAccess> da = DirAccess::open(p_folder);
	if (da.is_null()) {
		return ERR_FILE_CANT_OPEN;
	}

	// Sorted, so the same project gives the same package.
	PackedStringArray directories = da->get_directories();
	PackedStringArray files = da->get_files();
	directories.sort();
	files.sort();

	for (const String &file_name : files) {
		String path = p_folder.path_join(file_name);
		int entry = -1;
		Error err = p_writer.add_file(p_parent, file_name, path, _is_elf(path) ? 0755 : 0644, &entry);
		if (err != OK) {
			return err;
		}
		if (file_name == p_executable && r_executable) {
			*r_executable = entry;
		}
	}
	for (const String &dir_name : directories) {
		int entry = p_writer.add_directory(p_parent, dir_name);
		if (entry < 0) {
			return ERR_INVALID_PARAMETER;
		}
		Error err = _add_folder(p_writer, entry, p_folder.path_join(dir_name), String(), nullptr);
		if (err != OK) {
			return err;
		}
	}
	return OK;
}

Error EditorExportPlatformR5::_export_package(const Ref<EditorExportPreset> &p_preset, bool p_debug, const String &p_path, BitField<EditorExportPlatform::DebugFlags> p_flags) {
	ExportNotifier notifier(*this, p_preset, p_debug, p_path, p_flags);

	R5HpkgWriter::PackageInfo info;
	String error;
	if (!_make_package_info(p_preset, info, error)) {
		add_message(EXPORT_MESSAGE_ERROR, TTR("Package"), error);
		return ERR_INVALID_PARAMETER;
	}

	// The game as a folder first: the program, its .pck (unless embedded)
	// and any GDExtension libraries, in a new folder of this export's own.
	String app = _app_name(p_preset);
	String temp = make_unique_dir(EditorPaths::get_singleton()->get_temp_dir(), "r5_package-");
	if (temp.is_empty()) {
		add_message(EXPORT_MESSAGE_ERROR, TTR("Package"), vformat(TTR("Could not create a temporary directory in \"%s\"."), EditorPaths::get_singleton()->get_temp_dir()));
		return ERR_CANT_CREATE;
	}

	Error err = EditorExportPlatformPC::export_project(p_preset, p_debug, temp.path_join(app), p_flags, false);
	if (err == OK) {
		// apps/<Game>/<Game>, a Deskbar menu entry, and the package's own
		// .PackageInfo, as Haiku's packages have it.
		R5HpkgWriter writer;
		err = writer.begin(p_path);
		int executable = -1;
		if (err == OK) {
			int apps = writer.add_directory(-1, "apps");
			int folder = apps < 0 ? -1 : writer.add_directory(apps, app);
			err = folder < 0 ? ERR_INVALID_PARAMETER : _add_folder(writer, folder, temp, app, &executable);
		}
		if (err == OK && executable < 0) {
			err = ERR_FILE_NOT_FOUND;
			add_message(EXPORT_MESSAGE_ERROR, TTR("Package"), vformat(TTR("The program \"%s\" is missing from the export."), app));
		}
		if (err == OK) {
			err = _add_app_attributes(writer, executable, p_preset);
		}
		if (err == OK) {
			int data = writer.add_directory(-1, "data");
			int deskbar = data < 0 ? -1 : writer.add_directory(data, "deskbar");
			int menu = deskbar < 0 ? -1 : writer.add_directory(deskbar, "menu");
			int applications = menu < 0 ? -1 : writer.add_directory(menu, "Applications");
			if (applications < 0 || writer.add_symlink(applications, app, "../../../../apps/" + app + "/" + app) < 0) {
				err = ERR_INVALID_PARAMETER;
			}
		}
		if (err == OK) {

			CharString package_info = info.to_text().utf8();
			Vector<uint8_t> bytes;
			bytes.resize(package_info.length());
			memcpy(bytes.ptrw(), package_info.get_data(), package_info.length());
			err = writer.add_file_data(-1, ".PackageInfo", bytes, 0644);
		}
		if (err == OK) {
			err = writer.finish(info);
		} else {
			writer.abort();
		}
		if (err != OK && !writer.get_error().is_empty()) {
			add_message(EXPORT_MESSAGE_ERROR, TTR("Package"), writer.get_error());
		}
	}

	remove_dir(temp);
	return err;
}

Error EditorExportPlatformR5::export_project(const Ref<EditorExportPreset> &p_preset, bool p_debug, const String &p_path, BitField<EditorExportPlatform::DebugFlags> p_flags, bool p_notify) {
	if (p_path.get_extension().to_lower() == "hpkg") {
		return _export_package(p_preset, p_debug, p_path, p_flags);
	}
	return EditorExportPlatformPC::export_project(p_preset, p_debug, p_path, p_flags, p_notify);
}
// SPDX-SnippetEnd

// Run on this computer, when the editor runs on R5

Ref<Texture2D> EditorExportPlatformR5::get_run_icon() const {
	return run_icon;
}

bool EditorExportPlatformR5::poll_export() {
	Ref<EditorExportPreset> preset = EditorExport::get_singleton()->get_runnable_preset_for_platform(this);

	int previous = menu_options;
	menu_options = (preset.is_valid() && OS::get_singleton()->get_name() == "R5") ? 1 : 0;
	if (run_pid != 0) {
		if (menu_options == 0 || !OS::get_singleton()->is_process_running(run_pid)) {
			cleanup();
		} else {
			menu_options += 1;
		}
	}
	return menu_options != previous;
}

Ref<Texture2D> EditorExportPlatformR5::get_option_icon(int p_index) const {
	return p_index == 1 ? Ref<Texture2D>(stop_icon) : EditorExportPlatform::get_option_icon(p_index);
}

int EditorExportPlatformR5::get_options_count() const {
	return menu_options;
}

String EditorExportPlatformR5::get_option_label(int p_index) const {
	return p_index ? TTR("Stop") : TTR("Run on this computer");
}

String EditorExportPlatformR5::get_option_tooltip(int p_index) const {
	return p_index ? TTR("Stop the exported game") : TTR("Export the game for R5 and run it on this computer");
}

void EditorExportPlatformR5::cleanup() {
	if (run_pid != 0 && OS::get_singleton()->is_process_running(run_pid)) {
		OS::get_singleton()->kill(run_pid);
	}
	run_pid = 0;
	remove_dir(run_dir);
	run_dir = String();
}

Error EditorExportPlatformR5::run(const Ref<EditorExportPreset> &p_preset, int p_device, BitField<EditorExportPlatform::DebugFlags> p_debug_flags) {
	cleanup();
	if (p_device) { // Stop.
		return OK;
	}

	EditorProgress ep("run", TTR("Running..."), 2);

	// A new folder of this run's own; cleanup() removes it.
	String dest = make_unique_dir(EditorPaths::get_singleton()->get_temp_dir(), "r5_run-");
	if (dest.is_empty()) {
		EditorNode::get_singleton()->show_warning(TTR("Could not create temp directory:") + "\n" + EditorPaths::get_singleton()->get_temp_dir());
		return ERR_CANT_CREATE;
	}
	run_dir = dest;

	if (ep.step(TTR("Exporting project..."), 1)) {
		return ERR_SKIP;
	}
	String path = dest.path_join(_app_name(p_preset));
	Error err = export_project(p_preset, true, path, p_debug_flags);
	if (err != OK) {
		return err;
	}

	ep.step(TTR("Starting project..."), 2);
	List<String> args;
	for (const String &arg : gen_export_flags(p_debug_flags)) {
		args.push_back(arg);
	}
	return OS::get_singleton()->create_process(path, args, &run_pid);
}

void EditorExportPlatformR5::initialize() {
	if (EditorNode::get_singleton()) {
		Ref<Image> img = memnew(Image);
		const bool upsample = !Math::is_equal_approx(Math::round(EDSCALE), EDSCALE);

		ImageLoaderSVG::create_image_from_string(img, _r5_logo_svg, EDSCALE, upsample, HashMap<Color, Color>());
		set_logo(ImageTexture::create_from_image(img));
		run_icon = ImageTexture::create_from_image(img);

		Ref<Theme> theme = EditorNode::get_singleton()->get_editor_theme();
		if (theme.is_valid()) {
			stop_icon = theme->get_icon(SNAME("Stop"), EditorStringName(EditorIcons));
		} else {
			stop_icon.instantiate();
		}
	}
}
