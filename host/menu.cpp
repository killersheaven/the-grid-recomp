#include "menu.h"
#include "frontend.h"
#include "splash_kit.h"
#include "splash_png.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace {

constexpr int W = 1024, H = 800;
constexpr uint32_t GOLD = 0xe6be1e, WHITE = 0xe8e8e8, GREY = 0x9a9a9a, RED = 0xc4141c;

// 5x7 letters, one byte per column, lowest bit at the top; space to underscore
const uint8_t FONT[64][5] = {
	{ 0, 0, 0, 0, 0 }, { 0, 0, 0x5f, 0, 0 }, { 0, 7, 0, 7, 0 }, { 0x14, 0x7f, 0x14, 0x7f, 0x14 },
	{ 0x24, 0x2a, 0x7f, 0x2a, 0x12 }, { 0x23, 0x13, 0x08, 0x64, 0x62 }, { 0x36, 0x49, 0x55, 0x22, 0x50 }, { 0, 5, 3, 0, 0 },
	{ 0, 0x1c, 0x22, 0x41, 0 }, { 0, 0x41, 0x22, 0x1c, 0 }, { 0x14, 0x08, 0x3e, 0x08, 0x14 }, { 8, 8, 0x3e, 8, 8 },
	{ 0, 0x50, 0x30, 0, 0 }, { 8, 8, 8, 8, 8 }, { 0, 0x60, 0x60, 0, 0 }, { 0x20, 0x10, 8, 4, 2 },
	{ 0x3e, 0x51, 0x49, 0x45, 0x3e }, { 0, 0x42, 0x7f, 0x40, 0 }, { 0x42, 0x61, 0x51, 0x49, 0x46 }, { 0x21, 0x41, 0x45, 0x4b, 0x31 },
	{ 0x18, 0x14, 0x12, 0x7f, 0x10 }, { 0x27, 0x45, 0x45, 0x45, 0x39 }, { 0x3c, 0x4a, 0x49, 0x49, 0x30 }, { 1, 0x71, 9, 5, 3 },
	{ 0x36, 0x49, 0x49, 0x49, 0x36 }, { 6, 0x49, 0x49, 0x29, 0x1e }, { 0, 0x36, 0x36, 0, 0 }, { 0, 0x56, 0x36, 0, 0 },
	{ 8, 0x14, 0x22, 0x41, 0 }, { 0x14, 0x14, 0x14, 0x14, 0x14 }, { 0, 0x41, 0x22, 0x14, 8 }, { 2, 1, 0x51, 9, 6 },
	{ 0x32, 0x49, 0x79, 0x41, 0x3e }, { 0x7e, 0x11, 0x11, 0x11, 0x7e }, { 0x7f, 0x49, 0x49, 0x49, 0x36 }, { 0x3e, 0x41, 0x41, 0x41, 0x22 },
	{ 0x7f, 0x41, 0x41, 0x22, 0x1c }, { 0x7f, 0x49, 0x49, 0x49, 0x41 }, { 0x7f, 9, 9, 9, 1 }, { 0x3e, 0x41, 0x49, 0x49, 0x7a },
	{ 0x7f, 8, 8, 8, 0x7f }, { 0, 0x41, 0x7f, 0x41, 0 }, { 0x20, 0x40, 0x41, 0x3f, 1 }, { 0x7f, 8, 0x14, 0x22, 0x41 },
	{ 0x7f, 0x40, 0x40, 0x40, 0x40 }, { 0x7f, 2, 0x0c, 2, 0x7f }, { 0x7f, 4, 8, 0x10, 0x7f }, { 0x3e, 0x41, 0x41, 0x41, 0x3e },
	{ 0x7f, 9, 9, 9, 6 }, { 0x3e, 0x41, 0x51, 0x21, 0x5e }, { 0x7f, 9, 0x19, 0x29, 0x46 }, { 0x46, 0x49, 0x49, 0x49, 0x31 },
	{ 1, 1, 0x7f, 1, 1 }, { 0x3f, 0x40, 0x40, 0x40, 0x3f }, { 0x1f, 0x20, 0x40, 0x20, 0x1f }, { 0x3f, 0x40, 0x38, 0x40, 0x3f },
	{ 0x63, 0x14, 8, 0x14, 0x63 }, { 7, 8, 0x70, 8, 7 }, { 0x61, 0x51, 0x49, 0x45, 0x43 }, { 0, 0x7f, 0x41, 0x41, 0 },
	{ 2, 4, 8, 0x10, 0x20 }, { 0, 0x41, 0x41, 0x7f, 0 }, { 4, 2, 1, 2, 4 }, { 0x40, 0x40, 0x40, 0x40, 0x40 } };

