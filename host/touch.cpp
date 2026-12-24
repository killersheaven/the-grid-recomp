#include "touch.h"
#include "controls.h"
#include "menu.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace {

constexpr float TRAVEL = 0.11f;         // how far the thumb goes for a full stick
constexpr float SIDE = 0.42f;           // this much of the width, on the stick's side, moves; the rest aims
constexpr float CELL = 0.13f;           // one key of the keypad
constexpr float SMALLEST = 0.6f, LARGEST = 2.0f;

bool round_part(int p) { return p == touch::FIRE || p == touch::JUMP || p == touch::SUPERMOVE || p == touch::WELL || p == touch::KNOB; }

}

const char *const touch::NAMES[MOVABLE] = { "menu", "coin", "keypad", "start", "fire", "jump", "supermove", "stick" };

bool touch::layout::set(int i, spot s)
{
	if (!(std::fabs(s.x) <= 4 && s.y >= 0 && s.y <= 1 && s.size > 0))      // not a number fails too
		return false;
	at[i] = { s.x, s.y, std::clamp(s.size, SMALLEST, LARGEST) };
	return true;
}

bool touch::where(int p, const view &v, float wide, place &o)
{
	if (p < KEY || p == WELL)
	{
		static const place HALF[MOVABLE] = { { 0, 0, 0.085f, 0.055f }, { 0, 0, 0.085f, 0.055f }, { 0, 0, 0.085f, 0.055f }, { 0, 0, 0.085f, 0.055f },
			{ 0, 0, 0.125f, 0.125f }, { 0, 0, 0.095f, 0.095f }, { 0, 0, 0.085f, 0.085f }, { 0, 0, 0.16f, 0.16f } };
		int i = p == WELL ? MOVABLE - 1 : p;
		const spot &s = v.plan.at[i];
		o = { s.x < 0 ? wide + s.x : s.x, s.y, HALF[i].w * s.size, HALF[i].h * s.size };
		// all of it on the screen, whatever screen it was made for
		o.x = std::clamp(o.x, o.w, std::max(o.w, wide - o.w));
		o.y = std::clamp(o.y, o.h, std::max(o.h, 1 - o.h));
		if (p == WELL && v.stick)
		{
			o.x = v.x;
			o.y = v.y;
		}
		return true;
	}
	if (p == KNOB)
	{
		float size = v.plan.at[MOVABLE - 1].size;
		where(WELL, v, wide, o);
		o = { o.x + v.dx * TRAVEL * size, o.y + v.dy * TRAVEL * size, 0.065f * size, 0.065f * size };
		return true;
	}
	if (p == HINT)
	{
		o = { wide / 2, 0.29f, 0.37f, 0.035f };
		return v.editing;
	}
	if (p >= SMALLER)
	{
		int i = p - SMALLER;
		o = { wide / 2 + (i % 2 ? 0.19f : -0.19f), 0.40f + i / 2 * 0.13f, 0.18f, 0.055f };
		return v.editing;
	}
	int i = p - KEY;
	o = { wide / 2 + (i % 3 - 1) * CELL, 0.5f + (i / 3 - 1.5f) * CELL, CELL / 2 - 0.004f, CELL / 2 - 0.004f };
	return v.keypad && !v.editing && i >= 0 && i < 12;
}

void touch::edit(bool on)
{
	release();
	m_editing = on;
	m_chosen = FIRE;
}

void touch::edit_finger(int64_t id, phase p, float x, float y, float wide)
{
	auto f = std::find_if(m_fingers.begin(), m_fingers.end(), [id](const contact &c) { return c.id == id; });
	view v = look(false);
	place at;
	if (p == DOWN)
	{
		if (f != m_fingers.end())
			m_fingers.erase(f);
		if (!m_fingers.empty())
			return;             // one at a time
		contact c = { id, NOTHING, x, y, x, y };
		for (int i = SMALLER; i <= DONE; i++)
			if (where(i, v, wide, at) && std::fabs(x - at.x) <= at.w && std::fabs(y - at.y) <= at.h)
				c.on = i;
		float best = 1.25f;
		for (int i = 0; i < MOVABLE && c.on >= PARTS; i++)
		{
			int part = i == MOVABLE - 1 ? int(WELL) : i;
			where(part, v, wide, at);
			float dx = std::fabs(x - at.x) / at.w, dy = std::fabs(y - at.y) / at.h, d = round_part(part) ? std::hypot(dx, dy) : std::max(dx, dy);
			if (d < best)
			{
				best = d;
				m_chosen = part;
				c.x0 = at.x - x;        // it stays under the finger where it was taken
				c.y0 = at.y - y;
			}
		}
		if (best < 1.25f)
			c.on = m_chosen;
		float &size = plan.at[m_chosen == WELL ? MOVABLE - 1 : m_chosen].size;
		if (c.on == SMALLER || c.on == BIGGER)
			size = std::clamp(std::round(size * 10 + (c.on == BIGGER ? 1 : -1)) / 10, SMALLEST, LARGEST);
		else if (c.on == FAINTER || c.on == CLEARER)
			plan.opacity = std::clamp(std::round(plan.opacity * 10 + (c.on == CLEARER ? 1 : -1)) / 10, 0.2f, 1.0f);
		else if (c.on == RESET)
			plan = layout();
		m_fingers.push_back(c);
		return;
	}
	if (f == m_fingers.end())
		return;
	contact c = *f;
	if (p == UP)
		m_fingers.erase(f);
	if (c.on == DONE && p == UP)
		edit(false);
	else if (c.on < KEY || c.on == WELL)
	{
		spot &s = plan.at[c.on == WELL ? MOVABLE - 1 : c.on];
		where(c.on, v, wide, at);
		float nx = std::clamp(x + c.x0, at.w, std::max(at.w, wide - at.w)), ny = std::clamp(y + c.y0, at.h, std::max(at.h, 1 - at.h));
		// not under the editor's buttons, where it couldn't be picked up again
		if (std::fabs(nx - wide / 2) < 0.38f && ny > 0.25f && ny < 0.72f)
			ny = ny < 0.485f ? 0.25f : 0.72f;
		s.x = nx < wide / 2 ? nx : nx - wide;
		s.y = ny;
	}
}

