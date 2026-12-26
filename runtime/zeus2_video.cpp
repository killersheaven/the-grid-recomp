// Our own Midway Zeus 2 video chip. See zeus2_video.h.
//
// What the registers and commands mean comes from MAME's zeus2.cpp (Aaron
// Giles, Ted Green; BSD-3-Clause, see LICENSE-MAME.txt), the MAME Wiki and
// our own findings in ZEUS2.md. zeus2_replay compares this code with the
// MAME-derived chip on recorded frames.
//
// Drawing is queued: polygons and frame clears go into one list, and flush()
// runs it with every worker owning its own rows of the frame memory, so the
// order within a row, and the picture, never depend on the thread count.

#include "zeus2_video.h"
#include "spin_hint.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace {

constexpr uint32_t WAVE_BYTES = zeus2_video::WAVE_BLOCKS * 8;

uint32_t rgb555(uint32_t c) { return ((c & 0x7c00) << 9) | ((c & 0x3e0) << 6) | ((c & 0x1f) << 3); }
float as_float(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }

// TMS320C3x single: signed exponent, sign, 23-bit two's complement mantissa
float c3x_float(uint32_t v)
{
	int32_t man = int32_t(v << 8);
	int32_t exp = int32_t(v) >> 24;
	if (man == 0 && exp == -128)
		return 0.0f;
	uint32_t bits = (man >= 0)
		? uint32_t((exp + 127) << 23) + uint32_t(man >> 8)
		: 0x80000000u + uint32_t((exp + 127) << 23) + (((0u - uint32_t(man)) >> 8) & 0x00ffffffu);
	return as_float(bits);
}

int lo16(uint32_t v) { return int16_t(v); }
int hi16(uint32_t v) { return int16_t(v >> 16); }

// nearest pixel edge, halves go down
int edge(float v)
{
	int r = int(std::floor(v));
	return r + (v - float(r) > 0.5f);
}

// c * s / 256 on each byte
uint32_t scale8(uint32_t c, uint32_t s)
{
	return (((c & 0xff00ff) * s >> 8) & 0xff00ff) | (((c & 0x00ff00) * s >> 8) & 0x00ff00);
}
uint32_t add_sat(uint32_t a, uint32_t b)
{
	uint32_t rb = (a & 0xff00ff) + (b & 0xff00ff), g = (a & 0xff00) + (b & 0xff00);
	uint32_t over_rb = rb & 0x1000100, over_g = g & 0x10000;    // a byte that ran over becomes ff
	return ((rb | (over_rb - (over_rb >> 8))) & 0xff00ff) | ((g | (over_g - (over_g >> 8))) & 0xff00);
}
// frame memory keeps whatever 32 bits were written; a picture is 24-bit
void copy_masked(const uint32_t *from, size_t n, uint32_t *to)
{
	for (size_t i = 0; i < n; i++)
		to[i] = from[i] & 0xffffff;
}

// c * s / 256 on each byte, s from 0 and past 256
uint32_t brighten(uint32_t c, uint32_t s)
{
	uint32_t out = 0;
	for (int sh = 0; sh < 24; sh += 8)
		out |= std::min<uint32_t>(((c >> sh) & 0xff) * s >> 8, 0xff) << sh;
	return out;
}

// bilinear, per byte: ((c00 (256-u) + c01 u) (256-v) + (c10 (256-u) + c11 u) v) >> 16,
// red and blue side by side in 32-bit lanes of one 64-bit value
uint32_t mix(uint32_t c00, uint32_t c01, uint32_t c10, uint32_t c11, uint32_t u, uint32_t v)
{
	auto rb = [](uint32_t c) { return uint64_t(c & 0xff) | (uint64_t((c >> 16) & 0xff) << 32); };
	uint64_t iu = 256 - u, iv = 256 - v;
	uint64_t top = rb(c00) * iu + rb(c01) * u, bot = rb(c10) * iu + rb(c11) * u;
	uint64_t r_b = (top * iv + bot * v) >> 16;
	uint32_t gt = ((c00 >> 8) & 0xff) * uint32_t(iu) + ((c01 >> 8) & 0xff) * u;
	uint32_t gb = ((c10 >> 8) & 0xff) * uint32_t(iu) + ((c11 >> 8) & 0xff) * u;
	uint32_t g = (gt * uint32_t(iv) + gb * v) >> 16;
	return uint32_t(r_b & 0xff) | (uint32_t((r_b >> 32) & 0xff) << 16) | (g << 8);
}

enum texels { SOLID, BPP4, BPP8, BPP8_ALPHA, RGB555, BPP8_TALL, ART };

// byte offset of a texel; every format is stored in small blocks
template <int T> uint32_t texel_at(uint32_t y, uint32_t x, uint32_t w)
{
	if constexpr (T == BPP4)        // two 4x2 blocks stacked in 8 bytes; w is halved
		return (y / 4) * (w * 4) + ((x / 4) << 3) + ((y & 3) << 1) + ((x / 2) & 1);
	else if constexpr (T == BPP8)   // 4x2
		return (y / 2) * (w * 2) + ((x / 4) << 3) + ((y & 1) << 2) + (x & 3);
	else if constexpr (T == BPP8_TALL) // 2x4
		return (y / 4) * (w * 4) + ((x / 2) << 3) + ((y & 3) << 1) + (x & 1);
	else                            // 2x2 of 16 bits
		return ((y / 2) * (w * 2) + ((x / 2) << 2) + ((y & 1) << 1) + (x & 1)) * 2;
}

}

struct zeus2_video::material
{
	uint32_t pal;
	uint32_t texbase;       // bytes
	int texwidth;
	int texels;
	uint32_t solid;
	uint32_t transparent;   // palette index not drawn, 100 = none
	uint32_t src_alpha, dst_alpha;
	int32_t depth_floor;
	bool blend, depth_test, depth_write, depth_far;
	bool lit;               // multiply by the vertices' brightness
	bool flat;              // the 2D layer: drawn on the native grid at any scale
	int32_t half;           // half a texel (128) with the cabinet rules, else 0
	std::shared_ptr<const grid_art> art;    // ART: the letter drawn again (grid_text.h)
};

struct zeus2_video::op
{
	// a triangle, or with mat < 0 a fill of `count` native pixels from `row`:`col`
	int mat;
	int row, col;
	uint32_t count, color;
	int32_t depth;
	int left, right, top, bottom;
	float x1, y1, x2, y2;
	float p[5], dx[5], dy[5];
	float slope13, slope12, slope23;
};

struct zeus2_video::pool
{
	explicit pool(int n) : size(n)
	{
		for (int i = 1; i < n; i++)
			threads.emplace_back([this, i] {
				for (uint32_t seen = 0;;)
				{
					for (int k = 0; k < 2000 && gen.load(std::memory_order_acquire) == seen; k++)
						spin_hint();
					gen.wait(seen, std::memory_order_acquire);
					seen = gen.load(std::memory_order_acquire);
					if (quit)
						return;
					job(i);
					left.fetch_sub(1, std::memory_order_release);
				}
			});
	}
	~pool()
	{
		quit = true;
		gen.fetch_add(1);
		gen.notify_all();
		for (auto &t : threads)
			t.join();
	}
	void run(std::function<void(int)> f)
	{
		job = std::move(f);
		left.store(size - 1, std::memory_order_relaxed);
		gen.fetch_add(1, std::memory_order_release);
		gen.notify_all();
		job(0);
		while (left.load(std::memory_order_acquire))
			std::this_thread::yield();
	}
	int size;
	std::vector<std::thread> threads;
	std::function<void(int)> job;
	std::atomic<uint32_t> gen{ 0 };
	std::atomic<int> left{ 0 };
	std::atomic<bool> quit{ false };
};

zeus2_video::zeus2_video(int scale, int threads)
	: m_n(std::max(scale, 1))
	, m_wave(new uint32_t[WAVE_BLOCKS * 2]())
	, m_color(new uint32_t[size_t(FRAME_W) * ALL_ROWS * m_n * m_n]())
	, m_depth(new int32_t[size_t(FRAME_W) * ALL_ROWS * m_n * m_n]())
{
	if (threads <= 0)
		threads = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 16);
	m_pool = std::make_unique<pool>(threads);
	m_thread = std::thread([this] { render_loop(); });
}

zeus2_video::~zeus2_video()
{
	wait_idle();
	{
		std::lock_guard<std::mutex> lock(m_mx);
		m_quit = true;
		m_cv.notify_all();
	}
	m_thread.join();
}

void zeus2_video::load(const state &st, const uint32_t *wave, const uint32_t *color, const int32_t *depth)
{
	flush();
	s = st;
	m_pal_new = true;
	memcpy(m_wave.get(), wave, WAVE_BYTES);
	size_t w = size_t(FRAME_W) * m_n;
	for (size_t y = 0; y < size_t(FRAME_ROWS) * m_n; y++)
		for (size_t x = 0; x < w; x++)
		{
			size_t from = y / m_n * FRAME_W + x / m_n;
			m_color[y * w + x] = color[from] & 0xffffff;
			m_depth[y * w + x] = depth[from];
		}
}

