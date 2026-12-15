/* SPDX-License-Identifier: MIT */
/* Copyright 2026 R5 Operating System Contributors */

#include "r5_window.h"

#include "r5_input.h"

#include <app/Application.h>
#include <app/AppDefs.h>
#include <app/Cursor.h>
#include <app/Messenger.h>
#include <kernel/OS.h>
#include <kernel/image.h>
#include <interface/Bitmap.h>
#include <interface/Font.h>
#include <interface/Input.h>
#include <interface/InterfaceDefs.h>
#include <add-ons/graphics/Accelerant.h>
#include <interface/Screen.h>
#include <interface/View.h>
#include <interface/Window.h>
#if defined(GLES3_ENABLED)
// Mesa's GL Kit header (mesa_devel: develop/headers/os/opengl, on the
// include path for this file only, r5_gl_include_path).
#include <GLView.h>
#endif
#include <storage/AppFileInfo.h>
#include <storage/Entry.h>
#include <storage/File.h>
#include <storage/Path.h>
#include <support/Autolock.h>
#include <support/List.h>
#include <support/Locker.h>

#include <deque>
#include <vector>

#include <fcntl.h>
#include <math.h>
#include <string.h>

namespace r5_platform {

// Used when the executable has no signature of its own (an export template
// as it comes). The same fallback idea as SDL's "application/x-SDL-executable".
static const char *kDefaultSignature = "application/x-vnd.Godot-Game";

static thread_id sAppThread = -1;
static sem_id sAppReady = -1;
static volatile bool sAppQuitting = false;
static volatile status_t sAppStatus = B_NO_INIT;
// Written by RefsReceived() before ReadyToRun() releases sAppReady, read
// after app_start() acquired it.
static std::string sLaunchDocument;
// B_COLORS_UPDATED, from the BApplication thread to Godot's main thread
// (app_pop_colors_changed()).
static BLocker sAppEventsLock("godot app events");
static bool sAppColorsChanged = false;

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

	// Tracker opens a document with B_REFS_RECEIVED, not with argv
	// (BRoster::ArgVector::Init() adds the document only after other
	// arguments). The roster sends it before B_READY_TO_RUN, so the first
	// one is the file this program was launched for.
	virtual void RefsReceived(BMessage *p_message) override {
		if (sAppStatus == B_OK || !sLaunchDocument.empty()) {
			return;
		}
		entry_ref ref;
		BPath path;
		if (p_message->FindRef("refs", &ref) == B_OK && path.SetTo(&ref) == B_OK) {
			sLaunchDocument = path.Path();
		}
	}

	virtual bool QuitRequested() override;

	// B_COLORS_UPDATED does not reach MessageReceived(): BApplication
	// passes it on to the windows in DispatchMessage() (Application.cpp).
	virtual void DispatchMessage(BMessage *p_message, BHandler *p_handler) override {
		if (p_message->what == B_COLORS_UPDATED) {
			BAutolock lock(sAppEventsLock);
			sAppColorsChanged = true;
		}
		BApplication::DispatchMessage(p_message, p_handler);
	}

	virtual void MessageReceived(BMessage *p_message) override {
		if (p_message->what == B_KEY_MAP_LOADED) {
			// The Keymap setting changed (input_server broadcasts it).
			keymap_load();
			return;
		}
		BApplication::MessageReceived(p_message);
	}
};

// The view Godot draws in, and where its input comes from: the focus view
// gets the input method (BWindow sends B_MODIFIERS_CHANGED and
// B_INPUT_METHOD_EVENT to it; the keys come through Window), and
// the pointer's messages come to the view under it. Its hooks run on the
// BWindow thread with the window locked, as all of Window's input state.
class GodotView : public BView {
public:
	GodotView(BRect p_frame, r5_platform::Window *p_owner) :
			BView(p_frame, "godot", B_FOLLOW_ALL, B_WILL_DRAW),
			owner(p_owner) {}

	virtual void MessageReceived(BMessage *p_message) override;
	virtual void MouseDown(BPoint p_where) override;
	virtual void MouseUp(BPoint p_where) override;
	virtual void MouseMoved(BPoint p_where, uint32 p_transit, const BMessage *p_drag) override;

	// A key message for the game (Window::DispatchMessage()).
	void Key(BMessage *p_message, bool p_down);

private:
	r5_platform::Window *owner;

