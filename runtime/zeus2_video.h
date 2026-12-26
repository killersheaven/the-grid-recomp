// Our own Midway Zeus 2 video chip (killersheaven).
//
// Takes the register writes the game makes and draws the picture, at the
// arcade's 512x400 or at a whole multiple of it. It has no timers and answers
// no reads: the host's timing side does that. See zeus2_video.cpp for how the
// chip works and for credits.

#pragma once

#include "grid_text.h"

#include <array>
#include <climits>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cstdint>
#include <memory>
#include <vector>

class zeus2_video
{
public:
	static constexpr uint32_t WAVE_BLOCKS = 1024 * 2048;            // 8 bytes each
	static constexpr uint32_t FRAME_W = 512, FRAME_ROWS = 2048;     // colour and depth, native pixels
	// Two more pictures after the chip's own rows, for the in-between ones. The chip's rows are
	// all the game's: it keeps pictures and textures in the ones it doesn't show (800-1599)
	static constexpr uint32_t ALL_ROWS = FRAME_ROWS + 800;

	// everything a picture depends on
	struct state
	{
		uint32_t reg[0x80] = {};            // the chip's registers
		uint32_t render[0x50] = {};         // render registers, set through reg 20
		int32_t clip[4] = { 0, 511, 0, 399 };  // left, right, top, bottom
		float matrix[3][3] = {};
		float trans[4] = {};
		float light[3] = {};
		float interp = 0;
		uint32_t texbase = 0;
		int quad_words = 10;
		bool z_offset = false;
		uint32_t palette[0x100] = {};
		uint32_t ucode = 0;                 // wave RAM address of the loaded microcode
		uint32_t fifo[20] = {};
		uint32_t fifo_words = 0;
		uint32_t fill_color = 0;
		int32_t fill_depth = 0xffffff;
		float light_table[128] = {};        // brightness by angle to the light, 256 = full (ZEUS2-MICROCODE.md 68)
	};

	explicit zeus2_video(int scale = 1, int threads = 0);
	~zeus2_video();

	void write(uint32_t offset, uint32_t data);
	// what the game reads back: the registers, plus status words the chip
	// makes up (vblank and the line counter come from the display timing)
	uint32_t read(uint32_t offset, bool vblank, int vpos) const;
	uint32_t reg(int r) const { return s.reg[r & 0x7f]; }

	// the visible picture, width() x height(), 0xRRGGBB
	int scale() const { return m_n; }
	int width() const { return FRAME_W * m_n; }
	int height() const { return 400 * m_n; }
	void picture(uint32_t *out);
	// The same picture without waiting for it: the drawing goes on beside the game's next
	// frame, and out is filled in when it is done. wait_drawn() with the number returned
	// says when; until then out has to stay where it is.
	uint64_t picture_later(uint32_t *out);
	void wait_drawn(uint64_t seq);

	// time spent drawing since the last call, in ms, alongside the game or not
	double take_draw_ms();
	int threads() const;

	// start from a recorded state; the frame memory is native size
	void load(const state &s, const uint32_t *wave, const uint32_t *color, const int32_t *depth);

	// carry on from another one, at this one's scale: the frame memory is resampled, so a
	// screen that isn't redrawn every frame stays up
	void take_over(zeus2_video &from);

	// draw the 2D layer (text, HUD, menus) on the native 512x400 grid, each pixel
	// an n x n block, so it looks as on the cabinet at any scale; off = at full scale
	void set_flat_native(bool on) { m_flat_native = on; }

	// the cabinet's pixel and texel rules as the game's coordinates show them
	// (ZEUS2.md 46); off = MAME's rules, for comparing pictures with it
	void set_cabinet_rules(bool on) { m_cabinet = on; }
	// light 3D models from their normals, stored brightness and light tables
	// (ZEUS2-MICROCODE.md 75); off = unlit, as MAME draws them
	void set_lighting(bool on) { m_lighting = on; }
	// the game's letters drawn again at the full scale (grid_text.h); no effect at scale 1
	void set_sharp_text(bool on) { m_sharp_text = on; }

	// In-between pictures (PLAN.md 3b). With recording on, each frame's polygons
	// are kept in camera space; tween(t) draws the picture between the last two
	// frames (t = 0 the older, 1 the newer) into out, width() x height(). It
	// returns false when either frame can't be redrawn from its list (boot,
	// test and link screens): show picture() then.
	void set_recording(bool on);
	bool tween(float t, uint32_t *out);
	// For a window: with auto tween on, the picture at t between the last two
	// frames is drawn in the background as soon as the newer one is complete
	// (part way through the next vsync frame). take_tween() after picture()
	// hands it over once; copy_tween() may run on another thread and waits
	// until it is drawn.
	struct tween_ticket { bool ok = false; uint64_t seq = 0; int row = 0; };
	void set_auto_tween(bool on, float t = 0.5f) { m_auto_tween = on; m_auto_t = t; if (on) set_recording(true); }
	tween_ticket take_tween();
	void copy_tween(const tween_ticket &t, uint32_t *out);
	// frame row (0 or 400) of the newest record's picture, and of the picture shown when it ended
	int newest_row() const { return m_rec[m_last].clear_row; }
	int shown_row() const { return m_last_shown_row; }
	float m_tween_limit = 48.0f;    // native pixels a draw may move between frames and still be paired