void zeus2_video::take_over(zeus2_video &from)
{
	from.flush();
	flush();
	s = from.s;
	std::copy(std::begin(from.m_mesh), std::end(from.m_mesh), m_mesh);
	m_flat_native = from.m_flat_native;
	m_cabinet = from.m_cabinet;
	m_lighting = from.m_lighting;
	m_sharp_text = from.m_sharp_text;
	m_tween_limit = from.m_tween_limit;
	unknown = from.unknown;
	m_pal_new = true;
	m_last_pal = nullptr;
	memcpy(m_wave.get(), from.m_wave.get(), WAVE_BYTES);
	size_t w = size_t(FRAME_W) * m_n, fw = size_t(FRAME_W) * from.m_n;
	for (size_t y = 0; y < size_t(FRAME_ROWS) * m_n; y++)
	{
		size_t row = y * from.m_n / m_n * fw;
		for (size_t x = 0; x < w; x++)
		{
			m_color[y * w + x] = from.m_color[row + x * from.m_n / m_n];
			m_depth[y * w + x] = from.m_depth[row + x * from.m_n / m_n];
		}
	}
	set_recording(from.m_recording);
	m_auto_tween = from.m_auto_tween;
	m_auto_t = from.m_auto_t;
}

void zeus2_video::note(uint32_t what)
{
	for (auto &u : unknown)
		if (u[0] == what)
		{
			u[1]++;
			return;
		}
	unknown.push_back({ what, 1 });
}

// ---------------------------------------------------------------- registers

uint32_t zeus2_video::read(uint32_t offset, bool vblank, int vpos) const
{
	offset &= 0x7f;
	switch (offset)
	{
	case 0x00: return 0x20;                     // input FIFO empty: never fills here
	case 0x01: return vblank ? 0x04 : 0;        // only vblank; the busy bits never show
	case 0x07: return 0x10451998;               // the self-test checks this (chip id or date)
	case 0x54:                                  // line counter, in lines of one field
		return uint32_t(vpos >> ((((s.reg[0x39] >> 16) & 0xfff) >= 0x100) ? 1 : 0)) << 16;
	default: return s.reg[offset];
	}
}

void zeus2_video::write(uint32_t offset, uint32_t data)
{
	offset &= 0x7f;
	uint32_t old = s.reg[offset];
	s.reg[offset] = data;
	switch (offset)
	{
	case 0x08:
		s.reg[0x18]++;      // input FIFO read counter: one per word taken
		fifo_word(data);
		break;
	case 0x10:      // display on: the video timing sets the drawing window
		if (data & 0x20)
		{
			s.clip[0] = 0;
			s.clip[1] = int(s.reg[0x34] & 0xffff) - int(s.reg[0x33] >> 16) - 1;
			s.clip[2] = 0;
			s.clip[3] = int(s.reg[0x35] & 0xffff);
			if (((s.reg[0x39] >> 16) & 0xfff) >= 0x100)
				note(0x1039);   // double-height mode, not used by The Grid
		}
		break;
	case 0x20:
		render_reg(data >> 24, data & 0xffffff);
		break;
	case 0x40: case 0x41: case 0x48: case 0x49: case 0x4e:
		if (offset == 0x41)
			s.reg[0x41] &= 0x1fff03ff;
		if ((offset & 0xf) == (s.reg[0x4e] & 0xf))
			wave_port(offset, old);
		break;
	case 0x50: case 0x51: case 0x58: case 0x59: case 0x5a: case 0x5b: case 0x5e:
		if ((offset & 0xf) == (s.reg[0x5e] & 0xf))
			frame_port(offset, old);
		break;
	case 0x60: case 0x61: case 0x62: case 0x63:
		s.trans[offset & 3] = c3x_float(data);
		break;
	}
}

void zeus2_video::render_reg(uint32_t which, uint32_t value)
{
	if (which < 0x50)
		s.render[which] = value;
	switch (which)
	{
	case 0x01: s.clip[1] = s.render[1] = value & 0xfff; break;
	case 0x02: s.clip[3] = s.render[2] = value & 0xfff; break;
	case 0x05: s.texbase = value % WAVE_BLOCKS; break;
	case 0x08: load_palette(&m_wave[2 * (s.render[9] % WAVE_BLOCKS)], value); break;
	}
}

// 40-4E: access to wave RAM, where models, textures, palettes and microcode live
void zeus2_video::wave_port(uint32_t offset, uint32_t old)
{
	bool step = s.reg[0x4e] & 0x40;
	auto next = [&] {
		if (step)
		{
			uint32_t a = s.reg[0x41] + 1;
			s.reg[0x41] = (a + ((a & 0x400) << 6)) & ~0xfc00u;
		}
	};
	if (offset == 0x41 && step)
		s.reg[0x41] = old;
	uint32_t *p = wave(s.reg[0x41]);
	switch ((s.reg[0x40] >> 16) & 0xf)
	{
	case 0: case 1:
		break;
	case 2:
		s.reg[0x48] = p[0];
		s.reg[0x49] = p[1];
		next();
		break;
	case 4:
		load_palette(p, s.reg[0x40]);
		break;
	case 5:
		if ((s.reg[0x40] >> 24) < 0xc0)     // from C0 up it is a constant table, not a program
		{
			// Each of the game's programs draws one kind of polygon record.
			s.ucode = s.reg[0x41];
			s.z_offset = s.ucode == 0x15d || s.ucode == 0x1d5;
			switch (s.ucode)
			{
			case 0x037: s.quad_words = 14; break;
			case 0x0b3: s.quad_words = 12; break;
			case 0x266: s.quad_words = 8; break;
			case 0x343: s.quad_words = 512; break;
			default: s.quad_words = 10; break;
			}
		}
		else
			memcpy(s.light_table, p, sizeof s.light_table);
		break;
	case 9:
		if (p[0] != s.reg[0x48] || p[1] != s.reg[0x49])
		{
			flush();        // queued polygons still use the old texture
			p[0] = s.reg[0x48];
			p[1] = s.reg[0x49];
		}
		next();
		break;
	default:
		note(0x4000 + ((s.reg[0x40] >> 16) & 0xf));
	}
}

// 50-5E: access to the frame memory (colour and depth)
void zeus2_video::frame_port(uint32_t offset, uint32_t old)
{
	if (offset == 0x51 && (s.reg[0x5e] & 0x40))
		s.reg[0x51] = old;
	auto address = [&] { return (((s.reg[0x51] & 0x3ff0000) >> 7) | (s.reg[0x51] & 0x1ff)) << 1; };
	switch ((s.reg[0x50] >> 16) & 0xf)
	{
	case 0:
		break;
	case 1:
		if (s.reg[0x51] == 0x00400000)
		{
			if (s.reg[0x5e] & 0x20)
			{
				s.fill_color = s.reg[0x58] & 0xffffff;
				s.fill_depth = int32_t(((s.reg[0x59] & 0xffff) << 8) | (s.reg[0x58] >> 24));
			}
			else
			{
				s.fill_color = s.reg[0x58];
				s.fill_depth = int32_t((s.reg[0x5a] & 0xffff) << 8);
			}
		}
		break;
	case 2:
	{
		flush();
		uint32_t a = address() & (FRAME_W * FRAME_ROWS - 1);
		size_t at = size_t(a / FRAME_W) * m_n * FRAME_W * m_n + a % FRAME_W * m_n;
		s.reg[0x58] = m_color[at];
		s.reg[0x59] = m_color[at + m_n];
		s.reg[0x5a] = uint32_t(m_depth[at]);
		if (s.reg[0x5e] & 0x40)
		{
			uint32_t b = s.reg[0x51] + 1;
			s.reg[0x51] = (b + ((b & 0x200) << 7)) & ~0xfe00u;
		}
		break;
	}
	case 8:
	{
		op o = {};
		o.mat = -1;
		uint32_t a = address() & (FRAME_W * FRAME_ROWS - 1);
		o.count = ((s.reg[0x50] & 0xffff) + 1) * 16;
		if (s.reg[0x50] & 0x10000)
		{
			a = 0;
			o.count = FRAME_W * FRAME_ROWS;
		}
		o.row = a / FRAME_W;
		o.col = a % FRAME_W;
		o.color = s.fill_color & 0xffffff;
		o.depth = s.fill_depth;
		if (o.col == 0 && o.count == FRAME_W * 400)
			m_text.next_frame();
		if (m_recording)
		{
			// A clear of a whole 512x400 picture starts the next picture's list; the
			// game does it part way through a vsync frame (ZEUS2.md 47)
			if (o.col == 0 && o.count == FRAME_W * 400)
			{
				next_record();
				if (m_auto_tween)
				{
					// the last two records are complete: draw the picture between
					// them now, alongside the game's drawing so far
					m_ticket = {};
					int row;
					if (tween_build(m_auto_t, row))
					{
						submit();
						m_ticket = { true, m_submitted, row };
					}
				}
				record &r = m_rec[m_cur];
				r.clear_ok = true;
				r.clear_row = o.row;
				r.clear_color = o.color;
				r.clear_depth = o.depth;
			}
			m_rec[m_cur].fills++;
		}
		m_build.ops.push_back(o);
		rows_used(o.row, o.row + int((o.col + o.count + FRAME_W - 1) / FRAME_W));
		break;
	}
	case 9:
	{
		uint32_t n = (s.reg[0x50] & 0xffff) + 1;
		if (n > 1)
			s.reg[0x5e] |= 0x40;
		while (n--)
			frame_write();
		break;
	}
	default:
		note(0x5000 + ((s.reg[0x50] >> 16) & 0xf));
	}
}