void box(bitmap_rgb32 &p, int x, int y, int w, int h, uint32_t c)
{
	for (int j = std::max(y, 0); j < std::min(y + h, p.h); j++)
		for (int i = std::max(x, 0); i < std::min(x + w, p.w); i++)
			p.pix(j, i) = c;
}

int width(const std::string &s, int d) { return s.empty() ? 0 : int(s.size()) * 6 * d - d; }

void text(bitmap_rgb32 &p, int x, int y, int d, const std::string &s, uint32_t color)
{
	for (char ch : s)
	{
		int c = toupper(uint8_t(ch)) - ' ';
		if (c >= 0 && c < 64)
			for (int i = 0; i < 5; i++)
				for (int j = 0; j < 7; j++)
					if (FONT[c][i] >> j & 1)
						box(p, x + i * d, y + j * d, d, d, color);
		x += 6 * d;
	}
}

std::string number(const char *f, double v)
{
	char b[32];
	snprintf(b, sizeof b, f, v);
	return b;
}

// a round step up or down within limits, so 0.1 steps don't drift
void nudge(float &v, int dir, float step, float lo, float hi)
{
	v = std::clamp(std::round((v + dir * step) / step) * step, lo, hi);
}

const char *const TITLES[] = { "OPTIONS", "STICKS AND MOUSE", "KEYBOARD AND MOUSE BUTTONS", "GAMEPAD BUTTONS" };
const char *const ACTIONS[controls::COUNT] = { "", "MOVE FORWARD", "MOVE BACK", "MOVE LEFT", "MOVE RIGHT", "HALF STICK",
	"FIRE (TRIGGER)", "JUMP (THUMB)", "SUPERMOVE", "START", "COIN", "KEYPAD 0", "KEYPAD 1", "KEYPAD 2", "KEYPAD 3", "KEYPAD 4",
	"KEYPAD 5", "KEYPAD 6", "KEYPAD 7", "KEYPAD 8", "KEYPAD 9", "KEYPAD *", "KEYPAD #", "TEST SWITCH", "SERVICE", "CABINET VOLUME UP",
	"CABINET VOLUME DOWN" };

}

// ---------------------------------------------------------------- settings file

bool settings::load(const std::string &path, controls &ctl)
{
	std::ifstream f(path);
	if (!f)
		return false;
	auto trim = [](const std::string &s) {
		size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
		return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
	};
	std::string line;
	for (int n = 1; std::getline(f, line); n++)
	{
		line = trim(line.substr(0, line.find('#')));
		if (line.empty())
			continue;
		size_t eq = line.find('=');
		std::string k = trim(line.substr(0, eq)), v = eq == std::string::npos ? "" : trim(line.substr(eq + 1));
		char *end = nullptr;
		long i = strtol(v.c_str(), &end, 10);
		bool num = !v.empty() && !*end, ok = true;
		if (k == "scale" && num) scale = int(std::clamp(i, 1L, 4L));
		else if (k == "volume" && num) volume = int(std::clamp(i, 0L, 100L));
		else if (k == "fullscreen" && num) fullscreen = i != 0;
		else if (k == "vsync" && num) vsync = i != 0;
		else if (k == "aspect" && (v == "4:3" || v == "stretch" || v == "square"))
			aspect = v == "4:3" ? frontend::ASPECT_43 : v == "stretch" ? frontend::ASPECT_STRETCH : frontend::ASPECT_SQUARE;
		else if (k == "pacing" && (v == "original" || v == "smooth")) smooth = v == "smooth";
		else ok = ctl.set(k, v);
		if (!ok)
			fprintf(stderr, "%s line %d not understood, skipped: %s\n", path.c_str(), n, line.c_str());
	}
	return true;
}

