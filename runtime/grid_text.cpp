// The Grid's lettering from our own strokes: see grid_text.h.

#include "grid_text.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace {

// How a set of letters looks. Sizes in the game's texels.
struct style
{
	float cap;              // height of a capital
	float stroke;           // stroke width
	float slant;            // how far right the top leans, per texel of height
	float left, top;        // where the letters start in their picture
	float right;            // room on the right; below 0: measured (they have a soft shadow)
	float bevel;            // width of the lit and shaded edges, 0: flat
	float dx, dy, blur, dark;       // shadow or glow: offset, softness, strength (dark 0: none)
	float deep;             // which part of the original's darkest colours the shaded edges leave out
};

// a letter of a whole word in one picture: its sides at the foot, before the lean, and its top
struct spot { char c; float x0, x1, y0; };

#include "grid_text_table.h"

struct point { float x, y, r = 0; };
struct glyph { char c; float w; bool open; std::vector<std::vector<point>> strokes; };

// Letters in a box 1 high and w wide, for strokes T wide: only their middle lines, with the
// radius of round corners. Lines that run past the top or the bottom are cut off there,
// unless the letter is open (Q, $).
constexpr float T = .15f, a = T / 2, z = 1 - a, m = .5f, r = .11f, W = .67f, L = a, R = W - a;
const std::vector<glyph> &glyphs()
{
	static const std::vector<glyph> g = {
		{ 'A', W, false, { {{.03f,1.02f},{.33f,a,.04f},{R,a,.05f},{R,1}}, {{.20f,.68f},{R,.68f}} } },
		{ 'B', W, false, { {{L,0},{L,1}}, {{L,a},{R-.03f,a,r},{R-.03f,m-.02f,.08f},{L,m-.02f}}, {{L,m-.02f},{R,m-.02f,.09f},{R,z,r},{L,z}} } },
		{ 'C', W-.02f, false, { {{W-.02f,a},{L,a,r},{L,z,r},{W-.05f,z}} } },
		{ 'D', W, false, { {{L,0},{L,1}}, {{L,a},{R,a,r+.05f},{R,z,r+.05f},{L,z}} } },
		{ 'E', W-.04f, false, { {{W-.04f,a},{L,a,.05f},{L,z,.05f},{W-.06f,z}}, {{L,m},{W-.10f,m}} } },
		{ 'F', W-.04f, false, { {{W-.04f,a},{L,a,.05f},{L,1}}, {{L,m},{W-.10f,m}} } },
		{ 'G', W, false, { {{W,a},{L,a,r},{L,z,r},{R,z,r},{R,m-.02f,.05f},{.32f,m-.02f}} } },
		{ 'H', W, false, { {{L,0},{L,1}}, {{R,0},{R,1}}, {{L,m},{R,m}} } },
		{ 'I', T, false, { {{L,0},{L,1}} } },
		{ 'J', .5f, false, { {{.5f-a,0},{.5f-a,z,.05f},{0,z}} } },
		{ 'K', W, false, { {{L,0},{L,1}}, {{L,m+.02f},{.22f,m+.02f},{R,-.03f}}, {{.20f,m-.02f},{R+.03f,1.03f}} } },
		{ 'L', W-.08f, false, { {{L,0},{L,z,.05f},{W-.08f,z}} } },
		{ 'M', .80f, false, { {{L,1},{L,0}}, {{.80f-L,0},{.80f-L,1}}, {{L-.01f,0},{.40f,.86f},{.81f-L,0}} } },
		{ 'N', .66f, false, { {{L,1},{L,0}}, {{.66f-L,0},{.66f-L,1}}, {{L-.01f,-.02f},{.67f-L,1.02f}} } },
		{ 'O', W, false, { {{W/2,a},{R,a,r},{R,z,r},{L,z,r},{L,a,r},{W/2,a}} } },
		{ 'P', W, false, { {{L,1},{L,0}}, {{L,a},{R,a,r},{R,.60f,r},{L,.60f}} } },
		{ 'Q', W, true, { {{W/2,a},{R,a,r},{R,z,r},{L,z,r},{L,a,r},{W/2,a}}, {{.36f,.76f},{.52f,1.17f}} } },
		{ 'R', W, false, { {{L,1},{L,0}}, {{L,a},{R,a,r},{R,.56f,r},{L,.56f}}, {{.26f,.54f},{R+.01f,1.03f}} } },
		{ 'S', W, false, { {{W-.01f,a},{L,a,r},{L,m,r},{R,m,r},{R,z,r},{0,z}} } },
		{ 'T', W, false, { {{0,a},{W,a}}, {{W/2,a},{W/2,1}} } },
		{ 'U', W, false, { {{L,0},{L,z,r},{R,z,r},{R,0}} } },
		{ 'V', W, false, { {{L-.02f,-.02f},{W/2-.02f,.96f},{R+.05f,-.02f}} } },
		{ 'W', .95f, false, { {{L-.02f,-.02f},{.25f,.96f},{.475f,.04f},{.68f,.96f},{.95f-L+.03f,-.02f}} } },
		{ 'X', W, false, { {{L-.02f,-.02f},{R+.02f,1.02f}}, {{R+.02f,-.02f},{L-.02f,1.02f}} } },
		{ 'Y', W, false, { {{R+.04f,-.02f},{.17f,1.02f}}, {{L-.02f,-.02f},{.34f,.56f}} } },
		{ 'Z', W, false, { {{.03f,a},{R-.01f,a,.01f},{L+.01f,z,.01f},{W-.02f,z}} } },
		{ '0', W, false, { {{W/2,a},{R,a,r},{R,z,r},{L,z,r},{L,a,r},{W/2,a}} } },
		{ '1', .34f, false, { {{.34f-a,0},{.34f-a,1}}, {{0,.20f},{.10f,.18f,.05f},{.34f-a,-.02f}} } },
		{ '2', W, false, { {{L,.29f},{L,a,r},{R,a,r},{R,.43f,.14f},{L,.72f,.10f},{L,z,.01f},{W,z}} } },
		{ '3', W, false, { {{L,.28f},{L,a,r},{R-.01f,a,r},{R-.01f,m-.02f,.07f},{.24f,m-.02f}}, {{.24f,m-.02f},{R,m-.02f,.07f},{R,z,r},{L,z,r},{L,.70f}} } },
		{ '4', W, false, { {{.50f,1},{.50f,0}}, {{.50f,.02f},{.03f,.72f}}, {{0,.72f},{W,.72f}} } },
		{ '5', W, false, { {{W-.02f,a},{L,a,.03f},{L,m-.05f,.02f},{R,m-.05f,r},{R,z,r},{L,z,r},{L,.72f}} } },
		{ '6', W, false, { {{W-.04f,a},{L,a,r},{L,z,r},{R,z,r},{R,m-.05f,r},{L,m-.05f}} } },
		{ '7', W, false, { {{0,a},{R,a,.02f},{.27f,.56f,.25f},{.22f,1}} } },
		{ '8', W, false, { {{W/2,a},{R,a,r},{R,m-.02f,.07f},{L,m-.02f,.07f},{L,a,r},{W/2,a}}, {{W/2,m-.02f},{R,m-.02f,.07f},{R,z,r},{L,z,r},{L,m-.02f,.07f},{W/2,m-.02f}} } },
		{ '9', W, false, { {{.04f,z},{R,z,r},{R,a,r},{L,a,r},{L,m+.05f,r},{R,m+.05f}} } },
		{ '.', T, false, { {{L,1-T},{L,1}} } },
		{ ':', T, false, { {{L,.27f},{L,.42f}}, {{L,1-T},{L,1}} } },
		{ '!', T, false, { {{L,0},{L,.69f}}, {{L,1-T},{L,1}} } },
		{ '?', W-.1f, false, { {{L,.26f},{L,a,r},{R-.1f,a,r},{R-.1f,.43f,r},{.26f,.48f,.05f},{.26f,.70f}}, {{.26f,1-T},{.26f,1}} } },
		{ '-', .35f, false, { {{0,m},{.35f,m}} } },
		{ '/', .5f, false, { {{L,1.02f},{.5f-a,-.02f}} } },
		{ '\'', T, false, { {{L,0},{L,.30f}} } },
		{ ',', T, true, { {{L,1-T},{L,1},{L-.05f,1.12f}} } },
		// on the plates: A with both legs sloping, M with a shorter middle
		{ '^', .80f, false, { {{L-.02f,1.03f},{.345f,-.03f}}, {{.435f,-.03f},{.82f-a,1.03f}}, {{.2f,.68f},{.6f,.68f}} } },
		{ 'm', .84f, false, { {{L,1},{L,0}}, {{.84f-L,0},{.84f-L,1}}, {{L-.01f,-.02f},{.40f,.70f},{.85f-L,-.02f}} } },
		{ '#', W, false, { {{.538f,1},{.538f,0}}, {{.506f,0},{.085f,.75f}}, {{0,.75f},{W,.75f}} } },   // a 4
		// the numbers on the SYSTEM plates
		{ '"', .44f, false, { {{.44f-a,0},{.44f-a,1}}, {{0,.165f},{.12f,.165f,.05f},{.44f-a,-.02f}} } },     // 1
		{ '%', W, false, { {{L,.32f},{L,a,.14f},{R,a,.14f},{R,.41f,.22f},{.12f,.90f}}, {{0,z},{W-.03f,z}} } }, // 2
		{ '&', W, false, { {{L,.30f},{L,a,.14f},{R,a,.14f},{R,m-.03f,.10f},{.22f,m-.03f}}, {{.22f,m-.03f},{R-.02f,m-.03f,.10f},{R-.02f,z,.14f},{L,z,.12f},{L,.67f}} } }, // 3
		{ '(', W, false, { {{W-.0f,a},{L+.02f,a,.02f},{L-.0f,m-.05f,.02f},{R,m-.05f,.14f},{R,z,.14f},{L,z,.12f},{L,.70f}} } }, // 5
		// LOADING is in another face, an ordinary sans leaning to the right
		{ 'l', .58f, false, { {{L,0},{L,z,.0f},{.58f,z}} } },
		{ 'o', .84f, false, { {{.42f,a},{.84f-a,a,.42f},{.84f-a,m}}, {{.84f-a,m},{.84f-a,z,.42f},{.42f,z}}, {{.42f,z},{L,z,.42f},{L,m}}, {{L,m},{L,a,.42f},{.42f,a}} } },
		{ 'a', .80f, false, { {{L-.03f,1.02f},{.40f,.02f}}, {{.40f,.02f},{.83f-a,1.02f}}, {{.2f,.68f},{.6f,.68f}} } },
		{ 'd', .74f, false, { {{L,0},{L,1}}, {{L,a},{.34f,a}}, {{.34f,a},{.74f-a,a,.40f},{.74f-a,m}}, {{.74f-a,m},{.74f-a,z,.40f},{.34f,z}}, {{.34f,z},{L,z}} } },
		{ 'i', T, false, { {{L,0},{L,1}} } },
		{ 'n', .72f, false, { {{L,1},{L,0}}, {{L-.01f,-.02f},{.73f-L,1.02f}}, {{.72f-L,0},{.72f-L,1}} } },
		{ 'g', .82f, false, { {{.80f-a,.29f},{.72f,a,.2f},{.42f,a}}, {{.42f,a},{L,a,.42f},{L,m}}, {{L,m},{L,z,.42f},{.42f,z}}, {{.42f,z},{.64f,z,.1f},{.82f-a,.83f},{.82f-a,.53f},{.44f,.53f}} } },
		{ '$', W, true, { {{W-.01f,a},{L,a,r},{L,m,r},{R,m,r},{R,z,r},{0,z}}, {{W/2,-.12f},{W/2,1.12f}} } },
	};
	return g;
}

