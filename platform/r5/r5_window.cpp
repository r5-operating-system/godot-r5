/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "r5_window.h"

#include <app/Application.h>
#include <kernel/OS.h>
#include <kernel/image.h>
#include <interface/InterfaceDefs.h>
#include <add-ons/graphics/Accelerant.h>
#include <interface/Screen.h>
#include <interface/View.h>
#include <interface/Window.h>
#include <storage/AppFileInfo.h>
#include <storage/File.h>
#include <support/Autolock.h>
#include <support/List.h>
#include <support/Locker.h>

#include <deque>

#include <fcntl.h>
#include <string.h>

namespace r5_platform {

// Used when the executable has no signature of its own (an export template
// as it comes). The same fallback idea as SDL's "application/x-SDL-executable".
static const char *kDefaultSignature = "application/x-vnd.Godot-Game";

static thread_id sAppThread = -1;
static sem_id sAppReady = -1;
static volatile bool sAppQuitting = false;
static volatile status_t sAppStatus = B_NO_INIT;

class Window;

// The BApplication. Quit from the Deskbar asks every Godot window to close,
// like its close button, so the game decides; only app_stop() quits it.
class GodotApplication : public BApplication {
public:
	GodotApplication(const char *p_signature, status_t *r_status) :
			BApplication(p_signature, r_status) {}

	virtual void ReadyToRun() override {
		sAppStatus = B_OK;
		release_sem(sAppReady);
	}

	virtual bool QuitRequested() override;
};

class GodotView : public BView {
public:
	GodotView(BRect p_frame) :
			BView(p_frame, "godot", B_FOLLOW_ALL, B_WILL_DRAW) {}
};

class Window : public BWindow {
public:
	Window(BRect p_frame, const char *p_title) :
			BWindow(p_frame, p_title, B_TITLED_WINDOW, B_ASYNCHRONOUS_CONTROLS) {
		view = new GodotView(Bounds());
		AddChild(view);
	}

	GodotView *view = nullptr;

	BRect saved_frame;
	bool fullscreen = false;
	bool zoomed = false;
	float zoom_width = -1;
	float zoom_height = -1;

	void push(const WindowEvent &p_event) {
		BAutolock lock(queue_lock);
		queue.push_back(p_event);
	}

	bool pop(WindowEvent &r_event) {
		BAutolock lock(queue_lock);
		if (queue.empty()) {
			return false;
		}
		r_event = queue.front();
		queue.pop_front();
		return true;
	}

	void push_rect() {
		BRect frame = Frame();
		WindowEvent event;
		event.type = WINDOW_EVENT_RECT;
		event.x = (int32_t)frame.left;
		event.y = (int32_t)frame.top;
		event.width = frame.IntegerWidth() + 1;
		event.height = frame.IntegerHeight() + 1;
		push(event);
	}

	void push_visible() {
		WindowEvent event;
		event.type = WINDOW_EVENT_VISIBLE;
		event.flag = !IsMinimized() && (Workspaces() & (1u << current_workspace())) != 0;
		push(event);
	}

	virtual void FrameMoved(BPoint p_position) override {
		BWindow::FrameMoved(p_position);
		push_rect();
	}

	virtual void FrameResized(float p_width, float p_height) override {
		BWindow::FrameResized(p_width, p_height);
		if (p_width != zoom_width || p_height != zoom_height) {
			zoomed = false;
		}
		push_rect();
	}

	// Haiku's Zoom() (Window.cpp) zooms when the size is not the zoom size
	// and zooms back otherwise: each call of this hook flips the state. A
	// resize to another size ends it.
	// The hook below would hide BWindow::Zoom() without arguments.
	using BWindow::Zoom;
	virtual void Zoom(BPoint p_origin, float p_width, float p_height) override {
		zoomed = !zoomed;
		zoom_width = p_width;
		zoom_height = p_height;
		BWindow::Zoom(p_origin, p_width, p_height);
	}

	virtual void WindowActivated(bool p_active) override {
		BWindow::WindowActivated(p_active);
		WindowEvent event;
		event.type = p_active ? WINDOW_EVENT_FOCUS_IN : WINDOW_EVENT_FOCUS_OUT;
		push(event);
	}