void touch::finger(int64_t id, phase p, float x, float y, float wide, bool keypad)
{
	if (m_editing)
	{
		edit_finger(id, p, x, y, wide);
		return;
	}
	const float travel = TRAVEL * plan.at[MOVABLE - 1].size;
	auto f = std::find_if(m_fingers.begin(), m_fingers.end(), [id](const contact &c) { return c.id == id; });
	if (p != DOWN)
	{
		if (f == m_fingers.end())
			return;
		if (f->on == WELL)
		{
			// past the rim the stick comes along, so turning back is quick
			float dx = x - f->x0, dy = y - f->y0, d = std::sqrt(dx * dx + dy * dy);
			if (d > travel)
			{
				f->x0 = x - dx * travel / d;
				f->y0 = y - dy * travel / d;
			}
		}
		else if (f->on == AIM || f->on == FIRE || f->on == JUMP || f->on == SUPERMOVE)
		{
			m_dx += x - f->x;
			m_dy += y - f->y;
		}
		f->x = x;
		f->y = y;
		if (p == UP)
			m_fingers.erase(f);
		return;
	}
	if (f != m_fingers.end())
		m_fingers.erase(f);
	if (mode == OFF)
		return;
	contact c = { id, NOTHING, x, y, x, y };
	if (visible())          // else this touch only brings the controls up
	{
		view v;
		v.keypad = keypad;
		v.plan = plan;
		place at;
		c.on = AIM;
		for (int i = KEY; i < KEY + 12 && c.on == AIM; i++)
			if (where(i, v, wide, at) && std::fabs(x - at.x) <= CELL / 2 && std::fabs(y - at.y) <= CELL / 2)
				c.on = i;
		// a little past the edge still counts; between two controls the nearer one
		float best = 1.22f;
		int hit = -1;
		for (int i = MENU; i < KEY; i++)
		{
			where(i, v, wide, at);
			float dx = std::fabs(x - at.x) / at.w, dy = std::fabs(y - at.y) / at.h, d = round_part(i) ? std::hypot(dx, dy) : std::max(dx, dy);
			if (d < best)
			{
				best = d;
				hit = i;
			}
		}
		if (c.on == AIM && hit >= 0)
			c.on = hit;
		where(WELL, v, wide, at);
		if (c.on == AIM && (at.x < wide / 2 ? x < wide * SIDE : x > wide * (1 - SIDE)))
		{
			c.on = WELL;
			for (auto &o : m_fingers)
				if (o.on == WELL)
					c.on = NOTHING;         // one thumb at a time
		}
		if (c.on < WELL)
			m_taps |= 1u << c.on;
	}
	m_shown = true;
	m_fingers.push_back(c);
}

void touch::release()
{
	m_fingers.clear();
	m_taps = 0;
	m_dx = m_dy = 0;
}

void touch::pad(bool connected, bool used)
{
	m_pad = connected;
	if (used && m_fingers.empty())
		m_shown = false;
}

bool touch::held(int part) const
{
	return std::any_of(m_fingers.begin(), m_fingers.end(), [part](const contact &c) { return c.on == part; });
}

uint32_t touch::take_taps()
{
	uint32_t t = m_taps;
	m_taps = 0;
	return t;
}

bool touch::stick(float &x, float &y) const
{
	for (auto &c : m_fingers)
		if (c.on == WELL)
		{
			float travel = TRAVEL * plan.at[MOVABLE - 1].size;
			x = std::clamp((c.x - c.x0) / travel, -1.0f, 1.0f);
			y = std::clamp((c.y - c.y0) / travel, -1.0f, 1.0f);
			return true;
		}
	return false;
}

void touch::take_drag(float &x, float &y)
{
	x = m_dx;
	y = m_dy;
	m_dx = m_dy = 0;
}

