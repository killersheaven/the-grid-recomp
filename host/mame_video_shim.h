// Stand-ins for the parts of MAME's framework used by its Zeus 2 video device
// (src/devices/video/zeus2.cpp, BSD-3-Clause, Aaron Giles and contributors),
// so tools/c3x/port_mame_zeus2.py can build it on its own for the host.
// Everything in this file is ours: a scanline-parallel polygon rasterizer in
// place of MAME's poly.h, simple rgb_t/rgbaint_t, rectangle, attotime,
// timers and a screen interface the host board drives.

#pragma once

#include "mame_shim.h"
#include "spin_hint.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cassert>
#include <climits>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

// ---------------------------------------------------------------- time

struct attotime
{
	double s = 0;   // seconds; infinity = never
	static const attotime never;
	static attotime from_usec(double us) { return { us * 1e-6 }; }
	static attotime from_double(double sec) { return { sec }; }
	template <typename T> static attotime from_ticks(uint64_t ticks, T clock) { return { double(ticks) / double(clock) }; }
	bool is_never() const { return std::isinf(s); }
};
inline const attotime attotime::never = { INFINITY };

struct XTAL
{
	double v;
	constexpr XTAL(double hz) : v(hz) { }
	constexpr operator double() const { return v; }
};

// ---------------------------------------------------------------- geometry

struct rectangle
{
	int32_t min_x = 0, max_x = 0, min_y = 0, max_y = 0;
	rectangle() = default;
	rectangle(int32_t x0, int32_t x1, int32_t y0, int32_t y1) : min_x(x0), max_x(x1), min_y(y0), max_y(y1) { }
	int32_t left() const { return min_x; }
	int32_t right() const { return max_x; }
	int32_t top() const { return min_y; }
	int32_t bottom() const { return max_y; }
	int32_t width() const { return max_x + 1 - min_x; }
	int32_t height() const { return max_y + 1 - min_y; }
	bool contains(int32_t x, int32_t y) const { return x >= min_x && x <= max_x && y >= min_y && y <= max_y; }
	void set_origin(int32_t x, int32_t y) { max_x += x - min_x; max_y += y - min_y; min_x = x; min_y = y; }
};

struct bitmap_rgb32
{
	int w = 0, h = 0;
	std::vector<uint32_t> data;
	void resize(int width, int height) { w = width; h = height; data.assign(size_t(w) * h, 0); }
	uint32_t &pix(int y, int x = 0) { return data[size_t(y) * w + x]; }
};

// ---------------------------------------------------------------- colour

class rgb_t
{
public:
	constexpr rgb_t() : m_data(0) { }
	constexpr rgb_t(uint32_t d) : m_data(d) { }
	constexpr operator uint32_t() const { return m_data; }
	constexpr uint8_t a() const { return m_data >> 24; }
	constexpr uint8_t r() const { return m_data >> 16; }
	constexpr uint8_t g() const { return m_data >> 8; }
	constexpr uint8_t b() const { return m_data; }
	static constexpr uint8_t clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
	static constexpr uint32_t pack(int a, int r, int g, int b) { return (uint32_t(clamp(a)) << 24) | (uint32_t(clamp(r)) << 16) | (uint32_t(clamp(g)) << 8) | clamp(b); }
	rgb_t &scale8(uint8_t s)
	{
		m_data = pack((a() * s) >> 8, (r() * s) >> 8, (g() * s) >> 8, (b() * s) >> 8);
		return *this;
	}
	rgb_t &operator+=(const rgb_t &o)
	{
		m_data = pack(a() + o.a(), r() + o.r(), g() + o.g(), b() + o.b());
		return *this;
	}
private:
	uint32_t m_data;
};

struct rgbaint_t
{
	static uint32_t bilinear_filter(uint32_t c00, uint32_t c01, uint32_t c10, uint32_t c11, uint8_t u, uint8_t v)
	{
		uint32_t out = 0;
		for (int sh = 0; sh < 32; sh += 8)
		{
			uint32_t a = (c00 >> sh) & 0xff, b = (c01 >> sh) & 0xff, c = (c10 >> sh) & 0xff, d = (c11 >> sh) & 0xff;
			uint32_t top = a * (256 - u) + b * u;
			uint32_t bot = c * (256 - u) + d * u;
			out |= (((top * (256 - v) + bot * v) >> 16) & 0xff) << sh;
		}
		return out;
	}
};

namespace util {
template <typename T, typename U> T *little_endian_cast(U *p) { return reinterpret_cast<T *>(p); }
}

// ---------------------------------------------------------------- polygons

