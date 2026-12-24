/* Killers' Heaven splash kit: timing, placing and a small PNG reader. Plain C99 or C++, no
 * libraries. SPEC.md says how to use it. Ports that have stb_image can use that instead of
 * kh_png_read. Our own code: killersheaven. */
#ifndef KH_SPLASH_KIT_H
#define KH_SPLASH_KIT_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define KH_SPLASH_MS 3000
#define KH_FADE_MS 400

/* brightness at ms since the splash began, 0..256; -1 when it's over */
static inline int kh_splash_level(int ms)
{
	if (ms >= KH_SPLASH_MS)
		return -1;
	if (ms < 0)
		ms = 0;
	if (ms < KH_FADE_MS)
		return ms * 256 / KH_FADE_MS;
	if (ms > KH_SPLASH_MS - KH_FADE_MS)
		return (KH_SPLASH_MS - ms) * 256 / KH_FADE_MS;
	return 256;
}

/* the largest place for a pw x ph picture in a ww x wh window, centred: x, y, w, h */
static inline void kh_splash_fit(int pw, int ph, int ww, int wh, int out[4])
{
	int w = ww, h = (int)((int64_t)ww * ph / pw);
	if (h > wh)
	{
		h = wh;
		w = (int)((int64_t)wh * pw / ph);
	}
	out[0] = (ww - w) / 2;
	out[1] = (wh - h) / 2;
	out[2] = w;
	out[3] = h;
}

/* 0xRRGGBB at a brightness of 0..256 */
static inline uint32_t kh_splash_fade(uint32_t c, int level)
{
	return (((c & 0xff00ff) * (uint32_t)level >> 8) & 0xff00ff) | (((c & 0x00ff00) * (uint32_t)level >> 8) & 0x00ff00);
}

/* ---- PNG: 8-bit RGB, not interlaced, which is what make_splash.py writes */

typedef struct { const uint8_t *in; size_t n, at; uint32_t bits; int have, bad; } kh_bits;

static inline uint32_t kh_take(kh_bits *b, int n)
{
	uint32_t v;
	while (b->have < n)
	{
		if (b->at >= b->n)
		{
			b->bad = 1;
			return 0;
		}
		b->bits |= (uint32_t)b->in[b->at++] << b->have;
		b->have += 8;
	}
	v = b->bits & ((1u << n) - 1);
	b->bits >>= n;
	b->have -= n;
	return v;
}

typedef struct { uint16_t count[16], sym[288]; } kh_codes;

static inline void kh_make_codes(kh_codes *c, const uint8_t *len, int n)
{
	uint16_t at[16];
	int i;
	memset(c, 0, sizeof *c);
	for (i = 0; i < n; i++)
		c->count[len[i]]++;
	c->count[0] = 0;
	at[0] = at[1] = 0;
	for (i = 1; i < 15; i++)
		at[i + 1] = (uint16_t)(at[i] + c->count[i]);
	for (i = 0; i < n; i++)
		if (len[i])
			c->sym[at[len[i]]++] = (uint16_t)i;
}

static inline int kh_symbol(kh_bits *b, const kh_codes *c)
{
	int code = 0, first = 0, index = 0, len;
	for (len = 1; len < 16; len++)
	{
		int count = c->count[len];
		code |= (int)kh_take(b, 1);
		if (code - count < first)
			return c->sym[index + code - first];
		index += count;
		first = (first + count) << 1;
		code <<= 1;
	}
	b->bad = 1;
	return 256;
}

