/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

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
// The file Tracker launched this program to open (the first ref of the
// B_REFS_RECEIVED message the roster sends before B_READY_TO_RUN), as a
// path; empty when there is none. Valid after app_start().
std::string app_launch_document();
// True once after the system colours changed (B_COLORS_UPDATED, the
// Appearance settings or an R5 theme).
bool app_pop_colors_changed();
// The panel background and the control highlight (ui_color()), red, green,
// blue, alpha (step E1: light or dark, the accent colour).
void ui_colors(uint8_t r_panel[4], uint8_t r_accent[4]);

enum WindowEventType {
	WINDOW_EVENT_RECT, // x, y, width, height: the content area moved or resized
	WINDOW_EVENT_FOCUS_IN,
	WINDOW_EVENT_FOCUS_OUT,
	WINDOW_EVENT_CLOSE_REQUEST, // the close button, or Quit from the Deskbar
	WINDOW_EVENT_MINIMIZED, // flag: minimised (true) or restored (false)
	WINDOW_EVENT_VISIBLE, // flag: shown on the current workspace
	// Input (step G2). modifiers: PhysicalModifier bits (r5_input.h).
	// A key: key (Haiku's raw code), flag (down), echo (a repeat), text
	// (the key's characters with the modifiers, UTF-8; empty for a key
	// without any).
	WINDOW_EVENT_KEY,
	// The pointer moved: fx, fy in the view; dx, dy how far, when the
	// pointer is captured (the view sends it back to its centre);
	// buttons; pressure (-1: not a pen).
	WINDOW_EVENT_MOUSE_MOTION,
	// Buttons went down or up: fx, fy; buttons (all that are down now,
	// Haiku's bits); changed (the bits that changed); clicks (2 for a
	// double click).
	WINDOW_EVENT_MOUSE_BUTTON,
	// The wheel: dx, dy as Haiku gives them (positive y: down); fx, fy.
	WINDOW_EVENT_MOUSE_WHEEL,
	WINDOW_EVENT_MOUSE_ENTER,
	WINDOW_EVENT_MOUSE_EXIT,
	// An input method (B_INPUT_METHOD_EVENT): text not yet confirmed, with
	// the selection in characters (selection_start, selection_length).
	WINDOW_EVENT_IME_UPDATE,
	// The confirmed text of an input method.
	WINDOW_EVENT_IME_COMMIT,
	// Files dropped on the view (from Tracker): files, their paths.
	WINDOW_EVENT_DROP_FILES,
};

struct WindowEvent {
	WindowEventType type;
	int32_t x = 0;
	int32_t y = 0;
	int32_t width = 0;
	int32_t height = 0;
	bool flag = false;

	// Input.
	float fx = 0;
	float fy = 0;
	float dx = 0;
	float dy = 0;
	float pressure = -1;
	uint32_t key = 0;
	uint32_t modifiers = 0;
	uint32_t buttons = 0;
	uint32_t changed = 0;
	int32_t clicks = 0;
	bool echo = false;
	int32_t selection_start = 0;
	int32_t selection_length = 0;
	std::string text;
	std::vector<std::string> files;
};

// Godot's mouse modes (DisplayServerEnums::MouseMode, same order).
enum MouseMode {
	MOUSE_VISIBLE,
	MOUSE_HIDDEN,
	MOUSE_CAPTURED,
	MOUSE_CONFINED,
	MOUSE_CONFINED_HIDDEN,
};

// Godot's cursor shapes (DisplayServerEnums::CursorShape, same order).
static const int kCursorShapeCount = 17;

class Window;

// A BWindow (B_TITLED_WINDOW) with one BView that fills it. p_x, p_y: the
// content area's top left on the screen; p_width, p_height: its size.
Window *window_create(const char *p_title, int32_t p_x, int32_t p_y, int32_t p_width, int32_t p_height);
// Closes the BWindow (BWindow::Quit()).
void window_destroy(Window *p_window);