	void _input_method(BMessage *p_message);
	uint32 _modifiers(const BMessage *p_message);
};

class Window : public BWindow {
public:
	Window(BRect p_frame, const char *p_title) :
			BWindow(p_frame, p_title, B_TITLED_WINDOW, B_ASYNCHRONOUS_CONTROLS) {
		view = new GodotView(Bounds(), this);
		AddChild(view);
		view->MakeFocus(true);
	}

	// The keys, before BWindow sees them, as SDL's Haiku backend does
	// (SDL_BWin::DispatchMessage()). BWindow::_HandleKeyDown() eats every
	// key pressed with Command (Alt) and turns some others into its own
	// functions, so the game would never get Alt+C or Alt+Left. Only the
	// keys that belong to the system still go to BWindow, and the game
	// does not get them: Alt+Q and Alt+W ask the game to close, as in
	// every Haiku program (owner's choice, 14 Dec 2026), Ctrl+Tab is the
	// Deskbar's switcher and PrtScr takes a screenshot.
	virtual void DispatchMessage(BMessage *p_message, BHandler *p_target) override {
		switch (p_message->what) {
			case B_KEY_DOWN:
			case B_UNMAPPED_KEY_DOWN:
			case B_KEY_UP:
			case B_UNMAPPED_KEY_UP: {
				const bool down = p_message->what == B_KEY_DOWN || p_message->what == B_UNMAPPED_KEY_DOWN;
				int32 key;
				if (p_message->FindInt32("key", &key) != B_OK || key < 0 || key >= 256) {
					break;
				}
				if (down && _is_system_key(p_message, key)) {
					system_keys[key] = true;
					break;
				}
				if (!down && system_keys[key]) {
					system_keys[key] = false;
					return;
				}
				view->Key(p_message, down);
				return;
			}
			// With OpenGL the BGLView covers the Godot view, and Haiku sends
			// the pointer's messages to the view under it. The Godot view
			// takes them; both views have the same place and size, so the
			// coordinates are the same. While the Godot view asks for every
			// pointer event (pointer_events, a captured or confined pointer)
			// app_server sends it its own copy of each button and move as
			// well, so the BGLView's copy is dropped: passed on, every move
			// would count twice.
			case B_MOUSE_DOWN:
			case B_MOUSE_UP:
			case B_MOUSE_MOVED:
			case B_MOUSE_WHEEL_CHANGED: {
#if defined(GLES3_ENABLED)
				if (gl_view != nullptr && p_target == gl_view) {
					if (pointer_events && p_message->what != B_MOUSE_WHEEL_CHANGED) {
						return;
					}
					p_target = view;
				}
#endif
			} break;
		}
#if defined(GLES3_ENABLED)
		// A drop lands on the view under the pointer too: files dropped
		// on the BGLView go to the Godot view (GodotView::MessageReceived()).
		if (gl_view != nullptr && p_target == gl_view && p_message->WasDropped()) {
			p_target = view;
		}
#endif
		BWindow::DispatchMessage(p_message, p_target);
	}

	virtual ~Window() {
		for (int i = 0; i < kCursorShapeCount; i++) {
			delete system_cursors[i];
			delete custom_cursors[i];
		}
		delete no_cursor;
	}

	GodotView *view = nullptr;
	// The view has SetEventMask(B_POINTER_EVENTS) (apply_mouse_mode()).
	bool pointer_events = false;
	// The Compatibility renderer's view (OpenGL), over the Godot view; the
	// thread that has it locked (LockGL()) draws.
#if defined(GLES3_ENABLED)
	BGLView *gl_view = nullptr;
	thread_id gl_thread = -1;
	// window_gl_wait_frame(): the screen to wait on, or the clock once the
	// screen cannot wait for its retrace.
	BScreen *gl_screen = nullptr;
	bool gl_retrace_failed = false;
	bigtime_t gl_last_frame = 0;
#endif

	// The windows of its subset (window_set_feel()).
	std::vector<BWindow *> subset;

	BRect saved_frame;
	bool fullscreen = false;
	bool zoomed = false;
	float zoom_width = -1;
	float zoom_height = -1;

