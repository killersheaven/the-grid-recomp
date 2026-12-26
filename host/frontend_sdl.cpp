// Linux (and later Android): window, keyboard, mouse and gamepads through SDL2.
//
// SDL wants its window and events on the main thread, so main() keeps that thread
// and the game runs on another one. The two meet in the mailbox below: pictures
// go one way, input the other.
//
// Android: there is no command line, so android_setup() makes one from what is in
// the app's own folder (see README.md, "Android").

#ifndef _WIN32

#include "frontend.h"
#include "presenter.h"

#include <condition_variable>
#include <cmath>
#include <cstring>
#include <thread>

void frontend::prepare() { }

// The kernel's timer is good to well under 0.1 ms; the rest is a short spin.
void frontend::sleep_until(clock::time_point when)
{
	if (when - clock::now() > std::chrono::microseconds(200))
		std::this_thread::sleep_until(when - std::chrono::microseconds(100));
	while (clock::now() < when)
		std::this_thread::yield();
}

#ifdef HOST_SDL

#include <SDL.h>
#ifdef __ANDROID__
#include <android/choreographer.h>
#include <android/looper.h>
#endif

#include <algorithm>
#include <string>
#include <vector>

namespace {

struct input_event
{
	enum { KEY, MOUSE, RELEASE, POINT, CLICK, WHEEL, FINGER } kind;
	int a, b;
	int64_t id = 0;             // FINGER: which one,
	int phase = 0;              // touch::phase
	float x = 0, y = 0, wide = 1;   // and where (touch.h)
};

struct mailbox
{
	std::mutex mx;
	bitmap_rgb32 pic;
	bool fresh = false, closed = false;
	bool background = false;    // the app is out of sight: the game waits
	std::condition_variable woken;
	std::function<void()> saver;
	std::vector<input_event> input;
	pad_state pad;
	frontend::aspect aspect = frontend::ASPECT_43;
	bool fullscreen = false;
	bool overlay = false;       // copied from the controls, for drawing
	int cursor = 0;
	bool menu = false;          // a menu is up: the pointer stays free
	touch::view fingers;         // the on-screen controls to draw
	bool capture = false;       // the game wants the mouse, as after a click
} g_box;

controls *g_ctl = nullptr;
presenter g_pres;
uint32_t g_wake = 0;            // our event: there is a new picture, or the game ended
SDL_Window *g_win = nullptr;
SDL_Renderer *g_ren = nullptr;
SDL_Texture *g_tex = nullptr;
int g_tex_w = 0, g_tex_h = 0;
struct { SDL_Texture *t; int w, h; } g_sprites[touch::PARTS][2] = {};    // the touch controls, and lit
SDL_GameController *g_pad = nullptr;
bool g_captured = false;
SDL_Rect g_place = { 0, 0, 0, 0 };  // the picture in the window, in pixels
bool g_quiet = false;           // --background: never full screen

void wake()
{
	SDL_Event e = {};
	e.type = g_wake;
	SDL_PushEvent(&e);
}

void send(input_event e)
{
	std::lock_guard<std::mutex> lock(g_box.mx);
	g_box.input.push_back(e);
}

// the mouse aims only while captured: click the window to start, Esc to let go
void capture(bool on)
{
	if (on == g_captured)
		return;
	g_captured = on;
	SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE);
	if (!on)
		send({ input_event::RELEASE, 0, 0 });
}