touch::view touch::look(bool keypad) const
{
	view v;
	v.visible = visible() || m_editing;
	v.keypad = keypad;
	v.plan = plan;
	v.editing = m_editing;
	v.chosen = m_chosen;
	if (m_editing)
	{
		for (auto &c : m_fingers)
			if (c.on >= SMALLER && c.on < PARTS)
				v.held |= 1u << c.on;
		return v;
	}
	v.stick = stick(v.dx, v.dy);
	for (auto &c : m_fingers)
		if (c.on == WELL)
		{
			v.x = c.x0;
			v.y = c.y0;
		}
		else if (c.on < WELL)
			v.held |= 1u << c.on;
	if (keypad)
		v.held |= 1u << KEYS;
	return v;
}

bool touch::lit(int part, const view &v)
{
	if (v.editing && part < SMALLER)
		return part == v.chosen;
	return part == KNOB ? v.stick : part != WELL && (v.held >> part & 1);
}

touch::sprite touch::draw(int part, bool lit, const place &at, float high)
{
	static const char *const LABELS[KEY] = { "MENU", "COIN", "KEYPAD", "START", "FIRE", "JUMP", "SUPER" };
	static const char *const EDITOR[] = { "SMALLER", "BIGGER", "FAINTER", "CLEARER", "RESET", "DONE", "Drag to move. Tap one to resize it." };
	sprite s;
	s.w = std::max(8, int(at.w * 2 * high + 0.5f));
	s.h = std::max(8, int(at.h * 2 * high + 0.5f));
	s.px.resize(size_t(s.w) * s.h);
	bool key = part >= KEY && part < KEY + 12, tool = part >= SMALLER;
	std::string t = part < KEY ? LABELS[part] : key ? controls::overlay_label(part - KEY) : tool ? EDITOR[part - SMALLER] : "";
	// the largest letters, white on black, scaled to fit: how much of each pixel they cover
	bitmap_rgb32 letters;
	letters.resize(menu_text_width(t, 5) + 8, 60);
	std::fill(letters.data.begin(), letters.data.end(), 0);
	if (!t.empty())
		menu_text(letters, 4, 15, 5, t, 0xffffff);
	float tall = part == HINT ? 0.55f : key || tool ? 0.25f : part == FIRE ? 0.13f : part == JUMP || part == SUPERMOVE ? 0.15f : 0.22f;
	float scale = std::min(tall * s.h / 30, 0.8f * s.w / letters.w);     // those letters are 30 high
	auto ink_at = [&](int x, int y) {
		float u = (x + 0.5f - s.w / 2.0f) / scale + letters.w / 2.0f - 0.5f, v = (y + 0.5f - s.h / 2.0f) / scale + 30 - 0.5f;
		int x0 = int(std::floor(u)), y0 = int(std::floor(v));
		float sum = 0;
		for (int j = 0; j < 2; j++)
			for (int i = 0; i < 2; i++)
				if (x0 + i >= 0 && x0 + i < letters.w && y0 + j >= 0 && y0 + j < letters.h)
					sum += (letters.pix(y0 + j, x0 + i) & 255) * (i ? u - x0 : 1 - u + x0) * (j ? v - y0 : 1 - v + y0);
		return sum / 255;
	};
	float line = high / 960;        // the ring's thickness follows the screen
	float hw = s.w / 2.0f - 1, hh = s.h / 2.0f - 1, r = round_part(part) ? hw : key || tool ? 10 * line : hh;
	uint32_t color = part == FIRE ? 0xe0333a : part == SUPERMOVE || part == DONE ? 0xe6be1e : 0xffffff;
	for (int y = 0; y < s.h; y++)
		for (int x = 0; x < s.w; x++)
		{
			// distance to the edge of a box with round corners, inside negative
			float qx = std::fabs(x + 0.5f - s.w / 2.0f) - hw + r, qy = std::fabs(y + 0.5f - s.h / 2.0f) - hh + r;
			float d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
			float in = std::clamp(0.5f - d, 0.0f, 1.0f), ring = part == HINT ? 0 : std::clamp(2 * line - std::fabs(d + 2.5f * line), 0.0f, 1.0f);
			float fill = lit ? 0.55f : part == KNOB ? 0.35f : tool ? 0.80f : key ? 0.60f : 0.30f;
			uint32_t c = lit || part == KNOB ? color : 0;
			float a = fill;
			if (ring > 0)
			{
				a = std::max(a, 0.7f * ring);
				c = color;
			}
			if (float l = t.empty() ? 0 : ink_at(x, y); l > 0)
			{
				uint32_t ink = lit && color == 0xffffff ? 0 : 0xffffff;
				uint32_t m = 0;
				for (int b : { 16, 8, 0 })
					m |= uint32_t((c >> b & 255) * (1 - l) + (ink >> b & 255) * l + 0.5f) << b;
				c = m;
				a += (0.95f - a) * l;
			}
			s.px[size_t(y) * s.w + x] = uint32_t(a * in * 255 + 0.5f) << 24 | c;
		}
	return s;
}
