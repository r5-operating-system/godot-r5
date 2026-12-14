/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include <cstddef>
#include <cstdint>

// The Haiku side of AudioDriverMediaKit: sound out through BSoundPlayer and
// the microphone through BMediaRecorder (Haiku's Media Kit), both through
// the system mixer and the input the person chose in Settings, Media. Only
// plain types cross this header (as r5_window.h).

namespace r5_platform {

// How the samples of a buffer are stored (media_raw_audio_format::format).
enum SampleKind {
	SAMPLE_UNKNOWN,
	SAMPLE_FLOAT, // 32-bit float, -1 to 1
	SAMPLE_INT32,
	SAMPLE_INT16,
	SAMPLE_INT8,
	SAMPLE_UINT8, // 128 is silence
};

struct AudioFormat {
	int rate = 0;
	int channels = 0;
	SampleKind kind = SAMPLE_UNKNOWN;
	size_t buffer_bytes = 0; // 0: not known yet
};

// Fills p_buffer (p_size bytes, interleaved, in p_format) with what plays
// next. Runs on the Media Kit's thread.
typedef void (*AudioOutputFunc)(void *p_cookie, void *p_buffer, size_t p_size, const AudioFormat &p_format);
// p_size bytes of recorded sound in p_format. Runs on the Media Kit's thread.
typedef void (*AudioInputFunc)(void *p_cookie, const void *p_data, size_t p_size, const AudioFormat &p_format);

struct AudioOutput;
struct AudioInput;

// Asks the mixer for p_rate frames a second, p_channels channels of 32-bit
// integers and buffers of p_buffer_frames frames; r_format is what the
// mixer took. The output is silent until audio_output_start(). nullptr when
// the media_server cannot be reached.
AudioOutput *audio_output_open(const char *p_name, int p_rate, int p_channels, int p_buffer_frames, AudioOutputFunc p_func, void *p_cookie, AudioFormat &r_format);
bool audio_output_start(AudioOutput *p_output);
void audio_output_stop(AudioOutput *p_output);
// From the moment a buffer is filled to the moment it is heard, in seconds.
double audio_output_latency(AudioOutput *p_output);
void audio_output_close(AudioOutput *p_output);

// Connects to the system's audio input in its own format (r_format).
// nullptr when there is none.
AudioInput *audio_input_open(const char *p_name, AudioInputFunc p_func, void *p_cookie, AudioFormat &r_format);
bool audio_input_start(AudioInput *p_input);
void audio_input_stop(AudioInput *p_input);
void audio_input_close(AudioInput *p_input);

} // namespace r5_platform
