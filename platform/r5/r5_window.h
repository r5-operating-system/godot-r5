/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include <cstdint>

// The Haiku side of DisplayServerR5: the BApplication, the BWindow with its
// BView, and the screens. Only plain types cross this header, so Godot's
// sources and the Be headers never meet in one file (as r5_system.h).
//
// Threads, the BeOS way: the BApplication runs on a thread of its own (as
// SDL does on Haiku, src/core/haiku/SDL_BeApp.cc), each window on its
// BWindow thread. Those threads never call into Godot: they put events in
// the window's queue, and Godot's main thread takes them in
// DisplayServerR5::process_events(). Godot's calls lock the BWindow
// (BLooper::Lock()) for the time of one call.

namespace r5_platform {

// Starts the BApplication thread and waits until it runs. False when no
// BApplication can be made (no app_server).
bool app_start();
// Quits the BApplication and waits for its thread.
void app_stop();

enum WindowEventType {
	WINDOW_EVENT_RECT, // x, y, width, height: the content area moved or resized
	WINDOW_EVENT_FOCUS_IN,
	WINDOW_EVENT_FOCUS_OUT,
	WINDOW_EVENT_CLOSE_REQUEST, // the close button, or Quit from the Deskbar
	WINDOW_EVENT_MINIMIZED, // flag: minimised (true) or restored (false)
	WINDOW_EVENT_VISIBLE, // flag: shown on the current workspace
};

struct WindowEvent {
	WindowEventType type;
	int32_t x = 0;
	int32_t y = 0;
	int32_t width = 0;
	int32_t height = 0;
	bool flag = false;
};

class Window;

// A BWindow (B_TITLED_WINDOW) with one BView that fills it. p_x, p_y: the
// content area's top left on the screen; p_width, p_height: its size.
Window *window_create(const char *p_title, int32_t p_x, int32_t p_y, int32_t p_width, int32_t p_height);
// Closes the BWindow (BWindow::Quit()).
void window_destroy(Window *p_window);

void window_show(Window *p_window);
// The BView* for vkCreateViewSurfaceRFIVE().
void *window_view(Window *p_window);
// Takes the oldest queued event. False when the queue is empty.
bool window_pop_event(Window *p_window, WindowEvent &r_event);

void window_set_title(Window *p_window, const char *p_title);
void window_move_to(Window *p_window, int32_t p_x, int32_t p_y);
void window_resize_to(Window *p_window, int32_t p_width, int32_t p_height);
// 0 for no limit on a side; Haiku's own limits otherwise.
void window_set_size_limits(Window *p_window, int32_t p_min_width, int32_t p_min_height, int32_t p_max_width, int32_t p_max_height);
// The content area, and the frame with the tab and border (DecoratorFrame()).
void window_get_frame(Window *p_window, int32_t &r_x, int32_t &r_y, int32_t &r_width, int32_t &r_height);
void window_get_decorator_frame(Window *p_window, int32_t &r_x, int32_t &r_y, int32_t &r_width, int32_t &r_height);

void window_minimize(Window *p_window, bool p_minimize);
bool window_is_minimized(Window *p_window);
// Fills the screen the window is on, the way Haiku's MediaPlayer does
// (MainWin::_ToggleFullscreen()): the screen's resolution does not change.
// False puts back the frame from before.
void window_set_fullscreen(Window *p_window, bool p_fullscreen);
// Haiku's zoom: the window takes the screen's size; again puts it back.
void window_zoom(Window *p_window);
// True after a zoom, until the window is zoomed back or resized.
bool window_is_zoomed(Window *p_window);

void window_set_borderless(Window *p_window, bool p_borderless);
void window_set_resizable(Window *p_window, bool p_resizable);
void window_set_always_on_top(Window *p_window, bool p_on_top);
void window_set_minimizable(Window *p_window, bool p_minimizable);
void window_set_zoomable(Window *p_window, bool p_zoomable);
void window_activate(Window *p_window);
bool window_is_active(Window *p_window);
// Shown on the current workspace and not minimised.
bool window_is_visible(Window *p_window);
// The index of the screen the window is on (BScreen(BWindow*)).
int window_screen(Window *p_window);

// Screens, through BScreen: count, frame, and refresh rate in Hz (from the
// mode's pixel clock and totals; 0 when unknown).
int screen_count();
bool screen_frame(int p_screen, int32_t &r_x, int32_t &r_y, int32_t &r_width, int32_t &r_height);
float screen_refresh_rate(int p_screen);
// Dots per inch from the monitor's size in its EDID (BScreen::GetMonitorInfo(),
// in centimetres, as Haiku's Screen preferences read it); 0 when unknown.
int screen_dpi(int p_screen);

} // namespace r5_platform
