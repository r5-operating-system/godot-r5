/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "r5_joypad.h"

#include <GameController.h>

#include <app/Looper.h>
#include <app/Message.h>
#include <app/Messenger.h>
#include <support/Autolock.h>
#include <support/Locker.h>

#include <deque>
#include <utility>

namespace r5_platform {

// Takes BGameController's B_GAME_CONTROLLER_ADDED and _REMOVED (with the
// string "device") and keeps them until Godot's main thread asks.
class GamepadWatcher : public BLooper {
public:
	GamepadWatcher() :
			BLooper("godot game controllers") {}

	virtual void MessageReceived(BMessage *p_message) override {
		switch (p_message->what) {
			case B_GAME_CONTROLLER_ADDED:
			case B_GAME_CONTROLLER_REMOVED: {
				const char *device;
				if (p_message->FindString("device", &device) == B_OK) {
					BAutolock lock(changes_lock);
					changes.push_back(std::make_pair(std::string(device), p_message->what == B_GAME_CONTROLLER_ADDED));
				}
			} break;
			default:
				BLooper::MessageReceived(p_message);
				break;
		}
	}

	bool pop(std::string &r_device, bool &r_added) {
		BAutolock lock(changes_lock);
		if (changes.empty()) {
			return false;
		}
		r_device = changes.front().first;
		r_added = changes.front().second;
		changes.pop_front();
		return true;
	}

private:
	BLocker changes_lock;
	std::deque<std::pair<std::string, bool>> changes;
};

class Gamepad {
public:
	BGameController controller;
	std::string device;
};

static GamepadWatcher *sWatcher = nullptr;
// For the list of controllers (CountDevices(), GetDeviceName()).
static BGameController *sList = nullptr;

bool gamepads_start() {
	if (sWatcher != nullptr) {
		return true;
	}
	sList = new BGameController();
	sWatcher = new GamepadWatcher();
	sWatcher->Run();
	if (BGameController::StartWatching(BMessenger(sWatcher)) != B_OK) {
		// Controllers that are there at the start still work.
		sWatcher->Lock();
		sWatcher->Quit();
		sWatcher = nullptr;
	}
	return true;
}

void gamepads_stop() {
	if (sWatcher != nullptr) {
		BGameController::StopWatching(BMessenger(sWatcher));
		sWatcher->Lock();
		sWatcher->Quit();
		sWatcher = nullptr;
	}
	delete sList;
	sList = nullptr;
}

int gamepads_count() {
	if (sList == nullptr) {
		return 0;
	}
	sList->RescanDevices();
	return sList->CountDevices();
}

std::string gamepads_device(int p_index) {
	char name[B_OS_NAME_LENGTH];
	if (sList == nullptr || sList->GetDeviceName(p_index, name, sizeof(name)) != B_OK) {
		return std::string();
	}
	return std::string(name);
}

bool gamepads_pop_change(std::string &r_device, bool &r_added) {
	return sWatcher != nullptr && sWatcher->pop(r_device, r_added);
}

Gamepad *gamepad_open(const std::string &p_device) {
	Gamepad *gamepad = new Gamepad();
	if (gamepad->controller.Open(p_device.c_str()) != B_OK) {
		delete gamepad;
		return nullptr;
	}
	gamepad->device = p_device;
	return gamepad;
}

void gamepad_close(Gamepad *p_gamepad) {
	if (p_gamepad == nullptr) {
		return;
	}
	// Close() stops the motors.
	p_gamepad->controller.Close();
	delete p_gamepad;
}

const std::string &gamepad_device(Gamepad *p_gamepad) {
	return p_gamepad->device;
}

void gamepad_info(Gamepad *p_gamepad, GamepadInfo &r_info) {
	BGameController &controller = p_gamepad->controller;
	r_info.name = controller.Name() ? controller.Name() : "";
	r_info.vendor = controller.VendorID();
	r_info.product = controller.ProductID();
	switch (controller.Connection()) {
		case B_GAME_CONTROLLER_CONNECTION_USB:
			r_info.bus = 0x03;
			break;
		case B_GAME_CONTROLLER_CONNECTION_BLUETOOTH:
			r_info.bus = 0x05;
			break;
		default:
			r_info.bus = 0;
			break;
	}
	r_info.mapped = controller.HasMapping();
	r_info.rumble = controller.CanRumble();
	r_info.motion = controller.HasMotion();
}

bool gamepad_update(Gamepad *p_gamepad, GamepadState &r_state) {
	BGameController &controller = p_gamepad->controller;
	if (controller.Update() != B_OK) {
		return false;
	}
	r_state.buttons = controller.ButtonValues();
	for (int i = 0; i < kGamepadAxes; i++) {
		r_state.axes[i] = controller.AxisValue(game_controller_axis(i));
	}

	int32 count = controller.CountRawAxes();
	r_state.raw_axis_count = count < kRawAxesMax ? count : kRawAxesMax;
	for (int i = 0; i < r_state.raw_axis_count; i++) {
		r_state.raw_axes[i] = controller.RawAxisValue(i);
	}
	count = controller.CountRawButtons();
	r_state.raw_button_count = count < kRawButtonsMax ? count : kRawButtonsMax;
	for (int i = 0; i < r_state.raw_button_count; i++) {
		r_state.raw_buttons[i] = controller.IsRawButtonDown(i);
	}
	r_state.hat = controller.CountRawHats() > 0 ? controller.RawHatValue(0) : 0;

	r_state.has_motion = false;
	if (controller.IsMotionEnabled()) {
		game_controller_motion motion;
		if (controller.GetMotion(&motion) == B_OK) {
			r_state.has_motion = true;
			for (int i = 0; i < 3; i++) {
				r_state.acceleration[i] = motion.acceleration[i];
				r_state.rotation[i] = motion.rotation[i];
			}
		}
	}
	return true;
}

void gamepad_rumble(Gamepad *p_gamepad, float p_strong, float p_weak, int64_t p_duration) {
	if (p_strong <= 0 && p_weak <= 0) {
		p_gamepad->controller.StopRumble();
		return;
	}
	p_gamepad->controller.SetRumble(p_strong, p_weak, p_duration);
}

void gamepad_set_motion(Gamepad *p_gamepad, bool p_enabled) {
	p_gamepad->controller.SetMotionEnabled(p_enabled);
}

} // namespace r5_platform
