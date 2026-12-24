// Feeds made-up SDL events and a virtual gamepad through frontend_sdl.cpp and
// checks what the controls receive. No screen or controller needed:
//   SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy frontend_sdl_test

#define main frontend_main
#include "frontend_sdl.cpp"
#undef main
#include "board.h"
#include <cmath>
#include "audio_out.h"

int host_main(int, char **) { return 0; }

static int bad = 0;
static void check(const char *what, bool ok)
{
	if (!ok)
		bad++;
	printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
}

int main(int, char **)
{
	SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
	check("window", make_window(true));
	controls ctl;
	check("open", frontend::open(ctl, nullptr, "", true));
	inputs idle, in;
	auto frame = [&] { frontend::pump(); in = inputs(); frontend::read_pad(ctl.pad); ctl.frame(in); };
	auto key = [](SDL_Keycode k, bool down) {
		SDL_Event e = {};
		e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
		e.key.keysym.sym = k;
		handle(e);
	};
	auto button = [](int b, bool down) {
		SDL_Event e = {};
		e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
		e.button.button = uint8_t(b);
		handle(e);
	};
	auto same = [](const inputs &a, const inputs &b) { return !memcmp(&a, &b, sizeof a); };
	frame();
	idle = in;

	// each SDL key must do the same as the Windows key code it stands for
	const struct { SDL_Keycode k; int vk; } KEYS[] = { { SDLK_w, 'W' }, { SDLK_a, 'A' }, { SDLK_e, 'E' }, { SDLK_c, 'C' },
		{ SDLK_SPACE, 32 }, { SDLK_RETURN, 13 }, { SDLK_7, '7' }, { SDLK_KP_0, 0x60 }, { SDLK_KP_9, 0x69 },
		{ SDLK_KP_DIVIDE, 0x6f }, { SDLK_EQUALS, 0xbb }, { SDLK_MINUS, 0xbd }, { SDLK_F2, 0x71 } };
	for (auto &t : KEYS)
	{
		controls other;
		inputs want;
		other.frame(want);
		want = inputs();
		other.key(t.vk, true);
		other.frame(want);
		key(t.k, true);
		frame();
		bool ok = same(in, want) && !same(in, idle);
		key(t.k, false);
		for (int i = 0; i < 10; i++)
			frame();
		check(SDL_GetKeyName(t.k), ok && same(in, idle));
	}

	// the first click only captures the mouse, the next one fires; focus loss lets go
	button(SDL_BUTTON_LEFT, true);
	button(SDL_BUTTON_LEFT, false);
	frame();
	check("first click only captures", g_captured && same(in, idle));
	button(SDL_BUTTON_LEFT, true);
	frame();
	check("second click fires", !same(in, idle));
	SDL_Event lost = {};
	lost.type = SDL_WINDOWEVENT;
	lost.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
	handle(lost);
	frame();
	check("focus loss lets go", !g_captured && same(in, idle));

	// on a menu the pointer stays free and its place goes to the menu, a finger's too
	ctl.grab = true;
	frontend::pump();
	bitmap_rgb32 page;
	page.resize(1280, 960);
	frontend::show(page);
	draw();
	int ww = 0, wh = 0;
	SDL_GetWindowSize(g_win, &ww, &wh);
	SDL_Event click = {};
	click.type = SDL_MOUSEBUTTONDOWN;
	click.button.button = SDL_BUTTON_LEFT;
	click.button.x = ww / 2;
	click.button.y = wh / 4;
	handle(click);
	frontend::pump();
	check("click on a menu", !g_captured && ctl.pointer.click && std::fabs(ctl.pointer.x - 0.5f) < 0.01f && std::fabs(ctl.pointer.y - 0.25f) < 0.01f
		&& ctl.presses == std::vector<int>{ 1 });
	ctl.pointer = {};
	ctl.presses.clear();
	SDL_Event finger = {};
	finger.type = SDL_FINGERDOWN;
	finger.tfinger.x = 0.75f;
	finger.tfinger.y = 0.5f;
	handle(finger);
	frontend::pump();
	check("finger on a menu", ctl.pointer.click && std::fabs(ctl.pointer.x - 0.75f) < 0.01f && std::fabs(ctl.pointer.y - 0.5f) < 0.01f);
	ctl.grab = false;
	ctl.presses.clear();
	frontend::pump();

	// a gamepad that SDL makes up
	int id = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
	check("virtual pad", id >= 0);
	SDL_PumpEvents();
	SDL_Event e;
	while (SDL_PollEvent(&e))
		handle(e);
	check("pad found when plugged in", g_pad != nullptr);
	if (g_pad)
	{
		SDL_Joystick *j = SDL_GameControllerGetJoystick(g_pad);
		SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_LEFTY, -32768);
		SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_RIGHTX, 32767);
		SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_TRIGGERLEFT, -32768);
		SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
		SDL_JoystickSetVirtualButton(j, SDL_CONTROLLER_BUTTON_A, 1);
		SDL_JoystickSetVirtualButton(j, SDL_CONTROLLER_BUTTON_START, 1);
		SDL_GameControllerUpdate();
		poll_pad();
		pad_state p;
		frontend::read_pad(p);
		printf("      buttons %04X, left %.2f %.2f, right %.2f %.2f, triggers %.2f %.2f\n", p.buttons, p.lx, p.ly, p.rx, p.ry, p.lt, p.rt);
		check("pad buttons", p.connected && p.buttons == (PAD_A | PAD_START));
		check("stick up is up, right is right", p.ly > 0.99f && p.rx > 0.99f && std::abs(p.lx) < 0.01f);
		check("right trigger", p.rt > 0.99f && p.lt < 0.01f);
		frame();
		check("the game sees the pad", !same(in, idle));
		SDL_JoystickDetachVirtual(id);
		SDL_PumpEvents();
		while (SDL_PollEvent(&e))
			handle(e);
		poll_pad();
		frontend::read_pad(p);
		check("pad unplugged", !p.connected && !p.buttons);
	}

	// fingers on the on-screen controls (touch.h); SDL gives their places as 0..1 of the window
	{
		int ww = 1, wh = 1;
		SDL_GetWindowSize(g_win, &ww, &wh);
		float wide = float(ww) / float(wh);
		auto finger = [&](int id, Uint32 type, float x, float y) {
			SDL_Event t = {};
			t.type = type;
			t.tfinger.fingerId = id;
			t.tfinger.x = x / wide;
			t.tfinger.y = y;
			handle(t);
		};
		ctl.fingers.mode = touch::ON;
		frame();
		inputs rest = in;
		check("touch controls drawn", g_box.fingers.visible);
		for (int part : { int(touch::FIRE), int(touch::JUMP), int(touch::SUPERMOVE), int(touch::START), int(touch::COIN) })
		{
			touch::place at;
			bool there = touch::where(part, ctl.fingers.look(false), wide, at);
			finger(7, SDL_FINGERDOWN, at.x, at.y);
			frame();
			bool pressed = !same(in, rest);
			finger(7, SDL_FINGERUP, at.x, at.y);
			for (int i = 0; i < 30; i++)
				frame();
			char name[32];
			snprintf(name, sizeof name, "touch button %d", part);
			check(name, there && pressed && same(in, rest));
		}
		finger(1, SDL_FINGERDOWN, .3f, .7f);
		finger(1, SDL_FINGERMOTION, .3f, .5f);
		frame();
		check("left thumb moves", !same(in, rest) && g_box.fingers.stick);
		finger(1, SDL_FINGERUP, .3f, .5f);
		frame();
		check("and lets go", !g_box.fingers.stick);
		ctl.fingers.mode = touch::OFF;
		frame();
		check("touch controls off", !g_box.fingers.visible);
		// the layout editor over the menu
		ctl.grab = true;
		ctl.fingers.edit(true);
		frame();
		touch::place from, to;
		touch::where(touch::JUMP, g_box.fingers, wide, from);
		finger(1, SDL_FINGERDOWN, from.x, from.y);
		finger(1, SDL_FINGERMOTION, from.x - .2f, .15f);
		finger(1, SDL_FINGERUP, from.x - .2f, .15f);
		frame();
		touch::where(touch::JUMP, g_box.fingers, wide, to);
		check("editor moves a button", g_box.fingers.visible && std::fabs(to.x - from.x + .2f) < .01f && std::fabs(to.y - .15f) < .01f);
		draw();
		ctl.fingers.edit(false);
		ctl.fingers.plan = {};
		ctl.pointer = {};
		ctl.grab = false;
		ctl.fingers.mode = touch::AUTO;
	}

	// drawing, with the keypad overlay
	bitmap_rgb32 pic;
	pic.resize(1024, 800);
	std::fill(pic.data.begin(), pic.data.end(), 0x204060u);
	ctl.overlay = true;
	frontend::show(pic);
	frontend::pump();
	draw();
	check("picture taken", !g_box.fresh && g_tex_w == 1024);

	audio_out a;
	check("sound opens", a.open(31250, 0));
	a.push(std::vector<int16_t>(1000));
	check("sound queues", a.queued() > 0.05);
	a.close();

	SDL_Event q = {};
	q.type = SDL_QUIT;
	handle(q);
	check("closing the window ends the game", !frontend::pump());
	printf(bad ? "%d FAILED\n" : "frontend_sdl ok\n", bad);
	return bad != 0;
}
