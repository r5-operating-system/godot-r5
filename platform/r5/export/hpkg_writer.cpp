/* SPDX-License-Identifier: MIT */
/* SPDX-FileCopyrightText: 2026 R5 Operating System Contributors */

#include "hpkg_writer.h"

#include "core/io/dir_access.h"
#include "core/os/os.h"

#include <zlib.h>

// Format constants, from Haiku's description of the format
// (docs/develop/packages/FileFormat.rst) and HPKGDefs.h.
namespace {

const uint32_t HPKG_MAGIC = 0x68706b67; // 'hpkg'
const uint16_t HPKG_VERSION = 2;
const uint16_t HPKG_MINOR_VERSION = 1;
const uint16_t HPKG_HEADER_SIZE = 80; // struct hpkg_header, no padding
const uint16_t HPKG_COMPRESSION_ZLIB = 1;
const uint32_t HPKG_CHUNK_SIZE = 64 * 1024;
const uint64_t HPKG_MAX_INLINE_DATA_SIZE = 8;

// Attribute types.
const uint32_t TYPE_UINT = 2;
const uint32_t TYPE_STRING = 3;
const uint32_t TYPE_RAW = 4;

// Encodings.
const uint32_t ENCODING_INT_8 = 0;
const uint32_t ENCODING_INT_16 = 1;
const uint32_t ENCODING_INT_32 = 2;
const uint32_t ENCODING_INT_64 = 3;
const uint32_t ENCODING_STRING_INLINE = 0;
const uint32_t ENCODING_RAW_INLINE = 0;
const uint32_t ENCODING_RAW_HEAP = 1;

// Attribute IDs (Haiku's PackageAttributes.h).
const uint32_t ID_DIRECTORY_ENTRY = 0;
const uint32_t ID_FILE_TYPE = 1;
const uint32_t ID_FILE_PERMISSIONS = 2;
const uint32_t ID_FILE_MTIME = 6;
const uint32_t ID_FILE_ATTRIBUTE = 11;
const uint32_t ID_FILE_ATTRIBUTE_TYPE = 12;
const uint32_t ID_DATA = 13;
const uint32_t ID_SYMLINK_PATH = 14;
const uint32_t ID_PACKAGE_NAME = 15;
const uint32_t ID_PACKAGE_SUMMARY = 16;
const uint32_t ID_PACKAGE_DESCRIPTION = 17;
const uint32_t ID_PACKAGE_VENDOR = 18;
const uint32_t ID_PACKAGE_PACKAGER = 19;
const uint32_t ID_PACKAGE_ARCHITECTURE = 21;
const uint32_t ID_PACKAGE_VERSION_MAJOR = 22;
const uint32_t ID_PACKAGE_VERSION_MINOR = 23;
const uint32_t ID_PACKAGE_VERSION_MICRO = 24;
const uint32_t ID_PACKAGE_VERSION_REVISION = 25;
const uint32_t ID_PACKAGE_COPYRIGHT = 26;
const uint32_t ID_PACKAGE_LICENSE = 27;
const uint32_t ID_PACKAGE_PROVIDES = 28;
const uint32_t ID_PACKAGE_REQUIRES = 29;
const uint32_t ID_PACKAGE_RESOLVABLE_OPERATOR = 34;
const uint32_t ID_PACKAGE_VERSION_PRE_RELEASE = 36;

const char *const OPERATORS[] = { "<", "<=", "==", "!=", ">=", ">" };

void put_be16(uint8_t *p_out, uint16_t p_value) {
	p_out[0] = p_value >> 8;
	p_out[1] = p_value & 0xff;
}

void put_be32(uint8_t *p_out, uint32_t p_value) {
	for (int i = 0; i < 4; i++) {
		p_out[i] = (p_value >> (24 - 8 * i)) & 0xff;
	}
}

void put_be64(uint8_t *p_out, uint64_t p_value) {
	for (int i = 0; i < 8; i++) {
		p_out[i] = (p_value >> (56 - 8 * i)) & 0xff;
	}
}

// <entity_name_char>: anything but '-', '/', '=', '!', '<', '>' and white space.
bool is_entity_char(char32_t p_c) {
	return p_c > ' ' && p_c != '-' && p_c != '/' && p_c != '=' && p_c != '!' && p_c != '<' && p_c != '>' && p_c != 0x7f;
}

bool is_version_part(const String &p_part, bool p_dot_allowed) {
	if (p_part.is_empty()) {
		return false;
	}
	for (int i = 0; i < p_part.length(); i++) {
		char32_t c = p_part[i];
		bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (p_dot_allowed && c == '.');
		if (!ok) {
			return false;
		}
	}
	return true;
}

String quote(const String &p_text) {
	return "\"" + p_text.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n") + "\"";
}

} // namespace