// SDL key to the Windows key code that controls.cpp uses; letters go by what
// is printed on the key, as on Windows
int key_code(const SDL_Keysym &k)
{
	SDL_Keycode s = k.sym;
	if (s >= 'a' && s <= 'z')
		return s - 'a' + 'A';
	if (s >= '0' && s <= '9')
		return s;
	if (s >= SDLK_F1 && s <= SDLK_F12)
		return 0x70 + (s - SDLK_F1);
	if (s >= SDLK_KP_1 && s <= SDLK_KP_9)
		return 0x61 + (s - SDLK_KP_1);
	switch (s)
	{
	case SDLK_KP_0: return 0x60;
	case SDLK_KP_MULTIPLY: return 0x6a;
	case SDLK_KP_PLUS: return 0x6b;
	case SDLK_KP_DIVIDE: return 0x6f;
	case SDLK_RETURN: case SDLK_KP_ENTER: return 13;
	case SDLK_LSHIFT: case SDLK_RSHIFT: return 16;
	case SDLK_LCTRL: case SDLK_RCTRL: return 17;
	case SDLK_SPACE: return 32;
	case SDLK_LEFT: return 37;
	case SDLK_UP: return 38;
	case SDLK_RIGHT: return 39;
	case SDLK_DOWN: return 40;
	case SDLK_TAB: return 9;
	case SDLK_BACKSPACE: return 8;
	case SDLK_ESCAPE: case SDLK_AC_BACK: return 27;
	case SDLK_LALT: case SDLK_RALT: return 18;
	case SDLK_CAPSLOCK: return 20;
	case SDLK_PAGEUP: return 33;
	case SDLK_PAGEDOWN: return 34;
	case SDLK_END: return 35;
	case SDLK_HOME: return 36;
	case SDLK_INSERT: return 45;
	case SDLK_DELETE: return 46;
	case SDLK_KP_MINUS: return 0x6d;
	case SDLK_KP_PERIOD: return 0x6e;
	case SDLK_SEMICOLON: return 0xba;
	case SDLK_COMMA: return 0xbc;
	case SDLK_PERIOD: return 0xbe;
	case SDLK_SLASH: return 0xbf;
	case SDLK_BACKQUOTE: return 0xc0;
	case SDLK_LEFTBRACKET: return 0xdb;
	case SDLK_BACKSLASH: return 0xdc;
	case SDLK_RIGHTBRACKET: return 0xdd;
	case SDLK_QUOTE: return 0xde;
	case SDLK_MINUS: return 0xbd;
	case SDLK_EQUALS: return 0xbb;
	}
	return -1;
}

void find_pad()
{
	if (g_pad && SDL_GameControllerGetAttached(g_pad))
		return;
	if (g_pad)
		SDL_GameControllerClose(g_pad);
	g_pad = nullptr;
	for (int i = 0; i < SDL_NumJoysticks() && !g_pad; i++)
		if (SDL_IsGameController(i))
			g_pad = SDL_GameControllerOpen(i);
	if (g_pad)
		fprintf(stderr, "gamepad: %s\n", SDL_GameControllerName(g_pad));
}

void poll_pad()
{
	pad_state p;
	if (g_pad)
	{
		static const struct { SDL_GameControllerButton from; uint16_t to; } MAP[] = {
			{ SDL_CONTROLLER_BUTTON_DPAD_UP, PAD_UP }, { SDL_CONTROLLER_BUTTON_DPAD_DOWN, PAD_DOWN },
			{ SDL_CONTROLLER_BUTTON_DPAD_LEFT, PAD_LEFT }, { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, PAD_RIGHT },
			{ SDL_CONTROLLER_BUTTON_START, PAD_START }, { SDL_CONTROLLER_BUTTON_BACK, PAD_BACK },
			{ SDL_CONTROLLER_BUTTON_LEFTSTICK, PAD_LS }, { SDL_CONTROLLER_BUTTON_RIGHTSTICK, PAD_RS },
			{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PAD_LB }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PAD_RB },
			{ SDL_CONTROLLER_BUTTON_A, PAD_A }, { SDL_CONTROLLER_BUTTON_B, PAD_B },
			{ SDL_CONTROLLER_BUTTON_X, PAD_X }, { SDL_CONTROLLER_BUTTON_Y, PAD_Y } };
		auto axis = [](SDL_GameControllerAxis a) { return std::max(-1.0f, SDL_GameControllerGetAxis(g_pad, a) / 32767.0f); };
		p.connected = true;
		for (auto &m : MAP)
			if (SDL_GameControllerGetButton(g_pad, m.from))
				p.buttons |= m.to;
		p.lx = axis(SDL_CONTROLLER_AXIS_LEFTX);
		p.ly = -axis(SDL_CONTROLLER_AXIS_LEFTY);        // SDL has down positive
		p.rx = axis(SDL_CONTROLLER_AXIS_RIGHTX);
		p.ry = -axis(SDL_CONTROLLER_AXIS_RIGHTY);
		p.lt = axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT);
		p.rt = axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
#ifdef __ANDROID__
		// handhelds with their analog triggers turned off send L2 and R2 as keys, which
		// SDL gives as joystick buttons 15 and 16 without mapping them to the triggers
		SDL_Joystick *js = SDL_GameControllerGetJoystick(g_pad);
		if (js && SDL_JoystickNumButtons(js) > 16)
		{
			if (SDL_JoystickGetButton(js, 15))
				p.lt = 1;
			if (SDL_JoystickGetButton(js, 16))
				p.rt = 1;
		}