// one step of the frame port: two pixels, or one with its depth
void zeus2_video::frame_write()
{
	m_rec[m_cur].writes = true;
	flush();
	uint32_t a = (((s.reg[0x51] & 0x3ff0000) >> 7) | (s.reg[0x51] & 0x1ff)) << 1;
	a &= FRAME_W * FRAME_ROWS - 1;
	size_t w = size_t(FRAME_W) * m_n;
	size_t at = size_t(a / FRAME_W) * m_n * w + a % FRAME_W * m_n;
	auto put = [&](auto *mem, size_t p, auto v) {
		for (int y = 0; y < m_n; y++)
			std::fill_n(mem + p + y * w, m_n, v);
	};
	uint32_t en = s.reg[0x57];
	bool mode24 = s.reg[0x5e] & 0x20;
	// all 32 bits are kept: the boot memory test writes AAAAAAAA and reads it
	// back (pictures leave out the top byte)
	if (en & 1)
		put(m_color.get(), at, s.reg[0x58]);
	if (en & 4)
		put(m_color.get(), at + m_n, s.reg[mode24 ? 0x5a : 0x59]);
	if (!mode24 && (en & 0x10))
		put(m_depth.get(), at, int32_t(s.reg[0x5a]));
	if (s.reg[0x5e] & 0x40)
	{
		uint32_t b = s.reg[0x51] + 1;
		s.reg[0x51] = (b + ((b & 0x200) << 7)) & ~0xfe00u;
	}
}

void zeus2_video::load_palette(const uint32_t *src, uint32_t ctrl)
{
	m_rec_pal_new = true;
	m_pal_new = true;
	uint32_t at = (ctrl >> 24) << 1;
	uint32_t n = ((ctrl & 0xffff) + 1) * 4;
	for (uint32_t i = 0; i < n && at + i < 0x100; i++)
		s.palette[at + i] = rgb555(src[i / 2] >> (i & 1 ? 16 : 0));
}

// ---------------------------------------------------------------- commands

void zeus2_video::fifo_word(uint32_t data)
{
	s.fifo[s.fifo_words++] = data;
	if (command(s.fifo, s.fifo_words) || s.fifo_words == 20)
		s.fifo_words = 0;
}

// true when the command is complete
bool zeus2_video::command(const uint32_t *d, uint32_t words)
{
	auto floats = [&](float *to, int from, int n) {
		for (int i = 0; i < n; i++)
			to[i] = c3x_float(d[from + i]);
	};
	uint32_t cmd = d[0] >> 24, reg = (d[0] >> 16) & 0x7f;
	if (cmd == 0x00 && reg == 0)
		return true;
	switch (cmd)
	{
	case 0x00: case 0x05:       // register write
		if (words < 2) return false;
		if (reg != 0x08)
			write(reg, d[1]);
		return true;
	case 0x07:                  // matrix and position
		if (words < 13) return false;
		floats(&s.matrix[0][0], 1, 9);
		floats(s.trans, 10, 3);
		return true;
	case 0x08:                  // the same with one more value in front
		if (words < 14) return false;
		s.trans[3] = c3x_float(d[1]);
		floats(&s.matrix[0][0], 2, 9);
		floats(s.trans, 11, 3);
		return true;
	case 0x10: case 0x15: case 0x16:    // position
		if (words < 4) return false;
		floats(s.trans, 1, 3);
		return true;
	case 0x14: case 0x1c:       // fade and depth offset
		if (words < 3) return false;
		floats(s.light + 1, 1, 2);
		return true;
	case 0x1b:                  // light direction
		if (words < 4) return false;
		floats(s.light, 1, 3);
		return true;
	case 0x1d:                  // depth offset
		if (words < 2) return false;
		s.light[2] = c3x_float(d[1]);
		return true;
	case 0x17: case 0x23: case 0x24:    // draw a model from wave RAM
		if (words < 2) return false;
		{
			size_t first = m_rec[m_cur].polys.size();
			model(d[1], d[0] & 0xffff);
			if (m_recording)
				group_draw(d[1], first);
		}
		return true;
	case 0x25: case 0x31: case 0x32:    // wait for the renderer
		return true;
	case 0xb7:                  // blend between two poses of a mesh
		if (words < 2) return false;
		s.interp = c3x_float(d[1]);
		return true;
	default:
		note(cmd);
		return true;
	}
}

void zeus2_video::model(uint32_t addr, uint32_t count)
{
	if (!addr)
		return;
	uint32_t base = (addr & 0x3ff) + ((addr >> 16) & 0x7ff) * 1024;
	uint32_t d[512];
	int have = 0;
	uint32_t tex = 0;
	for (uint32_t i = 0; i <= count; i++)
	{
		const uint32_t *p = &m_wave[2 * ((base + i) % WAVE_BLOCKS)];
		d[have++] = p[0];
		d[have++] = p[1];
		uint32_t cmd = d[0] >> 24;
		bool poly = cmd == 0x38 || cmd == 0x2d || cmd == 0xa7 || cmd == 0xaf;
		if (have != (poly ? s.quad_words : 2))
			continue;
		s.reg[0x19] += have;
		have = 0;
		switch (cmd)
		{
		case 0x00: case 0x21: case 0x22:    // texture
			s.reg[0x68] = (d[0] >> 16) & 0xff;
			tex = d[1];
			break;
		case 0x31:                          // wait
			break;
		case 0x35: case 0x36:               // register write
			write((d[0] >> 16) & 0x7f, d[1]);
			break;
		case 0x38:
			if (s.quad_words == 8)
				mesh(d, tex);
			else if (s.ucode == 0x343)      // pixels straight into the frame memory
				for (int k = 0; k < s.quad_words; k += 2)
				{
					s.reg[0x5a] = d[k + 1] & 0xffffff;
					s.reg[0x58] = d[k] & 0xffffff;
					frame_write();
				}
			else
				quad(d, tex);
			break;
		case 0xa7: case 0xaf:
			mesh(d, tex);
			break;
		default:
			note(0x100 + cmd);
		}
	}
}

// ---------------------------------------------------------------- polygons

void zeus2_video::transform(vertex &v, float scale) const
{
	const auto &m = s.matrix;
	float x = v.x * scale, y = v.y * scale, z = v.z * scale;
	v.x = x * m[0][0] + y * m[0][1] + z * m[0][2] + s.trans[0];
	v.y = x * m[1][0] + y * m[1][1] + z * m[1][2] + s.trans[1];
	v.z = x * m[2][0] + y * m[2][1] + z * m[2][2] + s.trans[2];
}

// Brightness of a quad's corners, already in camera space (ZEUS2-MICROCODE.md 65-69, 75)
void zeus2_video::light(vertex *v, const uint32_t *d) const
{
	if (s.ucode == 0x0b3)           // brightness stored in the quad
	{
		const uint32_t l[4] = { d[10] & 0x1ff, (d[10] >> 16) & 0x1ff, d[11] & 0x1ff, (d[11] >> 16) & 0x1ff };
		// scene brightness and distance fade, command 1C: (limit - z) * rate, which goes above 1
		// (ZEUS2-MICROCODE.md 104)
		for (int i = 0; i < 4; i++)
			v[i].l = float(l[i]) * std::max((s.light[1] - v[i].z) * s.light[2], 0.0f);
	}
	else if (s.ucode == 0x037)      // a normal for each corner, 256 = 1, and the material's light table
	{
		auto part = [](uint32_t w, int shift) { return float(int32_t(w << (22 - shift)) >> 22) / 256.0f; };
		for (int i = 0; i < 4; i++)
		{
			const uint32_t *w = d + 10 + (i & 2);
			float n[3];
			if (i & 1)
				n[0] = part(w[0], 10), n[1] = part(w[1], 0), n[2] = part(w[1], 20);
			else
				n[0] = part(w[0], 0), n[1] = part(w[0], 20), n[2] = part(w[1], 10);
			float dot = 0;
			for (int k = 0; k < 3; k++)
				dot += (s.matrix[k][0] * n[0] + s.matrix[k][1] * n[1] + s.matrix[k][2] * n[2]) * s.light[k];
			int at = std::clamp(int(std::floor(dot / 32.0f)), -64, 63);
			v[i].l = s.light_table[at & 0x7f];
		}
	}
}