const glyph *glyph_of(char c)
{
	for (const glyph &q : glyphs())
		if (q.c == c)
			return &q;
	return &glyphs()[0];
}

struct pt { float x, y; };

// a stroke's middle line with its corners rounded
std::vector<pt> path(const std::vector<point> &s)
{
	std::vector<pt> out{ { s[0].x, s[0].y } };
	for (size_t i = 1; i + 1 < s.size(); i++)
	{
		const point &p = s[i - 1], &c = s[i], &q = s[i + 1];
		float d0 = std::hypot(p.x - c.x, p.y - c.y), d1 = std::hypot(q.x - c.x, q.y - c.y);
		float k = std::min({ c.r, d0 / 2, d1 / 2 });
		if (k <= 0)
		{
			out.push_back({ c.x, c.y });
			continue;
		}
		pt e{ c.x + (p.x - c.x) * k / d0, c.y + (p.y - c.y) * k / d0 }, f{ c.x + (q.x - c.x) * k / d1, c.y + (q.y - c.y) * k / d1 };
		for (int j = 0; j <= 8; j++)
		{
			float t = float(j) / 8, u = 1 - t;
			out.push_back({ u * u * e.x + 2 * t * u * c.x + t * t * f.x, u * u * e.y + 2 * t * u * c.y + t * t * f.y });
		}
	}
	out.push_back({ s.back().x, s.back().y });
	return out;
}