#endif
	}
	std::lock_guard<std::mutex> lock(g_box.mx);
	g_box.pad = p;
}

// 3x5 dots for the keypad overlay, top row first
void draw_label(char c, const SDL_Rect &cell)
{
	static const struct { char c; uint16_t dots; } FONT[] = { { '0', 075557 }, { '1', 026227 }, { '2', 071747 },
		{ '3', 071717 }, { '4', 055711 }, { '5', 074717 }, { '6', 074757 }, { '7', 071111 }, { '8', 075757 },
		{ '9', 075717 }, { '*', 005250 }, { '#', 057575 } };
	int d = std::max(1, cell.h / 9), x0 = cell.x + (cell.w - 3 * d) / 2, y0 = cell.y + (cell.h - 5 * d) / 2;
	for (auto &f : FONT)
		if (f.c == c)
			for (int i = 0; i < 15; i++)
				if (f.dots >> (14 - i) & 1)
				{
					SDL_Rect r = { x0 + i % 3 * d, y0 + i / 3 * d, d, d };
					SDL_RenderFillRect(g_ren, &r);
				}
}

void draw_touch(const touch::view &v, int w, int h)
{
	for (int i = 0; i < touch::PARTS; i++)
	{
		touch::place at;
		if (!touch::where(i, v, float(w) / h, at))
			continue;
		bool lit = touch::lit(i, v);
		auto &[t, tw, th] = g_sprites[i][lit];
		if (int nw = int(at.w * 2 * h + 0.5f), nh = int(at.h * 2 * h + 0.5f); !t || tw != nw || th != nh)
		{
			if (t)
				SDL_DestroyTexture(t);
			touch::sprite s = touch::draw(i, lit, at, float(h));
			tw = nw;
			th = nh;
			t = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, s.w, s.h);
			if (!t)
				continue;
			SDL_UpdateTexture(t, nullptr, s.px.data(), s.w * 4);
			SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
			SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
		}
		SDL_FRect to = { (at.x - at.w) * h, (at.y - at.h) * h, at.w * 2 * h, at.h * 2 * h };
		SDL_SetTextureAlphaMod(t, i >= touch::SMALLER ? 255 : Uint8(v.plan.opacity * 255));
		SDL_RenderCopyF(g_ren, t, nullptr, &to);
	}
}

void draw()
{
	bool overlay;
	touch::view fingers;
	int cursor;
	frontend::aspect aspect;
	{
		std::lock_guard<std::mutex> lock(g_box.mx);
		overlay = g_box.overlay;
		cursor = g_box.cursor;
		fingers = g_box.fingers;
		aspect = g_box.aspect;
		const bitmap_rgb32 &p = g_box.pic;
		if (g_box.fresh && p.w > 0)
		{
			if (p.w != g_tex_w || p.h != g_tex_h)
			{
				if (g_tex)
					SDL_DestroyTexture(g_tex);
				g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, p.w, p.h);
				g_tex_w = p.w;
				g_tex_h = p.h;
			}
			if (g_tex)
				SDL_UpdateTexture(g_tex, nullptr, p.data.data(), p.w * 4);
			g_box.fresh = false;
		}
	}
	int w = 0, h = 0;
	SDL_GetRendererOutputSize(g_ren, &w, &h);
	SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
	SDL_RenderClear(g_ren);
	if (g_tex)
	{
		// bars at the sides or top and bottom, unless stretched
		SDL_Rect to = { 0, 0, w, h };
		int aw = aspect == frontend::ASPECT_43 ? 4 : 512, ah = aspect == frontend::ASPECT_43 ? 3 : 400;
		if (aspect == frontend::ASPECT_STRETCH) { }
		else if (int64_t(w) * ah > int64_t(h) * aw)
			to.w = int(int64_t(h) * aw / ah);
		else
			to.h = int(int64_t(w) * ah / aw);
		to.x = (w - to.w) / 2;
		to.y = (h - to.h) / 2;
		g_place = to;
		// a whole multiple of the picture: whole pixels, so the 2D layer stays sharp
		bool whole = to.w % g_tex_w == 0 && to.h % g_tex_h == 0 && to.w / g_tex_w == to.h / g_tex_h;
		SDL_SetTextureScaleMode(g_tex, whole ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
		SDL_RenderCopy(g_ren, g_tex, nullptr, &to);
	}
	if (fingers.visible && h > 0)
		draw_touch(fingers, w, h);
	else if (overlay)
	{
		int s = std::max(24, h / 12), x0 = (w - s * 3) / 2, y0 = (h - s * 4) / 2;
		for (int i = 0; i < 12; i++)
		{
			SDL_Rect c = { x0 + i % 3 * s, y0 + i / 3 * s, s - 2, s - 2 };
			bool sel = i == cursor;
			SDL_SetRenderDrawColor(g_ren, sel ? 230 : 20, sel ? 190 : 40, sel ? 30 : 25, 255);
			SDL_RenderFillRect(g_ren, &c);
			SDL_SetRenderDrawColor(g_ren, sel ? 0 : 230, sel ? 0 : 230, sel ? 0 : 230, 255);
			draw_label(controls::overlay_label(i)[0], c);
		}
	}
	SDL_RenderPresent(g_ren);
}

