/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "audio_driver_media_kit.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/math/math_funcs.h"
#include "core/math/math_funcs_binary.h"
#include "core/os/os.h"

#include <string.h>

// One sample in Godot's form (32-bit, left-adjusted, as Haiku's
// B_AUDIO_INT) from a sample stored as p_kind.
static int32_t _sample_in(const uint8_t *p_at, r5_platform::SampleKind p_kind) {
	switch (p_kind) {
		case r5_platform::SAMPLE_FLOAT: {
			float value;
			memcpy(&value, p_at, sizeof(value));
			return int32_t(CLAMP(value, -1.0f, 1.0f) * 2147483647.0f);
		}
		case r5_platform::SAMPLE_INT32: {
			int32_t value;
			memcpy(&value, p_at, sizeof(value));
			return value;
		}
		case r5_platform::SAMPLE_INT16: {
			int16_t value;
			memcpy(&value, p_at, sizeof(value));
			return int32_t(value) << 16;
		}
		case r5_platform::SAMPLE_INT8:
			return int32_t(int8_t(*p_at)) << 24;
		case r5_platform::SAMPLE_UINT8:
			return (int32_t(*p_at) - 128) << 24;
		default:
			return 0;
	}
}

// One sample of Godot's in the form p_kind, at p_at.
static void _sample_out(uint8_t *p_at, r5_platform::SampleKind p_kind, int32_t p_value) {
	switch (p_kind) {
		case r5_platform::SAMPLE_FLOAT: {
			const float value = float(p_value) / 2147483648.0f;
			memcpy(p_at, &value, sizeof(value));
		} break;
		case r5_platform::SAMPLE_INT32:
			memcpy(p_at, &p_value, sizeof(p_value));
			break;
		case r5_platform::SAMPLE_INT16: {
			const int16_t value = int16_t(p_value >> 16);
			memcpy(p_at, &value, sizeof(value));
		} break;
		case r5_platform::SAMPLE_INT8:
			*p_at = uint8_t(int8_t(p_value >> 24));
			break;
		case r5_platform::SAMPLE_UINT8:
			*p_at = uint8_t((p_value >> 24) + 128);
			break;
		default:
			break;
	}
}

static int _sample_bytes(r5_platform::SampleKind p_kind) {
	switch (p_kind) {
		case r5_platform::SAMPLE_FLOAT:
		case r5_platform::SAMPLE_INT32:
			return 4;
		case r5_platform::SAMPLE_INT16:
			return 2;
		case r5_platform::SAMPLE_INT8:
		case r5_platform::SAMPLE_UINT8:
			return 1;
		default:
			return 0;
	}
}

// The name the game has in the mixer, as for every Haiku program.
static String _player_name() {
	String name = GLOBAL_GET("application/config/name");
	if (name.is_empty()) {
		name = "Godot";
	}
	return name;
}

Error AudioDriverMediaKit::init() {
	active.clear();
	recording.clear();
	mix_rate = _get_configured_mix_rate();
	channels = 2;
	// As the other drivers: the project's output latency, in whole buffers.
	const int latency = Engine::get_singleton()->get_audio_output_latency();
	buffer_frames = MAX(int(Math::closest_power_of_2(uint32_t(latency * mix_rate / 1000))), 64);
	samples_out.resize(buffer_frames * channels);

	output = r5_platform::audio_output_open(_player_name().utf8().get_data(), mix_rate, channels, buffer_frames, _play, this, output_format);
	if (output == nullptr) {
		ERR_PRINT("MediaKit: cannot play sound (the media_server does not answer).");
		return ERR_CANT_OPEN;
	}
	if (output_format.rate > 0) {
		mix_rate = output_format.rate;
	}
	print_verbose(vformat("MediaKit: %d Hz, %d channels, sample kind %d, %d frames asked, %d bytes a buffer taken, latency %.1f ms",
			output_format.rate, output_format.channels, int(output_format.kind), buffer_frames,
			int(output_format.buffer_bytes), r5_platform::audio_output_latency(output) * 1000.0));
	return OK;
}

void AudioDriverMediaKit::start() {
	if (output != nullptr && !active.is_set() && r5_platform::audio_output_start(output)) {
		active.set();
	}
}

