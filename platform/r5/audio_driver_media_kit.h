/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include "r5_audio.h"

#include "core/os/mutex.h"
#include "core/templates/vector.h"
#include "servers/audio/audio_driver.h"

// Sound through Haiku's Media Kit (r5_audio.cpp): BSoundPlayer to the
// system mixer, BMediaRecorder from the system's audio input. The shape is
// AudioDriverCoreAudio's, also a driver the system calls back. One output,
// "Default": the person picks the speakers in Settings, Media, as for every
// Haiku program (owner's choice, 14 Dec 2026).
class AudioDriverMediaKit : public AudioDriver {
	r5_platform::AudioOutput *output = nullptr;
	r5_platform::AudioInput *input = nullptr;
	r5_platform::AudioFormat output_format;
	r5_platform::AudioFormat input_format;

	Mutex mutex;
	SafeFlag active;
	SafeFlag recording;

	int mix_rate = 0;
	int channels = 2;
	int buffer_frames = 0;
	Vector<int32_t> samples_out;

	static void _play(void *p_cookie, void *p_buffer, size_t p_size, const r5_platform::AudioFormat &p_format);
	static void _record(void *p_cookie, const void *p_data, size_t p_size, const r5_platform::AudioFormat &p_format);

public:
	virtual const char *get_name() const override {
		return "MediaKit";
	}

	virtual Error init() override;
	virtual void start() override;
	virtual int get_mix_rate() const override;
	virtual int get_input_mix_rate() const override;
	virtual SpeakerMode get_speaker_mode() const override;
	virtual float get_latency() override;

	virtual void lock() override;
	virtual void unlock() override;
	virtual void finish() override;

	virtual Error input_start() override;
	virtual Error input_stop() override;
};