struct segment { pt a, b; bool end_a, end_b; };         // before the lean, in texels; a free end is cut square
struct box { float x0, y0, x1, y1; };

struct letter
{
	std::vector<segment> seg;
	float top, bottom;      // cut off there
	float base, slant, half;
	float from, to;         // its sides, for words
	float lean(float y) const { return slant * (base - y); }
	// distance to the edge of the letter, below 0 inside
	float edge(float x, float y) const
	{
		float px = x - lean(y), best = 1e9f;
		for (const segment &s : seg)
		{
			float dx = s.b.x - s.a.x, dy = s.b.y - s.a.y, len = std::sqrt(dx * dx + dy * dy);
			if (len < 1e-5f)
				continue;
			dx /= len; dy /= len;
			float along = (px - s.a.x) * dx + (y - s.a.y) * dy, off = std::fabs((px - s.a.x) * dy - (y - s.a.y) * dx);
			float over = std::max(-along, along - len), d;
			if (over <= 0)
				d = off - half;
			else if (along < 0 ? s.end_a : s.end_b)
				d = std::max(off - half, over);
			else
				d = std::sqrt(off * off + over * over) - half;
			best = std::min(best, d);
		}
		return std::max({ best, top - y, y - bottom });
	}
};

// Puts a letter in its box: its lines are moved, its strokes keep their width.
// With foot the box is that of the upright letter at the base line, else that of the leaning one.
// full: thick strokes still reach the sides of the box, and small right-angled corners are square.
letter place(const glyph &g, const style &st, box b, bool whole, bool foot, bool full = false)
{
	letter l;
	l.half = st.stroke / 2;
	l.slant = st.slant;
	l.from = b.x0;
	l.to = b.x1 + st.slant * st.cap;
	l.base = b.y1;
	l.top = b.y0 - 8;
	l.bottom = b.y1 + 8;
	auto make = [&](float x0, float sx, float y0, float sy) {
		l.seg.clear();
		auto add = [&](const std::vector<point> &s, bool more_a, bool more_b) {
			auto p = path(s);
			for (auto &q : p)
			{
				pt to{ x0 + (q.x - a) * sx, y0 + (q.y - a) * sy };
				if (full && g.w > T + .01f)
					to.x += q.x < a ? (q.x - a) * (l.half / a - sx) : q.x > g.w - a ? (q.x - g.w + a) * (l.half / a - sx) : 0;
				if (full)
					to.y += q.y < a ? (q.y - a) * (l.half / a - sy) : q.y > z ? (q.y - z) * (l.half / a - sy) : 0;
				q = to;
			}
			auto longer = [&](pt &end, pt from) {
				float d = std::hypot(end.x - from.x, end.y - from.y);
				if (d > 0)
					end = { end.x + (end.x - from.x) * l.half / d, end.y + (end.y - from.y) * l.half / d };
			};
			if (more_a)
				longer(p[0], p[1]);
			if (more_b)
				longer(p.back(), p[p.size() - 2]);
			for (size_t i = 0; i + 1 < p.size(); i++)
				l.seg.push_back({ p[i], p[i + 1], i == 0, i + 2 == p.size() });
		};
		for (const auto &s : g.strokes)
		{
			size_t at = 0;
			if (full && (g.c == 'E' || g.c == 'L' || g.c == 'F' || g.c == '5' || g.c == '('))
				for (size_t i = 1; i + 1 < s.size(); i++)
					if (s[i].r <= .05f && (s[i - 1].x == s[i].x || s[i - 1].y == s[i].y) && (s[i + 1].x == s[i].x || s[i + 1].y == s[i].y))
					{
						add({ s.begin() + at, s.begin() + i + 1 }, at > 0, true);
						at = i;
					}
			add({ s.begin() + at, s.end() }, at > 0, false);
		}
	};
	// the sides of the leaning letter: of every piece of stroke, cut at the top and the bottom
	auto extents = [&] {
		box e{ 1e9f, 1e9f, -1e9f, -1e9f };
		auto add = [&](float x, float y) {
			e.x0 = std::min(e.x0, x + l.lean(y)); e.x1 = std::max(e.x1, x + l.lean(y));
			e.y0 = std::min(e.y0, y); e.y1 = std::max(e.y1, y);
		};
		for (const segment &s : l.seg)
		{
			float dx = s.b.x - s.a.x, dy = s.b.y - s.a.y, len = std::sqrt(dx * dx + dy * dy);
			if (len < 1e-5f)
				continue;
			dx *= l.half / len; dy *= l.half / len;
			const pt q[4] = { { s.a.x - dy, s.a.y + dx }, { s.b.x - dy, s.b.y + dx }, { s.b.x + dy, s.b.y - dx }, { s.a.x + dy, s.a.y - dx } };
			for (int i = 0; i < 4; i++)
			{
				pt u = q[i], v = q[(i + 1) % 4];
				if (u.y >= l.top && u.y <= l.bottom)
					add(u.x, u.y);
				for (float cut : { l.top, l.bottom })
					if ((u.y < cut) != (v.y < cut))
						add(u.x + (v.x - u.x) * (cut - u.y) / (v.y - u.y), cut);
			}
			if (!s.end_b)
				for (int k = 0; k < 24; k++)
				{
					float y = s.b.y + l.half * std::sin(float(k) * .2618f);
					if (y >= l.top && y <= l.bottom)
						add(s.b.x + l.half * std::cos(float(k) * .2618f), y);
				}
		}
		return e;
	};
	float cap = st.cap, sy = (cap - 2 * l.half) / (1 - T), y0 = b.y0 + l.half;
	l.top = g.open ? -1e6f : b.y0;
	l.bottom = g.open ? 1e6f : b.y0 + cap;
	l.base = b.y0 + cap;
	float sx = g.w > T + .01f ? std::max(b.x1 - b.x0 - l.slant * cap - 2 * l.half, cap * .1f) / (g.w - T) : 1, x0 = b.x0 + l.half;
	if (whole)
	{
		// a picture that is only as high as what it shows: stretched to fill it
		l.top = -1e6f;
		l.bottom = 1e6f;
		l.base = b.y1;
		for (int i = 0; i < 4; i++)
		{
			make(x0, sx, y0, sy);
			box e = extents();
			sy *= std::clamp((b.y1 - b.y0 - 2 * l.half) / std::max(e.y1 - e.y0 - 2 * l.half, .5f), .05f, 3.f);
			make(x0, sx, y0, sy);
			y0 += b.y0 - extents().y0;
		}
	}
	for (int i = 0; i < (foot ? 0 : 5); i++)
	{
		make(x0, sx, y0, sy);
		box e = extents();
		if (g.w > T + .01f)
		{
			sx *= std::clamp(1 + (b.x1 - b.x0 - (e.x1 - e.x0)) / std::max(e.x1 - e.x0 - 2 * l.half, 1.f), .5f, 2.f);
			make(x0, sx, y0, sy);
			e = extents();
		}
		x0 += ((b.x0 + b.x1) - (e.x0 + e.x1)) / 2;
	}
	if (foot && g.w > T + .01f)
		sx = (b.x1 - b.x0 - 2 * l.half) / (g.w - T);
	make(x0, sx, y0, sy);
	return l;
}

