// The notice on the title screen, drawn again: see title_text.h.

#include "title_text.h"
#include "splash_kit.h"
#include "title_text_png.h"

#include <mutex>
#include <algorithm>
#include <vector>

namespace {

constexpr int W = 512, H = 400;
constexpr int NOTICE_TOP = 366, NOTICE_BOTTOM = 384;            // the rows Midway's line is in
constexpr uint64_t NOTICE = 0xe0ab1ce0d16abf7ull;            // FNV-1a of their pixels
constexpr int RED[3] = { 0xd4, 0x15, 0x1c }, LIGHT[3] = { 255, 170, 170 }, DARK[3] = { 90, 0, 4 };     // the site's red, lit and in shade

struct dot { uint8_t white, red, shadow, r, g, b; };    // how much of a pixel each covers, 0..255; the red's colour

// k times as fine as the game's picture
std::vector<dot> letters(int k)
{
	std::vector<dot> v;
	int w = 0, h = 0, f = TITLE_K % k ? 6 : TITLE_K / k;       // f x f points of the drawing to a pixel
	uint32_t *p = kh_png_read(title_text_png, sizeof title_text_png, &w, &h);
	if (p && w == W * TITLE_K && h == (TITLE_BOTTOM - TITLE_TOP) * TITLE_K)
	{
		int vw = W * k, vh = (TITLE_BOTTOM - TITLE_TOP) * k;
		v.resize(size_t(vw) * vh);
		for (int y = 0; y < vh; y++)
			for (int x = 0; x < vw; x++)
			{
				int white = 0, red = 0, shade = 0, shadow = 0;
				for (int j = 0; j < f; j++)
					for (int i = 0; i < f; i++)
					{
						uint32_t c = p[size_t((y * f + j) * TITLE_K / (k * f)) * w + (x * f + i) * TITLE_K / (k * f)];
						if (c >> 8 & 255) { red++; shade += c & 255; }
						else if (c >> 16 & 255) white++;
						else shadow += c & 255;
					}
				dot &d = v[size_t(y) * vw + x];
				d.white = uint8_t(white * 255 / (f * f));
				d.red = uint8_t(red * 255 / (f * f));
				d.shadow = uint8_t(shadow / (f * f));
				int s = red ? shade / red - 128 : 0;
				uint8_t *to[3] = { &d.r, &d.g, &d.b };
				for (int i = 0; i < 3; i++)
					*to[i] = uint8_t(RED[i] + ((s > 0 ? LIGHT : DARK)[i] - RED[i]) * std::abs(s) / 128);
			}
	}
	free(p);
	return v;
}

// How bright the title picture is, 0..255; 0: this isn't it. The one from the ROMs is known by
// its hash and then remembered, because the attract mode also fades it and adds sparks of light.
int brightness(const uint32_t *rows)
{
	static std::vector<uint32_t> known;
	constexpr int N = W * (NOTICE_BOTTOM - NOTICE_TOP);
	uint64_t hash = 0xcbf29ce484222325ull;
	for (int i = 0; i < N; i++)
		hash = (hash ^ rows[i]) * 0x100000001b3ull;
	if (hash == NOTICE)
	{
		if (known.empty())
			known.assign(rows, rows + N);
		return 255;
	}
	if (known.empty())
		return 0;
	// Midway's letters must all have one brightness, and the rest be no darker than it was
	int count[256] = {}, inked = 0;
	for (int i = 0; i < N; i++)
		if ((known[i] & 0xf0f0f0) == 0xf0f0f0)
		{
			count[rows[i] >> 8 & 255]++;
			inked++;
		}
	int level = 0;
	for (int half = 0; level < 255 && (half += count[level]) * 2 < inked; level++) { }
	if (level < 4)
		return 0;
	int off = 0, dark = 0;
	int64_t around = 0;
	for (int i = 0; i < N; i++)
	{
		int now = rows[i] >> 8 & 255, was = int(known[i] >> 8 & 255);
		if ((known[i] & 0xf0f0f0) == 0xf0f0f0)
			off += std::abs(now - level) > 12;
		else
		{
			dark += now < was * level / 255 - 6;
			around += now;
		}
	}
	if (off > inked / 25 || dark > N / 50 || around * 2 > int64_t(level) * (N - inked))
		return 0;
	return level;
}

}

bool title_text(const bitmap_rgb32 &in, bitmap_rgb32 &out)
{
	static std::mutex mx;        // the game's thread or the one that shows pictures
	std::lock_guard<std::mutex> lock(mx);
	int n = in.w / W;
	if (n < 1 || in.w != W * n || in.h != H * n)
		return false;
	auto at = [&](int x, int y) { return in.data[size_t(y) * n * in.w + size_t(x) * n] & 0xffffff; };
	static std::vector<uint32_t> rows(size_t(W) * (NOTICE_BOTTOM - NOTICE_TOP));
	for (int y = NOTICE_TOP; y < NOTICE_BOTTOM; y++)
		for (int x = 0; x < W; x++)
			rows[size_t(y - NOTICE_TOP) * W + x] = at(x, y);
	int level = brightness(rows.data());
	if (!level)
		return false;

	int k = n == 3 ? 6 : n > 4 ? n : 4;         // a multiple of n, fine enough for the letters
	static int have = 0;
	static std::vector<dot> cover;
	if (have != k)
	{
		cover = letters(k);
		have = k;
	}
	if (cover.empty())
		return false;
	int w = W * k, r = k / n;
	if (out.w != w || out.h != H * k)
		out.resize(w, H * k);
	for (int y = 0; y < in.h; y++)
	{
		uint32_t *to = &out.data[size_t(y) * r * w];
		const uint32_t *from = &in.data[size_t(y) * in.w];
		int row = y / n;
		if (row >= NOTICE_TOP && row < NOTICE_BOTTOM)
		{
			// Midway's letters off first: each column from the row over them to the one under
			int part = row - NOTICE_TOP + 1, all = NOTICE_BOTTOM - NOTICE_TOP + 1;
			for (int x = 0; x < W; x++)
			{
				uint32_t a = at(x, NOTICE_TOP - 1), b = at(x, NOTICE_BOTTOM), c = 0;
				for (int s : { 16, 8, 0 })
					c |= uint32_t((int(a >> s & 255) * (all - part) + int(b >> s & 255) * part) / all) << s;
				std::fill_n(to + x * k, k, c);
			}
		}
		else
			for (int x = 0; x < in.w; x++)
				std::fill_n(to + x * r, r, from[x]);
		for (int j = 1; j < r; j++)
			std::copy_n(to, w, to + size_t(j) * w);
	}
	for (size_t i = 0; i < cover.size(); i++)
	{
		const dot &d = cover[i];
		if (!(d.white | d.red | d.shadow))
			continue;
		uint32_t &c = out.data[size_t(TITLE_TOP) * k * w + i], mixed = 0;
		int left = 255 - d.white - d.red, behind = left * (255 - d.shadow) / 255;
		const int ink[3] = { d.r, d.g, d.b };
		for (int b = 0; b < 3; b++)
		{
			int s = 16 - b * 8;
			int v = (int(c >> s & 255) * behind + (255 * d.white + ink[b] * d.red) / 255 * level) / 255;
			mixed |= uint32_t(std::clamp(v, 0, 255)) << s;
		}
		c = mixed;
	}
	return true;
}