// Version and resolvables

bool R5HpkgWriter::Version::parse(const String &p_text, Version &r_version, String &r_error) {
	r_version = Version();
	String text = p_text.strip_edges();
	if (text.is_empty()) {
		r_error = "The version is empty.";
		return false;
	}

	int dash = text.rfind_char('-');
	if (dash >= 0 && !text.contains_char('~') && !text.substr(dash + 1).is_valid_int()) {
		// "1.0.0-beta", as many projects write it: in a package version
		// that is the pre-release "1.0.0~beta" (a "-" is the revision).
		text = text.substr(0, dash) + "~" + text.substr(dash + 1);
		dash = -1;
	}
	if (dash >= 0) {
		String revision = text.substr(dash + 1);
		if (!revision.is_valid_int() || revision.to_int() <= 0) {
			r_error = vformat("The revision \"%s\" is not a number above 0.", revision);
			return false;
		}
		r_version.revision = revision.to_int();
		text = text.substr(0, dash);
	}

	int tilde = text.find_char('~');
	if (tilde >= 0) {
		r_version.pre_release = text.substr(tilde + 1);
		text = text.substr(0, tilde);
		if (!is_version_part(r_version.pre_release, true)) {
			r_error = vformat("The pre-release part \"%s\" may only have letters, digits, '_' and '.'.", r_version.pre_release);
			return false;
		}
	}

	int dot = text.find_char('.');
	r_version.major = dot >= 0 ? text.substr(0, dot) : text;
	if (dot >= 0) {
		String rest = text.substr(dot + 1);
		int dot2 = rest.find_char('.');
		r_version.minor = dot2 >= 0 ? rest.substr(0, dot2) : rest;
		if (dot2 >= 0) {
			r_version.micro = rest.substr(dot2 + 1);
		}
	}

	if (!is_version_part(r_version.major, false) || (dot >= 0 && !is_version_part(r_version.minor, false)) || (!r_version.micro.is_empty() && !is_version_part(r_version.micro, true)) || text.ends_with(".")) {
		r_error = vformat("The version \"%s\" is not major.minor.micro of letters, digits and '_'.", p_text.strip_edges());
		return false;
	}
	return true;
}

String R5HpkgWriter::Version::to_string() const {
	String text = major;
	if (!minor.is_empty()) {
		text += "." + minor;
	}
	if (!micro.is_empty()) {
		text += "." + micro;
	}
	if (!pre_release.is_empty()) {
		text += "~" + pre_release;
	}
	if (revision > 0) {
		text += "-" + itos(revision);
	}
	return text;
}

