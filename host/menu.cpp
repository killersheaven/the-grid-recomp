#include "menu.h"
#include "version.h"
#include "frontend.h"
#include "splash_kit.h"
#include "splash_png.h"
#include "menu_font.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace {

constexpr int W = 1280, H = 960;      // the splash's size
constexpr uint32_t GOLD = 0xe6be1e, WHITE = 0xe8e8e8, GREY = 0x9a9a9a, RED = 0xc4141c;

void box(bitmap_rgb32 &p, int x, int y, int w, int h, uint32_t c)
{
	for (int j = std::max(y, 0); j < std::min(y + h, p.h); j++)
		for (int i = std::max(x, 0); i < std::min(x + w, p.w); i++)
			p.pix(j, i) = c;
}

// sizes d: 5 titles, 3 rows, 2 small print. The letters are in menu_font.h; \xa9 is the (c) sign.
int letter(char ch)
{
	int c = uint8_t(ch);
	return c == 0xa9 ? 95 : c >= 32 && c < 127 ? c - 32 : 0;
}

int size_row(int d) { return d >= 5 ? 0 : d == 3 ? 1 : 2; }

int width(const std::string &s, int d)
{
	int w = 0;
	for (char ch : s)
		w += FONT_WIDE[size_row(d)][letter(ch)];
	return w;
}

uint32_t mix(uint32_t under, uint32_t over, uint32_t a)     // a: 0..255
{
	a += a >> 7;
	return (((under & 0xff00ff) * (256 - a) + (over & 0xff00ff) * a) >> 8 & 0xff00ff)
		| (((under & 0x00ff00) * (256 - a) + (over & 0x00ff00) * a) >> 8 & 0x00ff00);
}

std::vector<uint32_t> read_png(const uint8_t *png, size_t n, int &w, int &h)
{
	std::vector<uint32_t> v;
	if (uint32_t *p = kh_png_read(png, n, &w, &h))
	{
		v.assign(p, p + size_t(w) * h);
		free(p);
	}
	return v;
}

// (x, y): the left end of the line and the top of its capitals, near enough
void text(bitmap_rgb32 &p, int x, int y, int d, const std::string &s, uint32_t color)
{
	static int fw = 0, fh = 0;
	static const std::vector<uint32_t> font = read_png(font_png, sizeof font_png, fw, fh);
	if (font.empty())
		return;
	int k = size_row(d), top = 0;
	for (int i = 0; i < k; i++)
		top += FONT_HIGH[i];
	y -= FONT_HIGH[k] / 5;
	for (char ch : s)
	{
		int c = letter(ch), from = FONT_AT[k][c] - 2, wide = FONT_WIDE[k][c] + 4;
		for (int j = std::max(0, -y); j < FONT_HIGH[k] && y + j < p.h; j++)
			for (int i = 0; i < wide; i++)
				if (uint32_t a = font[size_t(top + j) * fw + from + i] & 255; a && x + i - 2 >= 0 && x + i - 2 < p.w)
					p.pix(y + j, x + i - 2) = mix(p.pix(y + j, x + i - 2), color, a);
		x += FONT_WIDE[k][c];
	}
}

void middle(bitmap_rgb32 &p, int y, int d, const std::string &s, uint32_t color) { text(p, (W - width(s, d)) / 2, y, d, s, color); }

const std::vector<uint32_t> &splash_picture(int &w, int &h)
{
	static int sw = 0, sh = 0;
	static const std::vector<uint32_t> px = read_png(splash_png, sizeof splash_png, sw, sh);
	w = sw;
	h = sh;
	return px;
}

// the splash's grey, lighter in the middle (make_splash.py has the same sum)
float grey(int x, int y)
{
	float dx = (x - W / 2.0f) / (W / 2.0f), dy = (y - H / 2.4f) / (H / 1.6f);
	return 150 - 62 * std::min(std::sqrt(dx * dx + dy * dy), 1.0f);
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

const char *const TITLES[] = { "", "OPTIONS", "DIP SWITCHES", "STICKS AND MOUSE", "KEYBOARD AND MOUSE BUTTONS", "GAMEPAD BUTTONS", "CONTROLS", "CREDITS", "RESET GAME", "CODES" };
const char *const ACTIONS[controls::COUNT] = { "", "MOVE FORWARD", "MOVE BACK", "MOVE LEFT", "MOVE RIGHT", "HALF STICK",
	"FIRE (TRIGGER)", "JUMP (THUMB)", "SUPERMOVE", "START", "COIN", "KEYPAD 0", "KEYPAD 1", "KEYPAD 2", "KEYPAD 3", "KEYPAD 4",
	"KEYPAD 5", "KEYPAD 6", "KEYPAD 7", "KEYPAD 8", "KEYPAD 9", "KEYPAD *", "KEYPAD #", "TEST SWITCH", "SERVICE", "CABINET VOLUME UP",
	"CABINET VOLUME DOWN" };

}