void zeus2_video::quad(const uint32_t *d, uint32_t tex)
{
	vertex v[4] = {
		{ float(lo16(d[2])), float(lo16(d[3])), float(lo16(d[6])), float(d[1] & 0x3ff), float((d[1] >> 16) & 0x3ff), 0 },
		{ float(hi16(d[2])), float(hi16(d[3])), float(hi16(d[6])), float(d[4] & 0x3ff), float((d[4] >> 10) & 0x3ff), 0 },
		{ float(lo16(d[8])), float(lo16(d[9])), float(lo16(d[7])), float((d[4] >> 20) & 0x3ff), float(d[5] & 0x3ff), 0 },
		{ float(hi16(d[8])), float(hi16(d[9])), float(hi16(d[7])), float((d[5] >> 10) & 0x3ff), float((d[5] >> 20) & 0x3ff), 0 },
	};
	float scale = std::ldexp(1.0f, int(s.reg[0x66]) - 0x8e);
	float uv = std::ldexp(1.0f, int(s.reg[0x68]) - 0x9d);
	for (vertex &p : v)
	{
		transform(p, scale);
		p.u = p.u * uv * 256.0f;
		p.v = (p.v * uv + float(tex >> 16)) * 256.0f;
	}
	if (m_lighting)
		light(v, d);
	polygon(v, 4, tex);
}

// Vertices of a triangle mesh come one at a time; a new one replaces the oldest or the middle one.
void zeus2_video::mesh(const uint32_t *d, uint32_t tex)
{
	float t = s.interp;
	vertex v;
	v.x = float(hi16(d[2])) + t * float(hi16(d[4]));
	v.y = float(lo16(d[3])) + t * float(lo16(d[5]));
	v.z = float(hi16(d[3])) + t * float(hi16(d[5]));
	v.u = float(d[1] & 0xffff);
	v.v = float(d[1] >> 16) + float(tex >> 16) * 256.0f;
	v.w = 0;
	transform(v, std::ldexp(1.0f, int(s.reg[0x66]) - 0x8e));
	uint32_t cmd = d[0] >> 24;
	if (cmd == 0xa7)
		m_mesh[0] = m_mesh[2];
	else if (cmd == 0xaf)
		m_mesh[1] = m_mesh[2];
	m_mesh[2] = v;
	if (d[0] & 0x00200000)
		polygon(m_mesh, 3, tex);
}

zeus2_video::material zeus2_video::make_material(uint32_t tex)
{
	material m;
	uint32_t depth_mode = s.render[0x14], blend = s.render[0x40];
	m.pal = 0;
	m.texbase = s.texbase * 8;
	m.texwidth = 0x20 << ((tex >> 2) & 3);
	m.solid = rgb555(s.render[0x06]);
	m.transparent = (tex & 0x180) ? 0 : 0x100;
	m.src_alpha = (blend & 0xff) == 0x04 ? 0x100 : std::min<uint32_t>(s.render[0x0c], 0x100);
	m.dst_alpha = std::min<uint32_t>(s.render[0x0d], 0x100);
	m.blend = (blend & 0x02ff00) == 0x020200 || (blend == 0x021e0e && (tex & 3) == 2);
	m.depth_floor = int32_t(s.render[0x15] << 8) >> 8;
	m.depth_test = !(depth_mode & 0x20);
	m.depth_write = !(depth_mode & 0x1000);
	m.depth_far = depth_mode & 0xc00;
	// source factor 4 is the light; texture alpha (E) and constant (2) modes take none (ZEUS2-MICROCODE.md 79)
	m.lit = m_lighting && s.reg[0x6c] != 0 && (s.ucode == 0x037 || s.ucode == 0x0b3) && (blend & 0xf) == 4;
	// The Grid draws all its 2D (text, HUD, menus) with no perspective (reg 6C = 0)
	// and its 3D world with 6C = 9 (ZEUS2.md 42)
	m.flat = m_flat_native && s.reg[0x6c] == 0;
	m.half = m_cabinet ? 128 : 0;
	if ((tex & 0xc00) == 0xc00)
		m.texels = SOLID;
	else
		switch (tex & 3)
		{
		case 0: m.texels = BPP4; m.texwidth >>= 1; break;
		case 1: m.texels = BPP8; break;
		case 2: m.texels = (tex & 0x80) ? BPP8_ALPHA : RGB555; break;
		default: m.texels = BPP8_TALL; note(0x203); break;
		}
	return m;
}

zeus2_video::proj zeus2_video::make_proj() const
{
	proj p;
	p.nearz = as_float(s.reg[0x78]);
	p.ox = as_float(s.reg[0x6a]);
	p.oy = as_float(s.reg[0x6b]);
	p.one = float(1u << (s.reg[0x6c] & 31));
	p.zoffset = s.z_offset;
	p.zoff = s.light[2];
	// The game places 2D polygons centre to centre: corners on pixel centres and
	// texture coordinates on texel centres, meant to cover the end pixels too
	// (ZEUS2.md 46). They are grown by half a pixel so the usual fill rule does that.
	p.grow = m_cabinet && s.reg[0x6c] == 0;
	std::copy_n(s.clip, 4, p.clip);
	p.row = int(s.render[4]);
	p.col = int(s.render[3]);
	return p;
}

void zeus2_video::polygon(const vertex *in, int count, uint32_t tex)
{
	material m = make_material(tex);
	proj pj = make_proj();
	if (m_sharp_text && m_n > 1 && m.flat && count == 4 && !m.lit && (m.texels == BPP8_ALPHA || m.texels == BPP4 || m.texels == BPP8))
	{
		// texture coordinates are in 1/256 texel, on the centres of the first and last texels
		float u0 = in[0].u, u1 = u0, v0 = in[0].v, v1 = v0;
		for (int i = 1; i < 4; i++)
		{
			u0 = std::min(u0, in[i].u); u1 = std::max(u1, in[i].u);
			v0 = std::min(v0, in[i].v); v1 = std::max(v1, in[i].v);
		}
		if (u0 >= 0 && u0 < 256 && v0 >= 0 && v0 < 256)
			m.art = m_text.find({ reinterpret_cast<const uint8_t *>(m_wave.get()), WAVE_BYTES - 1, m.texbase, m.texwidth,
				m.texels == BPP4, int(u1) / 256 + 1, int(v1) / 256 + 1, m.transparent, m.texels == BPP8 }, s.palette, m_n);
		if (m.art)
		{
			m.blend = m.blend && m.texels == BPP8;  // pictures with their own alpha don't use it
			m.texels = ART;
			m.flat = false;         // drawn at the full scale
		}
	}
	if (m_recording && count <= 4)
	{
		record &r = m_rec[m_cur];
		if (m_rec_pal_new)
		{
			r.pals.emplace_back();
			std::copy_n(s.palette, 0x100, r.pals.back().begin());
			m_rec_pal_new = false;
		}
		material rm = m;
		rm.pal = uint32_t(r.pals.size() - 1);
		r.mats.push_back(rm);
		rec_poly rp;
		rp.mat = int(r.mats.size()) - 1;
		rp.pj = pj;
		rp.n = count;
		std::copy_n(in, count, rp.v);
		r.polys.push_back(rp);
	}
	emit(in, count, pj, m, s.palette);
	if (m_build.ops.size() > 30000)
		submit();
}

// clip, project and queue one polygon in camera space
void zeus2_video::emit(const vertex *in, int count, const proj &pj, material m, const uint32_t *pal)
{
	// cut off what is nearer than the near plane
	float nearz = pj.nearz;
	vertex v[8];
	int n = 0;
	for (int i = 0; i < count; i++)
	{
		const vertex &a = in[i], &b = in[(i + 1) % count];
		if (a.z >= nearz)
			v[n++] = a;
		if ((a.z >= nearz) != (b.z >= nearz))
		{
			float f = (nearz - a.z) / (b.z - a.z);
			v[n++] = { a.x + f * (b.x - a.x), a.y + f * (b.y - a.y), a.z + f * (b.z - a.z),
				a.u + f * (b.u - a.u), a.v + f * (b.v - a.v), 0, a.l + f * (b.l - a.l) };
		}
	}
	if (n < 3)
		return;

	for (int i = 0; i < n; i++)
	{
		vertex &p = v[i];
		p.z = std::max(p.z, 0.0f);
		p.w = pj.one / (p.z + 0.5f);
		p.x = p.x * p.w + pj.ox;
		p.y = p.y * p.w + pj.oy;
		p.u *= p.w;
		p.v *= p.w;
		p.l *= p.w;
		if (pj.zoffset)
			p.z += pj.zoff;
		p.z *= 4096.0f;     // depth memory holds 12.12
	}
	// facing away
	if ((v[0].y - v[1].y) * (v[1].x - v[2].x) - (v[0].x - v[1].x) * (v[1].y - v[2].y) >= 0)
		return;
	if (pj.grow)
		grow_flat(v, n);

	if (m_pal_new || pal != m_last_pal)
	{
		m_build.pals.emplace_back();
		std::copy_n(pal, 0x100, m_build.pals.back().begin());
		m_pal_new = false;
		m_last_pal = pal;
	}
	m.pal = uint32_t(m_build.pals.size() - 1);
	m_build.mats.push_back(m);
	for (int i = 2; i < n; i++)
		triangle(&v[0], &v[i - 1], &v[i], pj);
}