void window_show(Window *p_window);
// The BView* for vkCreateViewSurfaceRFIVE().
void *window_view(Window *p_window);
#if defined(GLES3_ENABLED)
// OpenGL for Godot's Compatibility renderer: a BGLView over the view, as
// Haiku's GLTeapot. False when there is no OpenGL (no EGL renderer).
bool window_gl_create(Window *p_window);
// Makes the context current on the calling thread (BGLView::LockGL()), and
// keeps it until window_gl_release_current() on the same thread.
void window_gl_make_current(Window *p_window);
void window_gl_release_current(Window *p_window);
// Shows the frame (BGLView::SwapBuffers()); it does not wait for the screen
// (r5os #5509).
void window_gl_swap_buffers(Window *p_window);
// V-sync for OpenGL: waits for the screen's retrace (BScreen::WaitForRetrace())
// or, when its driver has none, until one refresh period has passed since
// the last frame.
void window_gl_wait_frame(Window *p_window, float p_refresh_rate);
void window_gl_destroy(Window *p_window);
#endif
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

// How a window stays with others (step E1), Haiku's window feels.
enum WindowFeel {
	WINDOW_FEEL_NORMAL, // B_NORMAL_WINDOW_FEEL
	WINDOW_FEEL_ON_TOP, // B_FLOATING_ALL_WINDOW_FEEL: over every window
	// B_FLOATING_SUBSET_WINDOW_FEEL: over the windows of its subset, and
	// shown while one of them is the active window (a popup, a floating
	// dock, a transient window).
	WINDOW_FEEL_FLOATING,
	// B_MODAL_SUBSET_WINDOW_FEEL: over its subset, which gets no input
	// while it is open (an exclusive dialog).
	WINDOW_FEEL_MODAL,
};
// Sets the feel and the subset: the windows it floats over or blocks.
// Haiku takes only windows with the normal feel into a subset
// (BWindow::AddToSubset()); p_subset lists those.
void window_set_feel(Window *p_window, WindowFeel p_feel, Window *const *p_subset, int p_subset_count);
// A window that never becomes the active one (B_AVOID_FOCUS) and takes the
// first click (B_WILL_ACCEPT_FIRST_CLICK): popups, tooltips; the keys stay
// with the active window.
void window_set_no_focus(Window *p_window, bool p_no_focus);
void window_set_minimizable(Window *p_window, bool p_minimizable);
void window_set_zoomable(Window *p_window, bool p_zoomable);
void window_activate(Window *p_window);
bool window_is_active(Window *p_window);
// Shown on the current workspace and not minimised.
bool window_is_visible(Window *p_window);
// The index of the screen the window is on (BScreen(BWindow*)).
int window_screen(Window *p_window);

// Input (step G2).
// Hidden, captured or confined as Godot's modes say. Captured: the pointer
// is hidden and kept at the view's centre, and motion events carry how far
// it moved. Confined: the pointer is kept inside the view. Both only while
// the window is active.
void window_set_mouse_mode(Window *p_window, MouseMode p_mode);
// Moves the pointer to a place in the view.
void window_warp_mouse(Window *p_window, int32_t p_x, int32_t p_y);
// The cursor over the view: one of Godot's shapes (BCursor's system
// cursors), or the picture set for that shape.
void window_set_cursor_shape(Window *p_window, int p_shape);
// A picture for a shape: p_rgba is width*height pixels, 4 bytes each
// (red, green, blue, alpha). p_rgba nullptr puts back the system cursor.
void window_set_custom_cursor(Window *p_window, int p_shape, const uint8_t *p_rgba, int32_t p_width, int32_t p_height, int32_t p_hot_x, int32_t p_hot_y);
// Input method: on, the view says it is B_INPUT_METHOD_AWARE and gets the
// text not yet confirmed; off, input methods type into it as keys.
void window_set_ime_active(Window *p_window, bool p_active);
// Where the text cursor is in the view, for the input method's window.
void window_set_ime_position(Window *p_window, int32_t p_x, int32_t p_y);

// Screens, through BScreen: count, frame, and refresh rate in Hz (from the
// mode's pixel clock and totals; 0 when unknown).
int screen_count();
bool screen_frame(int p_screen, int32_t &r_x, int32_t &r_y, int32_t &r_width, int32_t &r_height);
float screen_refresh_rate(int p_screen);
// Dots per inch from the monitor's size in its EDID (BScreen::GetMonitorInfo(),
// in centimetres, as Haiku's Screen preferences read it); 0 when unknown.
int screen_dpi(int p_screen);

} // namespace r5_platform