void menu_text(bitmap_rgb32 &p, int x, int y, int d, const std::string &s, uint32_t color) { text(p, x, y, d, s, color); }
int menu_text_width(const std::string &s, int d) { return width(s, d); }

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
		else if (k == "sound_enabled" && num) sound_enabled = i != 0;
		else if (k == "volume" && num) volume = int(std::clamp(i, 0L, long(VOLUME_MAX)));
		else if (k == "game_text" && (v == "sharp" || v == "original")) game_text = v == "sharp";
		else if (k == "lighting" && num) lighting = i != 0;
		else if (k == "blood" && num) blood = int(std::clamp(i, 0L, 2L));
		else if (k == "rom_check" && num) rom_check = i != 0;
		else if (k == "free_play" && num) free_play = i != 0;
		else if (k == "difficulty" && num) difficulty = int(std::clamp(i, 1L, 5L));
		else if (k == "solo_clock" && (v == "arcade" || v == "slower" || v == "real")) solo_clock = v == "slower" ? 1 : v == "real" ? 2 : 0;
		else if (k == "codes") codes = codes::read(v);
		else if (k == "arcade_wanted" && num) arcade_wanted = i != 0;
		else if (k == "volume_saved" && num) volume_raised = i != 0;
		else if (k == "volume_raised" && num) volume_tried = i != 0;
		else if (k == "dips" && v.size() == 4 && v.find_first_not_of("0123456789abcdef") == std::string::npos) dips = uint16_t(strtoul(v.c_str(), nullptr, 16));
		else if (k == "title_text") { /* Legacy setting is obsolete; the earned credit stays enabled. */ }
		else if (k == "fullscreen" && num) fullscreen = i != 0;
		else if (k == "aspect" && (v == "4:3" || v == "stretch" || v == "square"))
			aspect = v == "4:3" ? frontend::ASPECT_43 : v == "stretch" ? frontend::ASPECT_STRETCH : frontend::ASPECT_SQUARE;
		else if (k == "pacing" && (v == "original" || v == "smooth")) smooth = v == "smooth";
		else if (k == "run_at_60" && num) sixty = i != 0;
		else ok = ctl.set(k, v);
		if (!ok)
			fprintf(stderr, "%s line %d not understood, skipped: %s\n", path.c_str(), n, line.c_str());
	}
	return true;
}

static std::string hex4(unsigned v)
{
	char s[8];
	snprintf(s, sizeof s, "%04x", v & 0xffff);
	return s;
}