	// Input. Guarded by the window's lock (the hooks run with it held;
	// Godot's calls take it).
	MouseMode mouse_mode = MOUSE_VISIBLE;
	int cursor_shape = 0;
	BCursor *system_cursors[kCursorShapeCount] = {};
	BCursor *custom_cursors[kCursorShapeCount] = {};
	BCursor *no_cursor = nullptr;
	uint32 buttons = 0; // the buttons down, as last reported
	uint32 last_modifiers = 0; // Haiku's, from the last key or mouse message
	bool ime_active = false;
	BPoint ime_position;
	BMessenger ime_reply; // the input method's, while it runs

	// The view's centre, where a captured pointer is kept.
	BPoint view_centre() const {
		BRect bounds = view->Bounds();
		return BPoint(floorf((bounds.left + bounds.right) / 2), floorf((bounds.top + bounds.bottom) / 2));
	}

	void warp_to(BPoint p_view_point) {
		BPoint screen = view->ConvertToScreen(p_view_point);
		mouse_warp_screen((int32_t)roundf(screen.x), (int32_t)roundf(screen.y));
	}

	bool grabs_pointer() const {
		return mouse_mode == MOUSE_CAPTURED || mouse_mode == MOUSE_CONFINED || mouse_mode == MOUSE_CONFINED_HIDDEN;
	}

	void update_cursor();
	void apply_mouse_mode();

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
		// A captured or confined pointer is let go while another window
		// is active, and taken again when this one is.
		apply_mouse_mode();
		if (!p_active) {
			buttons = 0;
		}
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
	// The keys whose press went to BWindow: their release does too.
	bool system_keys[256] = {};

	// The keys BWindow::_HandleKeyDown() (Window.cpp) keeps for the system.
	static bool _is_system_key(BMessage *p_message, int32 p_key) {
		const char *bytes;
		if (p_message->what != B_KEY_DOWN || p_message->FindString("bytes", &bytes) != B_OK) {
			return false;
		}
		int32 modifiers = 0;
		p_message->FindInt32("modifiers", &modifiers);
		const char c = bytes[0];
		if ((modifiers & B_COMMAND_KEY) != 0 && (c == 'q' || c == 'Q' || c == 'w' || c == 'W')) {
			return true;
		}
		if ((modifiers & B_CONTROL_KEY) != 0 && (c == B_TAB || p_key == 0x11)) {
			return true;
		}
		return c == B_FUNCTION_KEY && p_key == B_PRINT_KEY;
	}
};

// Godot's cursor shapes as Haiku's system cursors, the way SDL's Haiku
// backend maps its own (src/video/haiku/SDL_bvideo.cc,
// HAIKU_CreateSystemCursor()). Haiku has one busy cursor for WAIT and BUSY,
// and one resize cursor per direction for the size and split shapes.
static const BCursorID kCursorIDs[kCursorShapeCount] = {
	B_CURSOR_ID_SYSTEM_DEFAULT, // ARROW
	B_CURSOR_ID_I_BEAM, // IBEAM
	B_CURSOR_ID_FOLLOW_LINK, // POINTING_HAND
	B_CURSOR_ID_CROSS_HAIR, // CROSS
	B_CURSOR_ID_PROGRESS, // WAIT
	B_CURSOR_ID_PROGRESS, // BUSY
	B_CURSOR_ID_GRABBING, // DRAG: something is being dragged
	B_CURSOR_ID_COPY, // CAN_DROP: it may be dropped here
	B_CURSOR_ID_NOT_ALLOWED, // FORBIDDEN
	B_CURSOR_ID_RESIZE_NORTH_SOUTH, // VSIZE
	B_CURSOR_ID_RESIZE_EAST_WEST, // HSIZE
	B_CURSOR_ID_RESIZE_NORTH_EAST_SOUTH_WEST, // BDIAGSIZE ("/")
	B_CURSOR_ID_RESIZE_NORTH_WEST_SOUTH_EAST, // FDIAGSIZE ("\")
	B_CURSOR_ID_MOVE, // MOVE
	B_CURSOR_ID_RESIZE_NORTH_SOUTH, // VSPLIT
	B_CURSOR_ID_RESIZE_EAST_WEST, // HSPLIT
	B_CURSOR_ID_HELP, // HELP
};

