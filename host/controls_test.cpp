// Checks controls.cpp and menu.cpp without a window or a real gamepad.
// g++ -std=c++20 -Ihost -Iruntime -Ibuild/gen -DZEUS2_LIFTED_CPU host/controls_test.cpp host/controls.cpp host/menu.cpp -o build/controls_test.exe
#include "controls.h"
#include "board.h"
#include "menu.h"
#include "frontend.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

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
		CHECK(!(in.in1 & 0x10));
		c.pad.rt = 0; c.pad.buttons = PAD_A | PAD_B | PAD_START; c.frame(in);
		CHECK((in.in1 & 0x70) == 0x10 && !(in.system & 4));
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
		c.pad.buttons = PAD_B; c.frame(in); CHECK(!(in.in1 & 0x40));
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
		menu m(s, c, true, true);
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
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(s.scale == 2);
		for (int i = 0; i < 9; i++) tap(PAD_RIGHT);
		CHECK(s.scale == 4);
		tap(PAD_DOWN); tap(PAD_RIGHT); CHECK(s.aspect == frontend::ASPECT_STRETCH);
		key(40); key(39); CHECK(s.fullscreen);          // the arrow keys do the same
		key(40); key(37); CHECK(!s.smooth);
		key(40); key(39); CHECK(s.vsync);
		key(40); key(37); CHECK(s.volume == 95);
		c.pad.buttons = PAD_LEFT;                       // held: repeats
		for (int i = 0; i < 60; i++) m.frame(now += 0.02);
		CHECK(s.volume < 60 && s.volume > 0);
		c.pad.buttons = 0; m.frame(now += 0.02);
		int volume = s.volume;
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
		c.pad.buttons = PAD_Y; c.pad.lt = 1; c.frame(in); CHECK(!(in.in1 & 0x30));
		c.pad.buttons = 0; c.pad.lt = 0; c.pad.rt = 1; c.frame(in); CHECK(in.in1 & 0x10);
		// the file gives everything back, over other settings too
		std::string path = (dir.empty() ? std::string(".") : dir) + "/controls_test_settings.ini", err;
		CHECK(s.save(path, c));
		settings s2;
		controls c2;
		c2.set("key.p", "star");
		CHECK(s2.load(path, c2));
		CHECK(s2.scale == 4 && s2.aspect == s.aspect && s2.fullscreen && !s2.smooth && s2.vsync && s2.volume == volume);
		c2.set("key.p", "none");
		CHECK(!c2.arcade_stick && c2.bound(controls::DOWN, false).empty() && c2.bound(controls::TRIGGER, true) == "lt");
		c.set("key.p", "none");
		CHECK(c.save() == c2.save());
		remove(path.c_str());
		c.pad = {};
		m.open();
		key(38); key(38); key(13);                      // up from the top: quit, then reset everything
		CHECK(s.scale == 1 && s.volume == 100 && !s.vsync && c.save() == controls().save());
		key(40); CHECK(!key(13) && m.quit);
		CHECK(draw_splash(pic, 1) && pic.w * 3 == pic.h * 4 && !draw_splash(pic, 3.1));
		if (!dir.empty()) write_ppm(dir + "/splash.ppm", pic);
	}
	printf("%s\n", fails ? "FAILED" : "controls ok");
	return fails != 0;
}