bool settings::save(const std::string &path, const controls &ctl) const
{
	std::string part = path + ".new";
	{
		std::ofstream f(part);
		f << "# The Grid: settings from the options menu, which writes this file again.\n"
			"# aspect: 4:3, stretch or square; pacing: original or smooth; key and pad names as in host/controls.cpp\n"
			"scale = " << scale << "\naspect = " << (aspect == frontend::ASPECT_43 ? "4:3" : aspect == frontend::ASPECT_STRETCH ? "stretch" : "square")
			<< "\nfullscreen = " << int(fullscreen) << "\npacing = " << (smooth ? "smooth" : "original")
			<< "\nvsync = " << int(vsync) << "\nvolume = " << volume << "\n"
			<< ctl.save();
		f.close();
		if (!f)
		{
			fprintf(stderr, "could not write %s\n", part.c_str());
			return false;
		}
	}
	std::error_code e;
	std::filesystem::rename(part, path, e);     // replaces the old one in one go
	if (e)
		fprintf(stderr, "could not write %s: %s\n", path.c_str(), e.message().c_str());
	return !e;
}

// ---------------------------------------------------------------- splash

// The shared Killers' Heaven splash (the hub's shared/splash-kit, SPEC.md there): splash_png.h
// is its 4:3 picture for this game, splash_kit.h its timing and PNG reader.
bool draw_splash(bitmap_rgb32 &pic, double seconds)
{
	static int w = 0, h = 0;
	static std::vector<uint32_t> px = [] {
		std::vector<uint32_t> v;
		if (uint32_t *p = kh_png_read(splash_png, sizeof splash_png, &w, &h))
		{
			v.assign(p, p + size_t(w) * h);
			free(p);
		}
		return v;
	}();
	int level = kh_splash_level(int(seconds * 1000));
	if (level < 0 || px.empty())
		return false;
	if (pic.w != w || pic.h != h)
		pic.resize(w, h);
	for (size_t i = 0; i < px.size(); i++)
		pic.data[i] = kh_splash_fade(px[i], level);
	return true;
}

// ---------------------------------------------------------------- menu

menu::menu(settings &s, controls &c, bool has_window, bool can_toggle_vsync)
	: m_set(s), m_standard(s), m_ctl(c), m_window(has_window), m_can_toggle_vsync(can_toggle_vsync)
{
	settings d;
	d.smooth = s.smooth;        // the default depends on the screen
	m_standard = d;
}

void menu::open()
{
	m_open = true;
	quit = false;
	m_ctl.menu_wanted = false;
	m_ctl.overlay = false;
	m_ctl.release_all();
	m_ctl.presses.clear();
	m_ctl.grab = true;
	m_last = m_ctl.pad_down();
	m_dir = 0;
	m_main_at = 0;
	go(MAIN);
}

void menu::back()
{
	if (m_page == MAIN)
		m_open = false;
	else
		go(MAIN);
}