// The mixer asks for the next buffer.
void AudioDriverMediaKit::_play(void *p_cookie, void *p_buffer, size_t p_size, const r5_platform::AudioFormat &p_format) {
	AudioDriverMediaKit *ad = static_cast<AudioDriverMediaKit *>(p_cookie);
	const int sample_bytes = _sample_bytes(p_format.kind);
	const int out_channels = p_format.channels;
	if (!ad->active.is_set() || sample_bytes == 0 || out_channels <= 0 || !ad->mutex.try_lock()) {
		// Silence while Godot is busy with the mixing state
		// (AudioDriverCoreAudio::output_callback()).
		memset(p_buffer, p_format.kind == r5_platform::SAMPLE_UINT8 ? 128 : 0, p_size);
		return;
	}
	ad->start_counting_ticks();

	uint8_t *out = static_cast<uint8_t *>(p_buffer);
	const int frame_bytes = sample_bytes * out_channels;
	int frames_left = int(p_size / frame_bytes);
	while (frames_left > 0) {
		const int frames = MIN(frames_left, ad->buffer_frames);
		ad->audio_server_process(frames, ad->samples_out.ptrw());
		const int32_t *in = ad->samples_out.ptr();
		for (int i = 0; i < frames; i++) {
			const int32_t left = in[i * 2];
			const int32_t right = in[i * 2 + 1];
			for (int c = 0; c < out_channels; c++) {
				int32_t value;
				if (out_channels == 1) {
					value = int32_t((int64_t(left) + right) / 2);
				} else {
					// Left and right; further channels stay silent.
					value = c == 0 ? left : (c == 1 ? right : 0);
				}
				_sample_out(out + c * sample_bytes, p_format.kind, value);
			}
			out += frame_bytes;
		}
		frames_left -= frames;
	}

	ad->stop_counting_ticks();
	ad->mutex.unlock();
}

int AudioDriverMediaKit::get_mix_rate() const {
	return mix_rate;
}

int AudioDriverMediaKit::get_input_mix_rate() const {
	return input_format.rate > 0 ? input_format.rate : mix_rate;
}

AudioDriver::SpeakerMode AudioDriverMediaKit::get_speaker_mode() const {
	return get_speaker_mode_by_total_channels(channels);
}

float AudioDriverMediaKit::get_latency() {
	return output != nullptr ? float(r5_platform::audio_output_latency(output)) : 0.0f;
}

void AudioDriverMediaKit::lock() {
	mutex.lock();
}

void AudioDriverMediaKit::unlock() {
	mutex.unlock();
}

void AudioDriverMediaKit::finish() {
	input_stop();
	active.clear();
	// Stop() waits until the hook has returned (BSoundPlayer, block = true).
	r5_platform::audio_output_close(output);
	output = nullptr;
}

// Recorded sound, into Godot's input buffer as stereo 32-bit samples
// (AudioDriverCoreAudio::input_callback()); AudioStreamMicrophone
// resamples from get_input_mix_rate().
void AudioDriverMediaKit::_record(void *p_cookie, const void *p_data, size_t p_size, const r5_platform::AudioFormat &p_format) {
	AudioDriverMediaKit *ad = static_cast<AudioDriverMediaKit *>(p_cookie);
	const int sample_bytes = _sample_bytes(p_format.kind);
	if (!ad->recording.is_set() || sample_bytes == 0 || p_format.channels <= 0) {
		return;
	}
	const int frame_bytes = sample_bytes * p_format.channels;
	const int frames = int(p_size / frame_bytes);
	const uint8_t *in = static_cast<const uint8_t *>(p_data);

	ad->lock();
	ad->start_counting_ticks();
	for (int i = 0; i < frames; i++) {
		const int32_t left = _sample_in(in, p_format.kind);
		const int32_t right = p_format.channels > 1 ? _sample_in(in + sample_bytes, p_format.kind) : left;
		ad->input_buffer_write(left);
		ad->input_buffer_write(right);
		in += frame_bytes;
	}
	ad->stop_counting_ticks();
	ad->unlock();
}

Error AudioDriverMediaKit::input_start() {
	if (input != nullptr) {
		return OK;
	}
	r5_platform::AudioFormat format;
	r5_platform::AudioInput *opened = r5_platform::audio_input_open(_player_name().utf8().get_data(), _record, this, format);
	if (opened == nullptr) {
		ERR_PRINT("MediaKit: cannot record (no audio input, or another program records).");
		return ERR_CANT_OPEN;
	}
	lock();
	input = opened;
	input_format = format;
	// Room for a tenth of a second or the project's latency, whichever is
	// more; the recorder's buffers can be larger than the player's.
	const int latency = Engine::get_singleton()->get_audio_output_latency();
	const int rate = format.rate > 0 ? format.rate : mix_rate;
	input_buffer_init(MAX(int(Math::closest_power_of_2(uint32_t(latency * rate / 1000))), rate / 10));
	recording.set();
	unlock();
	if (!r5_platform::audio_input_start(input)) {
		input_stop();
		ERR_PRINT("MediaKit: the audio input does not start.");
		return ERR_CANT_OPEN;
	}
	print_verbose(vformat("MediaKit: recording %d Hz, %d channels, sample kind %d", format.rate, format.channels, int(format.kind)));
	return OK;
}

Error AudioDriverMediaKit::input_stop() {
	if (input == nullptr) {
		return OK;
	}
	recording.clear();
	// Not under the lock: the recorder's thread takes it in _record().
	r5_platform::audio_input_close(input);
	lock();
	input = nullptr;
	input_format = r5_platform::AudioFormat();
	unlock();
	return OK;
}