bool R5HpkgWriter::Resolvable::parse(const String &p_text, Resolvable &r_resolvable, String &r_error) {
	r_resolvable = Resolvable();
	String text = p_text.strip_edges();

	int name_end = 0;
	while (name_end < text.length() && is_entity_char(text[name_end])) {
		name_end++;
	}
	r_resolvable.name = text.substr(0, name_end);
	if (r_resolvable.name.is_empty()) {
		r_error = vformat("\"%s\" does not start with a name.", text);
		return false;
	}

	String rest = text.substr(name_end).strip_edges();
	if (rest.is_empty()) {
		return true;
	}

	// The longest operator first ("<=" before "<").
	static const int order[] = { OP_LESS_EQUAL, OP_GREATER_EQUAL, OP_EQUAL, OP_NOT_EQUAL, OP_LESS, OP_GREATER };
	for (int op : order) {
		if (rest.begins_with(OPERATORS[op])) {
			r_resolvable.op = Operator(op);
			rest = rest.substr(strlen(OPERATORS[op])).strip_edges();
			break;
		}
	}
	// "=" alone, as a .PackageInfo writes provides.
	if (r_resolvable.op == OP_NONE && rest.begins_with("=")) {
		r_resolvable.op = OP_EQUAL;
		rest = rest.substr(1).strip_edges();
	}
	if (r_resolvable.op == OP_NONE) {
		r_error = vformat("\"%s\": expected <, <=, ==, !=, >= or > after the name.", text);
		return false;
	}
	return Version::parse(rest, r_resolvable.version, r_error);
}

String R5HpkgWriter::Resolvable::to_string() const {
	if (op == OP_NONE) {
		return name;
	}
	return name + " " + OPERATORS[op] + " " + version.to_string();
}

bool R5HpkgWriter::is_valid_name(const String &p_name) {
	// Stricter than Haiku's <entity_name_char>: the name becomes part of
	// file names, so no '.' first (".", "..") and only plain characters.
	if (p_name.is_empty() || p_name.length() > MAX_NAME_LENGTH || p_name[0] == '.') {
		return false;
	}
	for (int i = 0; i < p_name.length(); i++) {
		char32_t c = p_name[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '+')) {
			return false;
		}
	}
	return true;
}

String R5HpkgWriter::make_name(const String &p_text) {
	String name;
	bool gap = false;
	for (int i = 0; i < p_text.length(); i++) {
		char32_t c = p_text[i];
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
			name += c;
			gap = false;
		} else if (c >= 'A' && c <= 'Z') {
			name += char32_t(c - 'A' + 'a');
			gap = false;
		} else if (!gap && !name.is_empty()) {
			name += "_";
			gap = true;
		}
	}
	while (name.ends_with("_")) {
		name = name.substr(0, name.length() - 1);
	}
	return name;
}

String R5HpkgWriter::PackageInfo::validate() const {
	String errors;
	if (!is_valid_name(name)) {
		errors += vformat("The package name \"%s\" must be letters, digits, '_', '.' or '+', not start with '.', and have at most %d characters.", name, MAX_NAME_LENGTH) + "\n";
	}
	if (summary.strip_edges().is_empty() || summary.contains_char('\n')) {
		errors += "The summary must be one line, not empty.\n";
	}
	if (description.strip_edges().is_empty()) {
		errors += "The description is empty.\n";
	}
	if (vendor.strip_edges().is_empty() || vendor.contains_char('\n')) {
		errors += "The vendor must be one line, not empty.\n";
	}
	if (packager.strip_edges().is_empty() || packager.contains_char('\n')) {
		errors += "The packager must be one line, not empty.\n";
	}
	if (version.major.is_empty()) {
		errors += "The version is empty.\n";
	}
	if (copyrights.is_empty()) {
		errors += "The package needs at least one copyright line.\n";
	}
	if (licenses.is_empty()) {
		errors += "The package needs at least one licence.\n";
	}
	if (provides.is_empty()) {
		errors += "The package provides nothing.\n";
	}
	for (const Resolvable &r : provides) {
		if (r.op != OP_NONE && r.op != OP_EQUAL) {
			errors += vformat("\"%s\": what a package provides can only have \"=\".", r.to_string()) + "\n";
		}
	}
	return errors;
}