// x, y: 0..1 of the window. Sent on as 1/10000 of the picture.
void send_point(float x, float y, bool click)
{
	int w = 0, h = 0;
	SDL_GetRendererOutputSize(g_ren, &w, &h);
	if (g_place.w > 0 && g_place.h > 0)
		send({ click ? input_event::CLICK : input_event::POINT, int((x * w - g_place.x) * 10000 / g_place.w), int((y * h - g_place.y) * 10000 / g_place.h) });
}

void send_mouse(int x, int y, bool click)
{
	int w = 0, h = 0;
	SDL_GetWindowSize(g_win, &w, &h);
	if (w > 0 && h > 0)
		send_point(float(x) / w, float(y) / h, click);
}

void send_finger(const SDL_TouchFingerEvent &f, touch::phase p)
{
	int w = 0, h = 0;
	SDL_GetWindowSize(g_win, &w, &h);
	if (w <= 0 || h <= 0)
		return;
	input_event e = { input_event::FINGER, 0, 0 };
	e.id = f.fingerId;
	e.phase = p;
	e.wide = float(w) / h;
	e.x = f.x * e.wide;
	e.y = f.y;
	send(e);
}

bool on_menu()
{
	std::lock_guard<std::mutex> lock(g_box.mx);
	return g_box.menu;
}

void handle(const SDL_Event &e)
{
	switch (e.type)
	{
	case SDL_QUIT:
	{
		std::lock_guard<std::mutex> lock(g_box.mx);
		g_box.closed = true;
		break;
	}
	case SDL_KEYDOWN:
	case SDL_KEYUP:
		if (e.key.keysym.sym == SDLK_ESCAPE)
			capture(false);
		if (e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT))
		{
			if (e.type == SDL_KEYDOWN && !e.key.repeat)
				send({ input_event::KEY, 0x7a, 1 });    // F11: full screen
			break;
		}
		// Android's Back opens the menu, unless it's a pad's B sent twice
		if (e.key.keysym.sym == SDLK_AC_BACK && g_pad && SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_B))
			break;
		if (!e.key.repeat)
			send({ input_event::KEY, key_code(e.key.keysym), e.type == SDL_KEYDOWN });
		break;
	case SDL_MOUSEBUTTONDOWN:
	case SDL_MOUSEBUTTONUP:
	{
		if (!g_captured && on_menu())
		{
			if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT)
				send_mouse(e.button.x, e.button.y, true);
		}
		else if (!g_captured)
		{
			if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT)
			{
				capture(true);      // this click only captures
				send({ input_event::KEY, controls::TAP, 1 });
			}
			break;
		}
		int b = e.button.button;
		int vk = b == SDL_BUTTON_LEFT ? 1 : b == SDL_BUTTON_RIGHT ? 2 : b == SDL_BUTTON_MIDDLE ? 4 : -1;
		send({ input_event::KEY, vk, e.type == SDL_MOUSEBUTTONDOWN });
		break;
	}
	case SDL_FINGERDOWN:
		send_point(e.tfinger.x, e.tfinger.y, true);
		send({ input_event::KEY, controls::TAP, 1 });
		send_finger(e.tfinger, touch::DOWN);
		break;
	case SDL_FINGERMOTION:
	case SDL_FINGERUP:
		send_finger(e.tfinger, e.type == SDL_FINGERUP ? touch::UP : touch::MOVE);
		break;
	case SDL_MOUSEWHEEL:
		if (e.wheel.y)
			send({ input_event::WHEEL, e.wheel.y > 0 ? 1 : -1, 0 });
		break;
	case SDL_MOUSEMOTION:
		if (g_captured)
			send({ input_event::MOUSE, e.motion.xrel, e.motion.yrel });
		else if (on_menu())
			send_mouse(e.motion.x, e.motion.y, false);
		break;
	case SDL_WINDOWEVENT:
		if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
		{
			capture(false);
			send({ input_event::RELEASE, 0, 0 });
		}
		else if (e.window.event == SDL_WINDOWEVENT_EXPOSED)
			draw();
		break;
	case SDL_RENDER_DEVICE_RESET:       // Android, back from the background: textures are gone
		if (g_tex)
			SDL_DestroyTexture(g_tex);
		g_tex = nullptr;
		g_tex_w = g_tex_h = 0;
		for (auto &part : g_sprites)
			for (auto &t : part)
			{
				if (t.t)
					SDL_DestroyTexture(t.t);
				t = {};
			}
		break;
	case SDL_CONTROLLERDEVICEADDED:
	case SDL_CONTROLLERDEVICEREMOVED:
		find_pad();
		break;
	}
}