/* zlib data into exactly `size` bytes; 0 if anything is wrong */
static inline int kh_inflate(const uint8_t *in, size_t n, uint8_t *out, size_t size)
{
	static const uint16_t LB[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
	static const uint8_t LX[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
	static const uint16_t DB[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
	static const uint8_t ORDER[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
	kh_bits b;
	size_t at = 0;
	int last = 0;
	memset(&b, 0, sizeof b);
	b.in = in;
	b.n = n;
	b.at = 2;                                       /* past the zlib header */
	while (!last && !b.bad)
	{
		uint8_t len[320];
		kh_codes lit, dist;
		int type, i;
		last = (int)kh_take(&b, 1);
		type = (int)kh_take(&b, 2);
		if (type == 0)
		{
			size_t k;
			b.bits = 0;
			b.have = 0;
			if (b.at + 4 > n)
				return 0;
			k = b.in[b.at] | (size_t)b.in[b.at + 1] << 8;
			b.at += 4;
			if (k > n - b.at || k > size - at)
				return 0;
			memcpy(out + at, in + b.at, k);
			b.at += k;
			at += k;
			continue;
		}
		if (type == 1)
		{
			for (i = 0; i < 288; i++)
				len[i] = (uint8_t)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
			kh_make_codes(&lit, len, 288);
			memset(len, 5, 30);
			kh_make_codes(&dist, len, 30);
		}
		else if (type == 2)
		{
			int nl = (int)kh_take(&b, 5) + 257, nd = (int)kh_take(&b, 5) + 1, nc = (int)kh_take(&b, 4) + 4;
			memset(len, 0, sizeof len);
			for (i = 0; i < nc; i++)
				len[ORDER[i]] = (uint8_t)kh_take(&b, 3);
			kh_make_codes(&lit, len, 19);
			for (i = 0; i < nl + nd && !b.bad;)
			{
				int s = kh_symbol(&b, &lit), again;
				uint8_t v = 0;
				if (s < 16)
				{
					len[i++] = (uint8_t)s;
					continue;
				}
				if (s == 16)
				{
					if (!i)
						return 0;
					v = len[i - 1];
				}
				again = s == 16 ? 3 + (int)kh_take(&b, 2) : s == 17 ? 3 + (int)kh_take(&b, 3) : 11 + (int)kh_take(&b, 7);
				if (i + again > nl + nd)
					return 0;
				while (again--)
					len[i++] = v;
			}
			if (b.bad || nl > 286 || nd > 30)
				return 0;
			kh_make_codes(&dist, len + nl, nd);
			kh_make_codes(&lit, len, nl);
		}
		else
			return 0;
		while (!b.bad)
		{
			int s = kh_symbol(&b, &lit);
			size_t k, back;
			if (s < 256)
			{
				if (at >= size)
					return 0;
				out[at++] = (uint8_t)s;
				continue;
			}
			if (s == 256)
				break;
			if (s > 285)
				return 0;
			k = LB[s - 257] + kh_take(&b, LX[s - 257]);
			s = kh_symbol(&b, &dist);
			if (s > 29)
				return 0;
			back = DB[s] + kh_take(&b, s < 4 ? 0 : s / 2 - 1);
			if (back > at || k > size - at)
				return 0;
			for (; k--; at++)
				out[at] = out[at - back];
		}
	}
	return !b.bad && at == size;
}

/* 0xRRGGBB pixels, top row first, to free() after use; NULL if it can't be read */
static inline uint32_t *kh_png_read(const uint8_t *png, size_t n, int *w, int *h)
{
	uint8_t *z = NULL, *raw = NULL;
	uint32_t *pic = NULL;
	size_t zn = 0, at = 8, row, x, y;
	*w = *h = 0;
	if (n < 8 || memcmp(png, "\x89PNG\r\n\x1a\n", 8) || !(z = (uint8_t *)malloc(n)))
		return NULL;
	while (at + 12 <= n)
	{
		const uint8_t *c = png + at;
		size_t k = (size_t)c[0] << 24 | (size_t)c[1] << 16 | (size_t)c[2] << 8 | c[3];
		if (k > n - at - 12)
			break;
		if (!memcmp(c + 4, "IHDR", 4) && k == 13 && c[16] == 8 && c[17] == 2 && !c[20])
		{
			*w = c[10] << 8 | c[11];                /* up to 65535 */
			*h = c[14] << 8 | c[15];
		}
		else if (!memcmp(c + 4, "IDAT", 4))
		{
			memcpy(z + zn, c + 8, k);
			zn += k;
		}
		at += 12 + k;
	}
	row = (size_t)*w * 3;
	if (*w && *h && (raw = (uint8_t *)malloc((row + 1) * *h)) && kh_inflate(z, zn, raw, (row + 1) * *h)
		&& (pic = (uint32_t *)malloc((size_t)*w * *h * 4)))
		for (y = 0; y < (size_t)*h; y++)
		{
			uint8_t *p = raw + y * (row + 1) + 1, *up = y ? p - row - 1 : NULL;
			int f = p[-1];
			for (x = 0; x < row; x++)
			{
				int a = x >= 3 ? p[x - 3] : 0, b = up ? up[x] : 0, c = up && x >= 3 ? up[x - 3] : 0;
				int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
				p[x] = (uint8_t)(p[x] + (f == 1 ? a : f == 2 ? b : f == 3 ? (a + b) / 2
					: f == 4 ? (pa <= pb && pa <= pc ? a : pb <= pc ? b : c) : 0));
			}
			for (x = 0; x < (size_t)*w; x++)
				pic[y * *w + x] = (uint32_t)p[x * 3] << 16 | (uint32_t)p[x * 3 + 1] << 8 | p[x * 3 + 2];
		}
	free(raw);
	free(z);
	return pic;
}

#endif