uint64_t hash_bytes(uint64_t h, const uint8_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++)
		h = (h ^ p[i]) * 0x100000001b3ull;
	return h;
}

// colours for the tones, dark to light: as much of the letter in each as in the original
void make_ramp(uint32_t *ramp, const std::vector<uint8_t> &ink, const std::vector<uint8_t> &tone, const std::vector<uint32_t> &inks)
{
	uint32_t count[256] = {}, total = 0, below = 0;
	for (size_t i = 0; i < ink.size(); i++)
		if (ink[i] > 200)
			count[tone[i]]++, total++;
	for (int i = 0; i < 256; i++)
	{
		float at = total ? (float(below) + float(count[i]) / 2) / float(total) * float(inks.size() - 1) : 0;
		below += count[i];
		size_t lo = size_t(at), hi = std::min(lo + 1, inks.size() - 1);
		float f = at - float(lo);
		ramp[i] = 0;
		for (int k = 0; k < 24; k += 8)
			ramp[i] |= uint32_t(float(inks[lo] >> k & 255) * (1 - f) + float(inks[hi] >> k & 255) * f + .5f) << k;
	}
}

int light_of(uint32_t c) { return int(c >> 16 & 255) * 3 + int(c >> 8 & 255) * 6 + int(c & 255); }

}

// a letter at one scale, without colours
struct grid_text::shape
{
	int w, h, n;
	void draw(const std::vector<letter> &set, const style &st, bool word);
	std::vector<uint8_t> ink, tone, shade;  // our pixels: the letter, how light it is there, its shadow
	std::vector<uint8_t> cover;             // the letter, for each of the game's texels
	std::vector<std::shared_ptr<shape>> lines;      // a plate: its lines of text, each like a picture of its own
	std::vector<uint8_t> hide;                      // and which of its texels they and the old letters touch
};