void Window::update_cursor() {
	const bool hidden = mouse_mode == MOUSE_HIDDEN || mouse_mode == MOUSE_CAPTURED || mouse_mode == MOUSE_CONFINED_HIDDEN;
	BCursor *cursor;
	if (hidden) {
		if (no_cursor == nullptr) {
			no_cursor = new BCursor(B_CURSOR_ID_NO_CURSOR);
		}
		cursor = no_cursor;
	} else if (custom_cursors[cursor_shape] != nullptr) {
		cursor = custom_cursors[cursor_shape];
	} else {
		if (system_cursors[cursor_shape] == nullptr) {
			system_cursors[cursor_shape] = new BCursor(kCursorIDs[cursor_shape]);
		}
		cursor = system_cursors[cursor_shape];
	}
	view->SetViewCursor(cursor);
#if defined(GLES3_ENABLED)
	if (gl_view != nullptr) {
		gl_view->SetViewCursor(cursor);
	}
#endif
}

void Window::apply_mouse_mode() {
	update_cursor();
	// While the window is active, a captured or confined pointer's moves
	// come to the view also outside it (SetEventMask(B_POINTER_EVENTS)),
	// so the view can bring it back. SDL's Haiku backend asks for the same
	// in its relative mode (HAIKU_SetRelativeMouseMode()).
	if (grabs_pointer() && IsActive()) {
		view->SetEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);
		pointer_events = true;
		if (mouse_mode == MOUSE_CAPTURED) {
			warp_to(view_centre());
		}
	} else {
		view->SetEventMask(0, 0);
		pointer_events = false;
	}
}

uint32 GodotView::_modifiers(const BMessage *p_message) {
	int32 modifiers;
	if (p_message != nullptr && p_message->FindInt32("modifiers", &modifiers) == B_OK) {
		owner->last_modifiers = modifiers;
	}
	return keymap_physical_modifiers(owner->last_modifiers);
}

void GodotView::Key(BMessage *p_message, bool p_down) {
	int32 key;
	if (p_message->FindInt32("key", &key) != B_OK) {
		return;
	}
	WindowEvent event;
	event.type = WINDOW_EVENT_KEY;
	event.key = key;
	event.flag = p_down;
	event.modifiers = _modifiers(p_message);
	// input_server counts the repeats of a held key (KeyboardInputDevice:
	// "be:key_repeat", 1 for the first press).
	int32 repeat;
	event.echo = p_down && p_message->FindInt32("be:key_repeat", &repeat) == B_OK && repeat > 1;
	const char *bytes;
	if (p_message->FindString("bytes", &bytes) == B_OK) {
		event.text = bytes;
	}
	owner->push(event);
}

// The number of characters in the first p_bytes bytes of UTF-8 text.
static int32_t _utf8_chars(const char *p_text, int32_t p_bytes) {
	int32_t count = 0;
	for (int32_t i = 0; i < p_bytes && p_text[i] != '\0'; i++) {
		if ((p_text[i] & 0xc0) != 0x80) {
			count++;
		}
	}
	return count;
}