void menu::go(page p)
{
	if (m_page == MAIN && p != MAIN)
		m_main_at = m_at;
	m_page = p;
	m_waiting = false;
	m_rows.clear();
	m_at = p == MAIN ? m_main_at : 0;
	auto add = [&](row r) { m_rows.push_back(std::move(r)); };
	auto on_off = [](bool b) { return std::string(b ? "ON" : "OFF"); };
	settings &s = m_set;
	controls &c = m_ctl;
	auto page_row = [&](const char *label, page to, const char *hint) { add({ label, nullptr, nullptr, [this, to] { go(to); }, hint }); };
	if (p == MAIN)
	{
		add({ "BACK TO THE GAME", nullptr, nullptr, [this] { m_open = false; } });
		add({ "INTERNAL RESOLUTION", [&s] { return number("%.0fX  (", s.scale) + number("%.0f", 512 * s.scale) + number("X%.0f)", 400 * s.scale); },
			[&s](int d) { s.scale = std::clamp(s.scale + d, 1, 4); }, nullptr, "FINER 3D. GO LOWER IF THE GAME SLOWS DOWN." });
		add({ "ASPECT", [&s] { return std::string(s.aspect == frontend::ASPECT_43 ? "4:3 WITH BARS" : s.aspect == frontend::ASPECT_STRETCH ? "STRETCH" : "SQUARE PIXELS"); },
			[&s](int d) { s.aspect = (s.aspect + d + 3) % 3; }, nullptr, "4:3 IS THE CABINET'S MONITOR. SQUARE PIXELS: 512X400 AS DRAWN." });
		if (m_window)
			add({ "FULL SCREEN", [&s, on_off] { return on_off(s.fullscreen); }, [&s](int) { s.fullscreen = !s.fullscreen; }, nullptr, "F11 OR ALT + ENTER AT ANY TIME." });
		add({ "FRAME PACING", [&s] { return std::string(s.smooth ? "SMOOTH (114 A SECOND)" : "ORIGINAL (57 A SECOND)"); },
			[&s](int) { s.smooth = !s.smooth; }, nullptr, "THE GAME'S SPEED IS THE SAME. SMOOTH WANTS A 120 HZ SCREEN." });
		if (m_can_toggle_vsync)
			add({ "VSYNC", [&s, on_off] { return on_off(s.vsync); },
				[&s](int) { s.vsync = !s.vsync; }, nullptr, "SYNC PRESENTATION TO YOUR DISPLAY. GAME SPEED STAYS THE SAME." });
		add({ "VOLUME", [&s] { return number("%.0f", s.volume); }, [&s](int d) { s.volume = std::clamp((s.volume + d * 5) / 5 * 5, 0, 100); }, nullptr });
		page_row("STICKS AND MOUSE", STICKS, "DEAD ZONE, CURVE, SPEED AND THE 49-WAY STICK.");
		page_row("GAMEPAD BUTTONS", PAD, "");
		page_row("KEYBOARD AND MOUSE BUTTONS", KEYS, "");
		add({ "RESET EVERYTHING", nullptr, nullptr, [this] { m_set = m_standard; m_ctl.reset_settings(); }, "ALL OPTIONS, STICKS AND BUTTONS BACK TO THE DEFAULTS." });
		add({ "QUIT", nullptr, nullptr, [this] { quit = true; m_open = false; } });
	}
	else if (p == STICKS)
	{
		const char *custom = "ONLY FOR MOVE STICK: CUSTOM.";
		add({ "MOVE STICK", [&c] { return std::string(c.arcade_stick ? "ARCADE 49-WAY" : "CUSTOM"); }, [&c](int) { c.arcade_stick = !c.arcade_stick; }, nullptr,
			"49-WAY: SEVEN EQUAL STEPS PER AXIS. THE GAME WALKS FROM STEP 2, AT ONE SPEED." });
		auto only = [&c](std::string v) { return c.arcade_stick ? "- (" + v + ")" : v; };
		add({ "MOVE DEAD ZONE", [&c, only] { return only(number("%.0f%%", c.stick_deadzone * 100)); }, [&c](int d) { nudge(c.stick_deadzone, d, 0.02f, 0, 0.6f); }, nullptr, custom });
		add({ "MOVE CURVE", [&c, only] { return only(number("%.1f", c.stick_curve)); }, [&c](int d) { nudge(c.stick_curve, d, 0.1f, 0.5f, 4); }, nullptr, custom });
		add({ "MOVE SENSITIVITY", [&c, only] { return only(number("%.0f%%", c.stick_gain * 100)); }, [&c](int d) { nudge(c.stick_gain, d, 0.1f, 0.5f, 3); }, nullptr, custom });
		// one count turns the view 0.015015 radians (ZEUS2.md 50), 57.135 frames a second
		add({ "AIM SPEED", [&c] { return number("%.1f  (", c.pad_aim) + number("%.0f DEG/S)", c.pad_aim * 0.015015 * 57.29578 * 57.135); },
			[&c](int d) { nudge(c.pad_aim, d, 0.5f, 0.5f, 20); }, nullptr, "THE RIGHT STICK PUSHED ALL THE WAY." });
		add({ "AIM DEAD ZONE", [&c] { return number("%.0f%%", c.aim_deadzone * 100); }, [&c](int d) { nudge(c.aim_deadzone, d, 0.02f, 0, 0.6f); }, nullptr });
		add({ "AIM CURVE", [&c] { return number("%.1f", c.aim_curve); }, [&c](int d) { nudge(c.aim_curve, d, 0.1f, 0.5f, 4); }, nullptr, "1 IS STRAIGHT. HIGHER IS FINER NEAR THE MIDDLE." });
		add({ "INVERT UP AND DOWN", [&c, on_off] { return on_off(c.invert_y); }, [&c](int) { c.invert_y = !c.invert_y; }, nullptr, "ONLY WITH FREE LOOK (CODE 373# AT THE FIGHTER SELECT)." });
		add({ "MOUSE SPEED", [&c] { return number("%.2f", c.mouse_aim); }, [&c](int d) { nudge(c.mouse_aim, d, 0.05f, 0.05f, 3); }, nullptr });
		page_row("BACK", MAIN, "");
	}
	else
	{
		bool pad = p == PAD;
		for (int i = 1; i < controls::COUNT; i++)
		{
			auto a = controls::action(i);
			if (pad && a == controls::HALF)
				continue;
			add({ ACTIONS[i], [&c, a, pad] {
				std::string v = c.bound(a, pad);
				if (pad && a == controls::COIN)
					v += v.empty() ? "TAP BACK" : ", TAP BACK";
				return v.empty() ? std::string("-") : v;
			}, nullptr, [this] { m_waiting = true; }, "PRESS TO CHANGE. X OR DELETE CLEARS IT.", a });
		}
		page_row("BACK", MAIN, "");
	}
	m_at = std::min(m_at, int(m_rows.size()) - 1);
}