String R5HpkgWriter::PackageInfo::to_text() const {
	static const char *arch_names[] = { "any", "x86", "x86_gcc2", "source", "x86_64", "ppc", "arm", "m68k", "sparc", "arm64", "riscv64" };
	String text;
	text += "name\t\t\t" + name + "\n";
	text += "version\t\t\t" + version.to_string() + "\n";
	text += "architecture\t" + String(arch_names[architecture]) + "\n";
	text += "summary\t\t\t" + quote(summary) + "\n";
	text += "description\t\t" + quote(description) + "\n";
	text += "packager\t\t" + quote(packager) + "\n";
	text += "vendor\t\t\t" + quote(vendor) + "\n";
	text += "copyrights {\n";
	for (const String &c : copyrights) {
		text += "\t" + quote(c) + "\n";
	}
	text += "}\nlicenses {\n";
	for (const String &l : licenses) {
		text += "\t" + quote(l) + "\n";
	}
	text += "}\nprovides {\n";
	for (const Resolvable &r : provides) {
		text += "\t" + (r.op == OP_NONE ? r.name : r.name + " = " + r.version.to_string()) + "\n";
	}
	text += "}\nrequires {\n";
	for (const Resolvable &r : requirements) {
		text += "\t" + r.to_string() + "\n";
	}
	text += "}\n";
	return text;
}

// Writing

R5HpkgWriter::~R5HpkgWriter() {
	if (file.is_valid()) {
		abort();
	}
}

Error R5HpkgWriter::_fail(Error p_error, const String &p_message) {
	if (error.is_empty()) {
		error = p_message;
	}
	return p_error;
}

Error R5HpkgWriter::begin(const String &p_path) {
	// The package is written next to its place as "<path>.part" and
	// renamed when it is complete, so a failed export leaves an older
	// package as it was.
	path = p_path;
	part_path = p_path + ".part";
	file = FileAccess::open(part_path, FileAccess::WRITE);
	if (file.is_null()) {
		return _fail(ERR_FILE_CANT_OPEN, vformat("Could not create \"%s\".", part_path));
	}
	mtime = OS::get_singleton()->get_unix_time();

	// The header is written last; leave room for it.
	uint8_t zero[HPKG_HEADER_SIZE] = {};
	file->store_buffer(zero, HPKG_HEADER_SIZE);

	chunk.reserve(HPKG_CHUNK_SIZE);
	compressed.resize(compressBound(HPKG_CHUNK_SIZE));
	return OK;
}

void R5HpkgWriter::abort() {
	if (file.is_valid()) {
		file.unref();
		DirAccess::remove_absolute(part_path);
	}
}

int R5HpkgWriter::_add_entry(int p_parent, const String &p_name, EntryType p_type, uint32_t p_permissions) {
	// A name is one file name: not "." or "..", no '/', at most 255
	// bytes (B_FILE_NAME_LENGTH with its end byte).
	if (p_name.is_empty() || p_name == "." || p_name == ".." || p_name.contains_char('/') || p_name.utf8().length() > 255) {
		_fail(ERR_INVALID_PARAMETER, vformat("Invalid entry name \"%s\".", p_name));
		return -1;
	}
	if (p_parent >= (int)entries.size() || (p_parent >= 0 && entries[p_parent].type != ENTRY_DIRECTORY)) {
		_fail(ERR_INVALID_PARAMETER, vformat("Invalid parent for \"%s\".", p_name));
		return -1;
	}

	Entry entry;
	entry.name = p_name;
	entry.type = p_type;
	entry.permissions = p_permissions;
	entry.mtime = mtime;
	int index = entries.size();
	entries.push_back(entry);
	if (p_parent < 0) {
		root_entries.push_back(index);
	} else {
		entries[p_parent].children.push_back(index);
	}
	return index;
}

int R5HpkgWriter::add_directory(int p_parent, const String &p_name) {
	return _add_entry(p_parent, p_name, ENTRY_DIRECTORY, 0755);
}

int R5HpkgWriter::add_symlink(int p_parent, const String &p_name, const String &p_target) {
	int index = _add_entry(p_parent, p_name, ENTRY_SYMLINK, 0777);
	if (index >= 0) {
		entries[index].symlink = p_target;
	}
	return index;
}

