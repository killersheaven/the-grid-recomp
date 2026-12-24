// Records what the game sends to the Zeus 2 chip: the chip's state at a chosen
// frame, then every register write and frame end after it. Drawing depends on
// nothing else, so a renderer can be tested on real frames without the game.
// The files are game-derived: keep them next to the ROMs, never in the repo.
//
// File: "Z2CAP001", the fields of io() in order, then 8-byte events:
//   { offset, value }             register write (offset 0-7F)
//   { 0x100, hash of the picture } frame end

#pragma once

#include "zeus2.h"
#include "zeus2_video.h"

#include <cstdio>
#include <string>
#include <vector>

struct zeus2_capture
{
	static constexpr uint32_t FRAME_END = 0x100;
	struct event { uint32_t what, value; };

	// loads or saves every field drawing depends on
	template <typename F> static void io(zeus2_device &z, F &&f)
	{
		z.poly->wait();
		f(z.m_zeusbase, sizeof z.m_zeusbase);
		f(z.m_renderRegs, sizeof z.m_renderRegs);
		int32_t clip[4] = { z.zeus_cliprect.min_x, z.zeus_cliprect.max_x, z.zeus_cliprect.min_y, z.zeus_cliprect.max_y };
		f(clip, sizeof clip);
		z.zeus_cliprect = rectangle(clip[0], clip[1], clip[2], clip[3]);
		f(&z.m_palSize, 4);
		f(z.zeus_matrix, sizeof z.zeus_matrix);
		f(z.zeus_trans, sizeof z.zeus_trans);
		f(z.zeus_light, sizeof z.zeus_light);
		f(&z.zeus_texbase, 4);
		f(&z.zeus_quad_size, 4);
		uint32_t zoff = z.m_useZOffset;
		f(&zoff, 4);
		z.m_useZOffset = zoff != 0;
		f(z.m_pal_table, sizeof z.m_pal_table);
		f(z.m_ucode, sizeof z.m_ucode);
		f(&z.m_interpFactor, 4);
		f(&z.m_curUCodeSrc, 4);
		f(&z.m_curPalTableSrc, 4);
		f(&z.m_texmodeReg, 4);
		f(&z.yoffs, 4);
		f(&z.texel_width, 4);
		f(&z.zbase, 4);
		f(z.zeus_fifo, sizeof z.zeus_fifo);
		uint32_t words = z.zeus_fifo_words;
		f(&words, 4);
		z.zeus_fifo_words = uint8_t(words);
		f(&z.m_fill_color, 4);
		f(&z.m_fill_depth, 4);
		f(&z.m_yScale, 4);
		f(z.m_waveram.get(), size_t(z.WAVERAM0_WIDTH) * z.WAVERAM0_HEIGHT * 8);
		f(z.m_frameColor.get(), size_t(z.WAVERAM1_WIDTH) * z.WAVERAM1_HEIGHT * 2 * 4);
		f(z.m_frameDepth.get(), size_t(z.WAVERAM1_WIDTH) * z.WAVERAM1_HEIGHT * 2 * 4);
		z.poly->palette_changed();
	}

	// starts our own chip from the state the MAME-derived one is in
	static void hand_over(zeus2_device &z, zeus2_video &to)
	{
		z.poly->wait();
		zeus2_video::state s;
		memcpy(s.reg, z.m_zeusbase, sizeof s.reg);
		memcpy(s.render, z.m_renderRegs, sizeof s.render);
		s.clip[0] = z.zeus_cliprect.min_x;
		s.clip[1] = z.zeus_cliprect.max_x;
		s.clip[2] = z.zeus_cliprect.min_y;
		s.clip[3] = z.zeus_cliprect.max_y;
		memcpy(s.matrix, z.zeus_matrix, sizeof s.matrix);
		memcpy(s.trans, z.zeus_trans, sizeof s.trans);
		memcpy(s.light, z.zeus_light, sizeof s.light);
		s.interp = z.m_interpFactor;
		s.texbase = z.zeus_texbase;
		s.quad_words = z.zeus_quad_size;
		s.z_offset = z.m_useZOffset;
		memcpy(s.palette, z.m_pal_table, sizeof s.palette);
		s.ucode = z.m_curUCodeSrc;
		memcpy(s.fifo, z.zeus_fifo, sizeof s.fifo);
		s.fifo_words = z.zeus_fifo_words;
		s.fill_color = z.m_fill_color;
		s.fill_depth = z.m_fill_depth;
		to.load(s, z.m_waveram.get(), z.m_frameColor.get(), z.m_frameDepth.get());
	}

	// the visible picture, as board::render shows it
	static void picture(zeus2_device &z, std::vector<uint32_t> &out, int w = 512, int h = 400)
	{
		out.assign(size_t(w) * h, 0);
		if (!(z.m_zeusbase[0x10] & 0x20))
			return;
		const uint32_t *fb = z.host_frame();
		for (int y = 0; y < h; y++)
		{
			uint32_t a = z.host_frame_addr(0, y);
			for (int x = 0; x < w; x++)
				out[size_t(y) * w + x] = fb[(a + x) & (512 * 1024 * 2 - 1)] & 0xffffff;
		}
	}
	static uint32_t hash(const std::vector<uint32_t> &p)
	{
		uint32_t h = 2166136261u;
		for (uint32_t v : p)
			h = (h ^ v) * 16777619u;
		return h;
	}

	// ---- recording
	FILE *file = nullptr;
	void start(zeus2_device &z, const std::string &path)
	{
		file = fopen(path.c_str(), "wb");
		if (!file)
			return;
		fwrite("Z2CAP001", 1, 8, file);
		io(z, [this](const void *p, size_t n) { fwrite(p, 1, n, file); });
	}
	void write(uint32_t offset, uint32_t data)
	{
		if (file)
			put({ offset, data });
	}
	void frame_end(zeus2_device &z)
	{
		std::vector<uint32_t> p;
		picture(z, p);
		put({ FRAME_END, hash(p) });
	}
	void stop()
	{
		if (file)
			fclose(file);
		file = nullptr;
	}

	// ---- playing back
	static bool load(zeus2_device &z, const std::string &path, std::vector<event> &events)
	{
		FILE *f = fopen(path.c_str(), "rb");
		if (!f)
			return false;
		char magic[8] = {};
		bool ok = fread(magic, 1, 8, f) == 8 && !memcmp(magic, "Z2CAP001", 8);
		if (ok)
			io(z, [&](void *p, size_t n) { ok = ok && fread(p, 1, n, f) == n; });
		events.clear();
		for (event e; ok && fread(&e, sizeof e, 1, f) == 1;)
			events.push_back(e);
		fclose(f);
		return ok;
	}

private:
	void put(event e) { fwrite(&e, sizeof e, 1, file); }
};