bool settings::save(const std::string &path, const controls &ctl) const
{
	std::string part = path + ".new";
	{
		std::ofstream f(part);
		f << "# The Grid: settings from the options menu, which writes this file again.\n"
			"# aspect: 4:3, stretch or square; pacing: original or smooth; key and pad names as in host/controls.cpp\n"
			"scale = " << scale << "\naspect = " << (aspect == frontend::ASPECT_43 ? "4:3" : aspect == frontend::ASPECT_STRETCH ? "stretch" : "square")
			<< "\nfullscreen = " << int(fullscreen) << "\npacing = " << (smooth ? "smooth" : "original") << "\nvolume = " << volume << "\nsound_enabled = " << int(sound_enabled)
			<< "\ndips = " << hex4(dips) << "\nvolume_saved = " << int(volume_raised)
			<< "\nblood = " << blood << "\nfree_play = " << int(free_play) << "\ndifficulty = " << difficulty
			<< "\nsolo_clock = " << (solo_clock == 1 ? "slower" : solo_clock == 2 ? "real" : "arcade") << "\ncodes = " << codes::write(codes)
			<< "\narcade_wanted = " << int(arcade_wanted)
			<< "\nrun_at_60 = " << int(sixty)
			<< "\nrom_check = " << int(rom_check)
			<< "\nlighting = " << int(lighting)
			<< "\ngame_text = " << (game_text ? "sharp" : "original")
			<< "\n"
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
	int w, h;
	const std::vector<uint32_t> &px = splash_picture(w, h);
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

menu::menu(settings &s, controls &c, bool has_window) : m_set(s), m_standard(s), m_ctl(c), m_window(has_window)
{
	settings d;
	d.smooth = s.smooth;        // the default depends on the screen
	m_standard = d;
}

void menu::open(bool front)
{
	m_open = true;
	m_front = front;
	quit = clicked = test_wanted = reset_wanted = false;
	m_ctl.menu_wanted = false;
	m_ctl.overlay = false;
	m_ctl.release_all();
	m_ctl.presses.clear();
	m_ctl.pointer = {};
	m_ctl.grab = true;
	m_last = m_ctl.pad_down();
	m_dir = 0;
	std::fill(std::begin(m_was), std::end(m_was), 0);
	go(front ? FRONT : MAIN);
}

void menu::back()
{
	if (m_page == FRONT)
		m_at = int(m_rows.size()) - 1;      // to Quit: it takes one more press to leave
	else if (m_page == MAIN && !m_front)
		m_open = false;
	else
		go(m_up, m_was[m_up]);
}

int menu::shown() const { return m_page == CARD || m_page == CREDITS || m_page == RESET ? 3 : m_page == FRONT ? 6 : 13; }

void menu::place(int i, int &y, int &h) const
{
	int n = int(m_rows.size());
	h = m_page == FRONT ? 60 : 50;
	y = m_page == FRONT ? 500 + i * 64 : m_page == CARD || m_page == CREDITS || m_page == RESET ? H - 84 - (n - i) * 50 : 136 + (i - m_first) * 52;
}

// switches 2 to 6, as the manual names them
static constexpr struct { uint16_t bits; const char *name; } COINAGE[] = {
	{ 0x3e, "USA 1" }, { 0x38, "USA 2" }, { 0x3c, "USA 10" }, { 0x3a, "USA 14" }, { 0x36, "USA DC1" }, { 0x30, "USA DC2" }, { 0x32, "USA DC4" }, { 0x34, "USA DC5" },
	{ 0x2e, "FRENCH ECA1" }, { 0x2c, "FRENCH ECA2" }, { 0x2a, "FRENCH ECA3" }, { 0x28, "FRENCH ECA4" }, { 0x26, "FRENCH ECA5" }, { 0x24, "FRENCH ECA6" }, { 0x22, "FRENCH ECA7" }, { 0x20, "FRENCH ECA8" },
	{ 0x1e, "GERMAN 1" }, { 0x1c, "GERMAN 2" }, { 0x1a, "GERMAN 3" }, { 0x18, "GERMAN 4" }, { 0x16, "GERMAN 5" }, { 0x14, "GERMAN ECA1" }, { 0x12, "GERMAN ECA2" }, { 0x10, "GERMAN ECA3" },
	{ 0x0e, "UK 1 ECA" }, { 0x0c, "UK 2 ECA" }, { 0x0a, "UK 3 ECA" }, { 0x08, "UK 4" }, { 0x06, "UK 5" }, { 0x04, "UK 6 ECA" }, { 0x02, "UK 7 ECA" }, { 0x00, "FREE PLAY" } };

static std::string coinage(uint16_t dips)
{
	for (auto &c : COINAGE)
		if (c.bits == (dips & 0x3e))
			return c.name;
	return "?";
}

void menu::go(page p, int at)
{
	if (!m_rows.empty())
		m_was[m_page] = m_at;
	if (p == MAIN || p == CARD || p == CREDITS)
		m_up = FRONT;
	else if (m_page == MAIN || m_page == CARD)
		m_up = m_page;
	m_page = p;
	m_first = 0;
	m_waiting = false;
	m_rows.clear();
	m_at = at;
	auto add = [&](row r) { m_rows.push_back(std::move(r)); };
	auto on_off = [](bool b) { return std::string(b ? "ON" : "OFF"); };
	settings &s = m_set;
	controls &c = m_ctl;
	auto page_row = [&](const char *label, page to, const char *hint) { add({ label, nullptr, nullptr, [this, to] { go(to); }, hint }); };
	if (p == FRONT)
	{
		add({ "START GAME", nullptr, nullptr, [this] { m_open = false; } });
		page_row("OPTIONS", MAIN, "");
		page_row("CONTROLS", CARD, "");
		page_row("CREDITS", CREDITS, "");
		add({ "QUIT", nullptr, nullptr, [this] { quit = true; m_open = false; } });
	}
	else if (p == CARD)
	{
		page_row("CHANGE KEYBOARD AND MOUSE BUTTONS", KEYS, "");
		page_row("CHANGE GAMEPAD BUTTONS", PAD, "");
		add({ "BACK", nullptr, nullptr, [this] { back(); } });
	}
	else if (p == CREDITS)
		add({ "BACK", nullptr, nullptr, [this] { back(); } });
	else if (p == RESET)
	{
		add({ "NO, KEEP MY GAME", nullptr, nullptr, [this] { back(); } });
		add({ "YES, RESET THE GAME", nullptr, nullptr, [this] { reset_wanted = true; m_open = false; }, "THIS CAN'T BE UNDONE." });
	}
	else if (p == MAIN)
	{
		add({ m_front ? "BACK" : "BACK TO THE GAME", nullptr, nullptr, [this] { back(); } });
		add({ "FREE PLAY", [&s, on_off] { return on_off(s.free_play); }, [&s](int) { s.free_play = !s.free_play; }, nullptr,
			"PLAY WITHOUT COINS. THE ARCADE GAME'S OWN SETTING." });
		add({ "BLOOD", [&s] { return std::string(s.blood_shown() == 0 ? "NONE" : s.blood == 1 ? "NORMAL" : "MAX"); }, [&s](int d) {
			s.blood = (s.blood_shown() + (d < 0 ? 2 : 1)) % 3;
			if (s.blood)
				s.dips |= 0x0100;           // the switch would hide it
		}, nullptr, "THE ARCADE GAME'S OWN BLOOD LEVEL." });
		add({ "GAME DIFFICULTY", [&s] {
			static const char *const NAMES[] = { "1 (VERY EASY)", "2 (EASY)", "3 (MEDIUM)", "4 (HARD)", "5 (VERY HARD)" };
			return std::string(NAMES[s.difficulty - 1]);
		}, [&s](int d) { s.difficulty = std::clamp(s.difficulty + d, 1, 5); }, nullptr, "THE ARCADE GAME'S OWN SETTING: HOW MANY KNOCKOUTS WIN A LEVEL. FROM THE NEXT LEVEL." });
		add({ "SOLO CLOCK", [&s] { return std::string(s.solo_clock == 1 ? "SLOWER" : s.solo_clock == 2 ? "REAL SECONDS" : "ARCADE"); },
			[&s](int d) { s.solo_clock = std::clamp(s.solo_clock + d, 0, 2); }, nullptr,
			"2:00 LASTS 73 SECONDS ON THE ARCADE CLOCK, 97 ON SLOWER, 120 ON REAL SECONDS." });
		page_row("CODES", CODES, "KEYPAD CODES TYPED FOR YOU AT THE FIGHTER SELECT.");
		add({ "INTERNAL RESOLUTION", [&s] { return number("%.0fX  (", s.scale) + number("%.0f", 512 * s.scale) + number("X%.0f)", 400 * s.scale); },
			[&s](int d) { s.scale = std::clamp(s.scale + d, 1, 4); }, nullptr, "FINER 3D. GO LOWER IF THE GAME SLOWS DOWN." });
		add({ "LIGHTING (TEST)", [&s, on_off] { return on_off(s.lighting); }, [&s](int) { s.lighting = !s.lighting; }, nullptr,
			"LIGHT AND SHADE ON THE 3D MODELS. NOT YET CHECKED AGAINST A REAL CABINET." });
		add({ "ASPECT", [&s] { return std::string(s.aspect == frontend::ASPECT_43 ? "4:3 WITH BARS" : s.aspect == frontend::ASPECT_STRETCH ? "STRETCH" : "SQUARE PIXELS"); },
			[&s](int d) { s.aspect = (s.aspect + d + 3) % 3; }, nullptr, "4:3 IS THE CABINET'S MONITOR. SQUARE PIXELS: 512X400 AS DRAWN." });
		if (m_window)
			add({ "FULL SCREEN", [&s, on_off] { return on_off(s.fullscreen); }, [&s](int) { s.fullscreen = !s.fullscreen; }, nullptr, "F11 OR ALT + ENTER AT ANY TIME." });
		add({ "FRAME PACING", [&s] { return std::string(s.smooth ? "SMOOTH" : "ORIGINAL") + (s.sixty ? s.smooth ? " (120 A SECOND)" : " (60 A SECOND)" : s.smooth ? " (114 A SECOND)" : " (57 A SECOND)"); },
			[&s](int) { s.smooth = !s.smooth; }, nullptr, "THE GAME'S SPEED IS THE SAME. SMOOTH WANTS A 120 HZ SCREEN." });
		add({ "RUN AT 60 HZ", [&s, on_off] { return on_off(s.sixty); }, [&s](int) { s.sixty = !s.sixty; }, nullptr,
			"ON: EVEN MOTION ON A 60 HZ SCREEN, BUT GAME, TIMERS AND MUSIC ARE 5% FAST. OFF: THE CABINET'S 57.1." });
		add({ "SOUND", [&s, on_off] { return on_off(s.sound_enabled); }, [&s](int) { s.sound_enabled = !s.sound_enabled; }, nullptr,
			"MUTE OR RESTORE AUDIO WITHOUT CHANGING THE VOLUME." });
		add({ "VOLUME", [&s] { return number("%.0f", s.volume); }, [&s](int d) { s.volume = std::clamp((s.volume + d * 5) / 5 * 5, 0, settings::VOLUME_MAX); }, nullptr,
			"100 IS THE ARCADE SOUND. HIGHER IS LOUDER" });
		if (frontend::has_touch)
			add({ "TOUCH CONTROLS", [&c] { return std::string(c.fingers.mode == touch::AUTO ? "AUTO" : c.fingers.mode == touch::ON ? "ALWAYS" : "OFF"); },
				[&c](int d) { c.fingers.mode = (c.fingers.mode + d + 3) % 3; }, nullptr, "AUTO: HIDDEN WHILE A GAMEPAD IS USED. TOUCH THE SCREEN TO BRING THEM BACK." });
		if (frontend::has_touch)
			add({ "TOUCH LAYOUT", nullptr, nullptr, [this] { m_ctl.fingers.edit(true); m_editing = true; }, "MOVE AND RESIZE THE ON-SCREEN BUTTONS, AND SET HOW CLEAR THEY ARE." });
		add({ "ROM CHECK AT START", [&s, on_off] { return on_off(s.rom_check); }, [&s](int) { s.rom_check = !s.rom_check; }, nullptr,
			"ON: THE ARCADE BOARD TESTS ITS CHIPS FIRST, AS THE CABINET DOES. FROM THE NEXT START." });
		page_row("DIP SWITCHES", DIPS, "THE ARCADE GAME'S OWN SETTINGS: VOLUME, COINS, DIFFICULTY AND MORE.");
		page_row("STICKS AND MOUSE", STICKS, "DEAD ZONE, CURVE, SPEED AND THE 49-WAY STICK.");
		page_row("GAMEPAD BUTTONS", PAD, "");
		page_row("KEYBOARD AND MOUSE BUTTONS", KEYS, "");
		add({ "GAME LETTERS", [&s] { return std::string(s.game_text ? "REDRAWN, SHARP" : "ORIGINAL"); },
			[&s](int) { s.game_text = !s.game_text; }, nullptr, "ORIGINAL: THE GAME'S OWN LETTERS, UNCHANGED." });
		page_row("RESET GAME", RESET, "CLEARS THE ARCADE GAME'S SAVE. YOUR OPTIONS AND CONTROLS STAY. ASKS FIRST.");
		add({ "RESET ALL OPTIONS", nullptr, nullptr, [this] { bool raised = m_set.volume_raised; m_set = m_standard; m_set.volume_raised = raised; m_ctl.reset_settings(); }, "ALL OPTIONS, STICKS AND BUTTONS BACK TO THE DEFAULTS." });
		if (!m_front)
			add({ "QUIT", nullptr, nullptr, [this] { quit = true; m_open = false; } });
	}
	else if (p == CODES)
	{
		for (const code_group &g : codes::GROUPS)
			add({ g.label, [&s, &g] { int i = codes::picked(g, s.codes); return std::string(i < 0 ? "OFF" : g.items[i].name); },
				[this, &s, &g](int d) { m_full = codes::change(g, s.codes, d) ? -1 : m_at; }, nullptr, g.hint });
		add({ "ALL OFF", nullptr, nullptr, [this, &s] { s.codes.clear(); m_full = -1; } });
		add({ "BACK", nullptr, nullptr, [this] { back(); } });
	}
	else if (p == DIPS)
	{
		// the test switch behind the coin door, and DS1 on the board (MAME's list, from the manual)
		add({ "ARCADE TEST MENU", nullptr, nullptr, [this] { test_wanted = true; m_open = false; },
			"STICK: CHOOSE. TRIGGER: OPEN. THE LOUDNESS IS UNDER VOLUME ADJUSTMENT." });
		add({ "BLOOD SWITCH", [&s, on_off] { return on_off(s.dips & 0x0100); }, [&s](int) { s.dips ^= 0x0100; }, nullptr, "SWITCH 9 ON THE BOARD. OFF: NO BLOOD, WHATEVER THE BLOOD LEVEL IS." });
		add({ "COINS SET BY", [&s] { return std::string(s.dips & 1 ? "THE SWITCHES HERE" : "THE ARCADE TEST MENU"); }, [&s](int) { s.dips ^= 1; }, nullptr, "SWITCH 1 ON THE BOARD." });
		add({ "COINS AND CREDITS", [&s] { return coinage(s.dips); }, [&s](int d) {
			int at = 0, n = int(std::size(COINAGE));
			while (at < n - 1 && COINAGE[at].bits != (s.dips & 0x3e))
				at++;
			s.dips = uint16_t((s.dips & ~0x3e) | COINAGE[(at + d + n) % n].bits);
		}, nullptr, "SWITCHES 2 TO 6. ONLY WHEN COINS ARE SET BY THE SWITCHES." });
		add({ "BACK", nullptr, nullptr, [this] { back(); } });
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
		if (frontend::has_touch)
			add({ "TOUCH AIM SPEED", [&c] { return number("%.0f", c.fingers.speed); }, [&c](int d) { nudge(c.fingers.speed, d, 10, 20, 500); }, nullptr, "HOW FAR A DRAG ON THE SCREEN TURNS." });
		add({ "BACK", nullptr, nullptr, [this] { back(); } });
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
		add({ "BACK", nullptr, nullptr, [this] { back(); } });
	}
	m_at = std::min(m_at, int(m_rows.size()) - 1);
}

bool menu::frame(double now)
{
	uint16_t down = m_ctl.pad_down(), hit = uint16_t(down & ~m_last);
	m_last = down;
	std::vector<int> keys;
	std::swap(keys, m_ctl.presses);
	auto mouse = m_ctl.pointer;
	m_ctl.pointer.moved = m_ctl.pointer.click = false;
	m_ctl.pointer.wheel = 0;
	m_ctl.menu_wanted = false;

	if (m_editing)      // the fingers do the work, and their taps aren't for the rows below
	{
		if (hit & (PAD_B | PAD_BACK | PAD_START) || std::any_of(keys.begin(), keys.end(), [](int k) { return k == 27 || k == 0x70; }))
			m_ctl.fingers.edit(false);
		m_editing = m_ctl.fingers.editing();
		return true;
	}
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
		case 27: case 0x70: case 2: leave = true; break;    // the right mouse button too
		case 8: case 46: clear = true; break;
		}
	int n = int(m_rows.size());
	m_at = ((m_at + dy) % n + n) % n;
	int show = std::min(shown(), n);
	m_first = std::clamp(m_first, std::max(0, m_at - show + 1), m_at);
	if (mouse.wheel)
	{
		m_first = std::clamp(m_first - mouse.wheel * 2, 0, n - show);
		m_at = std::clamp(m_at, m_first, m_first + show - 1);
	}
	if (mouse.moved)
	{
		bool on = false;
		int x = int(mouse.x * W), y = int(mouse.y * H), top, high;
		for (int i = m_first; i < m_first + show && !on; i++)
		{
			place(i, top, high);
			if (x >= 0 && x < W && y >= top && y < top + high)
			{
				m_at = i;
				on = true;
			}
		}
		place(m_first + show - 1, top, high);
		if (mouse.click && on)
		{
			// a value: its left half goes down, its right half up
			const row &r = m_rows[m_at];
			if (r.change)
				dx = x < W - 60 - width("< " + r.value() + " >", 3) / 2 ? -1 : 1;
			else
				ok = true;
		}
		else if (mouse.click && y >= top + high && y < top + high + 34 && m_first + show < n)
			m_at = m_first = std::min(m_first + show - 1, n - show);       // the V under a long list
		else if (mouse.click && y >= 100 && y < 136 && m_first > 0)
			m_at = m_first = std::max(m_first - show + 1, 0);              // and the ^ over it
	}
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
		clicked = !m_open && mouse.click;
	}
	else if (ok && r.change)
		r.change(1);
	n = int(m_rows.size());
	m_first = std::clamp(m_first, std::max(0, m_at - std::min(shown(), n) + 1), m_at);
	if (!m_open)
	{
		m_ctl.grab = false;
		m_ctl.release_all();
		m_ctl.swallow_held();
	}
	return m_open;
}

