#include "controls.h"
#include "board.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace {

const char *const NAMES[controls::COUNT] = { "none", "up", "down", "left", "right", "half", "trigger", "thumb",
	"supermove", "start", "coin", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "star", "hash", "test",
	"service", "volup", "voldown" };

const controls::action OVERLAY[12] = { controls::K1, controls::K2, controls::K3, controls::K4, controls::K5,
	controls::K6, controls::K7, controls::K8, controls::K9, controls::KSTAR, controls::K0, controls::KHASH };

// keypad port bits (midzeus.cpp KEYPAD), in K0..KHASH order
const uint16_t KEYPAD[12] = { 0x080, 0x001, 0x010, 0x100, 0x002, 0x020, 0x200, 0x004, 0x040, 0x400, 0x008, 0x800 };

const std::map<std::string, uint16_t> PAD_NAMES = { { "up", PAD_UP }, { "down", PAD_DOWN }, { "left", PAD_LEFT },
	{ "right", PAD_RIGHT }, { "start", PAD_START }, { "ls", PAD_LS }, { "rs", PAD_RS }, { "lb", PAD_LB },
	{ "rb", PAD_RB }, { "lt", PAD_LT }, { "rt", PAD_RT }, { "a", PAD_A }, { "b", PAD_B }, { "x", PAD_X }, { "y", PAD_Y } };

const std::map<std::string, int> KEY_NAMES = { { "mouse1", 1 }, { "mouse2", 2 }, { "mouse3", 4 }, { "enter", 13 },
	{ "shift", 16 }, { "ctrl", 17 }, { "space", 32 }, { "left", 37 }, { "up", 38 }, { "right", 39 }, { "down", 40 },
	{ "minus", 0xbd }, { "equals", 0xbb }, { "tab", 9 }, { "backspace", 8 },
	{ "alt", 18 }, { "caps", 20 }, { "pageup", 33 }, { "pagedown", 34 }, { "end", 35 }, { "home", 36 }, { "insert", 45 },
	{ "delete", 46 }, { "numstar", 0x6a }, { "numplus", 0x6b }, { "numminus", 0x6d }, { "numdot", 0x6e }, { "numslash", 0x6f },
	{ "semicolon", 0xba }, { "comma", 0xbc }, { "period", 0xbe }, { "slash", 0xbf }, { "backquote", 0xc0 },
	{ "leftbracket", 0xdb }, { "backslash", 0xdc }, { "rightbracket", 0xdd }, { "quote", 0xde } };

int key_code(const std::string &n)
{
	if (auto i = KEY_NAMES.find(n); i != KEY_NAMES.end())
		return i->second;
	if (n.size() == 1 && (isalnum(uint8_t(n[0]))))
		return toupper(n[0]);
	if (n.size() == 2 && n[0] == 'f' && isdigit(uint8_t(n[1])) && n[1] != '0')
		return 0x70 + n[1] - '1';
	if (n == "f10" || n == "f11" || n == "f12")
		return 0x79 + n[2] - '0';
	if (n.size() > 2 && n.size() < 6 && n.compare(0, 2, "vk") == 0 && n.find_first_not_of("0123456789", 2) == std::string::npos)
		return std::stoi(n.substr(2)) < 256 ? std::stoi(n.substr(2)) : -1;
	if (n.size() == 4 && n.compare(0, 3, "num") == 0 && isdigit(uint8_t(n[3])))
		return 0x60 + n[3] - '0';
	return -1;
}

// the other way round
std::string key_name(int vk)
{
	for (auto &k : KEY_NAMES)
		if (k.second == vk)
			return k.first;
	if (vk >= 'A' && vk <= 'Z')
		return std::string(1, char(vk - 'A' + 'a'));
	if (vk >= '0' && vk <= '9')
		return std::string(1, char(vk));
	if (vk >= 0x70 && vk <= 0x7b)
		return "f" + std::to_string(vk - 0x6f);
	if (vk >= 0x60 && vk <= 0x69)
		return "num" + std::to_string(vk - 0x60);
	return "vk" + std::to_string(vk);
}