	virtual void Minimize(bool p_minimize) override {
		BWindow::Minimize(p_minimize);
		WindowEvent event;
		event.type = WINDOW_EVENT_MINIMIZED;
		// BWindow::Minimize() ignores some calls (a hidden window, no
		// change): report what it did.
		event.flag = IsMinimized();
		push(event);
		push_visible();
	}

	virtual void WorkspaceActivated(int32 p_workspace, bool p_active) override {
		BWindow::WorkspaceActivated(p_workspace, p_active);
		push_visible();
	}

	// The window moved to other workspaces (the Workspaces menu, or a
	// script setting "Workspaces").
	virtual void WorkspacesChanged(uint32 p_old, uint32 p_new) override {
		BWindow::WorkspacesChanged(p_old, p_new);
		push_visible();
	}

	virtual void ScreenChanged(BRect p_frame, color_space p_mode) override {
		BWindow::ScreenChanged(p_frame, p_mode);
		push_rect();
	}

	// Godot decides whether the window closes (WINDOW_EVENT_CLOSE_REQUEST);
	// window_destroy() closes it with Quit(), which does not ask.
	virtual bool QuitRequested() override {
		WindowEvent event;
		event.type = WINDOW_EVENT_CLOSE_REQUEST;
		push(event);
		return false;
	}

private:
	BLocker queue_lock;
	std::deque<WindowEvent> queue;
};

static BLocker sWindowsLock("godot windows");
static BList sWindows;

bool GodotApplication::QuitRequested() {
	if (sAppQuitting) {
		return true;
	}
	BAutolock lock(sWindowsLock);
	for (int32 i = 0; i < sWindows.CountItems(); i++) {
		Window *window = static_cast<Window *>(sWindows.ItemAt(i));
		WindowEvent event;
		event.type = WINDOW_EVENT_CLOSE_REQUEST;
		window->push(event);
	}
	return false;
}

static void _get_signature(char *r_signature, size_t p_size) {
	strlcpy(r_signature, kDefaultSignature, p_size);
	image_info info;
	int32 cookie = 0;
	while (get_next_image_info(B_CURRENT_TEAM, &cookie, &info) == B_OK) {
		if (info.type != B_APP_IMAGE) {
			continue;
		}
		BFile file(info.name, O_RDONLY);
		BAppFileInfo app_info(&file);
		char signature[B_MIME_TYPE_LENGTH];
		if (file.InitCheck() == B_OK && app_info.InitCheck() == B_OK && app_info.GetSignature(signature) == B_OK) {
			strlcpy(r_signature, signature, p_size);
		}
		break;
	}
}

static status_t _app_thread(void *) {
	char signature[B_MIME_TYPE_LENGTH];
	_get_signature(signature, sizeof(signature));
	status_t status = B_OK;
	GodotApplication *app = new GodotApplication(signature, &status);
	if (status != B_OK) {
		// No app_server, or no registrar.
		delete app;
		sAppStatus = status;
		release_sem(sAppReady);
		return status;
	}
	app->Run();
	delete app;
	return B_OK;
}

bool app_start() {
	if (be_app != nullptr) {
		return true;
	}
	sAppReady = create_sem(0, "godot app ready");
	if (sAppReady < B_OK) {
		return false;
	}
	sAppThread = spawn_thread(_app_thread, "godot application", B_DISPLAY_PRIORITY, nullptr);
	if (sAppThread < B_OK || resume_thread(sAppThread) != B_OK) {
		delete_sem(sAppReady);
		sAppReady = -1;
		return false;
	}
	// ReadyToRun() releases it, or the thread when BApplication fails.
	status_t status = acquire_sem_etc(sAppReady, 1, B_RELATIVE_TIMEOUT, 10000000);
	delete_sem(sAppReady);
	sAppReady = -1;
	if (status != B_OK || sAppStatus != B_OK || be_app == nullptr) {
		if (sAppStatus != B_OK && sAppStatus != B_NO_INIT) {
			status_t result;
			wait_for_thread(sAppThread, &result);
		}
		sAppThread = -1;
		return false;
	}
	return true;
}

void app_stop() {
	if (sAppThread < B_OK) {
		return;
	}
	sAppQuitting = true;
	if (be_app != nullptr) {
		be_app->PostMessage(B_QUIT_REQUESTED);
	}
	status_t result;
	wait_for_thread(sAppThread, &result);
	sAppThread = -1;
	sAppQuitting = false;
}

Window *window_create(const char *p_title, int32_t p_x, int32_t p_y, int32_t p_width, int32_t p_height) {
	BRect frame(p_x, p_y, p_x + p_width - 1, p_y + p_height - 1);
	Window *window = new Window(frame, p_title);
	BAutolock lock(sWindowsLock);
	sWindows.AddItem(window);
	return window;
}

void window_destroy(Window *p_window) {
	{
		BAutolock lock(sWindowsLock);
		sWindows.RemoveItem(p_window);
	}
	if (p_window->Lock()) {
		p_window->Quit();
	}
}

void window_show(Window *p_window) {
	BAutolock lock(p_window);
	p_window->Show();
}

void *window_view(Window *p_window) {
	return static_cast<BView *>(p_window->view);
}

bool window_pop_event(Window *p_window, WindowEvent &r_event) {
	return p_window->pop(r_event);
}

void window_set_title(Window *p_window, const char *p_title) {
	BAutolock lock(p_window);
	p_window->SetTitle(p_title);
}

void window_move_to(Window *p_window, int32_t p_x, int32_t p_y) {
	BAutolock lock(p_window);
	p_window->MoveTo(p_x, p_y);
}

void window_resize_to(Window *p_window, int32_t p_width, int32_t p_height) {
	BAutolock lock(p_window);
	p_window->ResizeTo(p_width - 1, p_height - 1);
}

void window_set_size_limits(Window *p_window, int32_t p_min_width, int32_t p_min_height, int32_t p_max_width, int32_t p_max_height) {
	BAutolock lock(p_window);
	float min_width, max_width, min_height, max_height;
	p_window->GetSizeLimits(&min_width, &max_width, &min_height, &max_height);
	// Haiku's defaults stay where Godot sets no limit (0).
	static const float kNoLimit = 32768;
	p_window->SetSizeLimits(
			p_min_width > 0 ? p_min_width - 1 : 0,
			p_max_width > 0 ? p_max_width - 1 : kNoLimit,
			p_min_height > 0 ? p_min_height - 1 : 0,
			p_max_height > 0 ? p_max_height - 1 : kNoLimit);
}

static void _rect_out(BRect p_rect, int32_t &r_x, int32_t &r_y, int32_t &r_width, int32_t &r_height) {
	r_x = (int32_t)p_rect.left;
	r_y = (int32_t)p_rect.top;
	r_width = p_rect.IntegerWidth() + 1;
	r_height = p_rect.IntegerHeight() + 1;
}

void window_get_frame(Window *p_window, int32_t &r_x, int32_t &r_y, int32_t &r_width, int32_t &r_height) {
	BAutolock lock(p_window);
	_rect_out(p_window->Frame(), r_x, r_y, r_width, r_height);
}

void window_get_decorator_frame(Window *p_window, int32_t &r_x, int32_t &r_y, int32_t &r_width, int32_t &r_height) {
	BAutolock lock(p_window);
	_rect_out(p_window->DecoratorFrame(), r_x, r_y, r_width, r_height);
}

void window_minimize(Window *p_window, bool p_minimize) {
	BAutolock lock(p_window);
	p_window->Minimize(p_minimize);
}

bool window_is_minimized(Window *p_window) {
	BAutolock lock(p_window);
	return p_window->IsMinimized();
}

void window_set_fullscreen(Window *p_window, bool p_fullscreen) {
	BAutolock lock(p_window);
	if (p_fullscreen == p_window->fullscreen) {
		return;
	}
	p_window->fullscreen = p_fullscreen;
	// Haiku MediaPlayer's way (src/apps/mediaplayer/MainWin.cpp,
	// _ToggleFullscreen()): the content area covers the screen, the tab and
	// border lie outside it, and the screen's mode stays as it is.
	if (p_fullscreen) {
		p_window->saved_frame = p_window->Frame();
		BScreen screen(p_window);
		BRect rect(screen.Frame());
		p_window->Hide();
		p_window->MoveTo(rect.left, rect.top);
		p_window->ResizeTo(rect.Width(), rect.Height());
		p_window->Show();
	} else {
		p_window->Hide();
		p_window->MoveTo(p_window->saved_frame.left, p_window->saved_frame.top);
		p_window->ResizeTo(p_window->saved_frame.Width(), p_window->saved_frame.Height());
		p_window->Show();
	}
}

void window_zoom(Window *p_window) {
	BAutolock lock(p_window);
	p_window->Zoom();
}

bool window_is_zoomed(Window *p_window) {
	BAutolock lock(p_window);
	return p_window->zoomed;
}

void window_set_borderless(Window *p_window, bool p_borderless) {
	BAutolock lock(p_window);
	p_window->SetLook(p_borderless ? B_NO_BORDER_WINDOW_LOOK : B_TITLED_WINDOW_LOOK);
}

static void _set_flag(Window *p_window, uint32 p_flag, bool p_set) {
	BAutolock lock(p_window);
	uint32 flags = p_window->Flags();
	p_window->SetFlags(p_set ? (flags | p_flag) : (flags & ~p_flag));
}

void window_set_resizable(Window *p_window, bool p_resizable) {
	_set_flag(p_window, B_NOT_RESIZABLE, !p_resizable);
}

void window_set_minimizable(Window *p_window, bool p_minimizable) {
	_set_flag(p_window, B_NOT_MINIMIZABLE, !p_minimizable);
}

void window_set_zoomable(Window *p_window, bool p_zoomable) {
	_set_flag(p_window, B_NOT_ZOOMABLE, !p_zoomable);
}

void window_set_always_on_top(Window *p_window, bool p_on_top) {
	// MediaPlayer's "Always on top" (MainWin::_ToggleAlwaysOnTop()).
	BAutolock lock(p_window);
	p_window->SetFeel(p_on_top ? B_FLOATING_ALL_WINDOW_FEEL : B_NORMAL_WINDOW_FEEL);
}

void window_activate(Window *p_window) {
	BAutolock lock(p_window);
	p_window->Activate(true);
}

bool window_is_active(Window *p_window) {
	BAutolock lock(p_window);
	return p_window->IsActive();
}

bool window_is_visible(Window *p_window) {
	BAutolock lock(p_window);
	return !p_window->IsHidden() && !p_window->IsMinimized() && (p_window->Workspaces() & (1u << current_workspace())) != 0;
}

static bool _screen_at(int p_screen, BScreen &r_screen) {
	for (int i = 0; i < p_screen; i++) {
		if (r_screen.SetToNext() != B_OK) {
			return false;
		}
	}
	return r_screen.IsValid();
}

int window_screen(Window *p_window) {
	screen_id id;
	{
		BAutolock lock(p_window);
		BScreen screen(p_window);
		id = screen.ID();
	}
	BScreen screen(B_MAIN_SCREEN_ID);
	for (int index = 0; screen.IsValid(); index++) {
		if (screen.ID().id == id.id) {
			return index;
		}
		if (screen.SetToNext() != B_OK) {
			break;
		}
	}
	return 0;
}

int screen_count() {
	BScreen screen(B_MAIN_SCREEN_ID);
	int count = 0;
	while (screen.IsValid()) {
		count++;
		if (screen.SetToNext() != B_OK) {
			break;
		}
	}
	return count > 0 ? count : 1;
}

bool screen_frame(int p_screen, int32_t &r_x, int32_t &r_y, int32_t &r_width, int32_t &r_height) {
	BScreen screen(B_MAIN_SCREEN_ID);
	if (!_screen_at(p_screen, screen)) {
		return false;
	}
	_rect_out(screen.Frame(), r_x, r_y, r_width, r_height);
	return true;
}

float screen_refresh_rate(int p_screen) {
	BScreen screen(B_MAIN_SCREEN_ID);
	display_mode mode;
	if (!_screen_at(p_screen, screen) || screen.GetMode(&mode) != B_OK) {
		return 0;
	}
	// pixel_clock is in kHz (Haiku's Screen preferences compute the rate
	// the same way).
	const float total = float(mode.timing.h_total) * float(mode.timing.v_total);
	if (total <= 0) {
		return 0;
	}
	return float(mode.timing.pixel_clock) * 1000.0f / total;
}

int screen_dpi(int p_screen) {
	BScreen screen(B_MAIN_SCREEN_ID);
	monitor_info info;
	if (!_screen_at(p_screen, screen) || screen.GetMonitorInfo(&info) != B_OK || info.width == 0) {
		return 0;
	}
	const float inches = float(info.width) / 2.54f;
	return int(screen.Frame().Width() + 1) / inches + 0.5f;
}

} // namespace r5_platform