// The front page is the splash with the lower half cleared: its logo and title, moved up
// (the grey is worked out again, so no edge shows), and the rows under them.
void menu::draw_front(bitmap_rgb32 &pic) const
{
	constexpr int UP = 190, FROM = 280, TO = 600;       // the splash's logo, title and our credit line
	int w, h;
	const std::vector<uint32_t> &px = splash_picture(w, h);
	static std::vector<uint32_t> back;
	if (back.empty())
	{
		back.resize(size_t(W) * H);
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++)
			{
				int g = int(grey(x, y)), from = y + UP;
				uint32_t c = uint32_t(g << 16 | g << 8 | std::min(g + 3, 255));
				if (from >= FROM && from < TO && w == W && h == H
					&& (std::abs(int(px[size_t(from) * W + x] >> 16 & 255) - int(grey(x, from))) > 2
						|| std::abs(int(px[size_t(from) * W + x] >> 8 & 255) - int(grey(x, from))) > 2))
				{
					float k = grey(x, y) / grey(x, from);
					uint32_t s = px[size_t(from) * W + x];
					c = 0;
					for (int b : { 16, 8, 0 })
						c |= uint32_t(std::min(255.0f, (s >> b & 255) * k + 0.5f)) << b;
				}
				back[size_t(y) * W + x] = c;
			}
	}
	std::copy(back.begin(), back.end(), pic.data.begin());
	for (int i = 0; i < int(m_rows.size()); i++)
	{
		int y, high;
		place(i, y, high);
		if (i == m_at)
		{
			box(pic, 400, y, 480, high, 0x161618);
			box(pic, 400, y, 8, high, RED);
		}
		middle(pic, y + 18, 5, m_rows[i].label, i == m_at ? WHITE : 0x161618);
	}
	middle(pic, H - 100, 2, "The Grid " GRID_VERSION "  \xa9 2000 Midway Games Inc.", 0x202024);
	middle(pic, H - 72, 2, "A free fan project, not affiliated with or endorsed by the rights holders.", 0x202024);
	middle(pic, H - 44, 2, "Requires your own copy of the game.", 0x202024);
}