// Half a pixel outwards on each side, the other values carried along their slopes.
// Exact for the screen-aligned rectangles the 2D layer is made of.
void zeus2_video::grow_flat(vertex *v, int n) const
{
	float dx2 = v[1].x - v[0].x, dy2 = v[1].y - v[0].y, dx3 = v[2].x - v[0].x, dy3 = v[2].y - v[0].y;
	float area = dx2 * dy3 - dx3 * dy2;
	if (area == 0)
		return;
	float cx = 0, cy = 0;
	for (int i = 0; i < n; i++)
	{
		cx += v[i].x;
		cy += v[i].y;
	}
	cx /= float(n);
	cy /= float(n);
	vertex o = v[0];
	auto slope = [&](float a0, float a1, float a2, float &gx, float &gy) {
		float d2 = a1 - a0, d3 = a2 - a0;
		gx = (d2 * dy3 - d3 * dy2) / area;
		gy = (d3 * dx2 - d2 * dx3) / area;
	};
	float g[4][2];
	slope(v[0].z, v[1].z, v[2].z, g[0][0], g[0][1]);
	slope(v[0].u, v[1].u, v[2].u, g[1][0], g[1][1]);
	slope(v[0].v, v[1].v, v[2].v, g[2][0], g[2][1]);
	slope(v[0].w, v[1].w, v[2].w, g[3][0], g[3][1]);
	for (int i = 0; i < n; i++)
	{
		float mx = v[i].x > cx ? 0.5f : v[i].x < cx ? -0.5f : 0.0f;
		float my = v[i].y > cy ? 0.5f : v[i].y < cy ? -0.5f : 0.0f;
		v[i].x += mx;
		v[i].y += my;
		float ex = v[i].x - o.x, ey = v[i].y - o.y;
		v[i].z = o.z + g[0][0] * ex + g[0][1] * ey;
		v[i].u = o.u + g[1][0] * ex + g[1][1] * ey;
		v[i].v = o.v + g[2][0] * ex + g[2][1] * ey;
		v[i].w = o.w + g[3][0] * ex + g[3][1] * ey;
	}
}

void zeus2_video::triangle(const vertex *a, const vertex *b, const vertex *c, const proj &pj)
{
	if (b->y < a->y) std::swap(a, b);
	if (c->y < b->y)
	{
		std::swap(b, c);
		if (b->y < a->y) std::swap(a, b);
	}
	const material &mt = m_build.mats.back();
	int n = mt.flat ? 1 : m_n;      // units of this op: native pixels for the 2D layer
	float k = float(n);
	float x1 = a->x * k, y1 = a->y * k, x2 = b->x * k, y2 = b->y * k, x3 = c->x * k, y3 = c->y * k;
	op o;
	o.top = std::max(edge(y1), pj.clip[2] * n);
	o.bottom = std::min(edge(y3), (pj.clip[3] + 1) * n);
	if (o.top >= o.bottom)
		return;
	float dx2 = x2 - x1, dy2 = y2 - y1, dx3 = x3 - x1, dy3 = y3 - y1;
	float area = dx2 * dy3 - dx3 * dy2;
	if (area == 0)
		return;
	o.mat = int(m_build.mats.size()) - 1;
	o.row = pj.row * n;
	o.col = pj.col * n;
	o.left = pj.clip[0] * n;
	o.right = std::min((pj.clip[1] + 1) * n, int(FRAME_W) * n - o.col);
	o.x1 = x1; o.y1 = y1; o.x2 = x2; o.y2 = y2;
	const float pa[5] = { a->z, a->u, a->v, a->w, a->l }, pb[5] = { b->z, b->u, b->v, b->w, b->l }, pc[5] = { c->z, c->u, c->v, c->w, c->l };
	for (int i = 0; i < 5; i++)
	{
		float d2 = pb[i] - pa[i], d3 = pc[i] - pa[i];
		o.p[i] = pa[i];
		o.dx[i] = (d2 * dy3 - d3 * dy2) / area;
		o.dy[i] = (d3 * dx2 - d2 * dx3) / area;
	}
	o.slope13 = y3 == y1 ? 0 : (x3 - x1) / (y3 - y1);
	o.slope12 = y2 == y1 ? 0 : (x2 - x1) / (y2 - y1);
	o.slope23 = y3 == y2 ? 0 : (x3 - x2) / (y3 - y2);
	m_build.ops.push_back(o);
	rows_used((o.row + o.top) / n, (o.row + o.bottom + n - 1) / n);
}

// ---------------------------------------------------------------- drawing

// The render thread draws one batch at a time while the game goes on building
// the next; batches are drawn in order, so pictures don't depend on timing.
void zeus2_video::render_loop()
{
	std::unique_lock<std::mutex> lock(m_mx);
	for (;;)
	{
		m_cv.wait(lock, [this] { return m_busy || m_quit; });
		if (m_quit)
			return;
		lock.unlock();
		auto start = std::chrono::steady_clock::now();
		draw_all();
		if (m_copy.out)
		{
			std::atomic<size_t> next{ 0 };
			const size_t h = height(), part = std::max<size_t>(h / 32, 1);
			auto work = [&](int) {
				for (size_t y; (y = next.fetch_add(part, std::memory_order_relaxed)) < h;)
					copy_shown(m_copy, y, std::min(y + part, h));
			};
			m_pool->run(work);
		}
		double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		lock.lock();
		m_draw_ms += ms;
		m_done = m_job_seq;
		m_busy = false;
		m_cv.notify_all();
	}
}

double zeus2_video::take_draw_ms()
{
	std::lock_guard<std::mutex> lock(m_mx);
	return std::exchange(m_draw_ms, 0.0);
}

int zeus2_video::threads() const { return m_pool->size; }

void zeus2_video::wait_idle()
{
	std::unique_lock<std::mutex> lock(m_mx);
	m_cv.wait(lock, [this] { return !m_busy; });
}

void zeus2_video::submit(const copy_out *copy)
{
	wait_idle();
	if (m_build.ops.empty() && !copy)
		return;
	m_copy = copy ? *copy : copy_out{};
	std::swap(m_build, m_job);
	m_build.ops.clear();
	m_build.mats.clear();
	m_build.pals.clear();
	m_build.row_lo = INT_MAX;
	m_build.row_hi = INT_MIN;
	m_pal_new = true;
	m_last_pal = nullptr;
	std::lock_guard<std::mutex> lock(m_mx);
	m_job_seq = ++m_submitted;
	m_busy = true;
	m_cv.notify_all();
}

void zeus2_video::flush()
{
	submit();
	wait_idle();
}

void zeus2_video::rows_used(int lo, int hi)
{
	if (lo >= int(FRAME_ROWS))      // our own rows, never shown by the chip
		return;
	m_build.row_lo = std::min(m_build.row_lo, lo);
	m_build.row_hi = std::max(m_build.row_hi, hi);
}

// Rows of the frame memory an op touches, in this scale's rows: [lo, hi)
void zeus2_video::op_rows(const op &o, int &lo, int &hi) const
{
	if (o.mat < 0)
	{
		uint32_t rows = (o.col + o.count + FRAME_W - 1) / FRAME_W;
		if (uint32_t(o.row) < FRAME_ROWS && o.row + rows > FRAME_ROWS)
		{
			lo = 0;
			hi = int(FRAME_ROWS) * m_n;     // it goes on from the first row
			return;
		}
		lo = o.row * m_n;
		hi = int(o.row + rows) * m_n;
		return;
	}
	int rep = m_job.mats[o.mat].flat ? m_n : 1;
	int bottom = std::min(o.bottom, rows_end(o.row * rep) / rep - o.row);
	lo = (o.row + o.top) * rep;
	hi = (o.row + bottom) * rep;
}

