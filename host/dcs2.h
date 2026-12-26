// DCS2 sound board (ADSP-2104 version with the SDRC ASIC, ROM based), as on
// the Zeus 2 boards.
//
// Behaviour follows MAME's src/mame/shared/dcs.cpp (BSD-3-Clause, Aaron Giles;
// see runtime/LICENSE-MAME.txt); this is our own code written against that
// reference. The DSP runs the game's own sound program from the player's ROMs.
//
// The board is run lazily: the host calls run_until() with the main CPU's time
// before each access to the sound registers and once per slice. The I/O ASIC's
// interrupt is not wired on Zeus 2, so nothing here has to interrupt the main
// CPU between those points.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "adsp_shim.h"

class adsp21xx_device;

class dcs2_board : public adsp_bus
{
public:
	static constexpr double CLOCK = 16000000.0;     // one instruction per clock

	dcs2_board();
	~dcs2_board();

	bool load(const std::string &rom_dir);          // the_grid.u2/.u3/.u4
	bool present() const { return !m_rom.empty(); }

	void power_on();                                // at machine reset
	void run_until(double seconds);

	// host side (through the I/O ASIC)
	void reset_w(int state);                        // SOUNDCTL bit 0, low holds reset
	void data_w(uint16_t data);
	uint16_t data_r();
	void ack_w();
	bool output_full() const { return m_output_full; }
	uint16_t soundstat() const;                     // IOASIC_SOUNDSTAT value
	uint16_t irq_state() const { return m_irq_state; }

	// adsp_bus
	uint32_t program_read(uint32_t a) override;
	void program_write(uint32_t a, uint32_t d) override;
	uint16_t data_read(uint32_t a) override;
	void data_write(uint32_t a, uint16_t d) override;
	void timer_enable(int state) override;
	void sport_tx(int port, uint16_t data) override;

	// stereo output, left then right, at OUT_RATE; positions follow board time
	// (the self-test chime runs the DAC at half rate, so its samples repeat)
	static constexpr double OUT_RATE = 31250.0;
	std::vector<int16_t> samples;
	bool keep_samples = false;
	std::vector<int16_t> live;      // same, for a player to take and clear each frame
	bool keep_live = false;
	int master_volume = -1;         // as the game last sent it

	bool log_io = false;
	int log_unmapped = 16;
	uint32_t pc() const;
	void dump(const std::string &path) const;       // program space, 4000 words of 32 bits

private:
	static constexpr uint64_t NEVER = ~uint64_t(0);

	void board_reset();
	void boot();
	void sdrc_w(int off, uint16_t d);
	uint16_t sdrc_r(int off) const;
	uint16_t control_r(int off);
	void control_w(int off, uint16_t d);
	uint64_t cycles() const;
	uint64_t time_now() const;              // m_time plus the current slice so far
	void rearm(uint64_t &event, uint64_t when);
	void update_timer_count();
	void reset_timer();
	void fire_timer();
	void fire_dac();
	void fire_sport0();
	void run_cycles(uint64_t n);
	void unhandled(const char *what, uint32_t a, uint32_t d);

	std::unique_ptr<adsp21xx_device> m_cpu;
	std::vector<uint16_t> m_rom;
	uint32_t m_int_pram[0x200] = {};
	uint32_t m_ext_pram[0x3800] = {};
	uint16_t m_sram[0x4000] = {};           // 0000/1000/2000 = bank 0, 3000 = bank 1's 1800-27ff
	uint16_t m_iram[0x200] = {};
	uint16_t m_control[32] = {};
	uint16_t m_sdrc[4] = {};
	uint8_t m_seed = 0;

	bool m_halted = false, m_reboot = false;
	uint16_t m_last_word = 0;               // 55AA: the next word is the master volume
	uint16_t m_input = 0, m_output = 0, m_output_control = 0;
	bool m_input_full = false, m_output_full = false;
	uint16_t m_irq_state = 0x0080;          // 80 = input empty, 40 = output full
	uint64_t m_output_control_cycles = 0;
	uint8_t m_progflags = 0;

	uint64_t m_time = 0;                    // board time in DSP clocks, runs on in reset
	uint64_t m_timer_at = NEVER, m_dac_at = NEVER, m_sport0_at = NEVER;
	double m_dac_time = 0, m_dac_period = 0;

	bool m_timer_enabled = false, m_timer_ignore = false;
	uint64_t m_timer_start_cycles = 0;
	uint32_t m_timer_start_count = 0, m_timer_scale = 1, m_timer_period = 0, m_timers_fired = 0;

	int m_ireg = 0, m_incs = 0;
	uint32_t m_size = 0;
	double m_rate = 31250.0;
};