void menu::draw_card(bitmap_rgb32 &pic) const
{
	struct line { const char *what; controls::action a, b; const char *key, *pad; };
	using c = controls;
	static const line LINES[] = {
		{ "MOVE", c::NONE, c::NONE, nullptr, "left stick" }, { "AIM", c::NONE, c::NONE, "mouse", "right stick" },
		{ "FIRE", c::TRIGGER, c::NONE, nullptr, nullptr }, { "JUMP", c::THUMB, c::NONE, nullptr, nullptr },
		{ "SUPERMOVE", c::SUPERMOVE, c::NONE, nullptr, nullptr }, { "HALF SPEED", c::HALF, c::NONE, nullptr, "stick part of the way" },
		{ "START", c::START, c::NONE, nullptr, nullptr }, { "COIN", c::COIN, c::NONE, nullptr, nullptr },
		{ "CABINET KEYPAD", c::K0, c::K9, nullptr, "hold back" }, { "OPTIONS MENU", c::NONE, c::NONE, "esc, f1", "start + back" },
		{ "FULL SCREEN", c::NONE, c::NONE, "f11, alt + enter", "-" } };
	text(pic, 420, 140, 2, "KEYBOARD AND MOUSE", GOLD);
	text(pic, 860, 140, 2, "GAMEPAD", GOLD);
	auto first = [this](c::action a) {
		std::string s = m_ctl.bound(a, false);
		return s.empty() ? std::string("-") : s.substr(0, s.find(','));
	};
	int y = 184;
	for (const line &l : LINES)
	{
		std::string key = l.key ? l.key : "", gp = l.pad ? l.pad : "";
		if (l.a == c::NONE && !l.key)
			for (auto a : { c::UP, c::LEFT, c::DOWN, c::RIGHT })
			{
				key += (key.empty() ? "" : "  ") + first(a);
			}
		else if (l.b != c::NONE)
			key = first(l.a) + " to " + first(l.b);
		else if (key.empty())
			key = m_ctl.bound(l.a, false);
		if (gp.empty())
			gp = m_ctl.bound(l.a, true) + (l.a == c::COIN ? (m_ctl.bound(l.a, true).empty() ? "tap back" : ", tap back") : "");
		for (std::string *s : { &key, &gp })
		{
			if (s->empty())
				*s = "-";
			for (char &ch : *s)
				ch = char(toupper(uint8_t(ch)));
		}
		text(pic, 60, y, 3, l.what, WHITE);
		text(pic, 420, y, 3, key, GREY);
		text(pic, 860, y, 3, gp, GREY);
		y += 46;
	}
	if (frontend::has_touch)
		text(pic, 60, y - 6, 2, "Touch: move with the left thumb, drag on the right to aim, also from a held button.", GREY);
	text(pic, 60, y + (frontend::has_touch ? 17 : 6), 2, "Aiming up and down needs the cabinet's free look code: 373# on the keypad at the fighter select.", GREY);
}

