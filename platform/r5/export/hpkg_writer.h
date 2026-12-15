/* SPDX-License-Identifier: MIT */
/* SPDX-FileCopyrightText: 2026 R5 Operating System Contributors */

#pragma once

#include "core/io/file_access.h"
#include "core/string/ustring.h"
#include "core/templates/local_vector.h"
#include "core/templates/vector.h"

// Writes a Haiku package file (hpkg, format 2.1), so the editor on any
// system can export an R5 package. Written from Haiku's description of the
// format (docs/develop/packages/FileFormat.rst); Haiku's own reader
// (src/kits/package/hpkg) was read to check the details, nothing is copied.
//
// The heap holds the file data, then the table of contents, then the
// package attributes, cut in chunks of 64 KiB that are zlib-compressed
// when that makes them smaller. File data is streamed into the heap as
// files are added; the table of contents is written at finish().
class R5HpkgWriter {
public:
	// B_PACKAGE_ARCHITECTURE_* (Haiku's PackageArchitecture.h).
	enum Architecture {
		ARCHITECTURE_ANY = 0,
		ARCHITECTURE_X86_64 = 4,
		ARCHITECTURE_ARM64 = 9,
		ARCHITECTURE_RISCV64 = 10,
	};

	// B_PACKAGE_RESOLVABLE_OP_*, plus "no version".
	enum Operator {
		OP_LESS = 0,
		OP_LESS_EQUAL = 1,
		OP_EQUAL = 2,
		OP_NOT_EQUAL = 3,
		OP_GREATER_EQUAL = 4,
		OP_GREATER = 5,
		OP_NONE = 6,
	};

	// A package version, as text "major.minor.micro~prerelease-revision";
	// only major is required.
	struct Version {
		String major;
		String minor;
		String micro;
		String pre_release;
		uint32_t revision = 0;

		static bool parse(const String &p_text, Version &r_version, String &r_error);
		String to_string() const;
	};

	// "name", or "name <op> version" (provides: only "=").
	struct Resolvable {
		String name;
		Operator op = OP_NONE;
		Version version;

		static bool parse(const String &p_text, Resolvable &r_resolvable, String &r_error);
		String to_string() const;
	};

	struct PackageInfo {
		String name;
		String summary;
		String description;
		String vendor;
		String packager;
		Architecture architecture = ARCHITECTURE_X86_64;
		Version version;
		Vector<String> copyrights;
		Vector<String> licenses;
		Vector<Resolvable> provides;
		Vector<Resolvable> requirements;

		// What Haiku's BPackageInfo::InitCheck() asks for; empty if fine.
		String validate() const;
		// The same as a .PackageInfo file.
		String to_text() const;
	};

	// Longest package name: room for "-<version>-<revision>-<arch>.hpkg"
	// within a file name.
	static const int MAX_NAME_LENGTH = 128;

	static bool is_valid_name(const String &p_name);
	static String make_name(const String &p_text);

	// Writes "<p_path>.part"; finish() renames it to p_path.
	Error begin(const String &p_path);
	// p_parent -1 is the package root. Returns the new entry, or -1 (see
	// get_error()).
	int add_directory(int p_parent, const String &p_name);
	Error add_file(int p_parent, const String &p_name, const String &p_source_path, uint32_t p_permissions, int *r_entry = nullptr);
	Error add_file_data(int p_parent, const String &p_name, const Vector<uint8_t> &p_data, uint32_t p_permissions, int *r_entry = nullptr);
	int add_symlink(int p_parent, const String &p_name, const String &p_target);
	// A file attribute (BEOS:APP_SIG and the like) of an entry.
	Error add_attribute(int p_entry, const String &p_name, uint32_t p_type, const Vector<uint8_t> &p_data);
	Error finish(const PackageInfo &p_info);
	void abort();

	String get_error() const { return error; }

	~R5HpkgWriter();

private:
	enum EntryType {
		ENTRY_FILE = 0,
		ENTRY_DIRECTORY = 1,
		ENTRY_SYMLINK = 2,
	};

	struct Data {
		uint64_t size = 0;
		uint64_t heap_offset = 0;
		Vector<uint8_t> inline_bytes;
	};

	struct EntryAttribute {
		String name;
		uint32_t type = 0;
		Data data;
	};

	struct Entry {
		String name;
		EntryType type = ENTRY_FILE;
		uint32_t permissions = 0644;
		uint64_t mtime = 0;
		Data data;
		String symlink;
		Vector<EntryAttribute> attributes;
		Vector<int> children;
	};

	Ref<FileAccess> file;
	String path;
	String part_path;
	String error;
	uint64_t mtime = 0;

	LocalVector<Entry> entries;
	Vector<int> root_entries;

	// The heap.
	LocalVector<uint8_t> chunk;
	LocalVector<uint8_t> compressed;
	LocalVector<uint16_t> chunk_sizes;
	uint64_t heap_uncompressed = 0;
	uint64_t heap_compressed = 0;

	int _add_entry(int p_parent, const String &p_name, EntryType p_type, uint32_t p_permissions);
	Error _fail(Error p_error, const String &p_message);
	Error _heap_append(const uint8_t *p_data, uint64_t p_size);
	Error _flush_chunk();
	Error _store_data(const uint8_t *p_data, uint64_t p_size, Data &r_data);

	static void _put_uleb128(Vector<uint8_t> &r_out, uint64_t p_value);
	static void _put_tag(Vector<uint8_t> &r_out, uint32_t p_id, uint32_t p_type, uint32_t p_encoding, bool p_children);
	static void _put_string(Vector<uint8_t> &r_out, uint32_t p_id, const String &p_value, bool p_children = false);
	static void _put_uint(Vector<uint8_t> &r_out, uint32_t p_id, uint64_t p_value);
	static void _put_data(Vector<uint8_t> &r_out, const Data &p_data);
	static void _put_version(Vector<uint8_t> &r_out, const Version &p_version);
	void _put_entry(Vector<uint8_t> &r_out, int p_entry) const;
};