// B_INPUT_METHOD_EVENT, as BTextView takes it (TextView.cpp,
// _HandleInputMethodChanged() and _HandleInputMethodLocationRequest()).
void GodotView::_input_method(BMessage *p_message) {
	int32 opcode;
	if (p_message->FindInt32("be:opcode", &opcode) != B_OK) {
		return;
	}
	switch (opcode) {
		case B_INPUT_METHOD_STARTED: {
			BMessenger reply;
			if (p_message->FindMessenger("be:reply_to", &reply) == B_OK) {
				owner->ime_reply = reply;
			}
		} break;
		case B_INPUT_METHOD_STOPPED: {
			owner->ime_reply = BMessenger();
			WindowEvent event;
			event.type = WINDOW_EVENT_IME_UPDATE;
			owner->push(event);
		} break;
		case B_INPUT_METHOD_CHANGED: {
			const char *text = nullptr;
			if (p_message->FindString("be:string", &text) != B_OK || text == nullptr) {
				text = "";
			}
			bool confirmed = false;
			p_message->FindBool("be:confirmed", &confirmed);
			WindowEvent event;
			if (confirmed) {
				// The text goes in as typed keys (Godot's Wayland platform
				// does the same with a committed string), and nothing is
				// left that is not confirmed.
				event.type = WINDOW_EVENT_IME_COMMIT;
				event.text = text;
				owner->push(event);
				WindowEvent clear;
				clear.type = WINDOW_EVENT_IME_UPDATE;
				owner->push(clear);
				break;
			}
			// "be:selection": the selected part, in bytes; Godot wants
			// characters, as a start and a length.
			const int32 length = strlen(text);
			int32 start = length;
			int32 end = length;
			p_message->FindInt32("be:selection", 0, &start);
			p_message->FindInt32("be:selection", 1, &end);
			start = start < 0 ? 0 : (start > length ? length : start);
			end = end < start ? start : (end > length ? length : end);
			event.type = WINDOW_EVENT_IME_UPDATE;
			event.text = text;
			event.selection_start = _utf8_chars(text, start);
			event.selection_length = _utf8_chars(text + start, end - start);
			owner->push(event);
		} break;
		case B_INPUT_METHOD_LOCATION_REQUEST: {
			if (!owner->ime_reply.IsValid()) {
				break;
			}
			// One place per character of the text not yet confirmed. Godot
			// gives only where its text cursor is, so every character is
			// placed there, one line of the system font high.
			BMessage reply(B_INPUT_METHOD_EVENT);
			reply.AddInt32("be:opcode", B_INPUT_METHOD_LOCATION_REQUEST);
			font_height height;
			be_plain_font->GetHeight(&height);
			const float line = ceilf(height.ascent + height.descent + height.leading);
			const BPoint where = ConvertToScreen(owner->ime_position);
			const char *text = nullptr;
			int32 count = 1;
			if (p_message->FindString("be:string", &text) == B_OK && text != nullptr) {
				count = _utf8_chars(text, strlen(text));
			}
			for (int32 i = 0; i < (count > 0 ? count : 1); i++) {
				reply.AddPoint("be:location_reply", where);
				reply.AddFloat("be:height_reply", line);
			}
			owner->ime_reply.SendMessage(&reply);
		} break;
	}
}

void GodotView::MessageReceived(BMessage *p_message) {
	switch (p_message->what) {
		// The key messages do not come here: Window::DispatchMessage()
		// takes them before BWindow and BView::KeyDown() (which would move
		// the keyboard focus on Tab).
		case B_MODIFIERS_CHANGED:
			// The modifier key itself comes as a key message as well.
			_modifiers(p_message);
			break;
		case B_MOUSE_WHEEL_CHANGED: {
			WindowEvent event;
			event.type = WINDOW_EVENT_MOUSE_WHEEL;
			p_message->FindFloat("be:wheel_delta_x", &event.dx);
			p_message->FindFloat("be:wheel_delta_y", &event.dy);
			BPoint where;
			uint32 buttons;
			GetMouse(&where, &buttons, false);
			if (owner->mouse_mode == MOUSE_CAPTURED) {
				where = owner->view_centre();
			}
			event.fx = where.x;
			event.fy = where.y;
			event.buttons = owner->buttons;
			event.modifiers = _modifiers(p_message);
			owner->push(event);
		} break;
		case B_INPUT_METHOD_EVENT:
			_input_method(p_message);
			break;
		default:
			// Tracker drops files as B_SIMPLE_DATA with "refs", the way
			// Haiku's own programs take them (StyledEdit, ShowImage).
			if (p_message->WasDropped() && p_message->HasRef("refs")) {
				WindowEvent event;
				event.type = WINDOW_EVENT_DROP_FILES;
				entry_ref ref;
				for (int32 i = 0; p_message->FindRef("refs", i, &ref) == B_OK; i++) {
					BPath path;
					if (path.SetTo(&ref) == B_OK) {
						event.files.push_back(path.Path());
					}
				}
				if (!event.files.empty()) {
					owner->push(event);
				}
				break;
			}
			BView::MessageReceived(p_message);
			break;
	}
}

void GodotView::MouseDown(BPoint p_where) {
	BMessage *message = owner->CurrentMessage();
	int32 buttons = 0;
	int32 clicks = 1;
	if (message != nullptr) {
		message->FindInt32("buttons", &buttons);
		message->FindInt32("clicks", &clicks);
	}
	// The release comes here too when it happens outside the view.
	SetMouseEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);

	WindowEvent event;
	event.type = WINDOW_EVENT_MOUSE_BUTTON;
	if (owner->mouse_mode == MOUSE_CAPTURED) {
		p_where = owner->view_centre();
	}
	event.fx = p_where.x;
	event.fy = p_where.y;
	event.changed = buttons & ~owner->buttons;
	event.buttons = buttons;
	event.clicks = clicks;
	event.modifiers = _modifiers(message);
	owner->buttons = buttons;
	owner->push(event);
}