// Workers take bands of rows in turn (fast and slow cores alike); in a band,
// one worker draws every op in order, so the picture never depends on timing.
void zeus2_video::draw_all()
{
	constexpr int BAND = 8;
	int bands = int(ALL_ROWS) * m_n / BAND;
	if (int(m_bins.size()) != bands)
		m_bins.assign(bands, {});
	for (int b : m_used)
		m_bins[b].clear();
	m_used.clear();
	for (int i = 0; i < int(m_job.ops.size()); i++)
	{
		int lo, hi;
		op_rows(m_job.ops[i], lo, hi);
		if (lo >= hi)
			continue;
		for (int b = lo / BAND, e = (hi - 1) / BAND; b <= e; b++)
		{
			if (m_bins[b].empty())
				m_used.push_back(b);
			m_bins[b].push_back(i);
		}
	}
	std::atomic<int> next{ 0 };
	auto work = [&](int) {
		for (;;)
		{
			int k = next.fetch_add(1, std::memory_order_relaxed);
			if (k >= int(m_used.size()))
				return;
			int b = m_used[k];
			for (int i : m_bins[b])
			{
				const op &o = m_job.ops[i];
				if (o.mat < 0)
					fill_rows(o, b * BAND, (b + 1) * BAND);
				else
					draw_triangle(o, b * BAND, (b + 1) * BAND);
			}
		}
	};
	if (m_pool->size == 1 || m_used.size() < 2)
		work(0);
	else
		m_pool->run(work);
}

void zeus2_video::fill_rows(const op &o, int lo, int hi) const
{
	size_t w = size_t(FRAME_W) * m_n;
	uint32_t left = o.count;
	uint32_t col = o.col;
	for (uint32_t row = o.row; left; row = row + 1 == FRAME_ROWS ? 0 : row + 1, col = 0)
	{
		uint32_t part = std::min(left, FRAME_W - col);
		left -= part;
		for (int k = 0; k < m_n; k++)
		{
			int y = int(row) * m_n + k;
			if (y < lo || y >= hi)
				continue;
			std::fill_n(&m_color[y * w + col * m_n], part * m_n, o.color);
			std::fill_n(&m_depth[y * w + col * m_n], part * m_n, o.depth);
		}
	}
}

void zeus2_video::draw_triangle(const op &o, int lo, int hi) const
{
	const material &m = m_job.mats[o.mat];
	size_t w = size_t(FRAME_W) * m_n;
	// a 2D-layer op is in native units: each of its rows covers m_n rows here
	int rep = m.flat ? m_n : 1;
	int bottom = std::min(o.bottom, rows_end(o.row * rep) / rep - o.row);
	int first = std::max(o.top, lo / rep - o.row);
	bottom = std::min(bottom, (hi + rep - 1) / rep - o.row);
	for (int y = first; y < bottom; y++)
	{
		int base = (o.row + y) * rep;
		int sub0 = std::max(0, lo - base), sub1 = std::min(rep, hi - base);
		if (sub0 >= sub1)
			continue;
		float cy = float(y) + 0.5f;
		int x0 = edge(o.x1 + (cy - o.y1) * o.slope13);
		int x1 = edge(cy < o.y2 ? o.x1 + (cy - o.y1) * o.slope12 : o.x2 + (cy - o.y2) * o.slope23);
		if (x0 > x1)
			std::swap(x0, x1);
		x0 = std::max(x0, o.left);
		x1 = std::min(x1, o.right);
		if (x0 >= x1)
			continue;
		float fx = float(x0) + 0.5f - o.x1, fy = cy - o.y1;
		float start[5];
		for (int i = 0; i < 5; i++)
			start[i] = o.p[i] + o.dx[i] * fx + o.dy[i] * fy;
		auto go = [&]<int T>() {
			// the 2D layer's rows of one block are drawn together
			for (int sub = sub0; sub < sub1; sub = rep > 1 ? sub1 : sub + 1)
			{
				size_t at = (size_t(o.row + y) * rep + sub) * w + size_t(o.col) * rep;
				uint32_t *color = &m_color[at];
				int32_t *depth = &m_depth[at];
				if (rep > 1)
					span<T, true>(m, color, depth, x0, x1, start, o.dx, rep, sub1 - sub0, w);
				else if (m_n == 1)
					span<T, true>(m, color, depth, x0, x1, start, o.dx, 1, 1, 0);
				else if constexpr (T == BPP4 || T == BPP8 || T == BPP8_ALPHA || T == BPP8_TALL)
				{
					if (m.blend)
						m.lit ? span_fast<T, true, true>(m, color, depth, x0, x1, start, o.dx) : span_fast<T, true, false>(m, color, depth, x0, x1, start, o.dx);
					else
						m.lit ? span_fast<T, false, true>(m, color, depth, x0, x1, start, o.dx) : span_fast<T, false, false>(m, color, depth, x0, x1, start, o.dx);
				}
				else
					span<T, false>(m, color, depth, x0, x1, start, o.dx, 1, 1, 0);
			}
		};
		switch (m.texels)
		{
		case SOLID: go.template operator()<SOLID>(); break;
		case BPP4: go.template operator()<BPP4>(); break;
		case BPP8: go.template operator()<BPP8>(); break;
		case BPP8_ALPHA: go.template operator()<BPP8_ALPHA>(); break;
		case ART: go.template operator()<ART>(); break;
		case RGB555: go.template operator()<RGB555>(); break;
		default: go.template operator()<BPP8_TALL>(); break;
		}
	}
}

