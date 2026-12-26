// Checks controls.cpp and menu.cpp without a window or a real gamepad.
// g++ -std=c++20 -Ihost -Iruntime -Ibuild/gen -DZEUS2_LIFTED_CPU host/controls_test.cpp host/controls.cpp host/menu.cpp host/touch.cpp -o build/controls_test.exe
#include "controls.h"
#include "board.h"
#include "menu.h"
#include "frontend.h"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <fstream>
#include <cstdio>

const bool frontend::has_touch = true;
static int fails = 0;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); fails++; } } while (0)

static void write_ppm(const std::string &path, bitmap_rgb32 &p)
{
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return;
	fprintf(f, "P6\n%d %d\n255\n", p.w, p.h);
	for (uint32_t c : p.data)
		for (int s : { 16, 8, 0 })
			fputc(c >> s & 255, f);
	fclose(f);
}

// controls_test [folder]: also writes the menu's pages there as PPM pictures
int main(int argc, char **argv)
{
	static const uint8_t t49[7] = { 0x8, 0xc, 0xe, 0xf, 0x3, 0x1, 0x0 };   // MAME translate49
	(void)t49;
	inputs in;
	{
		controls c;
		c.frame(in);
		CHECK(in.way49x >> 4 == 3 && in.way49y >> 4 == 3 && in.system == 0xffff && in.in1 == 0xffff && !in.keypad);
		c.pad.connected = true;
		// the arcade stick: seven equal parts of the travel, sevenths apart
		for (int i = -100; i <= 100; i++)
		{
			c.pad.ly = i / 100.0f;
			c.frame(in);
			int step = (in.way49y >> 4) - 3, want = int(std::lround(i / 100.0 * 3.5));
			CHECK(step == std::clamp(want, -3, 3) || std::abs(std::abs(i / 100.0 * 3.5 - step) - 0.5) < 0.051);
		}
		c.pad.ly = 0.40f; c.frame(in); CHECK(in.way49y >> 4 == 4);      // step 1: the game stands still
		c.pad.ly = 0.46f; c.frame(in); CHECK(in.way49y >> 4 == 5);      // step 2: it walks
		c.pad.ly = c.pad.lx = 0.7071f; c.frame(in);                     // a round stick's diagonal walks diagonally
		CHECK(in.way49x >> 4 <= 1 && in.way49x >> 4 == 6 - (in.way49y >> 4));
		c.pad.lx = c.pad.ly = 0;
		c.frame(in);
		c.arcade_stick = false;                         // from here on the custom stick
		bool seen[7] = {};
		for (int i = -100; i <= 100; i++)
		{
			c.pad.lx = i / 100.0f;
			c.frame(in);
			CHECK((in.way49x >> 4) <= 6 && in.way49y >> 4 == 3);
			seen[in.way49x >> 4] = true;
		}
		for (bool s : seen) CHECK(s);
		CHECK(in.way49x >> 4 == 0);                     // full right
		c.pad.lx = c.pad.ly = 0.7071f;                  // a round stick reaches the corner
		c.frame(in);
		CHECK(in.way49x >> 4 == 0 && in.way49y >> 4 == 6);
		c.pad.lx = 0.1f; c.pad.ly = 0;                  // inside the dead zone
		c.frame(in);
		CHECK(in.way49x >> 4 == 3);
		c.pad.lx = 0;
		uint8_t x = in.trackx, y = in.tracky;
		c.pad.rx = 1; c.frame(in);
		c.frame(in);                                    // 4.5 counts a frame
		CHECK(uint8_t(in.trackx - x) == 9 && in.tracky == y);
		c.pad.rx = 0; c.pad.ry = 1; c.frame(in);        // up: tracky rises
		c.frame(in);
		CHECK(uint8_t(in.tracky - y) == 9);
		c.pad.ry = 0; c.pad.rt = 1; c.frame(in);
		CHECK(!(in.in1 & 0x20));
		c.pad.rt = 0; c.pad.buttons = PAD_A | PAD_B | PAD_START; c.frame(in);
		CHECK((in.in1 & 0x70) == 0x20 && !(in.system & 4));
	}
	{
		controls c;
		c.pad.connected = true;
		c.pad.buttons = PAD_BACK;                       // tap: one coin
		for (int i = 0; i < 5; i++) { c.frame(in); CHECK(in.system & 1); }
		c.pad.buttons = 0;
		int n = 0;
		for (int i = 0; i < 30; i++) { c.frame(in); n += !(in.system & 1); }
		CHECK(n == 6 && !c.overlay);
		c.pad.buttons = PAD_BACK;                       // hold: keypad, no coin
		for (int i = 0; i < 40; i++) { c.frame(in); CHECK(in.system & 1); }
		CHECK(c.overlay);
		c.pad.buttons = 0; c.frame(in);
		CHECK(c.overlay && (in.system & 1));
		c.pad.buttons = PAD_A; c.frame(in);             // starts on 5
		CHECK(in.keypad == 0x020 && (in.in1 & 0x70) == 0x70);
		c.pad.buttons = 0; for (int i = 0; i < 10; i++) c.frame(in);
		CHECK(!in.keypad);
		c.pad.buttons = PAD_DOWN; c.frame(in); c.pad.buttons = 0; c.frame(in);
		c.pad.buttons = PAD_DOWN; c.frame(in); c.pad.buttons = 0; c.frame(in);
		c.pad.buttons = PAD_A; c.frame(in);
		CHECK(in.keypad == 0x080);                      // 0
		c.pad.buttons = PAD_BACK; c.frame(in); c.pad.buttons = 0;
		for (int i = 0; i < 10; i++) { c.frame(in); CHECK(in.system & 1); }
		CHECK(!c.overlay);
		c.pad.buttons = PAD_B; c.frame(in); CHECK(!(in.in1 & 0x10));
		c.pad = {}; c.frame(in); CHECK(in.in1 == 0xffff);
	}
	{
		controls c;
		c.key('W', true); c.key(16, true); c.key('3', true); c.frame(in);
		CHECK(in.way49y >> 4 == 5 && in.keypad == 0x100);
		c.release_all(); c.frame(in);
		CHECK(in.way49y >> 4 == 3 && !in.keypad);
	}
	{
		// Start + Back opens the menu: no coin, no keypad, and Start isn't seen again until let go
		controls c;
		c.pad.connected = true;
		c.pad.buttons = PAD_BACK; c.frame(in);
		c.pad.buttons = PAD_BACK | PAD_START;
		for (int i = 0; i < 40; i++) { c.frame(in); CHECK(in.system == 0xffff && !c.overlay); }
		CHECK(c.menu_wanted);
		c.pad.buttons = PAD_START; c.frame(in); CHECK(in.system == 0xffff);
		c.pad.buttons = 0;
		for (int i = 0; i < 10; i++) { c.frame(in); CHECK(in.system == 0xffff); }
		c.pad.buttons = PAD_START; c.frame(in); CHECK(!(in.system & 4));
	}
	{
		settings s;
		controls c;
		menu m(s, c, true);
		double now = 0;
		c.pad.connected = true;
		c.pad.buttons = PAD_A;                          // held while it opens: not a choice
		c.key('W', true);
		m.open();
		CHECK(m.frame(now));
		auto tap = [&](uint16_t b) { c.pad.buttons = b; bool on = m.frame(now += 0.02); c.pad.buttons = 0; return m.frame(now += 0.02) && on; };
		auto key = [&](int vk) { c.key(vk, true); bool on = m.frame(now += 0.02); c.key(vk, false); return on; };
		std::string dir = argc > 1 ? argv[1] : "";
		bitmap_rgb32 pic, none;
		auto shot = [&](const char *n) { m.draw(pic, none); if (!dir.empty()) write_ppm(dir + "/" + n, pic); };
		shot("menu_main.ppm");
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(s.free_play); tap(PAD_LEFT); CHECK(!s.free_play);
		tap(PAD_DOWN); CHECK(s.blood_shown() == 1); tap(PAD_RIGHT); CHECK(s.blood_shown() == 2); shot("menu_blood.ppm");
		tap(PAD_RIGHT); CHECK(s.blood_shown() == 0); tap(PAD_LEFT); CHECK(s.blood_shown() == 2); tap(PAD_LEFT);
		s.dips = 0xfeff; CHECK(s.blood_shown() == 0); tap(PAD_RIGHT); CHECK(s.blood_shown() == 1 && s.dips == 0xffff);
		tap(PAD_DOWN); CHECK(s.difficulty == 3); tap(PAD_LEFT); CHECK(s.difficulty == 2); shot("menu_difficulty.ppm");
		for (int i = 0; i < 5; i++) tap(PAD_RIGHT);
		CHECK(s.difficulty == 5);
		tap(PAD_DOWN); CHECK(s.solo_clock == 0 && s.clock_frames() == 34); tap(PAD_LEFT); CHECK(s.solo_clock == 0); tap(PAD_RIGHT); CHECK(s.clock_frames() == 46); shot("menu_clock.ppm");
		tap(PAD_RIGHT); tap(PAD_RIGHT); CHECK(s.clock_frames() == 57);
		tap(PAD_DOWN); CHECK(tap(PAD_A)); CHECK(s.codes.empty()); tap(PAD_RIGHT); CHECK(codes::typed(s.codes) == std::vector<int>{ 937 }); shot("menu_codes.ppm");
		for (int i = 0; i < 2; i++) tap(PAD_UP);        // Back, All off
		CHECK(tap(PAD_A) && s.codes.empty());
		tap(PAD_UP); tap(PAD_RIGHT); tap(PAD_UP); tap(PAD_RIGHT);
		CHECK(codes::typed(s.codes) == (std::vector<int>{ 774, 864, 847, 392, 226 }));
		tap(PAD_UP); tap(PAD_RIGHT); CHECK(codes::typed(s.codes).size() == 5); shot("menu_codes_full.ppm");
		CHECK(tap(PAD_B));
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(s.scale == 2);
		for (int i = 0; i < 9; i++) tap(PAD_RIGHT);
		CHECK(s.scale == 4);
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(s.lighting); tap(PAD_RIGHT); CHECK(!s.lighting);
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(s.aspect == frontend::ASPECT_STRETCH);
		key(40); key(39); CHECK(s.fullscreen);          // the arrow keys do the same
		key(40); key(37); CHECK(!s.smooth); shot("menu_pacing.ppm");
		key(40); CHECK(!s.sixty); key(39); CHECK(s.sixty); shot("menu_sixty.ppm");
		key(40); CHECK(s.sound_enabled && s.live_volume() == 1.0f);
		key(37); CHECK(!s.sound_enabled && s.live_volume() == 0.0f);
		key(40); key(37); CHECK(s.volume == 95 && s.live_volume() == 0.0f);
		key(38); tap(PAD_RIGHT); CHECK(s.sound_enabled && s.live_volume() == 0.95f);
		tap(PAD_LEFT); key(40);
		c.pad.buttons = PAD_LEFT;                       // held: repeats
		for (int i = 0; i < 60; i++) m.frame(now += 0.02);
		CHECK(s.volume < 60 && s.volume > 0);
		c.pad.buttons = 0; m.frame(now += 0.02);
		c.pad.buttons = PAD_RIGHT;                      // up past the arcade's own level, and no further
		for (int i = 0; i < 400; i++) m.frame(now += 0.02);
		CHECK(s.volume == settings::VOLUME_MAX && settings().live_volume() == 1.0f);
		c.pad.buttons = 0; m.frame(now += 0.02); shot("menu_volume.ppm");
		int volume = s.volume;
		key(40); key(39); CHECK(c.fingers.mode == touch::ON); key(37);
		key(40); CHECK(key(13) && c.fingers.editing());     // the touch layout editor
		c.point(0.5f, 0.2f, true); CHECK(key(40) && c.fingers.editing() && s.scale == 4);   // a tap there isn't one on the rows
		c.fingers.edit(false); c.point(0.5f, 0.2f, true); m.frame(now += 0.02); CHECK(s.scale == 4 && c.grab);  // nor the one that ends it
		key(13); CHECK(c.fingers.editing()); CHECK(key(27) && !c.fingers.editing() && c.grab);   // Esc or a pad's B ends it too
		tap(PAD_DOWN); CHECK(!s.rom_check); tap(PAD_RIGHT); CHECK(s.rom_check); shot("menu_rom_check.ppm"); tap(PAD_LEFT); CHECK(!s.rom_check);
		tap(PAD_DOWN); tap(PAD_A); shot("menu_dips.ppm");  // DIP switches
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(s.dips == 0xfeff); tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(s.dips == 0xfefe);
		tap(PAD_DOWN); tap(PAD_LEFT); CHECK(s.dips == 0xfec0); tap(PAD_RIGHT); CHECK(s.dips == 0xfefe); tap(PAD_RIGHT); CHECK(s.dips == 0xfef8);
		CHECK(tap(PAD_B));
		tap(PAD_DOWN); tap(PAD_A);                      // sticks
		c.pad.lx = 0.5f; c.pad.ly = 1; m.frame(now += 0.02); shot("menu_sticks.ppm"); c.pad.lx = c.pad.ly = 0;
		tap(PAD_A); CHECK(!c.arcade_stick);
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(std::fabs(c.stick_deadzone - 0.20f) < 1e-4f);
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(std::fabs(c.stick_curve - 1.1f) < 1e-4f);
		tap(PAD_DOWN); tap(PAD_LEFT); CHECK(std::fabs(c.stick_gain - 0.9f) < 1e-4f);
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(std::fabs(c.pad_aim - 5) < 1e-4f);
		CHECK(tap(PAD_B));                              // back to the first page, on the same row
		tap(PAD_DOWN); tap(PAD_A);                      // gamepad buttons
		for (int i = 0; i < 5; i++) tap(PAD_DOWN);      // jump
		tap(PAD_A); shot("menu_pad.ppm");
		tap(PAD_Y); CHECK(c.bound(controls::THUMB, true) == "y");
		tap(PAD_UP); tap(PAD_A);
		c.pad.lt = 1; m.frame(now += 0.02); c.pad.lt = 0; m.frame(now += 0.02);
		CHECK(c.bound(controls::TRIGGER, true) == "lt");
		tap(PAD_B); tap(PAD_DOWN); tap(PAD_A);          // keyboard
		tap(PAD_A); key('I'); CHECK(c.bound(controls::UP, false) == "i");
		key(40); key(13); key(27); CHECK(c.bound(controls::DOWN, false) == "s");    // Esc changes nothing
		key(46); CHECK(c.bound(controls::DOWN, false).empty());
		shot("menu_keys.ppm");
		CHECK(key(27));
		CHECK(!key(27) && !c.grab && !m.quit);
		c.key('I', true); c.pad.buttons = PAD_Y; c.pad.lt = 1; c.swallow_held();
		c.frame(in); CHECK((in.in1 & 0x70) == 0x70 && in.way49y >> 4 == 6);         // buttons held at closing do nothing
		c.pad.buttons = 0; c.pad.lt = 0; c.frame(in);
		c.pad.buttons = PAD_Y; c.pad.lt = 1; c.frame(in); CHECK(!(in.in1 & 0x60));
		c.pad.buttons = 0; c.pad.lt = 0; c.pad.rt = 1; c.frame(in); CHECK(in.in1 & 0x20);
		// the file gives everything back, over other settings too
		std::string path = (dir.empty() ? std::string(".") : dir) + "/controls_test_settings.ini", err;
		CHECK(s.save(path, c));
		settings s2;
		controls c2;
		c2.set("key.p", "star");
		CHECK(s2.load(path, c2));
		{
			std::ofstream legacy(path, std::ios::app);
			legacy << "\ntitle_text = original\n";
		}
		CHECK(s2.load(path, c2));
		CHECK(s2.save(path, c2));
		{
			std::ifstream saved(path);
			std::ostringstream content;
			content << saved.rdbuf();
			CHECK(content.str().find("title_text") == std::string::npos);
		}
		CHECK(!s2.sound_enabled && s2.live_volume() == 0.0f);
		CHECK(s2.game_text == s.game_text);
		CHECK(s2.difficulty == 5 && s2.solo_clock == 2 && s2.codes == s.codes && s2.codes.size() == 2);
		CHECK(settings().clock_frames() == 34 && settings().codes.empty() && settings().difficulty == 3);
		CHECK(s2.dips == 0xfef8 && s2.volume_raised == s.volume_raised);
		CHECK(!settings().lighting && s2.lighting == s.lighting);
		{
			settings on = s, back;
			CHECK(!on.rom_check);
			on.rom_check = true;
			CHECK(on.save(path, c) && back.load(path, c2) && back.rom_check);
			CHECK(s.save(path, c) && s2.load(path, c2) && !s2.rom_check);
		}
		{
			settings lit = s, back;
			lit.lighting = true;
			CHECK(lit.save(path, c) && back.load(path, c2) && back.lighting);
			CHECK(s.save(path, c) && s2.load(path, c2) && s2.lighting == s.lighting);
		}
		CHECK(c2.fingers.mode == c.fingers.mode && c2.fingers.speed == c.fingers.speed);
		CHECK(s2.scale == 4 && s2.aspect == s.aspect && s2.fullscreen && !s2.smooth && s2.sixty && s2.volume == volume);
		c2.set("key.p", "none");
		CHECK(!c2.arcade_stick && c2.bound(controls::DOWN, false).empty() && c2.bound(controls::TRIGGER, true) == "lt");
		c.set("key.p", "none");
		CHECK(c.save() == c2.save());
		remove(path.c_str());
		c.pad = {};
		m.open();
		key(38); key(38); key(13);                      // up from the top: quit, then reset everything
		CHECK(!s.sixty && s.dips == 0xffff && s.scale == 1 && s.sound_enabled && s.volume == settings::VOLUME_START && c.save() == controls().save());
		key(40); CHECK(!key(13) && m.quit);
		// Reset game asks first, No is the chosen row, and the options stay
		s.scale = 3;
		m.open(); key(38); key(38); key(38); CHECK(key(13)); shot("menu_reset.ppm");
		CHECK(key(13) && !m.reset_wanted);
		CHECK(key(13) && key(27) && !m.reset_wanted);
		CHECK(key(13) && key(40)); CHECK(!key(13) && m.reset_wanted && !m.quit && s.scale == 3);
		m.open(); CHECK(!m.reset_wanted); CHECK(!key(27));
		s.scale = 1;
		// the front menu, with keys, a gamepad and a pointer
		m.open(true);
		m.frame(now += 0.02); shot("menu_front.ppm");
		CHECK(key(27) && key(38) && key(40)); CHECK(!key(13) && m.quit);        // Esc goes to Quit but doesn't leave
		m.open(true); CHECK(!key(13) && !m.quit && !m.clicked && !c.grab);      // Start Game
		auto at = [&](float x, float y, bool click) { c.point(x, y, click); if (click) c.key(1, true); bool on = m.frame(now += 0.02); c.key(1, false); return on; };
		m.open(true); CHECK(at(0.5f, 530 / 960.0f, false)); CHECK(!at(0.5f, 530 / 960.0f, true) && m.clicked && !m.quit);
		at(0.5f, 530 / 960.0f, true); CHECK(!c.pointer.click);                  // no menu: the pointer is nobody's
		m.open(true); CHECK(at(0.5f, 594 / 960.0f, true)); shot("menu_front_options.ppm");
		CHECK(at(0.9f, 470 / 960.0f, true) && s.scale == 2);                    // right half of the value, then left
		CHECK(at(0.3f, 470 / 960.0f, true) && s.scale == 1);
		CHECK(key(27)); key(40); CHECK(key(13)); shot("menu_controls.ppm");
		key(13); shot("menu_controls_keys.ppm");                                // change keys, and back twice
		for (int i = 0; i < 5; i++) key(40);
		at(0.5f, 422 / 960.0f, true); at(0.5f, 422 / 960.0f, true); CHECK(c.bound(controls::TRIGGER, false).find("mouse") != std::string::npos);
		c.pointer.wheel = -20; c.grab = true; m.frame(now += 0.02); shot("menu_keys_end.ppm");
		CHECK(key(27) && key(27)); key(40); key(13); shot("menu_credits.ppm");
		c.pad.connected = true; CHECK(tap(PAD_B)); tap(PAD_DOWN); CHECK(!tap(PAD_A) && m.quit);
		c.pad = {};
		c.reset_settings();
		CHECK(draw_splash(pic, 1) && pic.w * 3 == pic.h * 4 && !draw_splash(pic, 3.1));
		if (!dir.empty()) write_ppm(dir + "/splash.ppm", pic);
	}
	{
		// the codes: a stand-in for the game's keypad reader (30B9E) and code screen (34B7D on)
		using namespace codes;
		struct game
		{
			entry e;
			int before[2] = { -1, -1 }, buffer[3] = {}, busy = 0;
			std::vector<int> got;
			void frame(int key)
			{
				if (busy && !--busy) e.ready = true;
				if (e.ready && key >= 0 && key != before[0] && key != before[1])
				{
					if (key < 10) { buffer[2] = buffer[1]; buffer[1] = buffer[0]; e.digit = buffer[0] = key; }
					if (key == 11)
					{
						got.push_back(buffer[2] * 100 + buffer[1] * 10 + buffer[0]);
						buffer[0] = buffer[1] = buffer[2] = e.digit = 0;
						e.ready = false;
						if (--e.left) busy = 22; else e.select = false;
					}
				}
				before[1] = before[0]; before[0] = key;
			}
			void up() { e = { true, true, 5, 0 }; got.clear(); buffer[0] = buffer[1] = buffer[2] = 0; }
		} g;
		typist t;
		std::vector<int> picks = read("529 937 7 937 1234 900");
		CHECK((picks == std::vector<int>{ 529, 937 }) && write(picks) == "529 937" && read("").empty());
		CHECK((typed(picks) == std::vector<int>{ 937, 847, 392, 529 }));
		CHECK((typed({ 324 }) == std::vector<int>{ 244, 324 }));
		CHECK(typed(read("529 864 878 937 373 244")).size() <= size_t(MOST));
		for (auto &gr : GROUPS)
			for (int i = 0; i < gr.count; i++)
				CHECK(read(std::to_string(gr.items[i].code)).size() == 1 && gr.items[i].code < 1000);
		auto play = [&](int n, bool other = false) { while (n--) g.frame(t.frame(g.e, picks, other)); };
		play(500); CHECK(g.got.empty());                // no character select: nothing typed
		g.up(); play(500); CHECK(g.got == typed(picks) && t.typed_all == 1 && t.gave_up == 0);
		play(500); CHECK(g.got.size() == 4);            // once only
		g.e.select = g.e.ready = false; play(100);
		picks = { 244, 373, 246, 245, 937 };            // the same digit twice in a row, and all five
		g.up(); play(600); CHECK(g.got == typed(picks) && g.got.size() == 5 && t.typed_all == 2);
		g.e.select = g.e.ready = false; play(100);
		g.up(); play(40); play(1, true); play(500); CHECK(g.got.size() < 2 && t.gave_up == 1);      // the player's own keys: theirs
		g.e.select = g.e.ready = false; play(100);
		g.up(); play(60); g.e.select = false; play(30); g.e.select = true; play(600); CHECK(g.got == typed(picks));   // a short break
		g.e.select = g.e.ready = false; play(100);
		picks.clear(); g.up(); play(500); CHECK(g.got.empty());
	}
	{
		// touch: a 16:9 screen, places in window heights
		const float W = 16 / 9.0f;
		using t = touch;
		controls c;
		auto at = [&](int part, float &x, float &y) { t::place p; t::where(part, c.fingers.look(true), W, p); x = p.x; y = p.y; };
		auto put = [&](int id, int part) { float x, y; at(part, x, y); c.finger(id, t::DOWN, x, y, W); };
		auto frames = [&](int n) { while (n--) c.frame(in); };
		auto down = [&](uint16_t bit) { return !(in.in1 & bit); };
		frames(1);
		inputs idle = in;
		CHECK(c.fingers.visible());                             // no gamepad: they're up from the start
		put(1, t::FIRE); frames(1); CHECK(down(0x20));
		frames(20); CHECK(down(0x20));                          // held
		uint8_t was = in.trackx, was_y = in.tracky;
		float x, y; at(t::FIRE, x, y);
		c.finger(1, t::MOVE, x + 0.1f, y, W); frames(1);
		CHECK(down(0x20) && std::abs(uint8_t(in.trackx - was) - 15) < 2 && in.tracky == was_y);     // and aims by dragging: 0.1 x 150
		c.finger(2, t::DOWN, 0.3f, 0.6f, W); c.finger(2, t::MOVE, 0.3f, 0.5f, W);      // the other thumb moves meanwhile
		frames(1); CHECK(down(0x20) && in.way49y >> 4 == 6 && in.way49x >> 4 == 3);
		c.finger(2, t::MOVE, 0.3f, 0.2f, W); c.finger(2, t::MOVE, 0.3f, 0.31f, W); frames(1);
		CHECK(in.way49y >> 4 == 3);                             // the stick came along, so back a little is the middle
		c.finger(2, t::MOVE, 0.42f, 0.31f, W); frames(1); CHECK(in.way49x >> 4 == 0);  // right, as the pad's stick is
		c.finger(1, t::UP, x, y, W); c.finger(2, t::UP, 0, 0, W); frames(5);
		CHECK(in.in1 == idle.in1 && in.way49x == idle.way49x && in.way49y == idle.way49y);
		put(3, t::JUMP); c.finger(3, t::UP, 0, 0, W); frames(1); CHECK(down(0x40));     // down and up within one frame
		frames(5); CHECK(!down(0x40));
		put(3, t::COIN); c.finger(3, t::UP, 0, 0, W); frames(1); CHECK(!(in.system & 1)); frames(6); CHECK(in.system & 1);
		put(3, t::START); frames(1); CHECK(!(in.system & 4)); c.finger(3, t::UP, 0, 0, W);
		put(4, t::SUPERMOVE); frames(1); CHECK(down(0x10)); c.finger(4, t::UP, 0, 0, W); frames(10);
		was = in.trackx; was_y = in.tracky;
		c.finger(5, t::DOWN, 1.0f, 0.4f, W); c.finger(5, t::MOVE, 0.9f, 0.5f, W); frames(1);
		CHECK(std::abs(uint8_t(was - in.trackx) - 15) < 2 && std::abs(uint8_t(was_y - in.tracky) - 15) < 2);     // left and down, like the mouse
		c.finger(5, t::UP, 0.9f, 0.5f, W);
		// the keypad: 1 is the first key, in the corner 1 2 3 / 4 5 6 / 7 8 9 / * 0 #
		frames(1); put(6, t::KEY); frames(1); CHECK(!in.keypad); c.release_all();       // not up yet
		put(6, t::KEYS); c.finger(6, t::UP, 0, 0, W); frames(1); CHECK(c.overlay);
		bool each = true;
		inputs by_key;
		for (int i = 0; i < 12; i++)
		{
			put(7, t::KEY + i); c.finger(7, t::UP, 0, 0, W); frames(1);
			controls k;
			k.key(controls::overlay_label(i)[0] == '*' ? 0x6a : controls::overlay_label(i)[0] == '#' ? 0x6f : controls::overlay_label(i)[0], true);
			k.frame(by_key);
			each &= in.keypad == by_key.keypad && in.keypad;
			frames(8);
			each &= !in.keypad;
		}
		CHECK(each);
		put(6, t::KEYS); c.finger(6, t::UP, 0, 0, W); frames(1); CHECK(!c.overlay);
		put(6, t::MENU); frames(1); CHECK(c.menu_wanted); c.release_all();
		// a gamepad hides them; the first touch only brings them back
		c.pad.connected = true; c.pad.lx = 1; frames(1); CHECK(!c.fingers.visible()); c.pad.lx = 0; frames(1);
		put(8, t::FIRE); frames(1); CHECK(c.fingers.visible() && in.in1 == idle.in1); c.finger(8, t::UP, 0, 0, W);
		put(8, t::FIRE); frames(1); CHECK(down(0x20)); c.finger(8, t::UP, 0, 0, W); frames(5);
		c.pad.buttons = PAD_A; frames(1); CHECK(!c.fingers.visible() && down(0x40)); c.pad = {};
		c.fingers.mode = t::OFF; put(9, t::FIRE); frames(1); CHECK(!c.fingers.visible() && in.in1 == idle.in1);
		c.fingers.mode = t::AUTO; c.release_all();
		{
			// the layout editor, opened from the options
			settings s; menu m(s, c, false);
			auto spot = [&](int part) { t::place p; t::where(part, c.fingers.look(false), W, p); return p; };
			const std::string standard = c.save();
			CHECK(standard.find("touch_fire") == std::string::npos);
			m.open();
			c.fingers.edit(true);
			CHECK(c.fingers.look(true).visible && c.fingers.look(false).editing);
			// drag: it stays under the finger where it was taken, and the game gets nothing
			t::place was_at = spot(t::JUMP);
			c.finger(1, t::DOWN, was_at.x + 0.03f, was_at.y, W); c.finger(1, t::MOVE, 0.53f, 0.2f, W); c.finger(1, t::UP, 0.53f, 0.2f, W);
			CHECK(std::fabs(spot(t::JUMP).x - 0.5f) < 1e-3f && std::fabs(spot(t::JUMP).y - 0.2f) < 1e-3f);
			CHECK(c.fingers.look(false).chosen == t::JUMP && t::lit(t::JUMP, c.fingers.look(false)) && !t::lit(t::FIRE, c.fingers.look(false)));
			auto press = [&](int part) { put(2, part); c.finger(2, t::UP, 0, 0, W); };
			float w = spot(t::JUMP).w;
			press(t::BIGGER); press(t::BIGGER); CHECK(std::fabs(spot(t::JUMP).w / w - 1.2f) < 0.01f);
			for (int i = 0; i < 20; i++) press(t::BIGGER);
			CHECK(std::fabs(spot(t::JUMP).w / w - 2) < 0.01f);
			for (int i = 0; i < 30; i++) press(t::SMALLER);
			CHECK(std::fabs(spot(t::JUMP).w / w - 0.6f) < 0.01f);
			for (int i = 0; i < 20; i++) press(t::FAINTER);
			CHECK(std::fabs(c.fingers.plan.opacity - 0.2f) < 0.01f);
			// off the screen: all of it stays on; onto the editor's buttons: beside them
			put(1, t::FIRE); c.finger(1, t::MOVE, 9, 9, W); c.finger(1, t::UP, 9, 9, W);
			t::place p = spot(t::FIRE); CHECK(p.x + p.w < W + 1e-3f && p.y + p.h < 1.001f);
			put(1, t::SUPERMOVE); c.finger(1, t::MOVE, W / 2, 0.5f, W); c.finger(1, t::UP, W / 2, 0.5f, W);
			CHECK(std::fabs(spot(t::SUPERMOVE).y - 0.72f) < 1e-3f);
			// the stick on the right: that side moves then, and the left one aims
			put(1, t::WELL); c.finger(1, t::MOVE, 1.3f, 0.3f, W); c.finger(1, t::UP, 1.3f, 0.3f, W);
			// saved and read back; on a wider screen the right side's controls stay at the right
			controls d; std::istringstream lines(c.save()); std::string l;
			while (std::getline(lines, l)) CHECK(d.set(l.substr(0, l.find(" =")), l.substr(l.find("= ") + 2)));
			CHECK(d.save() == c.save() && c.save() != standard);
			t::place far; t::where(t::WELL, d.fingers.look(false), 2.2f, far); CHECK(std::fabs(2.2f - far.x - (W - 1.3f)) < 1e-3f);
			for (const char *bad : { "", "1", "1 2 3", "1 .5 0", "x .5 1", "nan .5 1", "1 .5 1 1" }) CHECK(!d.set("touch_fire", bad));
			put(3, t::DONE); CHECK(c.fingers.editing()); c.finger(3, t::UP, 0, 0, W); CHECK(!c.fingers.editing());
			c.release_all(); c.grab = false; c.menu_wanted = false;
			frames(5); inputs rest = in;
			c.finger(4, t::DOWN, 1.3f, 0.35f, W); c.finger(4, t::MOVE, 1.3f, 0.2f, W); frames(1); CHECK(in.way49y != rest.way49y);
			c.finger(5, t::DOWN, 0.3f, 0.6f, W); uint8_t tx = in.trackx; c.finger(5, t::MOVE, 0.4f, 0.6f, W); frames(1); CHECK(in.trackx != tx);
			c.release_all();
			c.fingers.edit(true); press(t::RESET); c.fingers.edit(false); CHECK(c.save() == standard);
		}
		if (argc > 1)
		{
			// all of them over a grey screen
			t f; f.mode = t::ON;
			for (float wide : { 16 / 9.0f, 4 / 3.0f, 20 / 9.0f, 1.34f })
			{
				bitmap_rgb32 p; p.resize(int(960 * wide), 960); std::fill(p.data.begin(), p.data.end(), 0x406040u);
				f.edit(wide == 1.34f);          // the editor
				t::view v = f.look(wide < 1.5f); v.held = 1u << t::JUMP;
				for (int i = 0; i < t::PARTS; i++)
				{
					t::place q;
					if (!t::where(i, v, wide, q)) continue;
					t::sprite s = t::draw(i, t::lit(i, v), q, 960);
					for (int j = 0; j < s.h; j++) for (int k = 0; k < s.w; k++)
					{
						int px = int(q.x * 960) - s.w / 2 + k, py = int(q.y * 960) - s.h / 2 + j;
						uint32_t o = s.px[size_t(j) * s.w + k], a = o >> 24, r = 0;
						if (px < 0 || py < 0 || px >= p.w || py >= p.h) continue;
						for (int b : { 16, 8, 0 }) r |= ((p.pix(py, px) >> b & 255) * (255 - a) + (o >> b & 255) * a) / 255 << b;
						p.pix(py, px) = r;
					}
				}
				write_ppm(std::string(argv[1]) + "/touch_" + std::to_string(p.w) + ".ppm", p);
			}
		}
	}
	printf("%s\n", fails ? "FAILED" : "controls ok");
	return fails != 0;
}