void GodotView::MouseUp(BPoint p_where) {
	BMessage *message = owner->CurrentMessage();
	int32 buttons = 0;
	if (message != nullptr) {
		message->FindInt32("buttons", &buttons);
	}
	WindowEvent event;
	event.type = WINDOW_EVENT_MOUSE_BUTTON;
	if (owner->mouse_mode == MOUSE_CAPTURED) {
		p_where = owner->view_centre();
	}
	event.fx = p_where.x;
	event.fy = p_where.y;
	event.changed = owner->buttons & ~buttons;
	event.buttons = buttons;
	event.modifiers = _modifiers(message);
	owner->buttons = buttons;
	owner->push(event);
}

void GodotView::MouseMoved(BPoint p_where, uint32 p_transit, const BMessage *p_drag) {
	BMessage *message = owner->CurrentMessage();
	const bool active = owner->IsActive();
	const MouseMode mode = owner->mouse_mode;

	if (mode != MOUSE_CAPTURED) {
		if (p_transit == B_ENTERED_VIEW) {
			WindowEvent event;
			event.type = WINDOW_EVENT_MOUSE_ENTER;
			owner->push(event);
		} else if (p_transit == B_EXITED_VIEW && !(owner->grabs_pointer() && active)) {
			WindowEvent event;
			event.type = WINDOW_EVENT_MOUSE_EXIT;
			owner->push(event);
		}
	}

	WindowEvent event;
	event.type = WINDOW_EVENT_MOUSE_MOTION;
	if (mode == MOUSE_CAPTURED && active) {
		// The pointer is brought back to the centre after every move; the
		// move that brings it there is not the player's.
		const BPoint centre = owner->view_centre();
		const float dx = p_where.x - centre.x;
		const float dy = p_where.y - centre.y;
		if (fabsf(dx) < 0.5f && fabsf(dy) < 0.5f) {
			return;
		}
		owner->warp_to(centre);
		event.fx = centre.x;
		event.fy = centre.y;
		event.dx = dx;
		event.dy = dy;
	} else {
		if ((mode == MOUSE_CONFINED || mode == MOUSE_CONFINED_HIDDEN) && active) {
			// Haiku has no confinement of its own: the pointer that leaves
			// is put back on the view's edge.
			const BRect bounds = Bounds();
			BPoint inside(
					p_where.x < bounds.left ? bounds.left : (p_where.x > bounds.right ? bounds.right : p_where.x),
					p_where.y < bounds.top ? bounds.top : (p_where.y > bounds.bottom ? bounds.bottom : p_where.y));
			if (inside != p_where) {
				owner->warp_to(inside);
				p_where = inside;
			}
		}
		event.fx = p_where.x;
		event.fy = p_where.y;
	}
	int32 buttons;
	if (message != nullptr && message->FindInt32("buttons", &buttons) == B_OK) {
		owner->buttons = buttons;
	}
	event.buttons = owner->buttons;
	event.modifiers = _modifiers(message);
	// A pen (Haiku's tablet devices add its pressure); a mouse has none.
	float pressure;
	if (message != nullptr && message->FindFloat("be:tablet_pressure", &pressure) == B_OK && pressure > 0) {
		event.pressure = pressure;
	}
	owner->push(event);
}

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
	keymap_load();
	return true;
}

std::string app_launch_document() {
	return sLaunchDocument;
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
	keymap_free();
}

bool app_pop_colors_changed() {
	BAutolock lock(sAppEventsLock);
	const bool changed = sAppColorsChanged;
	sAppColorsChanged = false;
	return changed;
}

