// The Grid / Zeus 2 board model. See board.h for credits.

#include "board.h"

#ifdef ZEUS2_LIFTED_CPU
#include "lifted_cpu.h"
#else
#include "tms320c3x.h"
#endif
#include "zeus2.h"

#include <cmath>
#include <ctime>
#include <fstream>
#include <initializer_list>

board *g_board = nullptr;
double host_time_seconds() { return g_board ? g_board->now() : 0.0; }

namespace {

bool read_file(const std::string &path, std::vector<uint8_t> &out)
{
	std::ifstream f(path, std::ios::binary);
	if (!f)
		return false;
	out.assign(std::istreambuf_iterator<char>(f), {});
	return true;
}

bool read_words(const std::string &path, std::vector<uint32_t> &out, size_t words)
{
	std::vector<uint8_t> b;
	if (!read_file(path, b))
		return false;
	out.assign(words, 0);
	memcpy(out.data(), b.data(), std::min(b.size(), words * 4));
	return true;
}

// Straight from the player's ROM files, as tools/build_images.py does (MAME's
// ROM_LOAD32_WORD): each pair gives 16 bits of each 32-bit word, low chip first.
bool interleave(const std::string &dir, std::initializer_list<const char *> pairs, std::vector<uint32_t> &out, size_t words)
{
	out.assign(words, 0);
	size_t at = 0;
	for (auto i = pairs.begin(); i != pairs.end(); i += 2)
	{
		std::vector<uint8_t> lo, hi;
		if (!read_file(dir + "/" + i[0], lo) || !read_file(dir + "/" + i[1], hi) || lo.size() != hi.size())
			return false;
		for (size_t k = 0; k + 1 < lo.size() && at < words; k += 2)
			out[at++] = uint32_t(lo[k]) | uint32_t(lo[k + 1]) << 8 | uint32_t(hi[k]) << 16 | uint32_t(hi[k + 1]) << 24;
	}
	return true;
}

uint8_t bcd(int v) { return uint8_t(((v / 10) << 4) | (v % 10)); }

}

// ---------------------------------------------------------------- screen

host_screen::host_screen()
	: m_htotal(666), m_vtotal(438), m_vis(0, 511, 0, 399)
{
	// midzeus2: set_raw(ZEUS2_VIDEO_CLOCK / 4, 666, 0, 512, 438, 0, 400)
	m_line = m_htotal / (ZEUS2_CLOCK / 4);
	m_frame = m_line * m_vtotal;
}

void host_screen::configure(int htotal, int vtotal, const rectangle &vis, const attotime &frame)
{
	if (htotal <= 0 || vtotal <= 0 || frame.s <= 0)
		return;
	m_htotal = htotal;
	m_vtotal = vtotal;
	m_vis = vis;
	m_frame = frame.s;
	m_line = m_frame / m_vtotal;
}

void host_screen::new_frame_check()
{
	double t = host_time_seconds();
	while (t >= m_frame_start + m_frame)
	{
		m_frame_start += m_frame;
		m_frame_no++;
	}
}

int host_screen::vpos() const
{
	double t = host_time_seconds() - m_frame_start;
	int v = int(t / m_line);
	return std::clamp(v, 0, m_vtotal - 1);
}

bool host_screen::vblank() const
{
	int v = vpos();
	return v < m_vis.min_y || v > m_vis.max_y;
}

attotime host_screen::time_until_pos(int line) const
{
	double t = host_time_seconds();
	double target = m_frame_start + line * m_line;
	while (target <= t)
		target += m_frame;
	return attotime::from_double(target - t);
}

attotime host_screen::time_until_vblank_end() const
{
	return time_until_pos(m_vis.min_y);
}

// ---------------------------------------------------------------- board

enum { IO_PORT0, IO_PORT1, IO_PORT2, IO_PORT3, IO_UARTCONTROL, IO_UARTOUT, IO_UARTIN, IO_COIN,
	IO_SOUNDCTL, IO_SOUNDOUT, IO_SOUNDSTAT, IO_SOUNDIN, IO_PICOUT, IO_PICIN, IO_INTSTAT, IO_INTCTL };

