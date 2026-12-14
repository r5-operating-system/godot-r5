/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "r5_audio.h"

#include <media/MediaDefs.h>
#include <media/MediaRecorder.h>
#include <media/MediaRoster.h>
#include <media/SoundPlayer.h>

#include <new>

namespace r5_platform {

static AudioFormat _format_of(const media_raw_audio_format &p_raw) {
	AudioFormat format;
	format.rate = int(p_raw.frame_rate);
	format.channels = int(p_raw.channel_count);
	format.buffer_bytes = p_raw.buffer_size;
	if (p_raw.byte_order != B_MEDIA_HOST_ENDIAN && p_raw.format != media_raw_audio_format::B_AUDIO_CHAR
			&& p_raw.format != media_raw_audio_format::B_AUDIO_UCHAR) {
		return format; // SAMPLE_UNKNOWN: the other byte order
	}
	switch (p_raw.format) {
		case media_raw_audio_format::B_AUDIO_FLOAT:
			format.kind = SAMPLE_FLOAT;
			break;
		case media_raw_audio_format::B_AUDIO_INT:
			format.kind = SAMPLE_INT32;
			break;
		case media_raw_audio_format::B_AUDIO_SHORT:
			format.kind = SAMPLE_INT16;
			break;
		case media_raw_audio_format::B_AUDIO_CHAR:
			format.kind = SAMPLE_INT8;
			break;
		case media_raw_audio_format::B_AUDIO_UCHAR:
			format.kind = SAMPLE_UINT8;
			break;
		default:
			break;
	}
	return format;
}

// Sound out. BSoundPlayer connects a node of its own to the system mixer,
// which mixes the game with the other programs and converts to what the
// output plays (the person picks it in Settings, Media); the mixer shows
// the game under p_name, with its own volume.
struct AudioOutput {
	BSoundPlayer *player = nullptr;
	AudioOutputFunc func = nullptr;
	void *cookie = nullptr;
	bigtime_t buffer_duration = 0;

	static void play(void *p_cookie, void *p_buffer, size_t p_size, const media_raw_audio_format &p_format) {
		AudioOutput *output = static_cast<AudioOutput *>(p_cookie);
		output->func(output->cookie, p_buffer, p_size, _format_of(p_format));
	}
};

AudioOutput *audio_output_open(const char *p_name, int p_rate, int p_channels, int p_buffer_frames, AudioOutputFunc p_func, void *p_cookie, AudioFormat &r_format) {
	media_raw_audio_format format = media_raw_audio_format::wildcard;
	format.frame_rate = p_rate;
	format.channel_count = p_channels;
	format.format = media_raw_audio_format::B_AUDIO_INT;
	format.byte_order = B_MEDIA_HOST_ENDIAN;
	format.buffer_size = size_t(p_buffer_frames) * p_channels * sizeof(int32_t);

	AudioOutput *output = new (std::nothrow) AudioOutput;
	if (output == nullptr) {
		return nullptr;
	}
	output->func = p_func;
	output->cookie = p_cookie;
	output->player = new (std::nothrow) BSoundPlayer(&format, p_name, AudioOutput::play, nullptr, output);
	if (output->player == nullptr || output->player->InitCheck() != B_OK) {
		delete output->player;
		delete output;
		return nullptr;
	}
	// The mixer may have changed what was asked; the buffers come in what
	// it took (the hook gets the format of each).
	const media_raw_audio_format taken = output->player->Format();
	r_format = _format_of(taken);
	const int frame_bytes = r_format.channels * int(taken.format & media_raw_audio_format::B_AUDIO_SIZE_MASK);
	if (r_format.rate > 0 && frame_bytes > 0 && taken.buffer_size > 0) {
		output->buffer_duration = bigtime_t(taken.buffer_size / frame_bytes) * 1000000 / r_format.rate;
	}
	return output;
}

bool audio_output_start(AudioOutput *p_output) {
	return p_output->player->Start() == B_OK;
}

void audio_output_stop(AudioOutput *p_output) {
	p_output->player->Stop();
}

double audio_output_latency(AudioOutput *p_output) {
	// The way to the output after the node (BMediaRoster::GetLatencyFor()),
	// plus the buffer being filled.
	return double(p_output->player->Latency() + p_output->buffer_duration) / 1000000.0;
}

void audio_output_close(AudioOutput *p_output) {
	if (p_output == nullptr) {
		return;
	}
	p_output->player->Stop();
	delete p_output->player;
	delete p_output;
}

// The microphone: a BMediaRecorder on the system's audio input, the way
// Haiku's SoundRecorder connects (RecorderWindow::MakeRecordConnection()).
struct AudioInput {
	BMediaRecorder *recorder = nullptr;
	media_node node; // the system's audio input, held while connected
	AudioInputFunc func = nullptr;
	void *cookie = nullptr;