void ui_colors(uint8_t r_panel[4], uint8_t r_accent[4]) {
	const rgb_color panel = ui_color(B_PANEL_BACKGROUND_COLOR);
	const rgb_color accent = ui_color(B_CONTROL_HIGHLIGHT_COLOR);
	r_panel[0] = panel.red;
	r_panel[1] = panel.green;
	r_panel[2] = panel.blue;
	r_panel[3] = panel.alpha;
	r_accent[0] = accent.red;
	r_accent[1] = accent.green;
	r_accent[2] = accent.blue;
	r_accent[3] = accent.alpha;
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

#if defined(GLES3_ENABLED)
bool window_gl_create(Window *p_window) {
	BAutolock lock(p_window);
	if (p_window->gl_view != nullptr) {
		return true;
	}
	// Double buffered RGB with depth, as GLTeapot; BGLView makes an EGL
	// context of OpenGL (not ES) on llvmpipe or Zink (docs/GPU-OPENGL.md).
	BGLView *gl_view = new BGLView(p_window->view->Bounds(), "godot gl", B_FOLLOW_ALL, B_WILL_DRAW, BGL_RGB | BGL_DOUBLE | BGL_DEPTH);
	// BGLView has no InitCheck(); without a renderer it has no EGL either.
	if (gl_view->GetGLProcAddress("glGetString") == nullptr) {
		delete gl_view;
		return false;
	}
	p_window->view->AddChild(gl_view);
	p_window->gl_view = gl_view;
	p_window->update_cursor();
	return true;
}

void window_gl_make_current(Window *p_window) {
	BGLView *gl_view = p_window->gl_view;
	if (gl_view == nullptr || p_window->gl_thread == find_thread(nullptr)) {
		return;
	}
	gl_view->LockGL();
	p_window->gl_thread = find_thread(nullptr);
}

void window_gl_release_current(Window *p_window) {
	BGLView *gl_view = p_window->gl_view;
	if (gl_view == nullptr || p_window->gl_thread != find_thread(nullptr)) {
		return;
	}
	p_window->gl_thread = -1;
	gl_view->UnlockGL();
}

void window_gl_swap_buffers(Window *p_window) {
	if (p_window->gl_view != nullptr) {
		p_window->gl_view->SwapBuffers();
	}
}

void window_gl_wait_frame(Window *p_window, float p_refresh_rate) {
	// R5's Vulkan swapchain waits the same way for FIFO (Mesa,
	// wsi_common_haiku.cpp, r5_fifo_wait()): the screen's retrace while
	// its driver has one, else at most one frame per refresh period.
	const bigtime_t period = bigtime_t(1000000.0f / (p_refresh_rate > 0 ? p_refresh_rate : 60.0f));
	if (!p_window->gl_retrace_failed) {
		if (p_window->gl_screen == nullptr) {
			p_window->gl_screen = new BScreen(p_window);
		}
		if (p_window->gl_screen->WaitForRetrace(period) == B_OK) {
			p_window->gl_last_frame = system_time();
			return;
		}
		p_window->gl_retrace_failed = true;
		delete p_window->gl_screen;
		p_window->gl_screen = nullptr;
	}
	const bigtime_t now = system_time();
	if (p_window->gl_last_frame != 0 && now - p_window->gl_last_frame < period) {
		snooze(period - (now - p_window->gl_last_frame));
	}
	p_window->gl_last_frame = system_time();
}

void window_gl_destroy(Window *p_window) {
	window_gl_release_current(p_window);
	delete p_window->gl_screen;
	p_window->gl_screen = nullptr;
	BAutolock lock(p_window);
	if (p_window->gl_view == nullptr) {
		return;
	}
	p_window->gl_view->RemoveSelf();
	delete p_window->gl_view;
	p_window->gl_view = nullptr;
}
#endif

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

void window_set_feel(Window *p_window, WindowFeel p_feel, Window *const *p_subset, int p_subset_count) {
	BAutolock lock(p_window);
	// Out of the old subset while the feel still has one, then the new
	// feel, then the new subset (BWindow::AddToSubset() wants a subset
	// feel on this window and the normal feel on the other).
	const window_feel old_feel = p_window->Feel();
	if (old_feel == B_FLOATING_SUBSET_WINDOW_FEEL || old_feel == B_MODAL_SUBSET_WINDOW_FEEL) {
		for (BWindow *other : p_window->subset) {
			p_window->RemoveFromSubset(other);
		}
	}
	p_window->subset.clear();
	static const window_feel kFeels[] = {
		B_NORMAL_WINDOW_FEEL,
		B_FLOATING_ALL_WINDOW_FEEL,
		B_FLOATING_SUBSET_WINDOW_FEEL,
		B_MODAL_SUBSET_WINDOW_FEEL,
	};
	p_window->SetFeel(kFeels[p_feel]);
	if (p_feel == WINDOW_FEEL_FLOATING || p_feel == WINDOW_FEEL_MODAL) {
		for (int i = 0; i < p_subset_count; i++) {
			if (p_subset[i] != nullptr && p_window->AddToSubset(p_subset[i]) == B_OK) {
				p_window->subset.push_back(p_subset[i]);
			}
		}
	}
}

void window_set_no_focus(Window *p_window, bool p_no_focus) {
	_set_flag(p_window, B_AVOID_FOCUS | B_WILL_ACCEPT_FIRST_CLICK, p_no_focus);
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

void window_set_mouse_mode(Window *p_window, MouseMode p_mode) {
	BAutolock lock(p_window);
	if (p_window->mouse_mode == p_mode) {
		return;
	}
	p_window->mouse_mode = p_mode;
	p_window->apply_mouse_mode();
}

void window_warp_mouse(Window *p_window, int32_t p_x, int32_t p_y) {
	BAutolock lock(p_window);
	p_window->warp_to(BPoint(p_x, p_y));
}

void window_set_cursor_shape(Window *p_window, int p_shape) {
	if (p_shape < 0 || p_shape >= kCursorShapeCount) {
		return;
	}
	BAutolock lock(p_window);
	p_window->cursor_shape = p_shape;
	p_window->update_cursor();
}

void window_set_custom_cursor(Window *p_window, int p_shape, const uint8_t *p_rgba, int32_t p_width, int32_t p_height, int32_t p_hot_x, int32_t p_hot_y) {
	if (p_shape < 0 || p_shape >= kCursorShapeCount) {
		return;
	}
	BCursor *cursor = nullptr;
	if (p_rgba != nullptr && p_width > 0 && p_height > 0) {
		// B_RGBA32 is blue, green, red, alpha in memory. BCursor sends the
		// pixels to app_server, so the bitmap can go right after.
		BBitmap bitmap(BRect(0, 0, p_width - 1, p_height - 1), B_RGBA32);
		if (bitmap.InitCheck() != B_OK) {
			return;
		}
		uint8 *bits = static_cast<uint8 *>(bitmap.Bits());
		const int32 row_bytes = bitmap.BytesPerRow();
		for (int32 y = 0; y < p_height; y++) {
			const uint8_t *from = p_rgba + size_t(y) * p_width * 4;
			uint8 *to = bits + size_t(y) * row_bytes;
			for (int32 x = 0; x < p_width; x++) {
				to[x * 4 + 0] = from[x * 4 + 2];
				to[x * 4 + 1] = from[x * 4 + 1];
				to[x * 4 + 2] = from[x * 4 + 0];
				to[x * 4 + 3] = from[x * 4 + 3];
			}
		}
		cursor = new BCursor(&bitmap, BPoint(p_hot_x, p_hot_y));
		if (cursor->InitCheck() != B_OK) {
			delete cursor;
			return;
		}
	}
	BAutolock lock(p_window);
	delete p_window->custom_cursors[p_shape];
	p_window->custom_cursors[p_shape] = cursor;
	if (p_window->cursor_shape == p_shape) {
		p_window->update_cursor();
	}
}

void window_set_ime_active(Window *p_window, bool p_active) {
	BAutolock lock(p_window);
	if (p_window->ime_active == p_active) {
		return;
	}
	p_window->ime_active = p_active;
	BView *view = p_window->view;
	if (!p_active && p_window->ime_reply.IsValid()) {
		// Ends the input method's text, as BTextView does when it stops
		// taking it (TextView.cpp, _CancelInputMethod()).
		BMessage message(B_INPUT_METHOD_EVENT);
		message.AddInt32("be:opcode", B_INPUT_METHOD_STOPPED);
		p_window->ime_reply.SendMessage(&message);
		p_window->ime_reply = BMessenger();
	}
	const uint32 flags = view->Flags();
	view->SetFlags(p_active ? (flags | B_INPUT_METHOD_AWARE) : (flags & ~B_INPUT_METHOD_AWARE));
	// input_server learns whether the focus view takes input methods when
	// the focus moves (BWindow::_SetFocus()): move it away and back.
	if (view->IsFocus()) {
		view->MakeFocus(false);
		view->MakeFocus(true);
	}
}

void window_set_ime_position(Window *p_window, int32_t p_x, int32_t p_y) {
	BAutolock lock(p_window);
	p_window->ime_position = BPoint(p_x, p_y);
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