bool menu::frame(double now)
{
	uint16_t down = m_ctl.pad_down(), hit = uint16_t(down & ~m_last);
	m_last = down;
	std::vector<int> keys;
	std::swap(keys, m_ctl.presses);
	m_ctl.menu_wanted = false;

	if (m_waiting)
	{
		auto a = m_rows[m_at].act;
		if (m_page == KEYS)
		{
			for (int k : keys)
				if (k != 27 && k != 0x70 && k != controls::TAP)
				{
					m_ctl.bind(a, false, k);
					m_waiting = false;
					return true;
				}
			if (!keys.empty() || (hit & (PAD_B | PAD_BACK)))
				m_waiting = false;
		}
		else if (hit & PAD_BACK || !keys.empty())
			m_waiting = false;          // Back stays coin and keypad
		else if (hit)
		{
			m_ctl.bind(a, true, hit & -hit);
			m_waiting = false;
		}
		return true;
	}

	uint16_t dir = down & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT);
	const pad_state &p = m_ctl.pad;
	if (p.connected && !dir && m_page != STICKS)    // there the stick is being tried out
	{
		if (std::max(std::fabs(p.lx), std::fabs(p.ly)) > 0.6f)
			dir = std::fabs(p.lx) > std::fabs(p.ly) ? (p.lx > 0 ? PAD_RIGHT : PAD_LEFT) : (p.ly > 0 ? PAD_UP : PAD_DOWN);
	}
	uint16_t go_dir = 0;
	if (dir != m_dir)
	{
		go_dir = dir;
		m_repeat = now + 0.4;
	}
	else if (dir && now >= m_repeat)
	{
		go_dir = dir;
		m_repeat = now + 0.09;
	}
	m_dir = dir;
	bool ok = hit & (PAD_A | PAD_START), leave = hit & (PAD_B | PAD_BACK), clear = hit & PAD_X;
	int dy = go_dir & PAD_UP ? -1 : go_dir & PAD_DOWN ? 1 : 0, dx = go_dir & PAD_LEFT ? -1 : go_dir & PAD_RIGHT ? 1 : 0;
	for (int k : keys)
		switch (k)
		{
		case 38: dy--; break;
		case 40: dy++; break;
		case 37: dx--; break;
		case 39: dx++; break;
		case 13: case 32: ok = true; break;
		case 27: case 0x70: leave = true; break;
		case 8: case 46: clear = true; break;
		}
	int n = int(m_rows.size());
	m_at = ((m_at + dy) % n + n) % n;
	row &r = m_rows[m_at];
	if (leave)
		back();
	else if (clear && r.act != controls::NONE)
		m_ctl.bind(r.act, m_page == PAD, -1);
	else if (dx && r.change)
		r.change(dx > 0 ? 1 : -1);
	else if (ok && r.press)
	{
		auto press = r.press;       // it may rebuild the rows
		press();
	}
	else if (ok && r.change)
		r.change(1);
	if (!m_open)
	{
		m_ctl.grab = false;
		m_ctl.release_all();
		m_ctl.swallow_held();
	}
	return m_open;
}