board::board()
{
	g_board = this;
	m_cpu = std::make_unique<tms320c3x_device>(*this);
	m_video = std::make_unique<zeus2_device>(m_screen);
	m_video->set_system_type(zeus2_device::THEGRID);
	m_video->m_vsync.fn = [this](int state) { if (state) m_irq0_pulse = true; };
	m_video->m_irq.fn = [this](int) { m_cpu->host_set_input(2, ASSERT_LINE); };
	m_fw.irq = [this](int state) { m_fw_int = state; update_firewire_irq(); };
	m_ram0.assign(0x40000, 0);
	m_ram1.assign(0x40000, 0);
	m_iram.assign(0x200, 0);
#ifdef ZEUS2_LIFTED_CPU
	m_cpu->host_memory(m_ram0.data(), m_ram1.data(), m_iram.data());
#endif
	m_zpram.assign(0x20000, 0xffffffff);     // NVRAM DEFAULT_ALL_1
	m_timekeeper.assign(0x8000, 0);
	m_pic.configure(474, 2000, 99);   // set_upper(474), set_yearoffs(99), GAME year 2000
	m_video->host_start();
}

board::~board()
{
	if (g_board == this)
		g_board = nullptr;
}

bool board::load(const std::string &image_dir, const std::string &nvram_dir)
{
	// the images built by tools/build_images.py, or the ROM files themselves
	if (!read_words(image_dir + "/maindata.bin", m_maindata, 0x200000) &&
		!interleave(image_dir, { "thegrid-12.u10", "thegrid-12.u11", "thegrid-12.u12", "thegrid-12.u13" }, m_maindata, 0x200000))
		return false;
	if (!read_words(image_dir + "/bankeddata.bin", m_bankeddata, 0xc00000) &&
		!interleave(image_dir, { "the_grid.u18", "the_grid.u19", "the_grid.u20", "the_grid.u21", "the_grid.u22", "the_grid.u23" }, m_bankeddata, 0xc00000))
		return false;
	if (!nvram_dir.empty())
	{
		std::vector<uint32_t> z;
		if (read_words(nvram_dir + "/nvram", z, 0x20000))
			m_zpram = z;
		std::vector<uint8_t> b;
		if (read_file(nvram_dir + "/m48t35", b) && b.size() == 0x8000)
			m_timekeeper = b;
		if (read_file(nvram_dir + "/ioasic", b) && b.size() == 0x100)
			m_pic.nvram = b;
	}
	return true;
}

bool board::save_nvram(const std::string &dir)
{
	std::ofstream a(dir + "/nvram", std::ios::binary);
	a.write(reinterpret_cast<const char *>(m_zpram.data()), m_zpram.size() * 4);
	std::ofstream b(dir + "/m48t35", std::ios::binary);
	b.write(reinterpret_cast<const char *>(m_timekeeper.data()), m_timekeeper.size());
	std::ofstream c(dir + "/ioasic", std::ios::binary);
	c.write(reinterpret_cast<const char *>(m_pic.nvram.data()), m_pic.nvram.size());
	return bool(a) && bool(b) && bool(c);
}

int board::operator_volume(bool settled) const
{
	// byte 1 the volume, 28 the sum of 0-26 (low byte), which the game leaves
	// a step or two behind after Volume Up
	int sum = 0;
	for (int i = 0; i < 0x27; i++)
		sum += m_timekeeper[i];
	return !settled || (m_timekeeper[2] == 15 && ((sum - m_timekeeper[0x28]) & 0xff) <= 4) ? m_timekeeper[1] : -1;
}

// the game's own sum (A4A2CE): each byte with one bit set in it, the bit moving along
static uint32_t adjustment_sum(const std::vector<uint8_t> &ram)
{
	uint32_t sum = 0;
	for (int i = 0; i < 10; i++)
		sum += ram[0x29 + i] | (1u << (i & 7));
	return sum;
}