// Android sends these from its own thread and may stop the app soon after, so
// they're handled here as they come rather than from the queue
int app_events(void *, SDL_Event *e)
{
	bool away = e->type == SDL_APP_WILLENTERBACKGROUND || e->type == SDL_APP_DIDENTERBACKGROUND;
	bool back = e->type == SDL_APP_DIDENTERFOREGROUND;
	if (away || back || e->type == SDL_APP_TERMINATING)
	{
		{
			std::lock_guard<std::mutex> lock(g_box.mx);
			if (e->type == SDL_APP_TERMINATING)
				g_box.closed = true;
			else
				g_box.background = away;
		}
		g_box.woken.notify_all();
	}
	return 1;
}

// only the main thread may take or free the mouse
void apply_capture()
{
	bool menu, want;
	{
		std::lock_guard<std::mutex> lock(g_box.mx);
		menu = g_box.menu;
		want = g_box.capture;
		g_box.capture = false;
	}
	if (menu)
		capture(false);
	else if (want && SDL_GetMouseFocus() == g_win)
		capture(true);
}

// only the main thread may change the window
void apply_fullscreen()
{
	static bool now = false;
	bool want;
	{
		std::lock_guard<std::mutex> lock(g_box.mx);
		want = g_box.fullscreen;
	}
	if (want == now || !frontend::has_window)
		return;
	now = want;
	capture(false);
	SDL_SetWindowFullscreen(g_win, want ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
}

bool make_window(bool background)
{
	g_quiet = background;
#ifdef __ANDROID__
	SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");   // some handhelds send Back for B
	SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");         // fingers are fingers (touch.h), the mouse is the mouse
	SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0)
		return false;
	// the game still runs without sound or a pad
#ifdef __ANDROID__
	// SDL 2.30's AAudio output gives each write 1 ms and drops what didn't fit;
	// AudioTrack waits until all of it is taken
	SDL_SetHint(SDL_HINT_AUDIODRIVER, "android");
	if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
		SDL_SetHint(SDL_HINT_AUDIODRIVER, nullptr);
#endif
	if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
		fprintf(stderr, "SDL sound: %s\n", SDL_GetError());
	if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
		fprintf(stderr, "SDL gamepads: %s\n", SDL_GetError());
	g_wake = SDL_RegisterEvents(1);
	SDL_AddEventWatch(app_events, nullptr);
	// a 4:3 window, a whole multiple of 400 lines high, as big as fits on the screen
	SDL_Rect area = { 0, 0, 1024, 800 };
	SDL_GetDisplayUsableBounds(0, &area);
	int k = std::clamp(std::min(area.w * 3 / 1600, (area.h - 40) / 400), 1, 8);
	if (background)
		SDL_SetHint(SDL_HINT_WINDOW_NO_ACTIVATION_WHEN_SHOWN, "1");
#ifdef __ANDROID__
	uint32_t how = SDL_WINDOW_FULLSCREEN;
#else
	uint32_t how = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
#endif
	g_win = SDL_CreateWindow("The Grid", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1600 * k / 3, 400 * k, how);
	if (!g_win)
		return false;
#ifndef __ANDROID__
	// the player's own icon, if there is one next to the program (game art, so not in the repo)
	if (char *base = SDL_GetBasePath())
	{
		if (SDL_Surface *icon = SDL_LoadBMP((std::string(base) + "the-grid.bmp").c_str()))
		{
			SDL_SetWindowIcon(g_win, icon);
			SDL_FreeSurface(icon);
			fprintf(stderr, "window icon loaded\n");
		}
		SDL_free(base);
	}
#endif
	// no vsync: the presenter keeps the time
	g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED);
	if (!g_ren)
		g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_SOFTWARE);
	if (!g_ren)
		return false;
	SDL_RendererInfo ri = {};
	SDL_GetRendererInfo(g_ren, &ri);
	fprintf(stderr, "SDL2 window %dx%d, video %s, renderer %s, sound %s\n", 1600 * k / 3, 400 * k, SDL_GetCurrentVideoDriver(),
		ri.name ? ri.name : "?", SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "none");
	find_pad();
	return true;
}

}