// Worker threads for the polygon queue. run() returns when every worker is done.
class render_pool
{
public:
	static inline int threads = 0;          // 0 = pick from the CPU; set before the first run()
	static render_pool &get() { static render_pool p; return p; }
	int size() const { return m_size; }
	template <typename F> void run(F &&fn)
	{
		m_job = [&fn](int id) { fn(id); };
		m_left.store(m_size - 1, std::memory_order_relaxed);
		m_gen.fetch_add(1, std::memory_order_release);
		m_gen.notify_all();
		fn(0);
		while (m_left.load(std::memory_order_acquire) != 0)
			std::this_thread::yield();
	}

private:
	render_pool()
	{
		int hw = int(std::thread::hardware_concurrency());
		m_size = threads > 0 ? threads : std::clamp(hw / 2, 1, 8);
		for (int i = 1; i < m_size; i++)
			m_workers.emplace_back([this, i] { work(i); });
	}
	~render_pool()
	{
		m_stop = true;
		m_gen.fetch_add(1);
		m_gen.notify_all();
		for (auto &w : m_workers)
			w.join();
	}
	void work(int id)
	{
		for (uint32_t seen = 0;;)
		{
			// batches follow each other closely while a frame is drawn, so spin a little first
			for (int k = 0; k < 2000 && m_gen.load(std::memory_order_acquire) == seen; k++)
				spin_hint();
			m_gen.wait(seen, std::memory_order_acquire);
			seen = m_gen.load(std::memory_order_acquire);
			if (m_stop)
				return;
			m_job(id);
			m_left.fetch_sub(1, std::memory_order_release);
		}
	}
	int m_size = 1;
	std::function<void(int)> m_job;
	std::atomic<uint32_t> m_gen{ 0 };
	std::atomic<int> m_left{ 0 };
	std::atomic<bool> m_stop{ false };
	std::vector<std::thread> m_workers;
};

// Stand-in for MAME's poly_manager. Triangles are queued and drawn in wait(),
// each worker taking every n-th scanline, in order, so the picture is the
// same for any number of threads. Whoever reads the frame buffer or changes
// textures or palettes must call wait() first (port_mame_zeus2.py adds the
// calls MAME doesn't have). Pixel centres are at +0.5, with the same
// round-half-down coordinate rule as MAME.
template <typename BaseType, typename ObjectType, int MaxParams>
class poly_manager
{
public:
	struct vertex_t
	{
		BaseType x = 0, y = 0;
		BaseType p[MaxParams] = {};
	};
	struct extent_param { BaseType start, dpdx; };
	struct extent_t
	{
		int16_t startx, stopx;
		extent_param param[MaxParams];
	};
	using render_delegate = std::function<void(int32_t, const extent_t &, const ObjectType &, int)>;

	template <typename T> explicit poly_manager(T &) { }
	virtual ~poly_manager() = default;

	struct object_store
	{
		std::deque<ObjectType> objs;
		ObjectType &next() { return objs.emplace_back(); }
	};
	object_store &object_data() { return m_objects; }

	void wait(const char * = nullptr)
	{
		if (!m_tris.empty())
			draw();
		m_objects.objs.clear();
		m_palettes.clear();
		m_palette_changed = true;
	}

	// the palette as it is now, kept until the next wait()
	void palette_changed() { m_palette_changed = true; }
	template <size_t N> const uint32_t *palette(const uint32_t (&table)[N])
	{
		if (m_palette_changed)
			m_palettes.emplace_back(table, table + N);
		m_palette_changed = false;
		return m_palettes.back().data();
	}

	static int32_t round_coordinate(BaseType value)
	{
		int32_t result = int32_t(std::floor(value));
		return result + (value - BaseType(result) > BaseType(0.5));
	}