// the letters' pixels, without colours; word: each one only touches what is around it
void grid_text::shape::draw(const std::vector<letter> &set, const style &st, bool word)
{
	int pw = w * n, ph = h * n;
	ink.resize(size_t(pw) * ph);
	tone.resize(size_t(pw) * ph);
	shade.resize(size_t(pw) * ph);
	cover.resize(size_t(w) * h);
	// Distances to the edge, letter by letter around each one; the shadow is soft, so
	// two of its points to a texel are enough.
	constexpr float FAR = 1e6f, REACH = 9;
	std::vector<float> d(size_t(pw + 2) * (ph + 2), FAR), soft;
	int sw = w * 2 + 1, shh = h * 2 + 1;
	if (st.dark > 0)
		soft.assign(size_t(sw) * shh, FAR);
	for (const letter &l : set)
	{
		// once for every texel first, to know where a closer look is needed
		const int M = 12;
		std::vector<float> rough(size_t(w + 2 * M) * (h + 2 * M));
		for (int y = 0; y < h + 2 * M; y++)
			for (int x = 0; x < w + 2 * M; x++)
			{
				float px = float(x - M) + .5f, py = float(y - M) + .5f;
				bool near = px > l.from - 3 - REACH && px < l.to + 3 + REACH && py > l.top - 3 - REACH && py < l.bottom + 3 + REACH;
				rough[size_t(y) * (w + 2 * M) + x] = near || !word ? l.edge(px, py) : FAR;
			}
		auto about = [&](float x, float y) {
			int i = std::clamp(int(std::floor(x)) + M, 0, w + 2 * M - 1), j = std::clamp(int(std::floor(y)) + M, 0, h + 2 * M - 1);
			return rough[size_t(j) * (w + 2 * M) + i];
		};
		int x0 = std::max(int(l.from * n) - 2 * n, -1), x1 = std::min(int(l.to * n) + 2 * n, pw);
		if (!word)
			x0 = -1, x1 = pw;
		int y0 = std::max(int((l.top - 1) * n), -1), y1 = l.bottom < float(h) ? std::min(int((l.bottom + 1) * n), ph) : ph;
		for (int y = y0; y <= y1; y++)
			for (int x = x0; x <= x1; x++)
			{
				float px = (float(x) + .5f) / n, py = (float(y) + .5f) / n, q = about(px, py);
				if (q < 3 && q > -st.bevel - 3)
					q = l.edge(px, py);
				float &to = d[size_t(y + 1) * (pw + 2) + x + 1];
				to = std::min(to, q);
			}
		if (soft.empty())
			continue;
		for (int y = 0; y < shh; y++)
			for (int x = 0; x < sw; x++)
			{
				float px = float(x) / 2 - st.dx, py = float(y) / 2 - st.dy;
				if (word && (px < l.from - REACH || px > l.to + REACH))
					continue;
				float q = about(px, py);
				if (std::fabs(q) < st.blur * 1.05f + 2.5f)
					q = l.edge(px, py);
				float &to = soft[size_t(y) * sw + x];
				to = std::min(to, q);
			}
	}
	for (float &q : soft)
		q = std::min(q, REACH);
	for (int y = 0; y < ph; y++)
		for (int x = 0; x < pw; x++)
		{
			const float *p = &d[size_t(y + 1) * (pw + 2) + x + 1];
			size_t at = size_t(y) * pw + x;
			ink[at] = uint8_t(std::clamp(.5f - *p * n, 0.f, 1.f) * 255 + .5f);
			float light = 0;
			if (st.bevel > 0 && *p < 1)     // lit from the top left
			{
				float gx = p[1] - p[-1], gy = p[pw + 2] - p[-pw - 2], len = std::sqrt(gx * gx + gy * gy);
				if (len > 0 && len < 100)
					light = -(gx * .6f + gy * .8f) / len * std::clamp(1 + *p / st.bevel, 0.f, 1.f);
			}
			tone[at] = uint8_t(128 + 120 * light);
			if (st.dark > 0)
			{
				float sx = (float(x) + .5f) / n * 2, sy = (float(y) + .5f) / n * 2;
				int ix = std::min(int(sx), sw - 2), iy = std::min(int(sy), shh - 2);
				float fx = sx - float(ix), fy = sy - float(iy);
				const float *c = &soft[size_t(iy) * sw + ix];
				float q = (c[0] * (1 - fx) + c[1] * fx) * (1 - fy) + (c[sw] * (1 - fx) + c[sw + 1] * fx) * fy;
				float t = st.dx == 0 && st.dy == 0 ? std::clamp(1.05f - q / st.blur, 0.f, 1.f)  // a glow
					: std::clamp(.5f - q / (2 * st.blur), 0.f, 1.f);
				shade[at] = uint8_t(t * t * (3 - 2 * t) * st.dark * 255);
			}
		}
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
		{
			int sum = 0;
			for (int j = 0; j < n; j++)
				for (int i = 0; i < n; i++)
					sum += ink[size_t(y * n + j) * pw + x * n + i];
			cover[size_t(y) * w + x] = uint8_t(sum / (n * n));
		}
}

void grid_text::keep(uint64_t key, std::shared_ptr<const grid_art> art)
{
	if (m_art.size() >= 600)
		for (auto it = m_art.begin(); it != m_art.end();)
			it = m_clock - it->second.used > 300 ? m_art.erase(it) : std::next(it);
	m_art[key] = { std::move(art), m_clock };
}