Error R5HpkgWriter::add_file(int p_parent, const String &p_name, const String &p_source_path, uint32_t p_permissions, int *r_entry) {
	ERR_FAIL_COND_V(file.is_null(), ERR_UNCONFIGURED);
	Ref<FileAccess> source = FileAccess::open(p_source_path, FileAccess::READ);
	if (source.is_null()) {
		return _fail(ERR_FILE_CANT_READ, vformat("Could not read \"%s\".", p_source_path));
	}

	int index = _add_entry(p_parent, p_name, ENTRY_FILE, p_permissions);
	if (index < 0) {
		return _fail(ERR_INVALID_PARAMETER, vformat("Invalid entry \"%s\".", p_name));
	}
	uint64_t modified = FileAccess::get_modified_time(p_source_path);
	if (modified > 0) {
		entries[index].mtime = modified;
	}

	uint64_t size = source->get_length();
	Data &data = entries[index].data;
	data.size = size;
	if (size <= HPKG_MAX_INLINE_DATA_SIZE) {
		data.inline_bytes.resize(size);
		if (size > 0 && source->get_buffer(data.inline_bytes.ptrw(), size) != size) {
			return _fail(ERR_FILE_CANT_READ, vformat("Could not read \"%s\".", p_source_path));
		}
	} else {
		data.heap_offset = heap_uncompressed;
		Vector<uint8_t> buffer;
		buffer.resize(1024 * 1024);
		uint64_t left = size;
		while (left > 0) {
			uint64_t want = MIN(left, (uint64_t)buffer.size());
			if (source->get_buffer(buffer.ptrw(), want) != want) {
				return _fail(ERR_FILE_CANT_READ, vformat("Could not read \"%s\".", p_source_path));
			}
			Error err = _heap_append(buffer.ptr(), want);
			if (err != OK) {
				return err;
			}
			left -= want;
		}
	}
	if (r_entry) {
		*r_entry = index;
	}
	return OK;
}

Error R5HpkgWriter::add_file_data(int p_parent, const String &p_name, const Vector<uint8_t> &p_data, uint32_t p_permissions, int *r_entry) {
	ERR_FAIL_COND_V(file.is_null(), ERR_UNCONFIGURED);
	int index = _add_entry(p_parent, p_name, ENTRY_FILE, p_permissions);
	if (index < 0) {
		return _fail(ERR_INVALID_PARAMETER, vformat("Invalid entry \"%s\".", p_name));
	}
	Error err = _store_data(p_data.ptr(), p_data.size(), entries[index].data);
	if (err == OK && r_entry) {
		*r_entry = index;
	}
	return err;
}

Error R5HpkgWriter::add_attribute(int p_entry, const String &p_name, uint32_t p_type, const Vector<uint8_t> &p_data) {
	if (p_entry < 0 || p_entry >= (int)entries.size() || p_name.is_empty()) {
		return _fail(ERR_INVALID_PARAMETER, vformat("Invalid attribute \"%s\".", p_name));
	}
	EntryAttribute attribute;
	attribute.name = p_name;
	attribute.type = p_type;
	Error err = _store_data(p_data.ptr(), p_data.size(), attribute.data);
	if (err == OK) {
		entries[p_entry].attributes.push_back(attribute);
	}
	return err;
}

Error R5HpkgWriter::_store_data(const uint8_t *p_data, uint64_t p_size, Data &r_data) {
	r_data.size = p_size;
	if (p_size <= HPKG_MAX_INLINE_DATA_SIZE) {
		r_data.inline_bytes.resize(p_size);
		if (p_size > 0) {
			memcpy(r_data.inline_bytes.ptrw(), p_data, p_size);
		}
		return OK;
	}
	r_data.heap_offset = heap_uncompressed;
	return _heap_append(p_data, p_size);
}