std::string pad_name(int bit)
{
	for (auto &p : PAD_NAMES)
		if (p.second == bit)
			return p.first;
	return "?";
}

std::string trim(const std::string &s)
{
	size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
	return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// one axis cut into seven equal parts: the middle one is 1/7 either side
float seventh(float v, int &last)
{
	float s = v * 3.5f;
	if (std::fabs(s - last) > 0.55f)
		last = std::clamp(int(std::lround(s)), -3, 3);
	return last / 3.0f;
}

const char *const TOUCH_MODES[] = { "auto", "on", "off" };

}

controls::controls()
{
	m_key_map = { { 'W', UP }, { 'S', DOWN }, { 'A', LEFT }, { 'D', RIGHT }, { 16, HALF }, { 1, TRIGGER },
		{ 32, THUMB }, { 2, THUMB }, { 'E', SUPERMOVE }, { 4, SUPERMOVE }, { 13, START }, { 'C', COIN },
		{ 0x6a, KSTAR }, { 0x6f, KHASH }, { 0x6b, KHASH }, { 0xbd, KSTAR }, { 0xbb, KHASH },
		{ 0x71, TEST }, { 0x72, SERVICE }, { 0x73, VOLDOWN }, { 0x74, VOLUP } };
	for (int i = 0; i < 10; i++)
	{
		m_key_map['0' + i] = action(K0 + i);
		m_key_map[0x60 + i] = action(K0 + i);
	}
	m_pad_map = { { PAD_A, THUMB }, { PAD_LB, THUMB }, { PAD_B, SUPERMOVE }, { PAD_RB, SUPERMOVE },
		{ PAD_START, START }, { PAD_RT, TRIGGER } };
}

const char *controls::overlay_label(int i) { return OVERLAY[i] == KSTAR ? "*" : OVERLAY[i] == KHASH ? "#" : NAMES[OVERLAY[i]]; }

controls::action controls::find(const std::string &name)
{
	for (int i = 0; i < COUNT; i++)
		if (name == NAMES[i])
			return action(i);
	return COUNT;
}

// Settings: "key.<name> = <action>", "pad.<name> = <action>", stick = arcade / custom, or
// stick_deadzone / stick_curve / stick_sensitivity (custom only) / aim_deadzone / pad_aim /
// aim_curve / mouse_aim / touch_aim / invert_y = <number>, touch = auto / on / off,
// touch_<menu, coin, keypad, start, fire, jump, supermove, stick> = <x> <y> <size>, touch_opacity = <0.2 to 1>. deadzone sets both sticks'. # starts a comment.
bool controls::set(const std::string &k, const std::string &v)
{
	if (v.empty())
		return false;
	if (k.rfind("key.", 0) == 0 || k.rfind("pad.", 0) == 0)
	{
		action a = find(v);
		if (a == COUNT)
			return false;
		std::string n = k.substr(4);
		if (k[0] == 'k')
		{
			int c = key_code(n);
			if (c < 0)
				return false;
			m_key_map[c] = a;
			return true;
		}
		auto i = PAD_NAMES.find(n);
		if (i == PAD_NAMES.end())
			return false;
		m_pad_map[i->second] = a;
		return true;
	}
	if (k == "stick")
	{
		arcade_stick = v == "arcade";
		return arcade_stick || v == "custom";
	}
	if (k == "touch")
	{
		for (int i = 0; i < 3; i++)
			if (v == TOUCH_MODES[i])
			{
				fingers.mode = i;
				return true;
			}
		return false;
	}
	for (int i = 0; i < touch::MOVABLE; i++)
		if (k == std::string("touch_") + touch::NAMES[i])
		{
			std::istringstream in(v);
			touch::spot s;
			return in >> s.x >> s.y >> s.size && (in >> std::ws).eof() && fingers.plan.set(i, s);
		}
	char *end = nullptr;
	float x = strtof(v.c_str(), &end);
	if (!end || *end || !std::isfinite(x))
		return false;
	if (k == "deadzone") stick_deadzone = aim_deadzone = std::clamp(x, 0.0f, 0.9f);
	else if (k == "stick_deadzone") stick_deadzone = std::clamp(x, 0.0f, 0.9f);
	else if (k == "stick_curve") stick_curve = std::clamp(x, 0.5f, 5.0f);
	else if (k == "stick_sensitivity") stick_gain = std::clamp(x, 0.1f, 5.0f);
	else if (k == "aim_deadzone") aim_deadzone = std::clamp(x, 0.0f, 0.9f);
	else if (k == "pad_aim") pad_aim = std::clamp(x, 0.0f, 100.0f);
	else if (k == "aim_curve") aim_curve = std::clamp(x, 0.5f, 5.0f);
	else if (k == "mouse_aim") mouse_aim = std::clamp(x, 0.0f, 20.0f);
	else if (k == "touch_aim") fingers.speed = std::clamp(x, 10.0f, 1000.0f);
	else if (k == "touch_opacity") fingers.plan.opacity = std::clamp(x, 0.2f, 1.0f);
	else if (k == "invert_y") invert_y = x != 0;
	else return false;
	return true;
}