int board::adjusted(adjustment which) const
{
	uint32_t kept = 0;
	for (int i = 0; i < 4; i++)
		kept = kept << 8 | m_timekeeper[0x34 + i];
	return kept == adjustment_sum(m_timekeeper) ? m_timekeeper[which] : -1;
}

bool board::adjust(adjustment which, int value)
{
	if (adjusted(which) < 0)
		return false;
	m_timekeeper[which] = uint8_t(value);
	uint32_t sum = adjustment_sum(m_timekeeper);
	for (int i = 0; i < 4; i++)
		m_timekeeper[0x34 + i] = uint8_t(sum >> (24 - 8 * i));
	return true;
}

void board::blood_now(int from, int to)
{
	// 0400 is set once the game runs, and 5003 is where its start-up (A49F46) put the level
	if (m_ram0[0x400] == 1 && m_ram0[0x5003] == uint32_t(from))
		m_ram0[0x5003] = uint32_t(to);
}

void board::solo_clock(int frames)
{
	uint32_t &now = m_ram0[0x5022];
	if (now == uint32_t(frames) || (now != CLOCK_ARCADE && now != uint32_t(m_clock)))   // right already, or the last five seconds
		return;
	if (m_ram0[0x38efb] == 0x08600022 && m_ram0[0x38efc] == 0x15205022)     // LDI 34,R0; STI R0,(5022)
		now = uint32_t(m_clock = frames);
}

codes::entry board::code_entry() const
{
	codes::entry e;
	// v1.2's code screen (34B7D) and keypad reader (30BDE)
	if (m_ram0[0x34b7d] != 0x62034c4c || m_ram0[0x34bbe] != 0x00034bca || m_ram0[0x30bde] != 0x086a0001 || m_ram0[0x400] != 1)
		return e;
	// The program's tasks: a list from 517E on; +3 is what a task is, +B its table.
	bool screen = false, reader = false;
	uint32_t at = m_ram0[0x517e];
	for (int n = 0; at && at < 0x3fff0 && n < 256; at = m_ram0[at], n++)
	{
		screen |= m_ram0[at + 3] == 0x639;
		reader |= m_ram0[at + 3] == 0x656 && m_ram0[at + 0xb] == 0x34bbe;
	}
	e.select = screen && int32_t(m_ram0[0x5006]) < 0;       // the fighter chosen, below 0 until then
	e.ready = e.select && reader;
	e.left = int(m_ram0[0xcf4d]);
	e.digit = int(m_ram0[0xcf49]);
	return e;
}

bool board::skip_system_test()
{
#ifdef ZEUS2_LIFTED_CPU
	if (read(0xa49f16) == 0x086a0001 && read(0xa49f17) == 0x62a44680)       // LDI 1,AR2; CALL A44680
	{
		m_cpu->host_argument(0xa44680, 0);
		return true;
	}
#endif
	return false;
}

void board::reset()
{
	// midzeus_state::machine_reset: RAM gets the first 1 MB of maindata and the
	// reset vector is doubled
	std::copy(m_maindata.begin(), m_maindata.begin() + 0x40000, m_ram0.begin());
	m_ram0[0] <<= 1;
	m_cmos_protected = true;
	memset(m_disk_asic_jr, 0, sizeof m_disk_asic_jr);
	m_disk_asic_jr[6] = 0xa0;   // Rev3 Athens
	memset(m_disk_asic, 0, sizeof m_disk_asic);
	memset(m_control, 0, sizeof m_control);
	m_bank = 0;
	// I/O ASIC reset
	memset(m_ioreg, 0, sizeof m_ioreg);
	m_shuffle_active = false;
	m_ioreg[IO_SOUNDCTL] = 0x0001;
	if (dcs.present())
		dcs.power_on();
	m_base_time = time(nullptr);
	m_pic.reset();
	m_video->host_reset();
	m_cpu->host_reset();
	m_fw.reset();
	// zeus2 rearms its vsync from device_reset in MAME via its start timer
	m_video->timers[1]->adjust(m_screen.time_until_vblank_start());
	m_zint_at = m_zvs_stop_at = INFINITY;
	m_zvs_start_at = now() + m_screen.time_until_vblank_start().s;
}

