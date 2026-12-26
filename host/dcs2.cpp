#include "dcs2.h"
#include "adsp2100.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace {
// index from 3FE0 (dcs.cpp's register list)
enum { PROG_FLAG_DATA = 5, PROG_FLAG_CONTROL = 6, S1_AUTOBUF = 15, S1_SCLKDIV = 17, S1_CONTROL = 18,
	TIMER_SCALE = 27, TIMER_COUNT = 28, TIMER_PERIOD = 29, SYSCONTROL = 31 };
}

dcs2_board::dcs2_board() : m_cpu(std::make_unique<adsp21xx_device>(*this)) { }
dcs2_board::~dcs2_board() = default;

uint32_t dcs2_board::pc() const { return m_cpu->host_pc(); }

bool dcs2_board::load(const std::string &dir)
{
	// ROM_REGION16_LE( 0xc00000, "dcs" ): u2, u3, u4, 4 MB each
	std::vector<uint8_t> all;
	for (const char *n : { "/the_grid.u2", "/the_grid.u3", "/the_grid.u4" })
	{
		std::ifstream f(dir + n, std::ios::binary);
		std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
		if (b.size() != 0x400000)
			return false;
		all.insert(all.end(), b.begin(), b.end());
	}
	m_rom.resize(all.size() / 2);
	for (size_t i = 0; i < m_rom.size(); i++)
		m_rom[i] = uint16_t(all[i * 2] | (all[i * 2 + 1] << 8));
	return true;
}

void dcs2_board::dump(const std::string &path) const
{
	std::vector<uint32_t> w(0x4000, 0);
	std::copy(std::begin(m_int_pram), std::end(m_int_pram), w.begin());
	std::copy(std::begin(m_ext_pram), std::end(m_ext_pram), w.begin() + 0x800);
	std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(w.data()), w.size() * 4);
}

// ---------------------------------------------------------------- reset

void dcs2_board::boot()
{
	// the boot page comes from the ROM page register, one byte per ROM word
	uint32_t page = (m_sdrc[2] & 0x1fff) * 0x1000;
	uint8_t buf[0x1000];
	for (int i = 0; i < 0x1000; i++)
		buf[i] = uint8_t(m_rom[(page + i) % m_rom.size()]);
	uint32_t words[0x800] = {};
	m_cpu->load_boot_data(buf, words);
	memcpy(m_int_pram, words, sizeof m_int_pram);
}

void dcs2_board::board_reset()
{
	memset(m_sdrc, 0, sizeof m_sdrc);
	memset(m_control, 0, sizeof m_control);
	m_size = 0;
	m_incs = 0;
	m_ireg = 0;
	m_cpu->host_set_input(ADSP2101_IRQ0, CLEAR_LINE);
	m_cpu->host_set_input(ADSP2101_IRQ1, CLEAR_LINE);
	m_cpu->host_set_input(ADSP2101_IRQ2, CLEAR_LINE);
	m_input_full = m_output_full = false;
	m_irq_state = 0x0080;
	boot();
	m_timer_ignore = false;
	m_timer_enabled = false;
	m_timer_scale = 1;
	m_timer_at = NEVER;
}

void dcs2_board::power_on()
{
	// m_time runs on: the main board's clock does too when the game is started over
	m_dac_at = m_sport0_at = NEVER;
	m_reboot = false;
	board_reset();
	m_cpu->host_reset();
	m_halted = false;
}

void dcs2_board::reset_w(int state)
{
	if (log_io)
		fprintf(stderr, "%.4f dcs reset %s\n", time_now() / CLOCK, state ? "off" : "on");
	if (!state)
	{
		board_reset();
		m_halted = true;
	}
	else if (m_halted)
	{
		m_cpu->host_reset();
		m_halted = false;
	}
}

// ---------------------------------------------------------------- running

uint64_t dcs2_board::cycles() const { return m_cpu->host_total_cycles(); }
uint64_t dcs2_board::time_now() const { return m_time + m_cpu->host_elapsed(); }

void dcs2_board::run_cycles(uint64_t n)
{
	if (m_halted)
	{
		m_time += n;
		return;
	}
	m_time += m_cpu->host_run(int(n));
	if (m_reboot)
	{
		// SYSCONTROL bit 9: software reboot from the current ROM page
		m_reboot = false;
		m_cpu->host_reset();
	}
}

void dcs2_board::rearm(uint64_t &event, uint64_t when)
{
	event = when;
	m_cpu->host_end_slice();
}

void dcs2_board::run_until(double seconds)
{
	uint64_t target = uint64_t(seconds * CLOCK);
	while (m_time < target)
	{
		uint64_t next = std::min({ target, m_timer_at, m_dac_at, m_sport0_at });
		if (next > m_time)
			run_cycles(std::min<uint64_t>(next - m_time, 1 << 20));
		if (m_timer_at <= m_time) fire_timer();
		if (m_dac_at <= m_time) fire_dac();
		if (m_sport0_at <= m_time) fire_sport0();
	}
}