bool controls::load(const std::string &path, std::string &err)
{
	std::ifstream f(path);
	if (!f)
	{
		err = "could not open " + path;
		return false;
	}
	std::string line;
	for (int n = 1; std::getline(f, line); n++)
	{
		line = trim(line.substr(0, line.find('#')));
		if (line.empty())
			continue;
		size_t eq = line.find('=');
		if (!set(trim(line.substr(0, eq)), eq == std::string::npos ? "" : trim(line.substr(eq + 1))))
		{
			err = path + " line " + std::to_string(n) + ": " + line;
			return false;
		}
	}
	return true;
}

// Every setting and binding. Default keys that are no longer bound are written as "none",
// so loading this over the defaults gives the same controls back.
std::string controls::save() const
{
	std::ostringstream o;
	o << "stick = " << (arcade_stick ? "arcade" : "custom") << "\nstick_deadzone = " << stick_deadzone << "\nstick_curve = " << stick_curve
		<< "\nstick_sensitivity = " << stick_gain << "\naim_deadzone = " << aim_deadzone << "\npad_aim = " << pad_aim
		<< "\naim_curve = " << aim_curve << "\nmouse_aim = " << mouse_aim << "\ninvert_y = " << int(invert_y)
		<< "\ntouch = " << TOUCH_MODES[fingers.mode] << "\ntouch_aim = " << fingers.speed << "\ntouch_opacity = " << fingers.plan.opacity << "\n";
	controls d;
	// only what the player changed, so better standard places reach everybody else
	for (int i = 0; i < touch::MOVABLE; i++)
		if (const touch::spot &s = fingers.plan.at[i], &t = d.fingers.plan.at[i]; s.x != t.x || s.y != t.y || s.size != t.size)
			o << "touch_" << touch::NAMES[i] << " = " << s.x << " " << s.y << " " << s.size << "\n";
	auto write = [&](const char *kind, auto now, const auto &standard, auto name) {
		for (auto &i : standard)
			now.emplace(i.first, NONE);
		for (auto &i : now)
			o << kind << name(i.first) << " = " << NAMES[i.second] << "\n";
	};
	write("key.", m_key_map, d.m_key_map, key_name);
	write("pad.", m_pad_map, d.m_pad_map, pad_name);
	return o.str();
}