Error R5HpkgWriter::_heap_append(const uint8_t *p_data, uint64_t p_size) {
	while (p_size > 0) {
		uint64_t room = HPKG_CHUNK_SIZE - chunk.size();
		uint64_t take = MIN(room, p_size);
		uint32_t at = chunk.size();
		chunk.resize(at + take);
		memcpy(chunk.ptr() + at, p_data, take);
		p_data += take;
		p_size -= take;
		heap_uncompressed += take;
		if (chunk.size() == HPKG_CHUNK_SIZE) {
			Error err = _flush_chunk();
			if (err != OK) {
				return err;
			}
		}
	}
	return OK;
}

Error R5HpkgWriter::_flush_chunk() {
	if (chunk.is_empty()) {
		return OK;
	}
	// A chunk is stored compressed only when that makes it smaller; the
	// reader takes a chunk whose stored size equals its size as raw.
	uLongf packed_size = compressed.size();
	int result = compress2(compressed.ptr(), &packed_size, chunk.ptr(), chunk.size(), Z_BEST_COMPRESSION);
	const uint8_t *stored = chunk.ptr();
	uint64_t stored_size = chunk.size();
	if (result == Z_OK && packed_size < chunk.size()) {
		stored = compressed.ptr();
		stored_size = packed_size;
	}
	file->store_buffer(stored, stored_size);
	if (file->get_error() != OK) {
		return _fail(ERR_FILE_CANT_WRITE, vformat("Could not write \"%s\".", part_path));
	}
	chunk_sizes.push_back(uint16_t(stored_size - 1));
	heap_compressed += stored_size;
	chunk.clear();
	return OK;
}

// Attribute encoding

void R5HpkgWriter::_put_uleb128(Vector<uint8_t> &r_out, uint64_t p_value) {
	do {
		uint8_t byte = p_value & 0x7f;
		p_value >>= 7;
		if (p_value != 0) {
			byte |= 0x80;
		}
		r_out.push_back(byte);
	} while (p_value != 0);
}

void R5HpkgWriter::_put_tag(Vector<uint8_t> &r_out, uint32_t p_id, uint32_t p_type, uint32_t p_encoding, bool p_children) {
	_put_uleb128(r_out, ((p_encoding << 11) | ((p_children ? 1 : 0) << 10) | (p_type << 7) | p_id) + 1);
}

void R5HpkgWriter::_put_string(Vector<uint8_t> &r_out, uint32_t p_id, const String &p_value, bool p_children) {
	_put_tag(r_out, p_id, TYPE_STRING, ENCODING_STRING_INLINE, p_children);
	CharString utf8 = p_value.utf8();
	for (int i = 0; i < utf8.length(); i++) {
		r_out.push_back(uint8_t(utf8[i]));
	}
	r_out.push_back(0);
}

void R5HpkgWriter::_put_uint(Vector<uint8_t> &r_out, uint32_t p_id, uint64_t p_value) {
	uint8_t bytes[8];
	if (p_value <= 0xff) {
		_put_tag(r_out, p_id, TYPE_UINT, ENCODING_INT_8, false);
		r_out.push_back(uint8_t(p_value));
		return;
	}
	if (p_value <= 0xffff) {
		_put_tag(r_out, p_id, TYPE_UINT, ENCODING_INT_16, false);
		put_be16(bytes, p_value);
		r_out.push_back(bytes[0]);
		r_out.push_back(bytes[1]);
		return;
	}
	if (p_value <= 0xffffffff) {
		_put_tag(r_out, p_id, TYPE_UINT, ENCODING_INT_32, false);
		put_be32(bytes, p_value);
		for (int i = 0; i < 4; i++) {
			r_out.push_back(bytes[i]);
		}
		return;
	}
	_put_tag(r_out, p_id, TYPE_UINT, ENCODING_INT_64, false);
	put_be64(bytes, p_value);
	for (int i = 0; i < 8; i++) {
		r_out.push_back(bytes[i]);
	}
}