	// queues the triangle; nothing in the device uses MAME's pixel count
	template <int ParamCount>
	uint32_t render_triangle(const rectangle &clip, const render_delegate &cb, const vertex_t &v1in, const vertex_t &v2in, const vertex_t &v3in)
	{
		const vertex_t *v1 = &v1in, *v2 = &v2in, *v3 = &v3in;
		if (v2->y < v1->y) std::swap(v1, v2);
		if (v3->y < v2->y) { std::swap(v2, v3); if (v2->y < v1->y) std::swap(v1, v2); }

		int32_t v1yclip = round_coordinate(v1->y);
		int32_t v3yclip = round_coordinate(v3->y);
		if (v3yclip - v1yclip <= 0)
			return 0;
		v1yclip = std::max(clip.min_y, v1yclip);
		v3yclip = std::min(clip.max_y + 1, v3yclip);
		if (v3yclip - v1yclip <= 0)
			return 0;

		// plane equations for the parameters: p = p0 + dpdx*(x - v1.x) + dpdy*(y - v1.y)
		BaseType dx1 = v2->x - v1->x, dy1 = v2->y - v1->y;
		BaseType dx2 = v3->x - v1->x, dy2 = v3->y - v1->y;
		BaseType area = dx1 * dy2 - dx2 * dy1;
		if (area == 0)
			return 0;

		// a scanline is only one worker's own memory while the frame layout stays the same
		const ObjectType &obj = m_objects.objs.back();
		if (!m_tris.empty())
		{
			const ObjectType &first = *m_tris.front().obj;
			if (first.frame_base != obj.frame_base || first.frame_shift != obj.frame_shift || m_tris.size() >= 16384)
			{
				draw();
				while (m_objects.objs.size() > 1)
					m_objects.objs.pop_front();
			}
		}
		if (m_tris.empty())
			m_cb = cb;

		triangle &t = m_tris.emplace_back();
		t.obj = &obj;
		t.params = ParamCount;
		t.v1 = *v1;
		t.v2x = v2->x;
		t.v2y = v2->y;
		t.top = v1yclip;
		t.bottom = v3yclip;
		t.left = clip.min_x;
		t.right = clip.max_x + 1;
		for (int i = 0; i < ParamCount; i++)
		{
			BaseType dp1 = v2->p[i] - v1->p[i], dp2 = v3->p[i] - v1->p[i];
			t.dpdx[i] = (dp1 * dy2 - dp2 * dy1) / area;
			t.dpdy[i] = (dp2 * dx1 - dp1 * dx2) / area;
		}
		t.dxdy_v1v3 = (v3->y == v1->y) ? 0 : (v3->x - v1->x) / (v3->y - v1->y);
		t.dxdy_v1v2 = (v2->y == v1->y) ? 0 : (v2->x - v1->x) / (v2->y - v1->y);
		t.dxdy_v2v3 = (v3->y == v2->y) ? 0 : (v3->x - v2->x) / (v3->y - v2->y);
		m_work += uint64_t(std::min<BaseType>(std::fabs(area) / 2, 512 * 400));
		return 1;
	}

	template <int ParamCount>
	uint32_t render_triangle_fan(const rectangle &clip, const render_delegate &cb, int numverts, const vertex_t *v)
	{
		uint32_t pixels = 0;
		for (int i = 2; i < numverts; i++)
			pixels += render_triangle<ParamCount>(clip, cb, v[0], v[i - 1], v[i]);
		return pixels;
	}

	// Sutherland-Hodgman clip against p[0] >= clipval
	template <int ParamCount>
	int zclip_if_less(int numverts, const vertex_t *v, vertex_t *outv, BaseType clipval)
	{
		int nextout = 0;
		for (int vnum = 0; vnum < numverts; vnum++)
		{
			const vertex_t &v1 = v[vnum];
			const vertex_t &v2 = v[(vnum + 1) % numverts];
			if (v1.p[0] >= clipval)
				outv[nextout++] = v1;
			if ((v1.p[0] >= clipval) != (v2.p[0] >= clipval))
			{
				BaseType frac = (clipval - v1.p[0]) / (v2.p[0] - v1.p[0]);
				vertex_t &o = outv[nextout++];
				o.x = v1.x + frac * (v2.x - v1.x);
				o.y = v1.y + frac * (v2.y - v1.y);
				for (int i = 0; i < ParamCount; i++)
					o.p[i] = v1.p[i] + frac * (v2.p[i] - v1.p[i]);
			}
		}
		return nextout;
	}

protected:
	object_store m_objects;

private:
	struct triangle
	{
		const ObjectType *obj;
		int params;
		vertex_t v1;
		BaseType v2x, v2y;
		int32_t top, bottom, left, right;
		BaseType dpdx[MaxParams], dpdy[MaxParams];
		BaseType dxdy_v1v3, dxdy_v1v2, dxdy_v2v3;
	};

	void draw()
	{
		render_pool &pool = render_pool::get();
		if (pool.size() == 1 || m_work < 3000)
			draw_lines(0, 1);
		else
			pool.run([this, &pool](int id) { draw_lines(id, pool.size()); });
		m_tris.clear();
		m_work = 0;
	}