// ---------------------------------------------------------------- host side

void dcs2_board::data_w(uint16_t data)
{
	if (log_io)
		fprintf(stderr, "%.4f dcs <- %04X%s [%04X]\n", time_now() / CLOCK, data, m_input_full ? " (previous word unread)" : "", m_cpu->host_pc());
	m_cpu->host_set_input(ADSP2101_IRQ2, ASSERT_LINE);
	m_input_full = true;
	m_irq_state &= ~0x0080;
	// master volume: 55AA, then the volume with its complement
	if (m_last_word == 0x55aa && (data >> 8) == (~data & 0xff))
		master_volume = data >> 8;
	m_last_word = data;
	m_input = data;
}

uint16_t dcs2_board::data_r()
{
	m_irq_state &= ~0x0040;
	return m_output;
}

void dcs2_board::ack_w() { m_output_full = false; }

uint16_t dcs2_board::soundstat() const
{
	return uint16_t((m_output_full ? 0x40 : 0) | (m_input_full ? 0 : 0x80) | 0x08 | (m_output_control & 0xff00));
}

// ---------------------------------------------------------------- DSP buses

void dcs2_board::unhandled(const char *what, uint32_t a, uint32_t d)
{
	if (log_unmapped > 0)
	{
		log_unmapped--;
		fprintf(stderr, "dcs [%04X] unhandled %s %04X (%04X)\n", m_cpu->host_pc(), what, a, d);
	}
}

uint32_t dcs2_board::program_read(uint32_t a)
{
	if (a < 0x200) return m_int_pram[a];
	if (a >= 0x800 && (m_sdrc[0] & 0x0800)) return m_ext_pram[a - 0x800];
	unhandled("program read", a, 0);
	return 0xffffff;
}

void dcs2_board::program_write(uint32_t a, uint32_t d)
{
	if (a < 0x200) m_int_pram[a] = d;
	else if (a >= 0x800 && (m_sdrc[0] & 0x0800)) m_ext_pram[a - 0x800] = d;
	else unhandled("program write", a, d);
}

// SDRC register 0: bits 0-1 ROM window (0000, 3000, 3400, none), bit 4 window
// size (4k/1k), bit 5 window in data space, bit 11 SRAM on, bit 12 SRAM bank
uint16_t dcs2_board::data_read(uint32_t a)
{
	if (a >= 0x3fe0) return control_r(a - 0x3fe0);
	if (a >= 0x3800 && a < 0x3a00) return m_iram[a - 0x3800];
	int st = m_sdrc[0] & 3;
	if ((m_sdrc[0] & 0x20) && st != 3)
	{
		uint32_t base = st == 0 ? 0x0000 : st == 1 ? 0x3000 : 0x3400;
		uint32_t size = (!(m_sdrc[0] & 0x10) && st != 0) ? 0x1000 : 0x400;
		if (a >= base && a < base + size && a < 0x3800)
			return m_rom[((m_sdrc[2] & 0x1fff) * size + (a - base)) % m_rom.size()];
	}
	if (a >= 0x0800 && a < 0x3800 && (m_sdrc[0] & 0x0800))
	{
		if (!(m_sdrc[0] & 0x1000)) return m_sram[a - 0x0800];
		if (a >= 0x2800) return m_sram[a - 0x0800];
		if (a >= 0x1800) return m_sram[a - 0x1800 + 0x3000];
	}
	switch (a)
	{
	case 0x400: return m_input;
	case 0x402: m_output_control_cycles = cycles(); return m_output_control;
	case 0x403: return uint16_t((m_input_full ? 0x80 : 0) | (m_output_full ? 0 : 0x40) | 0x08);
	case 0x404: case 0x405: case 0x406: case 0x407: return 0;    // FIFO, never filled here
	case 0x480: case 0x481: case 0x482: case 0x483: return sdrc_r(a - 0x480);
	}
	unhandled("data read", a, 0);
	return 0xffff;
}