bool frontend::open(controls &ctl, zeus2_video *video, const char *, bool)
{
	if (!g_ren)
		return false;
	g_ctl = &ctl;
	if (video)
	{
		g_pres.video = video;
		g_pres.show = [](bitmap_rgb32 &b) {
			{
				std::lock_guard<std::mutex> lock(g_box.mx);
				std::swap(g_box.pic, b);
				g_box.fresh = true;
			}
			wake();
		};
		g_pres.start();
	}
	return true;
}

#ifdef __ANDROID__
const bool frontend::has_window = false;
#else
const bool frontend::has_window = true;
#endif
const bool frontend::has_touch = true;
void frontend::set_video(zeus2_video *video) { g_pres.set_video(video); }

void frontend::set_view(aspect a, bool fullscreen)
{
	{
		std::lock_guard<std::mutex> lock(g_box.mx);
		g_box.aspect = a;
		g_box.fullscreen = fullscreen && !g_quiet;
	}
	wake();
}

void frontend::show(const bitmap_rgb32 &pic)
{
	{
		std::lock_guard<std::mutex> lock(g_box.mx);
		g_box.pic = pic;
		g_box.fresh = true;
	}
	wake();
}

void frontend::post(bitmap_rgb32 &pic, zeus2_video::tween_ticket ticket, clock::time_point when, clock::duration half)
{
	g_pres.post(pic, ticket, when, half);
}

void frontend::post_later(bitmap_rgb32 &pic, uint64_t drawn, clock::time_point when, bool timed) { g_pres.post_later(pic, drawn, when, timed); }
void frontend::settle() { g_pres.settle(); }

void frontend::last_shown(bitmap_rgb32 &pic)
{
	std::lock_guard<std::mutex> lock(g_box.mx);
	pic = g_box.pic;
}

#ifdef __ANDROID__

namespace {

// The system calls this at every refresh of the screen, on a thread of its own.
struct
{
	std::mutex mx;
	int64_t at = 0;             // ns, on the steady clock
	double period = 0;          // seconds, averaged
	bool started = false;
} g_beat;

void beat(long ns, void *)
{
	{
		std::lock_guard<std::mutex> lock(g_beat.mx);
		const double gap = double(int64_t(ns) - g_beat.at) * 1e-9;
		if (g_beat.at && gap > 0.002 && gap < 0.05)
		{
			// a call can be missed: then the gap is a whole number of refreshes
			const double n = g_beat.period > 0 ? std::max(1.0, std::round(gap / g_beat.period)) : 1.0, one = gap / n;
			if (g_beat.period <= 0 || std::abs(one / g_beat.period - 1) > 0.1)
				g_beat.period = one;    // the first one, or the screen changed its rate
			else
				g_beat.period += (one - g_beat.period) * 0.02;
		}
		g_beat.at = int64_t(ns);
	}
	AChoreographer_postFrameCallback(AChoreographer_getInstance(), beat, nullptr);
}

}

bool frontend::refresh(clock::time_point &at, double &period)
{
	std::lock_guard<std::mutex> lock(g_beat.mx);
	if (!g_beat.started)
	{
		g_beat.started = true;
		std::thread([] {
			ALooper_prepare(0);
			AChoreographer *c = AChoreographer_getInstance();
			if (!c)
				return;
			AChoreographer_postFrameCallback(c, beat, nullptr);
			for (;;)
				ALooper_pollOnce(-1, nullptr, nullptr, nullptr);
		}).detach();
	}
	at = clock::time_point(std::chrono::duration_cast<clock::duration>(std::chrono::nanoseconds(g_beat.at)));
	period = g_beat.period;
	// none for a while: the app was away
	return period > 0 && clock::now() - at < std::chrono::milliseconds(200);
}