// Midway's team as the game's own credits list it (its script at 0x3781B), then ours
void menu::draw_credits(bitmap_rgb32 &pic) const
{
	static const char *const LINES[][2] = {
		{ "Design and Software", "Ed Boon, Mike Boon, Alan Villani, Nigel Casey" },
		{ "Design and Game Engine", "Todd Allen" },
		{ "Design, Graphics and Animation", "Mike Taran, John Vogel, Steve Beran, Tony Goskie" },
		{ "Music and Sound", "Dan Forden" },
		{ "Game Testers / Analysts", "Paulo Garcia, Brian Lebaron, Eddie Ferrier" },
		{ "Cabinet Art", "Taaron Silverstein" },
		{ "The Voice of the Host", "Herman Sanchez" } };
	text(pic, 60, 140, 3, "THE GRID " GRID_VERSION "  \xa9 2000 MIDWAY GAMES INC.", GOLD);
	int y = 188;
	for (auto &l : LINES)
	{
		text(pic, 60, y, 2, l[0], GREY);
		text(pic, 440, y, 2, l[1], WHITE);
		y += 36;
	}
	text(pic, 60, y, 2, "The Grid Design Team, as the game lists it. Its own credits name everyone else at Midway.", GREY);
	y += 72;
	// one line each: what somebody did, and their name
	static const char *const OURS[][2] = {
		{ "With code from MAME", "Aaron Giles and the MAME team (BSD-3-Clause)" },
		{ "Menu letters", "DejaVu Sans" } };
	text(pic, 60, y, 3, "RECOMPILED BY KILLERS' HEAVEN, 2026", GOLD);
	y += 48;
	for (auto &l : OURS)
	{
		text(pic, 60, y, 2, l[0], GREY);
		text(pic, 440, y, 2, l[1], WHITE);
		y += 36;
	}
	text(pic, 60, y + 14, 2, "A free fan project, not affiliated with or endorsed by Midway, Warner Bros. or any rights holder.", GREY);
}