void menu::draw(bitmap_rgb32 &pic, const bitmap_rgb32 &behind)
{
	if (pic.w != W || pic.h != H)
		pic.resize(W, H);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			pic.pix(y, x) = behind.w > 0 ? behind.data[size_t(y) * behind.h / H * behind.w + size_t(x) * behind.w / W] >> 3 & 0x1f1f1f : 0;
	text(pic, 60, 46, 5, TITLES[m_page], WHITE);
	box(pic, 60, 92, W - 120, 4, RED);
	constexpr int SHOW = 12, STEP = 46, TOP = 124;
	int n = int(m_rows.size()), first = std::clamp(m_at - SHOW / 2, 0, std::max(0, n - SHOW));
	for (int i = first; i < std::min(n, first + SHOW); i++)
	{
		const row &r = m_rows[i];
		int y = TOP + (i - first) * STEP;
		bool sel = i == m_at;
		if (sel)
			box(pic, 48, y - 11, W - 96, 43, 0x3a3006);
		text(pic, 60, y, 3, r.label, sel ? GOLD : WHITE);
		std::string v = r.value ? r.value() : "";
		if (sel && m_waiting)
			v = m_page == PAD ? "PRESS A BUTTON" : "PRESS A KEY";
		else if (sel && r.change)
			v = "< " + v + " >";
		int room = (W - 120 - width(r.label, 3) - 30) / 18;
		if (int(v.size()) > room)
			v = v.substr(0, std::max(0, room - 2)) + "..";
		text(pic, W - 60 - width(v, 3), y, 3, v, sel ? GOLD : GREY);
	}
	if (first > 0)
		text(pic, W / 2 - 7, TOP - 24, 3, "^", GREY);
	if (first + SHOW < n)
		text(pic, W / 2 - 7, TOP + SHOW * STEP - 8, 3, "V", GREY);
	if (m_page == STICKS)
	{
		// the 49 positions, and where the left stick is now
		int sx, sy, x0 = 60, y0 = TOP + n * STEP + 2, d = 13;
		m_ctl.stick_step(sx, sy);
		for (int j = 0; j < 7; j++)
			for (int i = 0; i < 7; i++)
			{
				bool here = i - 3 == sx && 3 - j == sy, walks = std::max(std::abs(i - 3), std::abs(j - 3)) >= 2;
				box(pic, x0 + i * d, y0 + j * d, d - 2, d - 2, here ? GOLD : walks ? 0x6a6a6a : 0x303030);
			}
		text(pic, x0 + 7 * d + 20, y0 + 20, 2, "THE LEFT STICK NOW. LIGHT SQUARES: THE GAME WALKS.", GREY);
	}
	const char *hint = m_waiting ? (m_page == PAD ? "BACK: LEAVE IT AS IT IS" : "ESC: LEAVE IT AS IT IS") : m_rows[m_at].hint;
	text(pic, 60, H - 74, 2, hint, WHITE);
	text(pic, 60, H - 42, 2, "ARROWS OR D-PAD: CHOOSE AND CHANGE   ENTER OR A: OK   ESC OR B: BACK", GREY);
}