void board::factory_reset()
{
	std::fill(m_ram0.begin(), m_ram0.end(), 0);
	std::fill(m_ram1.begin(), m_ram1.end(), 0);
	std::fill(m_iram.begin(), m_iram.end(), 0);
	std::fill(m_zpram.begin(), m_zpram.end(), 0xffffffff);      // as in board()
	std::fill(m_timekeeper.begin(), m_timekeeper.end(), 0);
	std::fill(m_pic.nvram.begin(), m_pic.nvram.end(), 0xff);
	m_irq0_pulse = false;
	reset();
}

// ---------------------------------------------------------------- Zeus 2 timing

// VSync start is reg 0x35's high half and vsync end reg 0x36's low half, in
// lines of one field; until the game sets the display up both read 0, and the
// visible area's edges stand in (as in MAME)
double board::zeus_until_line(uint32_t line, double fallback) const
{
	line <<= m_zeus_interlaced;
	if (int(line) > m_screen.visible_area().bottom() && int(line) < m_screen.height())
		return m_screen.time_until_pos(int(line)).s;
	return fallback;
}

void board::zeus_rearm_vsync()
{
	m_zvs_stop_at = INFINITY;
	m_zvs_start_at = now() + zeus_until_line(m_ours->reg(0x35) >> 16, m_screen.time_until_vblank_start().s);
}

// display on (reg 0x10 bit 5): the display timing from the CRTC registers.
// The dot clock is the PLL's 100 MHz (video clock x 3/2) over reg 0x31's
// divider plus one (ZEUS2.md 36-41)
void board::zeus_display_setup()
{
	auto reg = [&](int r) { return m_ours->reg(r); };
	int ys = (((reg(0x39) >> 16) & 0xfff) < 0x100) ? 0 : 1;
	m_zeus_interlaced = ys;
	int hor = (int(reg(0x34) & 0xffff) - int(reg(0x33) >> 16)) << ys;
	int ver = int((reg(0x35) & 0xffff) + 1) << ys;
	int vtotal = int(reg(0x37) & 0xffff) << ys;
	int htotal = int(reg(0x34) >> 16) << ys;
	double dot = 66666700.0 * 3 / 2 / (((reg(0x31) >> 16) & 0xff) + 1) * (ys ? 4 : 1);
	m_screen.configure(htotal, vtotal, rectangle(0, hor - 1, 0, ver - 1), attotime::from_ticks(uint64_t(htotal * vtotal), dot));
	zeus_rearm_vsync();
}

void board::zeus_write_timing(uint32_t offset, uint32_t data)
{
	offset &= 0x7f;
	bool act = own_zeus();
	if (offset == 0x08)
		m_zint_at = now() + attotime::from_usec(20).s;   // "can take more" interrupt
	else if (offset == 0x10 && (data & 0x20))
	{
		if (act)
			zeus_display_setup();
		else
		{
			// the MAME device configures the screen; just follow its vsync rearm
			m_zeus_interlaced = ((m_ours->reg(0x39) >> 16) & 0xfff) >= 0x100 ? 1 : 0;
			zeus_rearm_vsync();
		}
	}
}

// the three events in the MAME device's order: interrupt, vsync start, vsync stop
void board::zeus_service(bool act)
{
	double t = now();
	if (m_zint_at <= t)
	{
		m_zint_at = INFINITY;
		if (act)
			m_cpu->host_set_input(2, ASSERT_LINE);
	}
	if (m_zvs_start_at <= now())
	{
		m_zvs_start_at = INFINITY;
		if (act)
			m_irq0_pulse = true;
		m_zvs_stop_at = now() + zeus_until_line(m_ours->reg(0x36) & 0xffff, m_screen.time_until_vblank_end().s);
	}
	if (m_zvs_stop_at <= now())
	{
		m_zvs_stop_at = INFINITY;
		zeus_rearm_vsync();
	}
}

