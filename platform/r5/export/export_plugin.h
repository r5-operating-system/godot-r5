/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include "hpkg_writer.h"

#include "core/os/process_id.h"
#include "editor/export/editor_export_platform_pc.h"
#include "scene/resources/image_texture.h"

// Exports a game for R5: as a package (.hpkg) that installs the game with
// a Deskbar menu entry, or as a program and its .pck in a folder.
class EditorExportPlatformR5 : public EditorExportPlatformPC {
	GDCLASS(EditorExportPlatformR5, EditorExportPlatformPC);

	Ref<ImageTexture> run_icon;
	Ref<ImageTexture> stop_icon;
	ProcessID run_pid = 0;
	String run_dir;
	int menu_options = 0;

	String _find_template(const String &p_file_name, String *r_error) const;
	String _template_path(const Ref<EditorExportPreset> &p_preset, bool p_debug, String *r_error) const;
	bool _make_package_info(const Ref<EditorExportPreset> &p_preset, R5HpkgWriter::PackageInfo &r_info, String &r_error) const;
	String _app_name(const Ref<EditorExportPreset> &p_preset) const;
	String _signature(const Ref<EditorExportPreset> &p_preset) const;
	String _package_name(const Ref<EditorExportPreset> &p_preset, String &r_error) const;
	String _version(const Ref<EditorExportPreset> &p_preset) const;
	Error _export_package(const Ref<EditorExportPreset> &p_preset, bool p_debug, const String &p_path, BitField<EditorExportPlatform::DebugFlags> p_flags);
	Error _add_folder(R5HpkgWriter &p_writer, int p_parent, const String &p_folder, const String &p_executable, int *r_executable);
	Error _add_app_attributes(R5HpkgWriter &p_writer, int p_entry, const Ref<EditorExportPreset> &p_preset);

	static bool _is_elf(const String &p_path);
	static bool _installed(const String &p_name);

public:
	virtual void get_export_options(List<ExportOption> *r_options) const override;
	virtual bool get_export_option_visibility(const EditorExportPreset *p_preset, const String &p_option) const override;
	virtual String get_export_option_warning(const EditorExportPreset *p_preset, const StringName &p_name) const override;
	virtual List<String> get_binary_extensions(const Ref<EditorExportPreset> &p_preset) const override;
	virtual bool has_valid_export_configuration(const Ref<EditorExportPreset> &p_preset, String &r_error, bool &r_missing_templates, bool p_debug = false) const override;
	virtual Error export_project(const Ref<EditorExportPreset> &p_preset, bool p_debug, const String &p_path, BitField<EditorExportPlatform::DebugFlags> p_flags = 0, bool p_notify = true) override;
	virtual Error prepare_template(const Ref<EditorExportPreset> &p_preset, bool p_debug, const String &p_path, BitField<EditorExportPlatform::DebugFlags> p_flags) override;
	virtual String get_template_file_name(const String &p_target, const String &p_arch) const override;
	virtual Error fixup_embedded_pck(const String &p_path, int64_t p_embedded_start, int64_t p_embedded_size) override;
	virtual bool is_executable(const String &p_path) const override;
	virtual void get_platform_features(List<String> *r_features) const override;

	virtual Ref<Texture2D> get_run_icon() const override;
	virtual bool poll_export() override;
	virtual Ref<Texture2D> get_option_icon(int p_index) const override;
	virtual int get_options_count() const override;
	virtual String get_option_label(int p_index) const override;
	virtual String get_option_tooltip(int p_index) const override;
	virtual Error run(const Ref<EditorExportPreset> &p_preset, int p_device, BitField<EditorExportPlatform::DebugFlags> p_debug_flags) override;
	virtual void cleanup() override;

	virtual void initialize() override;
};