std::shared_ptr<const grid_art> grid_text::find_plate(const source &from, const uint32_t *pal, int n)
{
	const int w = from.w, h = from.h;
	// colour index and alpha of every texel
	std::vector<uint8_t> index(size_t(w) * h), alpha(size_t(w) * h);
	auto at8 = [&](int y, int x) {
		return from.wave[(from.base + (y / 2) * (from.texwidth * 2) + ((x / 4) << 3) + ((y & 1) << 2) + (x & 3)) & from.mask];
	};
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
		{
			size_t i = size_t(y) * w + x;
			if (from.bits8)
			{
				index[i] = at8(y, x);
				// the game's picture leaves out a texel next to a transparent one
				alpha[i] = index[i] == from.transparent || at8(y, x + 1) == from.transparent
					|| at8(y + 1, x) == from.transparent || at8(y + 1, x + 1) == from.transparent ? 0 : 255;
			}
			else
			{
				const uint8_t *p = from.wave + ((from.base + ((y / 2) * (from.texwidth * 2) + ((x / 2) << 2) + ((y & 1) << 1) + (x & 1)) * 2) & from.mask);
				index[i] = p[0];
				alpha[i] = p[1];
			}
		}
	uint64_t key = hash_bytes(0xcbf29ce484222325ull, index.data(), index.size());
	const plate *e = std::find_if(std::begin(PLATES), std::end(PLATES), [&](const plate &p) { return p.hash == key && p.w == w && p.h == h; });
	if (e == std::end(PLATES))
		return nullptr;
	uint64_t look = (key ^ uint64_t(n)) * 0x9e3779b97f4a7c15ull;
	uint64_t with_pal = hash_bytes(look, reinterpret_cast<const uint8_t *>(pal), 256 * 4);
	m_clock++;
	if (auto it = m_art.find(with_pal); it != m_art.end())
	{
		it->second.used = m_clock;
		return it->second.art;
	}

	auto &sh = m_shapes[look];
	if (!sh)
	{
		// only one new one in a frame, so a screen full of them doesn't stop the game
		if (m_drawn)
			return nullptr;
		m_drawn = true;
		auto s = std::make_shared<shape>();
		s->w = w; s->h = h; s->n = n;
		std::vector<uint8_t> touched(size_t(w) * h);
		for (const line &l : e->lines)
		{
			if (!l.one.c && l.word < 0)
				break;
			const style &st = STYLES[l.look];
			std::vector<letter> set;
			if (l.word < 0)         // its sides are those of the leaning letter
				set.push_back(place(*glyph_of(l.one.c), st, { l.one.x0, l.one.y0, l.one.x1, l.one.y0 + st.cap }, false, false, true));
			else
				for (const spot *p = WORDS[l.word]; p->c; p++)
					set.push_back(place(*glyph_of(p->c), st, { p->x0, p->y0, p->x1, p->y0 + st.cap }, false, true, true));
			auto t = std::make_shared<shape>();
			t->w = w; t->h = h; t->n = n;
			t->draw(set, st, l.word >= 0);
			for (int y = 0; y < h; y++)
				for (int x = 0; x < w; x++)
					touched[size_t(y) * w + x] |= t->cover[size_t(y) * w + x] > 0 || t->shade[size_t(y * n + n / 2) * w * n + x * n + n / 2] > (e->grow ? 5 : 30);
			s->lines.push_back(t);
		}
		// a little more than that: the old letters are not quite the same
		s->hide.resize(size_t(w) * h);
		for (int y = e->lo; y < e->hi; y++)
			for (int x = e->left; x < e->right; x++)
				for (int j = std::max(y - e->grow, 0); j <= std::min(y + e->grow, h - 1); j++)
					for (int i = std::max(x - e->grow, 0); i <= std::min(x + e->grow, w - 1); i++)
						s->hide[size_t(y) * w + x] |= touched[size_t(j) * w + i];
		sh = s;
	}

	// what is behind the letters: from the nearest texels around them, then evened out
	std::vector<uint32_t> tex(index.size()), back;
	for (size_t i = 0; i < tex.size(); i++)
		tex[i] = pal[index[i]] & 0xffffff;
	back = tex;
	const auto &hide = sh->hide;
	for (int y = e->lo; y < e->hi; y++)
		for (int x = 0; x < w; x++)
		{
			if (!hide[size_t(y) * w + x])
				continue;
			float sum[3] = {}, all = 0;
			for (int k = 0; k < 4; k++)
			{
				int dx = k == 0 ? -1 : k == 1, dy = k == 2 ? -1 : k == 3, i = x, j = y, far = 0;
				while (i >= e->left && i < e->right && j >= e->lo && j < e->hi && hide[size_t(j) * w + i])
					i += dx, j += dy, far++;
				if (i < e->left || i >= e->right || j < e->lo || j >= e->hi || !alpha[size_t(j) * w + i])
					continue;
				float f = 1 / float(far * far);
				for (int c = 0; c < 3; c++)
					sum[c] += f * float(tex[size_t(j) * w + i] >> (8 * c) & 255);
				all += f;
			}
			if (all > 0)
				back[size_t(y) * w + x] = uint32_t(sum[0] / all + .5f) | uint32_t(sum[1] / all + .5f) << 8 | uint32_t(sum[2] / all + .5f) << 16;
		}
	for (int pass = 0; pass < 2 + 2 * e->grow; pass++)
	{
		std::vector<uint32_t> was = back;
		for (int y = e->lo; y < e->hi; y++)
			for (int x = e->left; x < e->right; x++)
			{
				size_t i = size_t(y) * w + x;
				if (!hide[i])
					continue;
				uint32_t c = 0;
				for (int k = 0; k < 24; k += 8)
				{
					uint32_t v = 0;
					for (int j = y - 1; j <= y + 1; j++)
					{
						size_t q = size_t(std::clamp(j, e->lo, e->hi - 1)) * w;
						v += (was[q + std::max(x - 1, e->left)] >> k & 255) + 2 * (was[q + x] >> k & 255) + (was[q + std::min(x + 1, e->right - 1)] >> k & 255);
					}
					c |= (v + 6) / 12 << k;
				}
				back[i] = c;
			}
	}

	auto art = std::make_shared<grid_art>();
	art->w = w; art->h = h; art->n = n;
	const int pw = w * n, ph = h * n;
	art->px.resize(size_t(pw) * ph);
	for (int y = 0; y < ph; y++)
		for (int x = 0; x < pw; x++)
		{
			int tx = x / n, ty = y / n;
			size_t i = size_t(ty) * w + tx;
			uint32_t c = tex[i];
			if (hide[i])            // smooth where it was filled in
			{
				float fx = (float(x) + .5f) / n - .5f, fy = (float(y) + .5f) / n - .5f;
				int x0 = std::max(int(fx), 0), y0 = std::max(int(fy), 0), x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
				fx = std::max(fx - float(x0), 0.f); fy = std::max(fy - float(y0), 0.f);
				if (y0 < e->lo) y0 = ty;
				if (y1 >= e->hi) y1 = ty;
				c = 0;
				for (int k = 0; k < 24; k += 8)
				{
					auto v = [&](int j, int l) { return float(back[size_t(j) * w + l] >> k & 255); };
					c |= uint32_t((v(y0, x0) * (1 - fx) + v(y0, x1) * fx) * (1 - fy) + (v(y1, x0) * (1 - fx) + v(y1, x1) * fx) * fy + .5f) << k;
				}
			}
			art->px[size_t(y) * pw + x] = uint32_t(alpha[i]) << 24 | c;
		}

	for (size_t q = 0; q < sh->lines.size(); q++)
	{
		const shape &l = *sh->lines[q];
		const style &st = STYLES[e->lines[q].look];
		// the colours of the old letters: what is unlike the background there
		auto unlike = [&](size_t i) {
			int d = 0;
			for (int k = 0; k < 24; k += 8)
				d += std::abs(int(tex[i] >> k & 255) - int(back[i] >> k & 255));
			return d;
		};
		int most = 0;
		for (size_t i = 0; i < tex.size(); i++)
			if (l.cover[i] >= 180)
				most = std::max(most, unlike(i));
		std::vector<uint32_t> inks;
		for (size_t i = 0; i < tex.size(); i++)
			if (l.cover[i] >= 180 && unlike(i) >= most * (st.bevel > 0 ? .2f : .7f))
				inks.push_back(tex[i]);
		if (inks.empty())
			continue;               // faded out
		std::sort(inks.begin(), inks.end(), [](uint32_t a, uint32_t b) { return light_of(a) < light_of(b); });
		uint32_t ramp[256];
		if (st.bevel > 0)
		{
			make_ramp(ramp, l.ink, l.tone, inks);
			// the flat front: on large letters the commonest colour of the old front, on small ones the
			// ink a little lighter than the middle that is least like the background
			uint32_t front = ramp[128];
			if (st.stroke > 2 * st.bevel + .7f)
			{
				int behind[3] = {}, count = 0, best = -1;
				for (size_t i = 0; i < tex.size(); i++)
					if (l.cover[i] >= 180)
					{
						count++;
						for (int k = 0; k < 3; k++)
							behind[k] += back[i] >> (8 * k) & 255;
					}
				for (size_t i = inks.size() / 2; i <= inks.size() * 7 / 10; i++)
				{
					int off = 2 * int(std::max({ inks[i] >> 16 & 255, inks[i] >> 8 & 255, inks[i] & 255 }));
					for (int k = 0; k < 3; k++)
						off += std::abs(int(inks[i] >> (8 * k) & 255) - behind[k] / count);
					if (off > best)
						best = off, front = inks[i];
				}
			}
			if (st.stroke > 2 * st.bevel + 3)
			{
				auto most_of = [](uint32_t c) { return std::max({ c >> 16 & 255, c >> 8 & 255, c & 255 }); };
				uint32_t bright = 0;             // the shaded edges are not the front
				for (uint32_t c : inks)
					bright = std::max(bright, most_of(c));
				std::unordered_map<uint32_t, int> times;
				for (size_t i = 0; i < tex.size(); i++)
					if (l.cover[i] == 255 && most_of(tex[i]) * 4 >= bright * 3 && std::abs(l.tone[(i / w * n + n / 2) * pw + i % w * n + n / 2] - 128) < 3 && ++times[tex[i]] > times[front])
						front = tex[i];
			}
			std::fill(ramp + 126, ramp + 131, front);
		}
		else
			std::fill(std::begin(ramp), std::end(ramp), inks[inks.size() / 2]);
		uint32_t under = e->lines[q].lit ? 255 : 0;
		for (size_t i = 0; i < art->px.size(); i++)
		{
			uint32_t in = l.ink[i], dark = l.shade[i];
			if (!in && !dark)
				continue;
			uint32_t p = art->px[i], top = ramp[l.tone[i]], c = p & 0xff000000;
			for (int k = 0; k < 24; k += 8)
			{
				uint32_t v = ((p >> k & 255) * (255 - dark) + under * dark) / 255;
				c |= ((top >> k & 255) * in + v * (255 - in) + 127) / 255 << k;
			}
			art->px[i] = c;
		}
	}
	keep(with_pal, art);
	return art;
}