	static void record(void *p_cookie, bigtime_t p_timestamp, void *p_data, size_t p_size, const media_format &p_format) {
		AudioInput *input = static_cast<AudioInput *>(p_cookie);
		input->func(input->cookie, p_data, p_size, _format_of(p_format.u.raw_audio));
	}
};

AudioInput *audio_input_open(const char *p_name, AudioInputFunc p_func, void *p_cookie, AudioFormat &r_format) {
	status_t error;
	BMediaRoster *roster = BMediaRoster::Roster(&error);
	if (roster == nullptr) {
		return nullptr;
	}
	media_node node;
	if (roster->GetAudioInput(&node) != B_OK) {
		return nullptr; // no input
	}
	media_output output;
	int32 count = 0;
	if (roster->GetFreeOutputsFor(node, &output, 1, &count, B_MEDIA_RAW_AUDIO) != B_OK || count < 1) {
		roster->ReleaseNode(node);
		return nullptr; // no free output (another program records)
	}

	AudioInput *input = new (std::nothrow) AudioInput;
	if (input == nullptr) {
		roster->ReleaseNode(node);
		return nullptr;
	}
	input->func = p_func;
	input->cookie = p_cookie;
	input->recorder = new (std::nothrow) BMediaRecorder(p_name, B_MEDIA_RAW_AUDIO);
	if (input->recorder == nullptr || input->recorder->InitCheck() != B_OK) {
		delete input->recorder;
		delete input;
		roster->ReleaseNode(node);
		return nullptr;
	}
	media_format accepted;
	accepted.type = B_MEDIA_RAW_AUDIO;
	accepted.u.raw_audio = media_raw_audio_format::wildcard;
	input->recorder->SetAcceptedFormat(accepted);

	// In the input's own format; Godot converts the samples and resamples.
	media_format format;
	format.type = B_MEDIA_RAW_AUDIO;
	format.u.raw_audio = output.format.u.raw_audio;
	if (input->recorder->SetHooks(AudioInput::record, nullptr, input) != B_OK
			|| input->recorder->Connect(node, &output, &format) != B_OK) {
		input->recorder->SetHooks(nullptr, nullptr, nullptr);
		delete input->recorder;
		delete input;
		roster->ReleaseNode(node);
		return nullptr;
	}
	input->node = node;
	r_format = _format_of(input->recorder->Format().u.raw_audio);
	return input;
}

bool audio_input_start(AudioInput *p_input) {
	return p_input->recorder->Start() == B_OK;
}

void audio_input_stop(AudioInput *p_input) {
	p_input->recorder->Stop(true);
}

void audio_input_close(AudioInput *p_input) {
	if (p_input == nullptr) {
		return;
	}
	if (p_input->recorder->IsRunning()) {
		p_input->recorder->Stop(true);
	}
	p_input->recorder->Disconnect();
	p_input->recorder->SetHooks(nullptr, nullptr, nullptr);
	delete p_input->recorder;
	if (BMediaRoster *roster = BMediaRoster::CurrentRoster()) {
		roster->ReleaseNode(p_input->node);
	}
	delete p_input;
}

} // namespace r5_platform