#else
bool frontend::refresh(clock::time_point &, double &) { return false; }
#endif

void frontend::read_pad(pad_state &p)
{
	std::lock_guard<std::mutex> lock(g_box.mx);
	p = g_box.pad;
}

void frontend::set_saver(std::function<void()> save)
{
	std::lock_guard<std::mutex> lock(g_box.mx);
	g_box.saver = std::move(save);
}

bool frontend::pump()
{
	std::unique_lock<std::mutex> lock(g_box.mx);
	if (g_box.background && !g_box.closed)
	{
		// save first: the app may be closed while it's away
		if (g_box.saver)
			g_box.saver();
		fprintf(stderr, "in the background: waiting\n");
		g_box.woken.wait(lock, [] { return !g_box.background || g_box.closed; });
		fprintf(stderr, "back: carrying on\n");
	}
	for (auto &e : g_box.input)
		if (e.kind == input_event::KEY)
			g_ctl->key(e.a, e.b != 0);
		else if (e.kind == input_event::MOUSE)
			g_ctl->mouse(e.a, e.b);
		else if (e.kind == input_event::POINT || e.kind == input_event::CLICK)
			g_ctl->point(e.a / 10000.0f, e.b / 10000.0f, e.kind == input_event::CLICK);
		else if (e.kind == input_event::WHEEL)
			g_ctl->pointer.wheel += g_ctl->grab ? e.a : 0;
		else if (e.kind == input_event::FINGER)
			g_ctl->finger(e.id, touch::phase(e.phase), e.x, e.y, e.wide);
		else
			g_ctl->release_all();
	g_box.input.clear();
	g_box.menu = g_ctl->grab;
	g_box.capture |= g_ctl->capture_wanted;
	g_ctl->capture_wanted = false;
	g_box.overlay = g_ctl->overlay;
	g_box.cursor = g_ctl->cursor;
	g_box.fingers = g_ctl->fingers.look(g_ctl->overlay);
	g_box.fingers.visible &= !g_ctl->grab || g_ctl->fingers.editing();
	return !g_box.closed;
}

void frontend::clear_counts() { g_pres.shown = g_pres.tweens = g_pres.late = 0; }
void frontend::close() { g_pres.stop(); }

#ifdef __ANDROID__

#include <fstream>
#include <sys/stat.h>

namespace {

// The app's folder on shared storage, Android/data/<app id>/files, holds the player's
// ROM files, log.txt, save/ (settings, scores, PINs), and if wanted controls.txt
// (--controls) and options.txt (more options, as on the command line; # for comments).
// False: something is missing, and the player has been told.
bool android_setup(std::vector<std::string> &args)
{
	const char *home = SDL_AndroidGetExternalStoragePath();
	if (!home)
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "The Grid", "Android gave the app no storage folder.", nullptr);
		return false;
	}
	std::string dir = home;
	if (freopen((dir + "/log.txt").c_str(), "w", stderr))
		setvbuf(stderr, nullptr, _IOLBF, 4096);
	fprintf(stderr, "folder %s\n", home);

	static const struct { const char *name; long size; } ROMS[] = {
		{ "thegrid-12.u10", 0x100000 }, { "thegrid-12.u11", 0x100000 }, { "thegrid-12.u12", 0x100000 }, { "thegrid-12.u13", 0x100000 },
		{ "the_grid.u18", 0x400000 }, { "the_grid.u19", 0x400000 }, { "the_grid.u20", 0x400000 }, { "the_grid.u21", 0x400000 },
		{ "the_grid.u22", 0x400000 }, { "the_grid.u23", 0x400000 },
		{ "the_grid.u2", 0x400000 }, { "the_grid.u3", 0x400000 }, { "the_grid.u4", 0x400000 } };
	std::string missing;
	for (auto &r : ROMS)
	{
		struct stat st;
		if (stat((dir + "/" + r.name).c_str(), &st) != 0)
			missing += std::string(missing.empty() ? "" : ", ") + r.name;
		else if (st.st_size != r.size)
			missing += std::string(missing.empty() ? "" : ", ") + r.name + " (wrong size)";
	}
	if (!missing.empty())
	{
		fprintf(stderr, "missing: %s\n", missing.c_str());
		std::string say = "Copy the files from your own The Grid v1.2 ROM set (unzipped) into this folder, then start the app again:\n\n"
			+ dir + "\n\nMissing: " + missing;
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "The Grid", say.c_str(), nullptr);
		return false;
	}

	std::string save = dir + "/save";
	mkdir(save.c_str(), 0770);
	args = { "thegrid", dir, "--window", "--sound", dir, "--nvram", save, "--out", save, "--snap", "0", "--fast", "2350" };
	struct stat st;
	if (stat((dir + "/controls.txt").c_str(), &st) == 0)
		args.insert(args.end(), { "--controls", dir + "/controls.txt" });
	// in-betweens need a screen that can show more than the game's 57 pictures a second
	SDL_DisplayMode mode = {};
	SDL_GetCurrentDisplayMode(0, &mode);
	fprintf(stderr, "screen %dx%d at %d Hz\n", mode.w, mode.h, mode.refresh_rate);
	if (mode.refresh_rate < 90)
		args.insert(args.end(), { "--default-pacing", "original" });
	std::ifstream f(dir + "/options.txt");
	for (std::string line; std::getline(f, line);)
	{
		line = line.substr(0, line.find('#'));
		for (size_t at = 0; (at = line.find_first_not_of(" \t\r", at)) != std::string::npos;)
		{
			size_t end = line.find_first_of(" \t\r", at);
			args.push_back(line.substr(at, end == std::string::npos ? end : end - at));
			at = end;
			if (at == std::string::npos)
				break;
		}
	}
	return true;
}

}