	// what the game used that this code doesn't handle: {command or register, times}
	std::vector<std::array<uint32_t, 2>> unknown;

private:
	struct vertex { float x, y, z, u, v, w, l = 256.0f; };    // l: brightness, 256 = full
	// what turning a camera-space polygon into pixels depends on
	struct proj
	{
		float nearz, ox, oy, one, zoff;
		bool zoffset, grow;
		int clip[4];
		int row, col;
	};
	struct rec_poly { int mat; proj pj; int n; vertex v[4]; };
	struct rec_draw { uint32_t addr; int first, count; float cx = 0, cy = 0, cz = 0; bool flat; };
	struct material;
	struct op;
	struct pool;

	void fifo_word(uint32_t data);
	bool command(const uint32_t *d, uint32_t words);
	void render_reg(uint32_t which, uint32_t value);
	void wave_port(uint32_t offset, uint32_t old);
	void frame_port(uint32_t offset, uint32_t old);
	void frame_write();
	void load_palette(const uint32_t *src, uint32_t ctrl);
	void model(uint32_t addr, uint32_t count);
	void quad(const uint32_t *d, uint32_t tex);
	void mesh(const uint32_t *d, uint32_t tex);
	void transform(vertex &v, float scale) const;
	void light(vertex *v, const uint32_t *d) const;
	void polygon(const vertex *v, int n, uint32_t tex);
	void triangle(const vertex *a, const vertex *b, const vertex *c, const proj &pj);
	material make_material(uint32_t tex);
	proj make_proj() const;
	void emit(const vertex *in, int count, const proj &pj, material m, const uint32_t *pal);
	void group_draw(uint32_t addr, size_t first);
	void next_record();
	bool tween_build(float t, int &row);
	bool m_auto_tween = false;
	float m_auto_t = 0.5f;
	tween_ticket m_ticket;
	uint64_t m_submitted = 0, m_job_seq = 0, m_done = 0;
	struct record
	{
		std::vector<rec_poly> polys;
		std::vector<rec_draw> draws;
		std::vector<material> mats;
		std::vector<std::array<uint32_t, 0x100>> pals;
		int fills = 0;
		bool writes = false, clear_ok = false;
		int clear_row = -1;
		uint32_t clear_color = 0;
		int32_t clear_depth = 0;
	};
	bool redrawable(const record &r) const;
	record m_rec[3];
	int m_cur = 0, m_last = 1, m_prev = 2, m_scratch = 0;
	int m_last_shown_row = -1;
	bool m_recording = false, m_rec_pal_new = true;
	const uint32_t *m_last_pal = nullptr;
	void grow_flat(vertex *v, int n) const;
	void note(uint32_t what);

	void flush();
	void draw_all();
	void op_rows(const op &o, int &lo, int &hi) const;
	void fill_rows(const op &o, int lo, int hi) const;
	void draw_triangle(const op &o, int lo, int hi) const;
	std::vector<std::vector<int>> m_bins;       // render thread: ops by band of rows
	std::vector<int> m_used;
	template <int Texels, bool Blend, bool Lit> void span_fast(const material &m, uint32_t *color, int32_t *depth, int x0, int x1, const float *start, const float *dx) const;
	template <int Texels, bool Exact> void span(const material &m, uint32_t *color, int32_t *depth, int x0, int x1, const float *start, const float *dx, int rep, int rows, size_t stride) const;

	uint32_t *wave(uint32_t addr) { return &m_wave[2 * ((addr & 0x3ff) + ((addr >> 16) & 0x7ff) * 1024)]; }

	int m_n;
	bool m_flat_native = true;
	bool m_cabinet = true;
	bool m_lighting = false;
	bool m_sharp_text = false;
	grid_text m_text;
	state s;
	vertex m_mesh[3] = {};
	std::unique_ptr<uint32_t[]> m_wave, m_color;
	std::unique_ptr<int32_t[]> m_depth;
	// what one picture's worth of drawing needs: built by the game's thread,
	// drawn by the render thread
	struct batch
	{
		std::vector<op> ops;
		std::vector<material> mats;
		std::vector<std::array<uint32_t, 0x100>> pals;
		int row_lo = INT_MAX, row_hi = INT_MIN;     // native frame rows touched
	};
	batch m_build, m_job;
	struct copy_out { uint32_t *out = nullptr; uint32_t from = 0; bool on = false; };
	copy_out m_copy;                            // for the render thread, after m_job (picture_later)
	std::thread m_thread;
	std::mutex m_mx;
	std::condition_variable m_cv;
	bool m_busy = false, m_quit = false;
	double m_draw_ms = 0;                       // under m_mx
	void render_loop();
	void submit(const copy_out *copy = nullptr);    // hand the built batch to the render thread
	void copy_shown(const copy_out &c, size_t y0, size_t y1) const;     // rows of the visible picture
	void wait_idle();
	void rows_used(int lo, int hi);
	int rows_end(int y) const { return int(y < int(FRAME_ROWS) * m_n ? FRAME_ROWS : ALL_ROWS) * m_n; }   // of the chip's rows or of ours, whichever y is in
	bool m_pal_new = true;
	std::unique_ptr<pool> m_pool;
};