void menu::draw_reset(bitmap_rgb32 &pic) const
{
	static const char *const LINES[] = {
		"The arcade game starts over as new. This clears:", "",
		"    - high scores and saved players", "    - everything set in the arcade test menu", "    - the game you are playing now", "",
		"These stay as they are:", "",
		"    - all options here, Free Play and Blood too", "    - your controls and touch layout", "    - your ROM files" };
	int y = 160;
	for (const char *l : LINES)
	{
		text(pic, 60, y, 3, l, WHITE);
		y += *l ? 46 : 20;
	}
}

void menu::draw(bitmap_rgb32 &pic, const bitmap_rgb32 &behind)
{
	if (pic.w != W || pic.h != H)
		pic.resize(W, H);
	if (m_page == FRONT)
	{
		draw_front(pic);
		return;
	}
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			if (behind.w > 0)
				pic.pix(y, x) = behind.data[size_t(y) * behind.h / H * behind.w + size_t(x) * behind.w / W] >> 3 & 0x1f1f1f;
			else
				pic.pix(y, x) = uint32_t(grey(x, y) / 5) * 0x010101;
	if (m_editing)
		return;
	text(pic, 60, 54, 5, TITLES[m_page], WHITE);
	text(pic, W - 60 - width(GRID_VERSION, 3), 66, 3, GRID_VERSION, GREY);
	box(pic, 60, 106, W - 120, 4, RED);
	if (m_page == CARD)
		draw_card(pic);
	else if (m_page == CREDITS)
		draw_credits(pic);
	else if (m_page == RESET)
		draw_reset(pic);
	int n = int(m_rows.size()), show = std::min(shown(), n), y = 0, high = 0;
	for (int i = m_first; i < m_first + show; i++)
	{
		const row &r = m_rows[i];
		place(i, y, high);
		bool sel = i == m_at;
		if (sel)
		{
			box(pic, 48, y, W - 96, high, 0x3a3006);
			box(pic, 48, y, 4, high, RED);
		}
		text(pic, 64, y + 17, 3, r.label, sel ? GOLD : WHITE);
		std::string v = r.value ? r.value() : "";
		for (char &ch : v)
			ch = char(toupper(uint8_t(ch)));
		if (sel && m_waiting)
			v = m_page == PAD ? "PRESS A BUTTON" : "PRESS A KEY OR MOUSE BUTTON";
		else if (sel && r.change)
			v = "< " + v + " >";
		int room = W - 124 - width(r.label, 3) - 30;
		if (width(v, 3) > room)
		{
			while (!v.empty() && width(v + "..", 3) > room)
				v.pop_back();
			v += "..";
		}
		text(pic, W - 60 - width(v, 3), y + 17, 3, v, sel ? GOLD : GREY);
	}
	if (m_first > 0)
		text(pic, W / 2 - 7, 118, 3, "^", GREY);
	if (m_first + show < n)
		text(pic, W / 2 - 7, y + high + 8, 2, "V", GREY);
	if (m_page == STICKS)
	{
		// the 49 positions, and where the left stick is now
		int sx, sy, x0 = 60, y0 = y + high + 10, d = 15;
		m_ctl.stick_step(sx, sy);
		for (int j = 0; j < 7; j++)
			for (int i = 0; i < 7; i++)
			{
				bool here = i - 3 == sx && 3 - j == sy, walks = std::max(std::abs(i - 3), std::abs(j - 3)) >= 2;
				box(pic, x0 + i * d, y0 + j * d, d - 2, d - 2, here ? GOLD : walks ? 0x6a6a6a : 0x303030);
			}
		text(pic, x0 + 7 * d + 20, y0 + 42, 2, "The left stick now. Light squares: the game walks.", GREY);
	}
	if (m_page == CODES)
	{
		std::string used = "TYPED AT THE FIGHTER SELECT: " + std::to_string(codes::typed(m_set.codes).size()) + " OF 5. PICK YOUR FIGHTER AFTER THE LAST ONE.";
		text(pic, W - 60 - width(used, 2), H - 110, 2, used, GREY);
	}
	const char *hint = m_page == CODES && m_full == m_at ? "NO ROOM: THE GAME TAKES FIVE CODES AT MOST. TURN ANOTHER ONE OFF FIRST." : m_waiting ? (m_page == PAD ? "BACK: LEAVE IT AS IT IS" : "ESC: LEAVE IT AS IT IS") : m_rows[m_at].hint;
	text(pic, 60, H - 76, 2, hint, WHITE);
	text(pic, 60, H - 42, 2, "ARROWS, D-PAD OR MOUSE: CHOOSE AND CHANGE     ENTER OR A: OK     ESC OR B: BACK", GREY);
}
