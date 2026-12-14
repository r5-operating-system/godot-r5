/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include "audio_driver_media_kit.h"

#include "core/os/mutex.h"
#include "drivers/unix/os_unix.h"

class JoypadR5;
class MainLoop;

// The OS layer of R5 Operating System. Files, folders, threads, sockets,
// processes and libraries come from OS_Unix; this class adds what is R5's
// own: its name, the person's folders, the executable's path, memory,
// entropy and the CA certificates. Step G1 added the window, G2 input and
// game controllers (JoypadR5), G3 sound (AudioDriverMediaKit; the Dummy
// driver when the media_server cannot be reached).
class OS_R5 : public OS_Unix {
	MainLoop *main_loop = nullptr;

	// The fonts in the font folders, read once (get_system_fonts()).
	struct FontFace {
		String family;
		String path;
		int weight = 400;
		int stretch = 100;
		bool italic = false;
	};
	mutable Vector<FontFace> font_faces;
	mutable bool font_faces_read = false;
	mutable Mutex font_faces_mutex;
	void _read_font_faces() const;
	JoypadR5 *joypad = nullptr;
	AudioDriverMediaKit driver_media_kit;

	virtual void delete_main_loop() override;

protected:
	virtual void initialize() override;
	virtual void finalize() override;

	virtual void initialize_joypads() override;

	virtual void set_main_loop(MainLoop *p_main_loop) override;

public:
	virtual String get_identifier() const override;
	virtual String get_name() const override;
	virtual String get_distribution_name() const override;
	virtual String get_version() const override;

	virtual MainLoop *get_main_loop() const override;

	virtual uint64_t get_embedded_pck_offset() const override;

	virtual String get_executable_path() const override;
	virtual Dictionary get_memory_info() const override;

	virtual String get_config_path() const override;
	virtual String get_data_path() const override;
	virtual String get_cache_path() const override;

	virtual String get_system_dir(SystemDir p_dir, bool p_shared_storage = true) const override;

	virtual bool _check_internal_feature_support(const String &p_feature) override;

	virtual String get_system_ca_certificates() override;
	virtual Error get_entropy(uint8_t *r_buffer, int p_bytes) override;

	// Step E1.
	virtual Error shell_open(const String &p_uri) override;
	virtual Error move_to_trash(const String &p_path) override;
	virtual Vector<String> get_system_fonts() const override;
	virtual String get_system_font_path(const String &p_font_name, int p_weight = 400, int p_stretch = 100, bool p_italic = false) const override;

	void run();

	OS_R5();
};