// The 3D scenes' textured pixels at scale 2 and up, four at a time. It gives the
// same picture as span() below, bit for bit (zeus2_replay --speed --ppm shows it),
// in about half the time: a phone needs that to draw a busy fight in one frame.
template <int T, bool Blend, bool Lit>
void zeus2_video::span_fast(const material &m, uint32_t *color, int32_t *depth, int x0, int x1, const float *start, const float *dx) const
{
	typedef float f4 __attribute__((vector_size(16)));
	typedef int32_t i4 __attribute__((vector_size(16)));
	const uint8_t *const wave = reinterpret_cast<const uint8_t *>(m_wave.get());
	const uint32_t *const pal = m_job.pals[m.pal].data();
	// copies: the compiler can't tell that writing pixels leaves the material alone
	const uint32_t base = m.texbase, tw = uint32_t(m.texwidth), transparent = m.transparent;
	const uint32_t src_alpha = m.src_alpha, dst_alpha = m.dst_alpha;
	const int32_t half = m.half, lowest = std::max(m.depth_floor, 0);
	const bool test = m.depth_test, store = m.depth_write, far = m.depth_far;
	const float s0 = start[0], s1 = start[1], s2 = start[2], s3 = start[3], s4 = start[4];
	const float d0 = dx[0], d1 = dx[1], d2 = dx[2], d3 = dx[3], d4 = dx[4];
	auto all = [](float f) { return f4{ f, f, f, f }; };
	// where a texel's row and column start; the two add up to its place
	auto row_at = [&](uint32_t y) -> uint32_t {
		if constexpr (T == BPP8)
			return (y / 2) * (tw * 2) + ((y & 1) << 2);
		else if constexpr (T == BPP8_ALPHA)
			return ((y / 2) * (tw * 2) + ((y & 1) << 1)) * 2;
		else
			return (y / 4) * (tw * 4) + ((y & 3) << 1);
	};
	auto col_at = [&](uint32_t x) -> uint32_t {
		if constexpr (T == BPP4)
			return ((x / 4) << 3) + ((x / 2) & 1);
		else if constexpr (T == BPP8)
			return ((x / 4) << 3) + (x & 3);
		else if constexpr (T == BPP8_ALPHA)
			return (((x / 2) << 2) + (x & 1)) * 2;
		else
			return ((x / 2) << 3) + (x & 1);
	};
	auto lanes = [](uint32_t c) { return uint64_t(c & 0xff) | (uint64_t((c >> 16) & 0xff) << 32); };
	int last_x = -1, last_y = -1;       // neighbours often share their four texels
	bool see_through = false;
	uint64_t rb0 = 0, rb1 = 0, rb2 = 0, rb3 = 0;
	uint32_t g0 = 0, g1 = 0, g2 = 0, g3 = 0;
	uint32_t a0 = 0, a1 = 0, a2 = 0, a3 = 0;
	for (int x = x0; x < x1; x += 4)
	{
		int n = std::min(4, x1 - x);
		float at = float(x - x0);
		f4 k = { at, at + 1, at + 2, at + 3 };
		i4 d = __builtin_convertvector(all(s0) + k * all(d0), i4);
		unsigned todo = 0;
		int32_t ds[4];
		for (int i = 0; i < n; i++)
		{
			ds[i] = far ? 0xffffff : std::max(d[i], lowest);
			todo |= unsigned(!(test && ds[i] > depth[x + i])) << i;
		}
		if (!todo)
			continue;
		f4 w = all(s3) + k * all(d3);
		f4 inv = all(1.0f) / w;
		i4 us = __builtin_convertvector((all(s1) + k * all(d1)) * inv, i4);
		i4 vs = __builtin_convertvector((all(s2) + k * all(d2)) * inv, i4);
		for (int i = 0; i < n; i++)
		{
			if (!(todo >> i & 1))
				continue;
			int32_t tu = us[i] - half, tv = vs[i] - half;
			int xx = std::max(tu >> 8, 0), yy = std::max(tv >> 8, 0);
			if (xx != last_x || yy != last_y)
			{
				last_x = xx;
				last_y = yy;
				uint32_t r0 = base + row_at(yy), r1 = base + row_at(yy + 1), c0 = col_at(xx), c1 = col_at(xx + 1);
				uint32_t t0 = wave[(r0 + c0) & (WAVE_BYTES - 1)], t1 = wave[(r0 + c1) & (WAVE_BYTES - 1)];
				uint32_t t2 = wave[(r1 + c0) & (WAVE_BYTES - 1)], t3 = wave[(r1 + c1) & (WAVE_BYTES - 1)];
				if constexpr (T == BPP4)
				{
					int a = 4 * (xx & 1), b = 4 - a;
					t0 = (t0 >> a) & 0xf;
					t1 = (t1 >> b) & 0xf;
					t2 = (t2 >> a) & 0xf;
					t3 = (t3 >> b) & 0xf;
				}
				if constexpr (T == BPP8_ALPHA)      // the byte after each texel
				{
					a0 = wave[(r0 + c0 + 1) & (WAVE_BYTES - 1)];
					a1 = wave[(r0 + c1 + 1) & (WAVE_BYTES - 1)];
					a2 = wave[(r1 + c0 + 1) & (WAVE_BYTES - 1)];
					a3 = wave[(r1 + c1 + 1) & (WAVE_BYTES - 1)];
					see_through = !(a0 | a1 | a2 | a3);
				}
				else
					see_through = t0 == transparent || t1 == transparent || t2 == transparent || t3 == transparent;
				if (!see_through)
				{
					uint32_t p0 = pal[t0], p1 = pal[t1], p2 = pal[t2], p3 = pal[t3];
					rb0 = lanes(p0); rb1 = lanes(p1); rb2 = lanes(p2); rb3 = lanes(p3);
					g0 = (p0 >> 8) & 0xff; g1 = (p1 >> 8) & 0xff; g2 = (p2 >> 8) & 0xff; g3 = (p3 >> 8) & 0xff;
				}
			}
			if (see_through)
				continue;
			// mix(): the same sum with its four weights worked out first
			uint32_t fu = tu & 0xff, fv = tv & 0xff;
			uint32_t w3 = fu * fv, w2 = (fv << 8) - w3, w1 = (fu << 8) - w3, w0 = 0x10000 - w1 - w2 - w3;
			uint32_t alpha = 0;
			if constexpr (T == BPP8_ALPHA)
			{
				alpha = (a0 * w0 + a1 * w1 + a2 * w2 + a3 * w3) >> 16;
				if (!alpha)
					continue;
			}
			uint64_t rb = (rb0 * w0 + rb1 * w1 + rb2 * w2 + rb3 * w3) >> 16;
			uint32_t g = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3) >> 16;
			uint32_t c = uint32_t(rb & 0xff) | (uint32_t((rb >> 32) & 0xff) << 16) | (g << 8);
			if constexpr (Lit)
				c = brighten(c, uint32_t(std::max((s4 + k[i] * d4) / w[i], 0.0f)));
			int X = x + i;
			if constexpr (T == BPP8_ALPHA)
				c = add_sat(scale8(c, alpha), scale8(color[X], 0x100 - alpha));
			else if constexpr (Blend)
			{
				if (src_alpha == 0)
					continue;
				if (src_alpha != 0x100)
					c = scale8(c, src_alpha);
				c = add_sat(c, dst_alpha == 0x100 ? color[X] : scale8(color[X], dst_alpha));
			}
			color[X] = c;
			if (store)
				depth[X] = ds[i];
		}
	}
}

// Exact steps depth in whole units along the row, as the MAME-derived chip does,
// so the two can be compared pixel by pixel. The error grows with the length of
// the row, so higher resolutions work it out for every pixel instead.
template <int T, bool Exact>
void zeus2_video::span(const material &m, uint32_t *color, int32_t *depth, int x0, int x1, const float *start, const float *dx, int rep, int rows, size_t stride) const
{
	const uint8_t *wave = reinterpret_cast<const uint8_t *>(m_wave.get());
	const uint32_t *pal = m_job.pals[m.pal].data();
	float z = start[0], u = start[1], v = start[2], w = start[3];
	int32_t iz = int32_t(z), idz = int32_t(dx[0]);
	auto put = [&](size_t x, uint32_t c, int32_t d) {
		if (m.blend)
		{
			if (m.src_alpha == 0)
				return;
			if (m.src_alpha != 0x100)
				c = scale8(c, m.src_alpha);
			c = add_sat(c, m.dst_alpha == 0x100 ? color[x] : scale8(color[x], m.dst_alpha));
		}
		color[x] = c;
		if (m.depth_write)
			depth[x] = d;
	};
	// with rep > 1 (the 2D layer at a higher scale) one sample covers rep pixels of `rows` rows
	auto each = [&](int x, int32_t d, auto &&f) {
		for (int r = 0; r < rows; r++)
			for (size_t X = r * stride + size_t(x) * rep, end = X + rep; X < end; X++)
				if (!(m.depth_test && d > depth[X]))
					f(X);
	};
	for (int x = x0; x < x1; x++)
	{
		int32_t d = Exact ? iz + (x - x0) * idz : int32_t(z + float(x - x0) * dx[0]);
		float cu = u, cv = v, cw = w;
		if constexpr (Exact)
		{
			u += dx[1];
			v += dx[2];
			w += dx[3];
		}
		else
		{
			float k = float(x - x0);
			cu += k * dx[1];
			cv += k * dx[2];
			cw += k * dx[3];
		}
		d = m.depth_far ? 0xffffff : std::max(std::max(d, m.depth_floor), 0);
		if (rep == 1 && m.depth_test && d > depth[x])
			continue;
		// brightness, divided by depth like the texture coordinates
		uint32_t bright = m.lit ? uint32_t(std::max((start[4] + float(x - x0) * dx[4]) / cw, 0.0f)) : 256;
		auto shade = [&](uint32_t c) { return m.lit ? brighten(c, bright) : c; };
		if constexpr (T == SOLID)
		{
			each(x, d, [&](size_t X) { put(X, shade(m.solid), d); });
			continue;
		}
		float inv = 1.0f / cw;
		if constexpr (T == ART)
		{
			const grid_art &art = *m.art;
			int ax = int(cu * inv * float(art.n) / 256), ay = int(cv * inv * float(art.n) / 256);
			if (ax < 0 || ay < 0 || ax >= art.w * art.n || ay >= art.h * art.n)
				continue;
			uint32_t c = art.px[size_t(ay) * art.w * art.n + ax], al = c >> 24;
			if (!al)
				continue;
			if (m.blend)
			{
				put(x, c & 0xffffff, d);
				continue;
			}
			al += al >> 7;
			color[x] = add_sat(scale8(c & 0xffffff, al), scale8(color[x], 0x100 - al));
			if (m.depth_write)
				depth[x] = d;
			continue;
		}
		// texel centres sit at .5 (ZEUS2.md 46); MAME samples them half a texel early
		int32_t tu = int32_t(cu * inv) - m.half, tv = int32_t(cv * inv) - m.half;
		int xx = std::max(tu >> 8, 0), yy = std::max(tv >> 8, 0);
		uint32_t fu = tu & 0xff, fv = tv & 0xff;
		auto byte = [&](uint32_t y, uint32_t x, int plus) { return wave[(m.texbase + texel_at<T>(y, x, m.texwidth) + plus) & (WAVE_BYTES - 1)]; };
		auto texel = [&](uint32_t y, uint32_t x) -> uint32_t {
			uint32_t b = byte(y, x, 0);
			if constexpr (T == BPP4)
				return (b >> (4 * (x & 1))) & 0xf;
			else
				return b;
		};
		if constexpr (T == RGB555)
		{
			uint32_t c = shade(rgb555(byte(yy, xx, 0) | byte(yy, xx, 1) << 8));
			each(x, d, [&](size_t X) { color[X] = c; });
			continue;
		}
		uint32_t t0 = texel(yy, xx), t1 = texel(yy, xx + 1), t2 = texel(yy + 1, xx), t3 = texel(yy + 1, xx + 1);
		if constexpr (T == BPP8_ALPHA)
		{
			uint32_t a = ((byte(yy, xx, 1) * (256 - fu) + byte(yy, xx + 1, 1) * fu) * (256 - fv)
				+ (byte(yy + 1, xx, 1) * (256 - fu) + byte(yy + 1, xx + 1, 1) * fu) * fv) >> 16;
			if (!a)
				continue;
			uint32_t c = scale8(shade(mix(pal[t0], pal[t1], pal[t2], pal[t3], fu, fv)), a);
			each(x, d, [&](size_t X) {
				color[X] = add_sat(c, scale8(color[X], 0x100 - a));
				if (m.depth_write)
					depth[X] = d;
			});
			continue;
		}
		if (t0 == m.transparent || t1 == m.transparent || t2 == m.transparent || t3 == m.transparent)
			continue;
		uint32_t c = shade(mix(pal[t0], pal[t1], pal[t2], pal[t3], fu, fv));
		each(x, d, [&](size_t X) { put(X, c, d); });
	}
}