// IRQ3: the FireWire link interrupt, gated by Disk ASIC register 1 bit 9
void board::update_firewire_irq()
{
	m_cpu->host_set_input(3, (m_fw_int && (m_disk_asic[1] & 0x200)) ? ASSERT_LINE : CLEAR_LINE);
}

uint32_t board::unhandled(offs_t addr, bool write, uint32_t data)
{
	for (auto &e : m_unhandled_counts)
		if (e.first == addr)
		{
			if (++e.second <= log_unmapped)
				fprintf(stderr, "[%06X] unhandled %s %06X%s\n", m_cpu->host_pc(), write ? "write" : "read", addr,
					write ? (" = " + std::to_string(data)).c_str() : "");
			return 0xffffffff;
		}
	m_unhandled_counts.push_back({ addr, 1 });
	if (log_unmapped > 0)
		fprintf(stderr, "[%06X] unhandled %s %06X%s\n", m_cpu->host_pc(), write ? "write" : "read", addr,
			write ? (" = " + std::to_string(data)).c_str() : "");
	return 0xffffffff;   // map.unmap_value_high()
}

// ---- TMS320C32 peripheral registers (midzeus_state::tms320c32_control_r/w)

uint32_t board::control_r(offs_t off)
{
	if (off == 0x24 || off == 0x34)
	{
		int which = (off >> 4) & 1;
		double rate = (m_control[off - 4] & 0x200) ? 60000000.0 / 4 : 10000000.0;
		return uint32_t(int64_t((now() - m_timer_start[which]) * rate));
	}
	if (off == 0x64)
		return m_cpu->host_bus_control_r();
	return m_control[off];
}

void board::control_w(offs_t off, uint32_t data)
{
	m_control[off] = data;
	if (off == 0x64)
		m_cpu->host_bus_control_w(data);
	else if ((off == 0x20 || off == 0x30) && (data & 0x40))
		m_timer_start[(off >> 4) & 1] = now();
}

// ---- I/O ASIC (midway_ioasic_device::read/write)

uint32_t board::ioasic_r(offs_t off)
{
	uint32_t result = m_ioreg[off];
	switch (off)
	{
	case IO_PORT0: result = m_shuffle_active ? in.dips : 0x2001; break;
	case IO_PORT1: result = in.system; break;
	case IO_PORT2: result = in.in1; break;
	case IO_PORT3:
	{
		static const uint8_t t49[7] = { 0x8, 0xc, 0xe, 0xf, 0x3, 0x1, 0x0 };
		uint8_t way = uint8_t((t49[std::min(in.way49y >> 4, 6)] << 4) | t49[std::min(in.way49x >> 4, 6)]);
		result = (in.in2 & 0xff00) | uint8_t(~way);   // IP_ACTIVE_LOW custom
		break;
	}
	case IO_UARTIN:
		m_ioreg[off] &= ~0x1000;
		if ((result & 0xff) == 0x0d)
			m_ioreg[off] = 0x300a;
		break;
	case IO_INTSTAT:
		result = ioasic_intstat();
		break;
	case IO_SOUNDSTAT:
		result = 0x48;     // MAME's no-DCS value
		if (dcs.present())
		{
			run_sound(now_in_slice());
			result = dcs.soundstat();
		}
		break;
	case IO_SOUNDIN:
	{
		static uint16_t val = 0;
		if (dcs.present())
		{
			run_sound(now_in_slice());
			// An empty read is a poll. The game only polls 5,000 times for the
			// sound program's "ready" after a reset (03CDBB), so the time a real
			// bus access takes matters; this is MAME's allowance (dcs.cpp).
			if (!dcs.output_full())
				m_cpu->host_eat_cycles(4444);
			result = dcs.data_r();
		}
		else
			result = val = ~val;
		break;
	}
	case IO_PICIN:
		result = m_pic.read() | (m_pic.status_r(now()) << 8);
		break;
	}
	if (log_io)
		fprintf(stderr, "[%06X] ioasic_r(%X) = %04X\n", m_cpu->host_pc(), off, result);
	return result;
}