#endif

int main(int argc, char **argv)
{
#ifdef __ANDROID__
	std::vector<std::string> args;
	std::vector<char *> list;
	bool opened = make_window(false);
	if (!opened)
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "The Grid", SDL_GetError(), nullptr);
	if (!opened || !android_setup(args))
	{
		SDL_Quit();
		return 1;
	}
	for (auto &a : args)
	{
		fprintf(stderr, "%s ", a.c_str());
		list.push_back(a.data());
	}
	fprintf(stderr, "\n");
	argc = int(list.size());
	list.push_back(nullptr);
	argv = list.data();
#else
	bool window = false, background = false;
	for (int i = 1; i < argc; i++)
	{
		window |= !strcmp(argv[i], "--window");
		background |= !strcmp(argv[i], "--background");
	}
	if (!window)
		return host_main(argc, argv);
	if (!make_window(background))
		fprintf(stderr, "SDL: %s\n", SDL_GetError());
#endif
	int rc = 0;
	std::atomic<bool> done{ false };
	std::thread game([&] {
		rc = host_main(argc, argv);
		done = true;
		if (g_ren)
			wake();
	});
	while (g_ren && !done)
	{
		SDL_Event e;
		bool picture = false;
		// wakes for input and pictures; at least every 4 ms to read the pad
		if (SDL_WaitEventTimeout(&e, 4))
			do
				if (e.type == g_wake)
					picture = true;
				else
					handle(e);
			while (SDL_PollEvent(&e));
		poll_pad();
		if (picture)
		{
			apply_fullscreen();
			apply_capture();
			draw();
		}
	}
	game.join();
#ifdef __ANDROID__
	if (rc && g_win)
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "The Grid", "The game stopped with an error. The app folder's log.txt says why.", g_win);
#endif
	SDL_Quit();
	return rc;
}

#else   // built without SDL2: no window

bool frontend::open(controls &, zeus2_video *, const char *, bool) { return false; }
void frontend::read_pad(pad_state &) { }
const bool frontend::has_window = true;
const bool frontend::has_touch = false;
void frontend::set_video(zeus2_video *) { }
void frontend::set_view(aspect, bool) { }
void frontend::show(const bitmap_rgb32 &) { }
void frontend::post(bitmap_rgb32 &, zeus2_video::tween_ticket, clock::time_point, clock::duration) { }
void frontend::post_later(bitmap_rgb32 &, uint64_t, clock::time_point, bool) { }
void frontend::settle() { }
void frontend::last_shown(bitmap_rgb32 &) { }
bool frontend::refresh(clock::time_point &, double &) { return false; }
bool frontend::pump() { return false; }
void frontend::set_saver(std::function<void()>) { }
void frontend::clear_counts() { }
void frontend::close() { }

int main(int argc, char **argv) { return host_main(argc, argv); }

#endif
#endif