	void draw_lines(int id, int n) const
	{
		for (const triangle &t : m_tris)
		{
			int32_t y = t.top + ((id - t.top) % n + n) % n;
			for (; y < t.bottom; y += n)
			{
				BaseType fully = BaseType(y) + BaseType(0.5);
				BaseType startx = t.v1.x + (fully - t.v1.y) * t.dxdy_v1v3;
				BaseType stopx = (fully < t.v2y) ? t.v1.x + (fully - t.v1.y) * t.dxdy_v1v2 : t.v2x + (fully - t.v2y) * t.dxdy_v2v3;
				int32_t istartx = round_coordinate(startx), istopx = round_coordinate(stopx);
				if (istartx > istopx) std::swap(istartx, istopx);
				if (istartx < t.left) istartx = t.left;
				if (istopx > t.right) istopx = t.right;
				if (istartx >= istopx)
					continue;
				extent_t ext;
				ext.startx = istartx;
				ext.stopx = istopx;
				BaseType fx = BaseType(istartx) + BaseType(0.5) - t.v1.x, fy = fully - t.v1.y;
				for (int i = 0; i < t.params; i++)
				{
					ext.param[i].start = t.v1.p[i] + t.dpdx[i] * fx + t.dpdy[i] * fy;
					ext.param[i].dpdx = t.dpdx[i];
				}
				m_cb(y, ext, *t.obj, id);
			}
		}
	}

	std::vector<triangle> m_tris;
	std::deque<std::vector<uint32_t>> m_palettes;
	bool m_palette_changed = true;
	render_delegate m_cb;
	uint64_t m_work = 0;
};

// MAME binds render_delegate(&class::member, this); a lambda does the same here.
#define POLY_BIND(fn, obj) [obj](int32_t y, const auto &e, const auto &o, int t) { obj->fn(y, e, o, t); }

// ---------------------------------------------------------------- devices

struct emu_timer
{
	double when = INFINITY;              // absolute host time in seconds
	std::function<void(int32_t)> fn;
	double (*now)() = nullptr;
	void adjust(const attotime &t, int32_t = 0) { when = t.is_never() ? INFINITY : now() + t.s; }
	double remaining() const { return when - now(); }
};

// The host's screen: board.cpp supplies the timing.
struct screen_device
{
	virtual ~screen_device() = default;
	virtual int vpos() const = 0;
	virtual bool vblank() const = 0;
	virtual int height() const = 0;
	virtual const rectangle &visible_area() const = 0;
	virtual attotime time_until_pos(int line) const = 0;
	virtual attotime time_until_vblank_start() const = 0;
	virtual attotime time_until_vblank_end() const = 0;
	virtual void configure(int htotal, int vtotal, const rectangle &vis, const attotime &frame) = 0;
	virtual void update_partial(int) { }
};

enum { KEYCODE_L, KEYCODE_UP, KEYCODE_DOWN, KEYCODE_LEFT, KEYCODE_RIGHT, KEYCODE_LSHIFT };
struct shim_input { bool code_pressed(int) const { return false; } };
struct shim_system { const char *name = "thegrid"; };
struct shim_video_machine
{
	shim_input input() const { return {}; }
	shim_system system() const { return {}; }
	const char *describe_context() const { return "zeus2"; }
	template <typename... A> void add_notifier(A &&...) { }
	bool side_effects_disabled() const { return false; }
};

inline bool g_video_log = false;
template <typename... A> inline void popmessage(A &&...) { }
inline void osd_printf_info(const char *fmt, ...) { (void)fmt; }

class device_video_interface
{
public:
	explicit device_video_interface(screen_device &s) : m_screen(&s) { }
	screen_device &screen() const { return *m_screen; }
private:
	screen_device *m_screen;
};

double host_time_seconds();

class device_t
{
public:
	virtual ~device_t() = default;
	shim_video_machine &machine() { static shim_video_machine m; return m; }
	void logerror(const char *fmt, ...)
	{
		if (!g_video_log) return;
		va_list ap;
		va_start(ap, fmt);
		vfprintf(stderr, fmt, ap);
		va_end(ap);
	}
	std::vector<std::unique_ptr<emu_timer>> timers;
	template <typename C> emu_timer *timer_alloc(void (C::*fn)(int32_t), C *obj)
	{
		auto t = std::make_unique<emu_timer>();
		t->fn = [obj, fn](int32_t p) { (obj->*fn)(p); };
		t->now = host_time_seconds;
		timers.push_back(std::move(t));
		return timers.back().get();
	}
	// fire any timers that are due; returns true if one fired
	bool service_timers()
	{
		bool any = false;
		for (auto &t : timers)
			if (t->when <= host_time_seconds())
			{
				t->when = INFINITY;
				t->fn(0);
				any = true;
			}
		return any;
	}
	double next_timer() const
	{
		double n = INFINITY;
		for (auto &t : timers) n = std::min(n, t->when);
		return n;
	}

protected:
	virtual void device_start() { }
	virtual void device_reset() { }
	virtual void device_stop() { }
	template <typename... A> void save_item(A &&...) { }
	template <typename... A> void save_pointer(A &&...) { }
};

#define NAME(x) x
#define FUNC(x) &x
#define TIMER_CALLBACK_MEMBER(name) void name(int32_t param)