void R5HpkgWriter::_put_data(Vector<uint8_t> &r_out, const Data &p_data) {
	if (p_data.size <= HPKG_MAX_INLINE_DATA_SIZE) {
		_put_tag(r_out, ID_DATA, TYPE_RAW, ENCODING_RAW_INLINE, false);
		_put_uleb128(r_out, p_data.size);
		for (int i = 0; i < p_data.inline_bytes.size(); i++) {
			r_out.push_back(p_data.inline_bytes[i]);
		}
		return;
	}
	_put_tag(r_out, ID_DATA, TYPE_RAW, ENCODING_RAW_HEAP, false);
	_put_uleb128(r_out, p_data.size);
	_put_uleb128(r_out, p_data.heap_offset);
}

void R5HpkgWriter::_put_version(Vector<uint8_t> &r_out, const Version &p_version) {
	bool children = !p_version.minor.is_empty() || !p_version.micro.is_empty() || !p_version.pre_release.is_empty() || p_version.revision > 0;
	_put_string(r_out, ID_PACKAGE_VERSION_MAJOR, p_version.major, children);
	if (!children) {
		return;
	}
	if (!p_version.minor.is_empty()) {
		_put_string(r_out, ID_PACKAGE_VERSION_MINOR, p_version.minor);
	}
	if (!p_version.micro.is_empty()) {
		_put_string(r_out, ID_PACKAGE_VERSION_MICRO, p_version.micro);
	}
	if (!p_version.pre_release.is_empty()) {
		_put_string(r_out, ID_PACKAGE_VERSION_PRE_RELEASE, p_version.pre_release);
	}
	if (p_version.revision > 0) {
		_put_uint(r_out, ID_PACKAGE_VERSION_REVISION, p_version.revision);
	}
	r_out.push_back(0);
}

void R5HpkgWriter::_put_entry(Vector<uint8_t> &r_out, int p_entry) const {
	const Entry &entry = entries[p_entry];
	_put_string(r_out, ID_DIRECTORY_ENTRY, entry.name, true);

	// The reader resets the permissions when it reads the type, and hands
	// the entry on at its first child: type, permissions, time and data
	// come first.
	_put_uint(r_out, ID_FILE_TYPE, entry.type);
	_put_uint(r_out, ID_FILE_PERMISSIONS, entry.permissions);
	_put_uint(r_out, ID_FILE_MTIME, entry.mtime);
	if (entry.type == ENTRY_FILE) {
		_put_data(r_out, entry.data);
	} else if (entry.type == ENTRY_SYMLINK) {
		_put_string(r_out, ID_SYMLINK_PATH, entry.symlink);
	}

	for (const EntryAttribute &attribute : entry.attributes) {
		_put_string(r_out, ID_FILE_ATTRIBUTE, attribute.name, true);
		_put_uint(r_out, ID_FILE_ATTRIBUTE_TYPE, attribute.type);
		_put_data(r_out, attribute.data);
		r_out.push_back(0);
	}

	for (int child : entry.children) {
		_put_entry(r_out, child);
	}
	r_out.push_back(0);
}