void controls::reset_settings()
{
	controls d;
	m_key_map = d.m_key_map;
	m_pad_map = d.m_pad_map;
	arcade_stick = d.arcade_stick;
	stick_deadzone = d.stick_deadzone;
	stick_curve = d.stick_curve;
	stick_gain = d.stick_gain;
	aim_deadzone = d.aim_deadzone;
	pad_aim = d.pad_aim;
	aim_curve = d.aim_curve;
	mouse_aim = d.mouse_aim;
	invert_y = d.invert_y;
	fingers.mode = d.fingers.mode;
	fingers.speed = d.fingers.speed;
	fingers.plan = d.fingers.plan;
}

const char *controls::name(action a) { return NAMES[a]; }

std::string controls::bound(action a, bool gamepad) const
{
	std::string s;
	auto add = [&](const std::string &n) { s += (s.empty() ? "" : ", ") + n; };
	if (gamepad)
	{
		for (auto &p : m_pad_map)
			if (p.second == a)
				add(pad_name(p.first));
	}
	else
		for (auto &k : m_key_map)
			if (k.second == a)
				add(key_name(k.first));
	return s;
}

void controls::bind(action a, bool gamepad, int code)
{
	auto put = [&](auto &map) {
		for (auto i = map.begin(); i != map.end();)
			i = i->second == a ? map.erase(i) : std::next(i);
		if (code >= 0)
			map[code] = a;
	};
	if (gamepad)
		put(m_pad_map);
	else
		put(m_key_map);
}

void controls::key(int vk, bool down)
{
	if (vk < 0 || vk > 255)
		return;
	if (vk == 0x7a)                         // F11
		fullscreen_wanted |= down;
	else if (grab)
	{
		if (down)
			presses.push_back(vk);
		else
			m_keys[vk] = false;
	}
	else if (vk == TAP) { }
	else if (vk == 27 || vk == 0x70)        // Esc, F1
		menu_wanted |= down;
	else
		m_keys[vk] = down;
}

void controls::point(float x, float y, bool click)
{
	if (!grab)
		return;
	pointer.x = x;
	pointer.y = y;
	pointer.moved = true;
	pointer.click |= click;
}

void controls::finger(int64_t id, touch::phase p, float x, float y, float wide)
{
	if (!grab || fingers.editing())     // a menu gets taps through point()
		fingers.finger(id, p, x, y, wide, overlay);
}

uint16_t controls::pad_down() const
{
	if (!pad.connected)
		return 0;
	return uint16_t((pad.buttons & ~(PAD_LT | PAD_RT)) | (pad.lt > 0.3f ? PAD_LT : 0) | (pad.rt > 0.3f ? PAD_RT : 0));
}

// Test script, one press per line, frames counted from the start:
//   <frame> <action> <frames held>
//   <frame> stick <x> <y> <frames>      -1..1, up and right positive
//   <frame> track <dx> <dy> <frames>    trackball counts per frame, right and down positive
bool controls::load_script(const std::string &path, std::string &err)
{
	std::ifstream f(path);
	if (!f)
	{
		err = "could not open " + path;
		return false;
	}
	std::string line;
	for (int n = 1; std::getline(f, line); n++)
	{
		line = trim(line.substr(0, line.find('#')));
		if (line.empty())
			continue;
		std::istringstream s(line);
		step st{};
		std::string what;
		s >> st.frame >> what;
		st.kind = what == "stick" ? 's' : what == "track" ? 't' : 'a';
		if (st.kind != 'a')
			s >> st.x >> st.y;
		else
			st.act = find(what);
		s >> st.frames;
		if (!s || (st.kind == 'a' && st.act == COUNT))
		{
			err = path + " line " + std::to_string(n) + ": " + line;
			return false;
		}
		m_script.push_back(st);
	}
	return true;
}

// One axis to a 49-way band, -3..3, with a little hysteresis so a stick
// resting on an edge does not flicker between two positions
int controls::band(float v, int &last) const
{
	float s = v * 3.0f;
	if (std::fabs(s - last) > 0.6f)
		last = std::clamp(int(std::lround(s)), -3, 3);
	return last;
}