void zeus2_video::picture(uint32_t *out)
{
	m_text.next_frame();
	m_last_shown_row = (s.reg[0x38] >> 7) / FRAME_W;
	// The game has just drawn its back buffer; send that off and copy the shown
	// one meanwhile, unless the two share rows (single-buffered screens).
	submit();
	uint32_t row = (s.reg[0x38] >> 7) / FRAME_W;
	int lo = m_job.row_lo, hi = m_job.row_hi;
	auto overlaps = [&](int a, int b) { return a < b && a < int(row) + 400 && int(row) < b; };
	if (overlaps(lo, hi) || overlaps(lo - int(FRAME_ROWS), hi - int(FRAME_ROWS)) || hi > int(FRAME_ROWS))
		wait_idle();
	copy_shown({ out, s.reg[0x38] >> 7, (s.reg[0x10] & 0x20) != 0 }, 0, height());
}

uint64_t zeus2_video::picture_later(uint32_t *out)
{
	m_text.next_frame();
	m_last_shown_row = (s.reg[0x38] >> 7) / FRAME_W;
	copy_out c = { out, s.reg[0x38] >> 7, (s.reg[0x10] & 0x20) != 0 };
	submit(&c);
	return m_submitted;
}

void zeus2_video::wait_drawn(uint64_t seq)
{
	std::unique_lock<std::mutex> lock(m_mx);
	m_cv.wait(lock, [&] { return m_done >= seq; });
}

void zeus2_video::copy_shown(const copy_out &c, size_t y0, size_t y1) const
{
	const size_t w = width();
	uint32_t *out = c.out;
	if (!c.on)
	{
		std::fill_n(out + y0 * w, (y1 - y0) * w, 0);
		return;
	}
	// 38: row in the high half, column (unused by The Grid) in the low half
	const uint32_t from = c.from;
	size_t mem = w * FRAME_ROWS * m_n;
	size_t at = size_t(from / FRAME_W) * m_n * w + from % FRAME_W * m_n;
	for (size_t y = y0; y < y1; y++)
	{
		size_t from_px = (at + y * w) % mem;
		if (from_px + w <= mem)
			copy_masked(&m_color[from_px], w, out + y * w);
		else
			for (size_t x = 0; x < w; x++)
				out[y * w + x] = m_color[(from_px + x) % mem] & 0xffffff;
	}
}

// ---------------------------------------------------------------- in-between pictures (PLAN.md 3b)

void zeus2_video::set_recording(bool on)
{
	m_recording = on;
	for (auto &r : m_rec)
		r = record{};
	m_rec_pal_new = true;
}

// the list being built is complete: it becomes the newest record
void zeus2_video::next_record()
{
	m_prev = m_last;
	m_last = m_cur;
	m_cur = 3 - m_prev - m_last;
	m_rec[m_cur] = record{};
	m_rec_pal_new = true;
}

void zeus2_video::group_draw(uint32_t addr, size_t first)
{
	record &r = m_rec[m_cur];
	rec_draw d;
	d.addr = addr;
	d.first = int(first);
	d.count = int(r.polys.size() - first);
	d.flat = d.count && r.polys[first].pj.one == 1.0f;
	float cx = 0, cy = 0, cz = 0;
	int k = 0;
	for (int i = d.first; i < d.first + d.count; i++)
		for (int j = 0; j < r.polys[i].n; j++, k++)
		{
			cx += r.polys[i].v[j].x;
			cy += r.polys[i].v[j].y;
			cz += r.polys[i].v[j].z;
		}
	if (k)
	{
		d.cx = cx / float(k);
		d.cy = cy / float(k);
		d.cz = cz / float(k);
	}
	r.draws.push_back(d);
}

bool zeus2_video::redrawable(const record &r) const
{
	return r.clear_ok && r.fills == 1 && !r.writes;
}

// The last record is the picture the cabinet shows next; the one before it is
// showing now (or the other way round when the game didn't flip). t = 0 gives
// the older, t = 1 the newer, drawn from their lists into spare frame rows.
bool zeus2_video::tween(float t, uint32_t *out)
{
	if (!m_recording || !redrawable(m_rec[m_prev]) || !redrawable(m_rec[m_last]))
		return false;
	flush();
	int row;
	tween_build(t, row);
	flush();
	size_t w = width();
	copy_masked(&m_color[size_t(row) * m_n * w], w * height(), out);
	return true;
}

zeus2_video::tween_ticket zeus2_video::take_tween()
{
	tween_ticket t = m_ticket;
	m_ticket = {};
	return t;
}

void zeus2_video::copy_tween(const tween_ticket &t, uint32_t *out)
{
	{
		std::unique_lock<std::mutex> lock(m_mx);
		m_cv.wait(lock, [&] { return m_done >= t.seq; });
	}
	size_t w = width();
	copy_masked(&m_color[size_t(t.row) * m_n * w], w * height(), out);
}

// adds the in-between picture's drawing to the batch being built
bool zeus2_video::tween_build(float t, int &row)
{
	if (!m_recording)
		return false;
	const record &A = m_rec[m_prev], &B = m_rec[m_last];
	if (!redrawable(A) || !redrawable(B))
		return false;
	m_scratch ^= 1;
	row = int(FRAME_ROWS) + (m_scratch ? 400 : 0);
	op c = {};
	c.mat = -1;
	c.row = row;
	c.count = FRAME_W * 400;
	c.color = B.clear_color;
	c.depth = B.clear_depth;
	m_build.ops.push_back(c);
	rows_used(row, row + 400);

	// pair each 3D draw of B with the nearest draw of the same model in A
	std::vector<char> used(A.draws.size(), 0);
	std::vector<int> by_addr_first;
	auto screen = [](const rec_draw &d, const proj &p, float &x, float &y) {
		float w = p.one / (std::max(d.cz, 0.0f) + 0.5f);
		x = d.cx * w + p.ox;
		y = d.cy * w + p.oy;
	};
	for (const rec_draw &db : B.draws)
	{
		const rec_draw *da = nullptr;
		if (!db.flat && db.count)
		{
			float best = 1e30f;
			int pick = -1;
			for (size_t i = 0; i < A.draws.size(); i++)
			{
				const rec_draw &a = A.draws[i];
				if (used[i] || a.addr != db.addr || a.count != db.count || a.flat)
					continue;
				float dx = a.cx - db.cx, dy = a.cy - db.cy, dz = a.cz - db.cz;
				float d2 = dx * dx + dy * dy + dz * dz;
				if (d2 < best)
				{
					best = d2;
					pick = int(i);
				}
			}
			if (pick >= 0)
			{
				const rec_draw &a = A.draws[pick];
				const proj &pb = B.polys[db.first].pj;
				float ax, ay, bx, by;
				screen(a, pb, ax, ay);
				screen(db, pb, bx, by);
				bool near_ok = a.cz > pb.nearz && db.cz > pb.nearz && a.cz < db.cz * 1.5f && db.cz < a.cz * 1.5f;
				if (near_ok && (ax - bx) * (ax - bx) + (ay - by) * (ay - by) < m_tween_limit * m_tween_limit)
				{
					used[pick] = 1;
					da = &a;
				}
			}
		}
		for (int i = 0; i < db.count; i++)
		{
			const rec_poly &pb = B.polys[db.first + i];
			vertex v[4];
			std::copy_n(pb.v, pb.n, v);
			if (da && A.polys[da->first + i].n == pb.n)
			{
				const rec_poly &pa = A.polys[da->first + i];
				for (int j = 0; j < pb.n; j++)
				{
					v[j].x = pa.v[j].x + (pb.v[j].x - pa.v[j].x) * t;
					v[j].y = pa.v[j].y + (pb.v[j].y - pa.v[j].y) * t;
					v[j].z = pa.v[j].z + (pb.v[j].z - pa.v[j].z) * t;
					v[j].u = pa.v[j].u + (pb.v[j].u - pa.v[j].u) * t;
					v[j].v = pa.v[j].v + (pb.v[j].v - pa.v[j].v) * t;
					v[j].l = pa.v[j].l + (pb.v[j].l - pa.v[j].l) * t;
				}
			}
			proj pj = pb.pj;
			pj.row = row;
			const material &m = B.mats[pb.mat];
			emit(v, pb.n, pj, m, B.pals[m.pal].data());
		}
	}
	return true;
}