std::shared_ptr<const grid_art> grid_text::find(const source &from, const uint32_t *pal, int n)
{
	if (from.w < 2 || from.h < 2 || from.w > 256)
		return nullptr;
	for (const plate &p : PLATES)
		if (p.w == from.w && p.h == from.h && p.texwidth == from.texwidth && p.bits8 == from.bits8)
			return find_plate(from, pal, n);
	if (from.h > 90 || from.bits8)
		return nullptr;
	// known by its first rows: enough to tell the letters apart, whatever hangs below them
	int rows = from.h >= 34 ? 32 : from.h >= 22 ? 22 : from.h;
	rows = from.bits4 ? (rows + 3) & ~3 : (rows + 1) & ~1;
	uint32_t bytes = uint32_t(rows) * from.texwidth * (from.bits4 ? 1 : 2), base = from.base & from.mask;
	if (base + bytes > from.mask)
		return nullptr;
	uint64_t key = hash_bytes(0xcbf29ce484222325ull, from.wave + base, bytes);
	const entry *e = std::lower_bound(std::begin(TABLE), std::end(TABLE), key, [](const entry &x, uint64_t k) { return x.hash < k; });
	if (e == std::end(TABLE) || e->hash != key)
		return nullptr;

	uint64_t look = (key ^ uint64_t(from.w) << 8 ^ uint64_t(from.h) << 16 ^ n) * 0x9e3779b97f4a7c15ull;
	uint64_t with_pal = hash_bytes(look, reinterpret_cast<const uint8_t *>(pal), 256 * 4);
	m_clock++;
	if (auto it = m_art.find(with_pal); it != m_art.end())
	{
		it->second.used = m_clock;
		return it->second.art;
	}

	// the game's texels
	int w = from.w, h = from.h;
	std::vector<uint32_t> tex(size_t(w) * h);
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
		{
			uint32_t alpha = 255, c;
			if (from.bits4)
			{
				c = from.wave[base + (y / 4) * (from.texwidth * 4) + ((x / 4) << 3) + ((y & 3) << 1) + ((x / 2) & 1)] >> (4 * (x & 1)) & 15;
				if (c == from.transparent)
					alpha = 0;
			}
			else
			{
				const uint8_t *p = from.wave + ((base + ((y / 2) * (from.texwidth * 2) + ((x / 2) << 2) + ((y & 1) << 1) + (x & 1)) * 2) & from.mask);
				c = p[0];
				alpha = p[1];
			}
			tex[size_t(y) * w + x] = alpha << 24 | (pal[c] & 0xffffff);
		}

	const style &st = STYLES[e->look];
	auto &sh = m_shapes[look];
	if (!sh)
	{
		auto s = std::make_shared<shape>();
		s->w = w; s->h = h; s->n = n;
		box b{ st.left, st.top, float(w) - st.right, st.top + st.cap };
		if (st.right < 0)
		{
			int x0 = w, x1 = 0;
			for (int y = 0; y < h; y++)
				for (int x = 0; x < w; x++)
					if (tex[size_t(y) * w + x] >> 24 >= 200)
						x0 = std::min(x0, x), x1 = std::max(x1, x + 1);
			b.x0 = float(x0); b.x1 = float(x1);
		}
		std::vector<letter> set;
		if (e->word < 0)
		{
			const glyph *g = glyph_of(e->c);
			bool whole = st.right >= 0 && (float(h) < st.cap * .8f || g->open);
			if (whole)
				b.y1 = float(h);
			set.push_back(place(*g, st, b, whole, false));
		}
		else
			for (const spot *p = WORDS[e->word]; p->c; p++)
				set.push_back(place(*glyph_of(p->c), st, { p->x0 - e->from, p->y0, p->x1 - e->from, p->y0 + st.cap }, false, true));
		s->draw(set, st, e->word >= 0);
		sh = s;
	}

	// The colours of the original's letter from dark to light, and of what is around it.
	auto light = [](uint32_t c) { return int(c >> 16 & 255) * 3 + int(c >> 8 & 255) * 6 + int(c & 255); };
	std::vector<uint32_t> inks;
	uint32_t strong = 0;
	uint64_t around[4] = {};
	for (int least = 180; least > 60 && inks.size() < 4; least -= 40)
	{
		inks.clear();
		for (size_t i = 0; i < tex.size(); i++)
			if (sh->cover[i] >= least && tex[i] >> 24 >= 128)
				inks.push_back(tex[i] & 0xffffff);
	}
	if (inks.empty())
		return nullptr;         // faded out, or not what it seems
	for (size_t i = 0; i < tex.size(); i++)
	{
		uint32_t al = tex[i] >> 24;
		strong = std::max(strong, al);
		if (sh->cover[i] < 8 && al >= 64)
		{
			for (int k = 0; k < 3; k++)
				around[k] += (tex[i] >> (8 * k) & 255) * al;
			around[3] += al;
		}
	}
	std::sort(inks.begin(), inks.end(), [&](uint32_t p, uint32_t q) { return light(p) < light(q); });
	inks.erase(inks.begin(), inks.begin() + size_t((e->c == '.' || e->c == ':' ? std::max(st.deep, .35f) : st.deep) * float(inks.size())));
	uint32_t shadow = 0;
	if (around[3])
		for (int k = 0; k < 3; k++)
			shadow |= uint32_t(around[k] / around[3]) << (8 * k);
	uint32_t ramp[256];
	make_ramp(ramp, sh->ink, sh->tone, inks);
	if (st.bevel <= 0)
		std::fill(std::begin(ramp), std::end(ramp), inks[inks.size() * 3 / 4]);

	auto art = std::make_shared<grid_art>();
	art->w = w; art->h = h; art->n = n;
	art->px.resize(sh->ink.size());
	for (size_t i = 0; i < art->px.size(); i++)
	{
		uint32_t in = sh->ink[i] * strong / 255, under = sh->shade[i] * (255 - in) / 255, all = in + under;
		if (!all)
			continue;
		uint32_t c = 0, top = ramp[sh->tone[i]];
		for (int k = 0; k < 24; k += 8)
			c |= ((top >> k & 255) * in + (shadow >> k & 255) * under) / all << k;
		art->px[i] = all << 24 | c;
	}
	if (m_art.size() >= 600)
		for (auto it = m_art.begin(); it != m_art.end();)
			it = m_clock - it->second.used > 300 ? m_art.erase(it) : std::next(it);
	m_art[with_pal] = { art, m_clock };
	return art;
}