void board::ioasic_w(offs_t off, uint32_t data)
{
	if (m_shuffle_active)
		m_ioreg[off] = data;
	if (log_io)
		fprintf(stderr, "[%06X] ioasic_w(%X) = %04X\n", m_cpu->host_pc(), off, data);
	switch (off)
	{
	case IO_PORT0:
		if (data == 0xe2)
		{
			m_shuffle_active = true;
			m_ioreg[IO_INTCTL] = 0;
			m_ioreg[IO_UARTCONTROL] = 0;
		}
		break;
	case IO_SOUNDCTL:
	case IO_SOUNDOUT:
	case IO_SOUNDIN:
		if (!dcs.present())
			break;
		run_sound(now_in_slice());
		if (off == IO_SOUNDCTL)
			dcs.reset_w(m_ioreg[off] & 1);
		else if (off == IO_SOUNDOUT)
			dcs.data_w(uint16_t(m_ioreg[off]));
		else
			dcs.ack_w();
		break;
	case IO_PICOUT:
		m_pic.write(uint8_t(m_ioreg[off]), now(), m_base_time + time_t(now()));
		break;
	case IO_UARTOUT:
		if (m_ioreg[IO_UARTCONTROL] & 0x800)
			m_ioreg[IO_UARTIN] = (m_ioreg[off] & 0xff) | 0x3000;
		else
			m_ioreg[IO_UARTIN] |= 0x2000;
		break;
	}
}

// update_ioasic_irq(): status bits; the I/O ASIC IRQ is not wired on Zeus 2
uint32_t board::ioasic_intstat()
{
	uint16_t irqbits = 0x2000;
	if (dcs.present())
		run_sound(now_in_slice());
	irqbits |= dcs.irq_state();
	irqbits |= m_ioreg[IO_UARTIN] & 0x3f00;
	irqbits |= 0x0008;   // sound FIFO empty (The Grid's sound ROMs are on the sound bus)
	if (irqbits)
		irqbits |= 0x0001;
	m_ioreg[IO_INTSTAT] = irqbits;
	return irqbits;
}

// ---- timekeeper (M48T35); clock registers follow the host clock

uint32_t board::timekeeper_r(offs_t off)
{
	if (off >= 0x7ff9)
	{
		time_t t = m_base_time + time_t(now());
		struct tm lt;
#ifdef _WIN32
		localtime_s(&lt, &t);
#else
		localtime_r(&t, &lt);
#endif
		switch (off)
		{
		case 0x7ff9: return bcd(lt.tm_sec) | 0xffffff00;
		case 0x7ffa: return bcd(lt.tm_min) | 0xffffff00;
		case 0x7ffb: return bcd(lt.tm_hour) | 0xffffff00;
		case 0x7ffc: return bcd(lt.tm_wday + 1) | 0xffffff00;
		case 0x7ffd: return bcd(lt.tm_mday) | 0xffffff00;
		case 0x7ffe: return bcd(lt.tm_mon + 1) | 0xffffff00;
		case 0x7fff: return bcd(lt.tm_year % 100) | 0xffffff00;
		}
	}
	return m_timekeeper[off] | 0xffffff00;
}

// ---------------------------------------------------------------- bus

// now() stands still within a run, and with it the line counter and the timers
bool board::steady(offs_t a) const
{
	return (a >= 0x880000 && a < 0x880080 && own_zeus()) || (a >= 0x808000 && a < 0x808080)
		|| (a >= 0x990000 && a <= 0x990003 && !log_io);
}