Error R5HpkgWriter::finish(const PackageInfo &p_info) {
	ERR_FAIL_COND_V(file.is_null(), ERR_UNCONFIGURED);

	String invalid = p_info.validate();
	if (!invalid.is_empty()) {
		abort();
		return _fail(ERR_INVALID_DATA, invalid.strip_edges());
	}

	// The TOC: an empty string table (only its end byte), then the entries.
	Vector<uint8_t> toc;
	toc.push_back(0);
	for (int entry : root_entries) {
		_put_entry(toc, entry);
	}
	toc.push_back(0);

	// The package attributes, in the same form.
	Vector<uint8_t> attributes;
	attributes.push_back(0);
	_put_string(attributes, ID_PACKAGE_NAME, p_info.name);
	_put_string(attributes, ID_PACKAGE_SUMMARY, p_info.summary);
	_put_string(attributes, ID_PACKAGE_DESCRIPTION, p_info.description);
	_put_string(attributes, ID_PACKAGE_VENDOR, p_info.vendor);
	_put_string(attributes, ID_PACKAGE_PACKAGER, p_info.packager);
	_put_uint(attributes, ID_PACKAGE_ARCHITECTURE, p_info.architecture);
	_put_version(attributes, p_info.version);
	for (const String &copyright : p_info.copyrights) {
		_put_string(attributes, ID_PACKAGE_COPYRIGHT, copyright);
	}
	for (const String &license : p_info.licenses) {
		_put_string(attributes, ID_PACKAGE_LICENSE, license);
	}
	for (const Resolvable &provides : p_info.provides) {
		bool versioned = provides.op != OP_NONE;
		_put_string(attributes, ID_PACKAGE_PROVIDES, provides.name, versioned);
		if (versioned) {
			_put_version(attributes, provides.version);
			attributes.push_back(0);
		}
	}
	for (const Resolvable &requirement : p_info.requirements) {
		bool versioned = requirement.op != OP_NONE;
		_put_string(attributes, ID_PACKAGE_REQUIRES, requirement.name, versioned);
		if (versioned) {
			_put_uint(attributes, ID_PACKAGE_RESOLVABLE_OPERATOR, requirement.op);
			_put_version(attributes, requirement.version);
			attributes.push_back(0);
		}
	}
	attributes.push_back(0);

	if (toc.size() > 64 * 1024 * 1024 || attributes.size() > 1024 * 1024) {
		abort();
		return _fail(ERR_OUT_OF_MEMORY, "The package's table of contents is larger than Haiku's reader takes.");
	}

	Error err = _heap_append(toc.ptr(), toc.size());
	if (err == OK) {
		err = _heap_append(attributes.ptr(), attributes.size());
	}
	if (err == OK) {
		err = _flush_chunk();
	}
	if (err != OK) {
		abort();
		return err;
	}

	// The stored size of every chunk but the last, after the heap.
	if (chunk_sizes.size() > 1) {
		Vector<uint8_t> table;
		table.resize((chunk_sizes.size() - 1) * 2);
		for (uint32_t i = 0; i + 1 < chunk_sizes.size(); i++) {
			put_be16(table.ptrw() + i * 2, chunk_sizes[i]);
		}
		file->store_buffer(table.ptr(), table.size());
		heap_compressed += table.size();
	}

	uint8_t header[HPKG_HEADER_SIZE] = {};
	put_be32(header + 0, HPKG_MAGIC);
	put_be16(header + 4, HPKG_HEADER_SIZE);
	put_be16(header + 6, HPKG_VERSION);
	put_be64(header + 8, HPKG_HEADER_SIZE + heap_compressed);
	put_be16(header + 16, HPKG_MINOR_VERSION);
	put_be16(header + 18, HPKG_COMPRESSION_ZLIB);
	put_be32(header + 20, HPKG_CHUNK_SIZE);
	put_be64(header + 24, heap_compressed);
	put_be64(header + 32, heap_uncompressed);
	put_be32(header + 40, attributes.size());
	put_be32(header + 44, 1); // strings length: only the end byte
	put_be32(header + 48, 0); // strings count
	put_be32(header + 52, 0); // reserved
	put_be64(header + 56, toc.size());
	put_be64(header + 64, 1);
	put_be64(header + 72, 0);
	file->seek(0);
	file->store_buffer(header, HPKG_HEADER_SIZE);

	bool failed = file->get_error() != OK;
	file.unref();
	if (failed) {
		DirAccess::remove_absolute(part_path);
		return _fail(ERR_FILE_CANT_WRITE, vformat("Could not write \"%s\".", part_path));
	}
	// rename() puts the new package in the old one's place in one step, so a
	// failed rename leaves the older package as it was.
	if (DirAccess::rename_absolute(part_path, path) != OK) {
		DirAccess::remove_absolute(part_path);
		return _fail(ERR_FILE_CANT_WRITE, vformat("Could not rename \"%s\" to \"%s\".", part_path, path));
	}
	return OK;
}
