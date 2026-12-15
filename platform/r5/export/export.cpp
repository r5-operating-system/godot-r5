/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "export.h"

#include "export_plugin.h"

#include "core/object/class_db.h"
#include "editor/export/editor_export.h"

void register_r5_exporter_types() {
	GDREGISTER_VIRTUAL_CLASS(EditorExportPlatformR5);
}

void register_r5_exporter() {
	Ref<EditorExportPlatformR5> platform;
	platform.instantiate();
	platform->set_name("R5");
	platform->set_os_name("R5");
	platform->set_chmod_flags(0755);

	EditorExport::get_singleton()->add_export_platform(platform);
}