// The left stick as the cabinet's stick, -1..1 in thirds or finer (band() makes the steps).
// The game only asks for steps 2 and 3, and moves at the same full speed for both
// (ZEUS2.md 51): where step 2 begins is what a player feels.
void controls::move(float &x, float &y)
{
	x = y = 0;
	if (!pad.connected)
		return;
	if (arcade_stick)
	{
		x = seventh(pad.lx, m_step_x);
		y = seventh(pad.ly, m_step_y);
		return;
	}
	float m = std::sqrt(pad.lx * pad.lx + pad.ly * pad.ly);
	if (m > stick_deadzone)
	{
		// a round thumbstick reaches the corners of the cabinet's square range
		float g = std::min(1.0f, (m - stick_deadzone) / (1.0f - stick_deadzone));
		if (stick_curve != 1.0f)
			g = std::pow(g, stick_curve);
		g = std::min(1.0f, g * stick_gain) / std::max(std::fabs(pad.lx), std::fabs(pad.ly));
		x = pad.lx * g;
		y = pad.ly * g;
	}
}

void controls::stick_step(int &x, int &y)
{
	float a, b;
	move(a, b);
	x = std::clamp(int(std::lround(a * 3)), -3, 3);
	y = std::clamp(int(std::lround(b * 3)), -3, 3);
}

uint16_t controls::keypad_bit(int key) { return KEYPAD[key]; }