void dcs2_board::data_write(uint32_t a, uint16_t d)
{
	if (a >= 0x3fe0) { control_w(a - 0x3fe0, d); return; }
	if (a >= 0x3800 && a < 0x3a00) { m_iram[a - 0x3800] = d; return; }
	if (a >= 0x0800 && a < 0x3800 && (m_sdrc[0] & 0x0800))
	{
		if (!(m_sdrc[0] & 0x1000) || a >= 0x2800) { m_sram[a - 0x0800] = d; return; }
		if (a >= 0x1800) { m_sram[a - 0x1800 + 0x3000] = d; return; }
	}
	switch (a)
	{
	case 0x400:
		m_input_full = false;
		m_irq_state |= 0x0080;
		m_cpu->host_set_input(ADSP2101_IRQ2, CLEAR_LINE);
		return;
	case 0x401:
		if (log_io)
			fprintf(stderr, "%.4f dcs -> %04X [%04X]\n", time_now() / CLOCK, d, m_cpu->host_pc());
		m_output = d;
		m_output_full = true;
		m_irq_state |= 0x0040;
		return;
	case 0x402:
		m_output_control = d;
		m_output_control_cycles = 0;
		return;
	case 0x480: case 0x481: case 0x482: case 0x483: sdrc_w(a - 0x480, d); return;
	}
	unhandled("data write", a, d);
}

// ---------------------------------------------------------------- SDRC ASIC

uint16_t dcs2_board::sdrc_r(int off) const
{
	if (off != 3)
		return m_sdrc[off];
	static const uint16_t ids[8] = { 0x5a81, 0x5aa4, 0x5a00, 0x5ab9, 0x5a03, 0x5a69, 0x5a20, 0x5aff };
	int mode = m_sdrc[0] >> 13;
	return mode == 2 ? uint16_t(0x5a00 | ((m_seed & 0x3f) << 1)) : ids[mode];
}

void dcs2_board::sdrc_w(int off, uint16_t d)
{
	if (off != 3)
	{
		m_sdrc[off] = d;
		return;
	}
	uint8_t &s = m_seed;
	switch (m_sdrc[0] >> 13)
	{
	case 1: s = uint8_t(d); break;
	case 3: s = uint8_t((s << 1) | 1); break;
	case 4: s = uint8_t(s + (s >> 1)); break;
	case 5: s = uint8_t(s ^ ((s << 1) | 1)); break;
	case 6: s = uint8_t((((s << 7) ^ (s << 5) ^ (s << 4) ^ (s << 3)) & 0x80) | (s >> 1)); break;
	case 7: s = uint8_t(~s); break;
	}
}

// ---------------------------------------------------------------- DSP control registers

uint16_t dcs2_board::control_r(int off)
{
	if (off == PROG_FLAG_DATA)
	{
		uint16_t r = (m_control[PROG_FLAG_CONTROL] & m_control[PROG_FLAG_DATA]) | (m_progflags & ~m_control[PROG_FLAG_CONTROL]);
		m_progflags ^= 6;
		return r;
	}
	if (off == TIMER_COUNT)
		update_timer_count();
	return m_control[off];
}

void dcs2_board::control_w(int off, uint16_t d)
{
	m_control[off] = d;
	switch (off)
	{
	case SYSCONTROL:
		if (d & 0x0200)
		{
			boot();
			m_control[SYSCONTROL] = 0;
			m_reboot = true;
			m_cpu->host_end_slice();
		}
		if (!(d & 0x0800))
			m_dac_at = NEVER;
		// SPORT0 is the sound program's 1 kHz tick
		if (d & 0x1000)
			rearm(m_sport0_at, time_now() + 160);
		else
			m_sport0_at = NEVER;
		break;
	case S1_AUTOBUF:
		if (!(d & 2))
			m_dac_at = NEVER;
		break;
	case TIMER_SCALE:
		d = (d & 0xff) + 1;
		if (d != m_timer_scale)
		{
			update_timer_count();
			m_timer_scale = d;
			reset_timer();
		}
		break;
	case TIMER_COUNT:
		m_timer_start_count = d;
		reset_timer();
		break;
	case TIMER_PERIOD:
		if (d != m_timer_period)
		{
			update_timer_count();
			m_timer_period = d;
			reset_timer();
		}
		break;
	}
}

// ---------------------------------------------------------------- DSP timer

void dcs2_board::update_timer_count()
{
	if (!m_timer_enabled)
		return;
	uint64_t clocks = (cycles() - m_timer_start_cycles) / m_timer_scale;
	if (clocks < m_timer_start_count + 1)
		m_timer_start_count -= uint32_t(clocks);
	else
	{
		clocks -= m_timer_start_count + 1;
		m_timer_start_count = m_timer_period - uint32_t(clocks % (m_timer_period + 1));
	}
	m_control[TIMER_COUNT] = uint16_t(m_timer_start_count);
}

void dcs2_board::reset_timer()
{
	if (!m_timer_enabled)
		return;
	m_timer_start_cycles = cycles();
	m_timers_fired = 0;
	// a handler that only refreshes the DRAM does not need to run
	static const uint32_t stub[5] = { 0x0c0030, 0x804828, 0x904828, 0x0c0020, 0x0a001f };
	if (!m_timer_ignore && !memcmp(&m_int_pram[0x18], stub, sizeof stub))
		m_timer_ignore = true;
	if (!m_timer_ignore)
		rearm(m_timer_at, time_now() + uint64_t(m_timer_scale) * (m_timer_start_count + 1));
}