uint32_t board::read(offs_t a)
{
	if (a < 0x040000) return m_ram0[a];
	if (a >= 0x400000 && a < 0x440000) return m_ram1[a - 0x400000];
	if (a >= 0xa00000 && a < 0xc00000) return m_maindata[a - 0xa00000];
	if (a >= 0xc00000) return m_bankeddata[size_t(m_bank) * 0x400000 + (a - 0xc00000)];
	if (a >= 0x87fe00 && a < 0x880000) return m_iram[a - 0x87fe00];
	if (a >= 0x808000 && a < 0x808080) return control_r(a - 0x808000);
	if (a >= 0x880000 && a < 0x880080 && own_zeus())
		return m_ours->read(a - 0x880000, m_screen.vblank(), m_screen.vpos());
	if (a >= 0x880000 && a < 0x880080)
	{
		uint32_t r = m_video->zeus2_r(a - 0x880000);
		if (m_ours && shadow_reads)
		{
			uint32_t o = m_ours->read(a - 0x880000, m_screen.vblank(), m_screen.vpos());
			shadow_count[(a - 0x880000) & 0x7f][o != r]++;
			if (o != r && shadow_logged < 20)
			{
				shadow_logged++;
				fprintf(stderr, "shadow read %02X: borrowed %08X, ours %08X (frame %llu, pc %06X)\n", a - 0x880000, r, o,
					(unsigned long long)m_screen.frame_number(), m_cpu->host_pc());
			}
		}
		return r;
	}
	if (a >= 0x900000 && a < 0x940000) return m_zpram[(a - 0x900000) & 0x1ffff] | 0xffffff00;
	if (a >= 0x990000 && a < 0x990010) return ioasic_r(a - 0x990000);
	if (a >= 0x8a0000 && a < 0x8a00d0) return m_fw.read(a - 0x8a0000);
	if (a >= 0x8d0000 && a < 0x8d000a) return m_disk_asic_jr[a - 0x8d0000];
	if (a >= 0x9d0000 && a < 0x9d0010)
	{
		offs_t o = a - 0x9d0000;
		if (o == 0) return (m_disk_asic[0] & 0xffff00ff) | 0x3300;
		if (o == 1) return m_fw_int ? 0x200 : 0;
		return m_disk_asic[o];
	}
	if (a >= 0x9f0000 && a < 0x9f8000) return timekeeper_r(a - 0x9f0000);
	if (a == 0x8c0000) return in.tracky;
	if (a == 0x8c0001) return in.trackx;
	if (a >= 0x9b0000 && a <= 0x9b0004) return (in.keypad >> (((a - 0x9b0000) >> 1) << 2)) & 0xf;
	return unhandled(a, false, 0);
}

void board::write(offs_t a, uint32_t d)
{
	if (a < 0x040000) { m_ram0[a] = d; return; }
	if (a >= 0x400000 && a < 0x440000) { m_ram1[a - 0x400000] = d; return; }
	if (a >= 0x87fe00 && a < 0x880000) { m_iram[a - 0x87fe00] = d; return; }
	if (a >= 0x808000 && a < 0x808080) { control_w(a - 0x808000, d); return; }
	if (a >= 0x880000 && a < 0x880080)
	{
		zeus_capture.write(a - 0x880000, d);
		if (!own_zeus() || zeus_capture.file)
			m_video->zeus2_w(a - 0x880000, d);
		if (m_ours)
		{
			m_ours->write(a - 0x880000, d);
			zeus_write_timing(a - 0x880000, d);
		}
		return;
	}
	if (a >= 0x900000 && a < 0x940000)
	{
		if (m_disk_asic_jr[2])
			m_zpram[(a - 0x900000) & 0x1ffff] = d;
		return;
	}
	if (a >= 0x990000 && a < 0x990010) { ioasic_w(a - 0x990000, d); return; }
	if (a >= 0x8a0000 && a < 0x8a00d0) { m_fw.write(a - 0x8a0000, d); return; }
	if (a >= 0x8d0000 && a < 0x8d000a)
	{
		offs_t o = a - 0x8d0000;
		m_disk_asic_jr[o] = d;
		if (o == 5)
			m_bank = std::min<int>(d & 3, 2);
		return;
	}
	if (a >= 0x9d0000 && a < 0x9d0010)
	{
		m_disk_asic[a - 0x9d0000] = d;
		if (a == 0x9d0001)
			update_firewire_irq();
		return;
	}
	if (a == 0x9e0000) return;   // watchdog
	if (a >= 0x9f0000 && a < 0x9f8000)
	{
		if (m_disk_asic_jr[2] && !m_cmos_protected)
			m_timekeeper[a - 0x9f0000] = uint8_t(d);
		m_cmos_protected = true;
		return;
	}
	if (a == 0x9f8000) { m_cmos_protected = false; return; }
	if (a >= 0xa00000) return;   // ROM
	unhandled(a, true, d);
}