void controls::frame(inputs &in)
{
	std::array<bool, COUNT> on{};
	for (auto &k : m_key_map)
		if (m_keys[k.first])
			on[k.second] = true;

	uint16_t down = pad_down();
	fingers.pad(pad.connected, down || std::max({ std::fabs(pad.lx), std::fabs(pad.ly), std::fabs(pad.rx), std::fabs(pad.ry) }) > 0.4f);
	m_swallow &= down;
	down &= ~m_swallow;
	if ((down & PAD_BACK) && (down & PAD_START))
	{
		menu_wanted = true;
		m_back_frames = 0;                  // no coin, no keypad
		m_swallow |= PAD_BACK | PAD_START;
		down &= ~m_swallow;
	}
	uint16_t pressed = down & ~m_last_buttons;
	if (overlay)
	{
		if (pressed & PAD_LEFT) cursor = cursor % 3 ? cursor - 1 : cursor + 2;
		if (pressed & PAD_RIGHT) cursor = cursor % 3 < 2 ? cursor + 1 : cursor - 2;
		if (pressed & PAD_UP) cursor = (cursor + 9) % 12;
		if (pressed & PAD_DOWN) cursor = (cursor + 3) % 12;
		if (pressed & PAD_A) m_pulse[OVERLAY[cursor]] = 6;
		if (pressed & PAD_X) m_pulse[KSTAR] = 6;
		if (pressed & PAD_Y) m_pulse[KHASH] = 6;
		if (pressed & (PAD_B | PAD_BACK))
		{
			overlay = false;
			m_back_frames = 1000;       // this press is used up
		}
	}
	else
	{
		for (auto &p : m_pad_map)
			if (down & p.first)
				on[p.second] = true;
		// Back: a tap is a coin, holding it opens the keypad
		if (down & PAD_BACK)
		{
			if (++m_back_frames == 20)
				overlay = true;
		}
		else
		{
			if (m_back_frames > 0 && m_back_frames < 20)
				m_pulse[COIN] = 6;
			m_back_frames = 0;
		}
	}
	if (!(down & PAD_BACK))
		m_back_frames = 0;
	m_last_buttons = down;

	// stick: keys go to the edge, half with Shift
	float x, y;
	move(x, y);
	float sx, sy;
	if (fingers.stick(sx, sy))
	{
		x = seventh(sx, m_touch_x);
		y = seventh(-sy, m_touch_y);
	}
	else
		m_touch_x = m_touch_y = 0;
	float full = on[HALF] ? 0.5f : 1.0f;
	if (on[LEFT] != on[RIGHT]) x = on[RIGHT] ? full : -full;
	if (on[UP] != on[DOWN]) y = on[UP] ? full : -full;

	// aim: mouse movement plus the right stick as a speed
	float tx = m_mx * mouse_aim, ty = m_my * mouse_aim * (invert_y ? -1 : 1);
	m_mx = m_my = 0;
	if (pad.connected)
	{
		float m = std::sqrt(pad.rx * pad.rx + pad.ry * pad.ry);
		if (m > aim_deadzone)
		{
			float g = std::pow(std::min(1.0f, (m - aim_deadzone) / (1.0f - aim_deadzone)), aim_curve) * pad_aim / m;
			tx += pad.rx * g;
			ty += (invert_y ? pad.ry : -pad.ry) * g;
		}
	}

	// touch: a press counts for a few frames, however short the tap was
	float dx, dy;
	fingers.take_drag(dx, dy);
	tx += dx * fingers.speed;
	ty += dy * fingers.speed * (invert_y ? -1 : 1);
	uint32_t taps = fingers.take_taps();
	auto part = [&](int p, action a, int frames) {
		if (taps >> p & 1)
			m_pulse[a] = std::max(m_pulse[a], frames);
		if (fingers.held(p))
			on[a] = true;
	};
	part(touch::FIRE, TRIGGER, 3);
	part(touch::JUMP, THUMB, 3);
	part(touch::SUPERMOVE, SUPERMOVE, 3);
	part(touch::START, START, 6);
	part(touch::COIN, COIN, 6);
	for (int i = 0; i < 12; i++)
		part(touch::KEY + i, OVERLAY[i], 6);
	if (taps >> touch::KEYS & 1)
		overlay = !overlay;
	if (taps >> touch::MENU & 1)
		menu_wanted = true;

	for (auto &s : m_script)
		if (m_frame >= s.frame && m_frame < s.frame + s.frames)
		{
			if (s.kind == 's') { x = s.x; y = s.y; }
			else if (s.kind == 't') { tx += s.x; ty += s.y; }
			else on[s.act] = true;
		}
	m_frame++;
	for (int i = 0; i < COUNT; i++)
		if (m_pulse[i] > 0)
		{
			m_pulse[i]--;
			on[i] = true;
		}

	// registers; the board's stick values fall to the right and rise upwards (PORT_REVERSE)
	in.way49x = uint8_t((3 - band(x, m_band_x)) * 16 + 8);
	in.way49y = uint8_t((3 + band(y, m_band_y)) * 16 + 8);
	m_fx = std::clamp(m_fx + tx, -100.0f, 100.0f);
	m_fy = std::clamp(m_fy + ty, -100.0f, 100.0f);
	int cx = int(m_fx), cy = int(m_fy);
	m_fx -= cx;
	m_fy -= cy;
	in.trackx = uint8_t(in.trackx + cx);
	in.tracky = uint8_t(in.tracky - cy);

	uint16_t sys = 0, btn = 0;
	if (on[COIN]) sys |= 0x0001;
	if (on[START]) sys |= 0x0004;
	if (on[TEST]) sys |= 0x0010;
	if (on[SERVICE]) sys |= 0x0040;
	if (on[VOLDOWN]) sys |= 0x0800;
	if (on[VOLUP]) sys |= 0x1000;
	// checked in a match, one button at a time (MAME calls 0x20 "Fire" and 0x40 "Action")
	if (on[TRIGGER]) btn |= 0x0020;
	if (on[THUMB]) btn |= 0x0040;
	if (on[SUPERMOVE]) btn |= 0x0010;
	in.system = uint16_t(~sys);
	in.in1 = uint16_t(~btn);
	in.keypad = 0;
	for (int i = 0; i < 12; i++)
		if (on[K0 + i])
			in.keypad |= KEYPAD[i];
}