void dcs2_board::timer_enable(int state)
{
	if (state)
	{
		m_timer_enabled = true;
		reset_timer();
	}
	else
	{
		update_timer_count();
		m_timer_enabled = false;
		m_timer_at = NEVER;
	}
}

void dcs2_board::fire_timer()
{
	m_timers_fired++;
	m_timer_at = NEVER;
	if (!m_timer_ignore && (m_timer_period > 10 || m_timer_scale > 1))
	{
		uint64_t due = m_timer_start_cycles + uint64_t(m_timer_scale) * (m_timer_start_count + 1 + m_timers_fired * uint64_t(m_timer_period + 1));
		uint64_t c = cycles();
		m_timer_at = m_time + (due > c ? due - c : 1);
	}
	m_cpu->host_set_input(ADSP2101_TIMER, ASSERT_LINE);
	m_cpu->host_set_input(ADSP2101_TIMER, CLEAR_LINE);
}

void dcs2_board::fire_sport0()
{
	m_sport0_at += uint64_t(CLOCK / 1000);
	// the sound program changes the output control register outside interrupts;
	// skip a tick that would land inside that (see dcs.cpp's sport0_irq)
	if (cycles() - m_output_control_cycles > 5)
	{
		m_cpu->host_set_input(ADSP2101_SPORT0_RX, ASSERT_LINE);
		m_cpu->host_set_input(ADSP2101_SPORT0_RX, CLEAR_LINE);
	}
}

// ---------------------------------------------------------------- serial port 1: the DAC

void dcs2_board::sport_tx(int port, uint16_t)
{
	if (port != 1)
		return;
	m_dac_at = NEVER;
	if (!(m_control[SYSCONTROL] & 0x0800) || !(m_control[S1_AUTOBUF] & 2))
		return;
	m_ireg = (m_control[S1_AUTOBUF] >> 9) & 7;
	int mreg = ((m_control[S1_AUTOBUF] >> 7) & 3) | (m_ireg & 4);
	m_incs = m_cpu->host_m(mreg);
	m_size = m_cpu->host_l(m_ireg);
	m_cpu->host_set_i(m_ireg, m_cpu->host_i(m_ireg) & ~0xfu);

	double r = 31250.0;     // external frame clock
	if (m_control[S1_CONTROL] & 0x4000)
		r = CLOCK / (2.0 * (m_control[S1_SCLKDIV] + 1)) / 32.0;
	if (log_io || r != m_rate)
		fprintf(stderr, "dcs [%04X] DAC on: %.1f Hz, buffer %04X size %X step %d\n", m_cpu->host_pc(), r,
			m_cpu->host_i(m_ireg), m_size, m_incs);
	m_rate = r;
	if (m_incs > 0 && m_size)
	{
		// one event per half buffer
		m_dac_period = m_size / (4.0 * m_incs) / r * CLOCK;
		m_dac_time = double(time_now()) + m_dac_period;
		rearm(m_dac_at, uint64_t(m_dac_time));
	}
}

void dcs2_board::fire_dac()
{
	m_dac_time += m_dac_period;
	m_dac_at = uint64_t(m_dac_time);

	uint32_t reg = m_cpu->host_i(m_ireg);
	int count = int(m_size / (2 * m_incs)) & ~1;
	int repeat = std::max(1, int(OUT_RATE / m_rate + 0.5));
	if (keep_samples)
	{
		// silence while the DAC was off
		size_t at = size_t(double(m_time) / CLOCK * OUT_RATE) * 2;
		size_t block = size_t(count) * repeat;
		if (at > samples.size() + block * 2)
			samples.resize(at - block, 0);
	}
	for (int i = 0; i < count; i += 2)
	{
		// the first word of each pair is the right channel
		int16_t r = int16_t(data_read(reg & 0x3fff));
		int16_t l = int16_t(data_read((reg + m_incs) & 0x3fff));
		reg += 2 * m_incs;
		for (int k = 0; keep_samples && k < repeat; k++)
		{
			samples.push_back(l);
			samples.push_back(r);
		}
		for (int k = 0; keep_live && k < repeat; k++)
		{
			live.push_back(l);
			live.push_back(r);
		}
	}
	uint32_t base = m_cpu->host_base(m_ireg);
	bool wrap = reg >= base + m_size;
	m_cpu->host_set_i(m_ireg, wrap ? base : reg);
	if (wrap)
	{
		m_cpu->host_set_input(ADSP2101_IRQ1, ASSERT_LINE);
		run_cycles(1);
		m_cpu->host_set_input(ADSP2101_IRQ1, CLEAR_LINE);
	}
}