// ---------------------------------------------------------------- scheduling

void board::run_cycles(int64_t n)
{
	while (n > 0)
	{
		int slice = int(std::min<int64_t>(n, 1 << 20));
		m_slice = slice;
		m_cpu->host_run(slice);
		int done = slice - m_cpu->host_icount();
		if (done <= 0)
			done = slice;   // idling: the core eats the cycles
		m_slice = 0;
		m_cycles += done;
		n -= done;
	}
	if (dcs.present())
		run_sound(now());
}

double board::now_in_slice() const
{
	return (m_cycles + (m_slice ? m_slice - m_cpu->host_icount() : 0)) / CPU_CYCLES_PER_SEC;
}

bool board::run_frame()
{
	uint64_t frame = m_screen.frame_number();
	try
	{
		while (m_screen.frame_number() == frame)
		{
			if (m_irq0_pulse)
			{
				// vsync_changed: IRQ0 pulsed for two clocks (one CPU cycle)
				m_irq0_pulse = false;
				m_cpu->host_set_input(0, ASSERT_LINE);
				run_cycles(1);
				m_cpu->host_set_input(0, CLEAR_LINE);
			}
			double zn = own_zeus() ? zeus_next() : m_video->next_timer();
			if (zeus_shadow && m_ours)
			{
				zeus_shadow_checks++;
				if (zeus_next() != m_video->next_timer() && zeus_shadow_diffs++ < 10)
					fprintf(stderr, "zeus shadow: next event borrowed %.9f, ours %.9f (frame %llu)\n", m_video->next_timer(), zeus_next(), (unsigned long long)frame);
			}
			double next = std::min(zn, m_screen.frame_start() + m_screen.frame_period());
			int64_t n = int64_t(std::ceil((next - now()) * CPU_CYCLES_PER_SEC));
			n = std::clamp<int64_t>(n, 1, 20000);
			run_cycles(n);
			if (own_zeus())
				zeus_service(true);
			else
			{
				m_video->service_timers();
				if (zeus_shadow && m_ours)
					zeus_service(false);
			}
			m_screen.new_frame_check();
		}
	}
	catch (const std::exception &e)
	{
		fault = e.what();
		return false;
	}
	return true;
}

void board::use_our_video(int scale, int threads, bool flat_native)
{
	m_ours = std::make_unique<zeus2_video>(scale, threads);
	m_ours->set_flat_native(flat_native);
	m_video->host_no_draw = true;
}

std::unique_ptr<zeus2_video> board::rescale_video(int scale, int threads)
{
	auto fresh = std::make_unique<zeus2_video>(scale, threads);
	fresh->take_over(*m_ours);
	std::swap(fresh, m_ours);
	return fresh;
}

uint64_t board::render_later(bitmap_rgb32 &bmp)
{
	if (bmp.w != m_ours->width() || bmp.h != m_ours->height())
		bmp.resize(m_ours->width(), m_ours->height());
	return m_ours->picture_later(bmp.data.data());
}

void board::render(bitmap_rgb32 &bmp)
{
	if (m_ours)
	{
		if (bmp.w != m_ours->width() || bmp.h != m_ours->height())
			bmp.resize(m_ours->width(), m_ours->height());
		m_ours->picture(bmp.data.data());
		return;
	}
	const rectangle &vis = m_screen.visible_area();
	bmp.resize(vis.width(), vis.height());
	screen_device &scr = m_screen;
	(void)scr;
	if (!(m_video->m_zeusbase[0x10] & 0x20))
		return;
	const uint32_t *fb = m_video->host_frame();
	for (int y = 0; y < vis.height(); y++)
	{
		uint32_t addr = m_video->host_frame_addr(0, y);
		for (int x = 0; x < vis.width(); x++)
			bmp.pix(y, x) = fb[(addr + x) & (512 * 1024 * 2 - 1)] & 0xffffff;
	}
}
