// The Grid / Zeus 2 board model for the host runtime.
//
// Memory map, device behaviour and timing follow MAME's midzeus.cpp and
// midwayic.cpp (BSD-3-Clause, Aaron Giles and contributors; see
// runtime/LICENSE-MAME.txt). This is our own code written against that
// reference. The CPU core and Zeus 2 video device are MAME's own, generated
// into the build by tools/c3x/port_mame_core.py and port_mame_zeus2.py.

#pragma once

#include <chrono>

#include <array>
#include <ctime>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "mame_video_shim.h"
#include "zeus2_capture.h"
#include "pic2.h"
#include "firewire.h"
#include "dcs2.h"

class tms320c3x_device;
#include "codes.h"

class zeus2_device;

constexpr double CPU_CYCLES_PER_SEC = 60000000.0 / 2;   // 60 MHz, 2 clocks per cycle
constexpr double ZEUS2_CLOCK = 66666700.0;

struct inputs
{
	uint16_t dips = 0xffff;     // DS1 (all off: Normal mode, USA-1, show blood)
	uint16_t system = 0xffff;   // coins, starts, test, service (active low)
	uint16_t in1 = 0xffff;
	uint16_t in2 = 0xffff;      // low byte: 49-way stick, set from way49x/y
	uint16_t keypad = 0;        // active high
	uint8_t trackx = 0, tracky = 0;
	uint8_t way49x = 0x38, way49y = 0x38;
};

// The host's screen; geometry starts as midzeus2's set_raw() and follows
// Zeus 2 reg 0x10 writes, like MAME's screen_device::configure().
class host_screen : public screen_device
{
public:
	host_screen();
	int vpos() const override;
	bool vblank() const override;
	int height() const override { return m_vtotal; }
	const rectangle &visible_area() const override { return m_vis; }
	attotime time_until_pos(int line) const override;
	attotime time_until_vblank_start() const override { return time_until_pos(m_vis.max_y + 1); }
	attotime time_until_vblank_end() const override;
	void configure(int htotal, int vtotal, const rectangle &vis, const attotime &frame) override;

	double frame_period() const { return m_frame; }
	double frame_start() const { return m_frame_start; }
	void new_frame_check();       // advance m_frame_start when a frame has passed
	uint64_t frame_number() const { return m_frame_no; }

private:
	int m_htotal, m_vtotal;
	rectangle m_vis;
	double m_frame, m_line;
	double m_frame_start = 0;
	uint64_t m_frame_no = 0;
};

class board : public c3x_bus
{
public:
	board();
	~board();

	bool load(const std::string &image_dir, const std::string &nvram_dir);
	bool save_nvram(const std::string &dir);
	// The operator's volume in the battery RAM (test menu, Volume Adjustment, 0-100;
	// the factory's is 40), or -1 while the settings aren't filled in yet.
	// The game writes their checksum some time after a change: settled false skips that.
	int operator_volume(bool settled = true) const;
	// Two of the settings under Game Adjustments in the arcade test menu, in battery RAM.
	// The game checks a sum over all ten of them and goes back to the factory's when it is
	// wrong, so both are written together, and only over a sum that is right.
	enum adjustment { FREE_PLAY = 0x2b, DIFFICULTY = 0x2c, BLOOD = 0x32 };     // 0 or 1; 0 to 4; 0 none, 1 default, 2 max
	int adjusted(adjustment which) const;                   // -1: not set up yet, or being written
	bool adjust(adjustment which, int value);
	// the blood level the running game took from there (and the DIP switch) when it started
	void blood_now(int from, int to);
	// Frames in one second of the solo match clock. The program sets 34 when a match starts
	// (38EFB), takes any number from 30 to 60, and does the last five seconds in 55 itself.
	// Call once per frame. With 34 this never writes anything.
	static constexpr int CLOCK_ARCADE = 34;
	void solo_clock(int frames);
	// the keypad at the character select, read only
	codes::entry code_entry() const;
	// The game's start-up routine takes an argument: 1 runs the arcade board's system test
	// (memory, ROM checksums, sound board) first, 0 goes straight on. The game itself always
	// passes 1. False if this version's code isn't the one we know.
	bool skip_system_test();
	static constexpr int SYSTEM_TEST_FRAMES = 1342;
	void reset();
	// the board as it left the factory, switched on: battery RAM (high scores, players, the
	// arcade test menu's settings) and work RAM cleared. The clocks run on.
	void factory_reset();

	// run until the next frame boundary; false on a CPU fault
	bool run_frame();
	// copy the visible frame (MAME's screen_update) as 0x00RRGGBB
	void render(bitmap_rgb32 &bmp);
	// render() that comes back at once (zeus2_video::picture_later); our own chip only
	uint64_t render_later(bitmap_rgb32 &bmp);
	// draw with our own Zeus 2 chip (runtime/zeus2_video.h) at scale x 512x400;
	// the MAME-derived chip then keeps only registers, timing and reads
	void use_our_video(int scale, int threads, bool flat_native);
	zeus2_video *our_video() { return m_ours.get(); }
	// change our chip's scale while the game runs; returns the old chip, to delete once nothing shows from it
	std::unique_ptr<zeus2_video> rescale_video(int scale, int threads);

	// c3x_bus
	uint32_t read(offs_t addr) override;
	bool steady(offs_t a) const override;
	void write(offs_t addr, uint32_t data) override;

	tms320c3x_device &cpu() { return *m_cpu; }
	zeus2_device &video() { return *m_video; }
	host_screen &screen() { return m_screen; }
	dcs2_board dcs;      // sound; runs when its ROMs are loaded
	zeus2_capture zeus_capture;
	void capture_start(const std::string &path) { zeus_capture.start(*m_video, path); }
	void capture_frame() { if (zeus_capture.file) zeus_capture.frame_end(*m_video); }
	double sound_seconds = 0;   // host time spent in it
	// --shadow-reads: answer every Zeus 2 read from the borrowed chip but check ours
	bool shadow_reads = false;
	// --zeus-shadow: the MAME device stays in charge of reads and timing; ours
	// runs beside it and every difference in event times is counted
	bool zeus_shadow = false;
	uint64_t zeus_shadow_checks = 0, zeus_shadow_diffs = 0;
	uint64_t shadow_count[0x80][2] = {};
	int shadow_logged = 0;
	void run_sound(double until)
	{
		auto t = std::chrono::steady_clock::now();
		dcs.run_until(until);
		sound_seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
	}
	inputs in;

	double now() const { return m_cycles / CPU_CYCLES_PER_SEC; }
	double now_in_slice() const;    // now() plus the CPU's progress in this slice
	uint64_t cycles() const { return m_cycles; }

	int log_unmapped = 16;  // log the first N accesses to each unhandled address
	bool log_io = false;
	std::string fault;

private:
	uint32_t unhandled(offs_t addr, bool write, uint32_t data);
	uint32_t control_r(offs_t off);
	void control_w(offs_t off, uint32_t data);
	uint32_t ioasic_r(offs_t off);
	void ioasic_w(offs_t off, uint32_t data);
	uint32_t timekeeper_r(offs_t off);
	uint32_t ioasic_intstat();
	void run_cycles(int64_t n);

	std::unique_ptr<tms320c3x_device> m_cpu;
	host_screen m_screen;
	std::unique_ptr<zeus2_device> m_video;
	std::unique_ptr<zeus2_video> m_ours;

	int m_clock = CLOCK_ARCADE;         // what solo_clock() last left there
	std::vector<uint32_t> m_ram0, m_ram1, m_iram;
	std::vector<uint32_t> m_maindata, m_bankeddata;
	std::vector<uint32_t> m_zpram;
	std::vector<uint8_t> m_timekeeper;
	serial_pic2 m_pic;
	firewire_link m_fw;
	bool m_fw_int = false;
	void update_firewire_irq();
	uint32_t m_control[0x80] = {};
	uint32_t m_disk_asic[0x10] = {};
	uint32_t m_disk_asic_jr[0x10] = {};
	bool m_cmos_protected = true;
	int m_bank = 0;

	// I/O ASIC (midwayic.cpp, SHUFFLE_STANDARD = identity map)
	uint32_t m_ioreg[16] = {};
	bool m_shuffle_active = false;
	int m_slice = 0;

	uint64_t m_cycles = 0;
	time_t m_base_time = 0;        // wall clock at reset; the clocks advance with emulated time
	double m_timer_start[2] = {};
	bool m_irq0_pulse = false;
	// Zeus 2 timing, our own (used with our chip): the FIFO interrupt 20 us after
	// each FIFO word, and the vsync line between the lines in regs 0x35 and 0x36.
	// Same events, in the same order, as the MAME device's three timers.
	double m_zint_at = INFINITY, m_zvs_start_at = INFINITY, m_zvs_stop_at = INFINITY;
	int m_zeus_interlaced = 0;      // lines doubled, as set up at the last display-on
	bool own_zeus() const { return m_ours && !zeus_shadow; }
	double zeus_until_line(uint32_t line, double fallback) const;
	void zeus_rearm_vsync();
	void zeus_display_setup();
	void zeus_write_timing(uint32_t offset, uint32_t data);
	double zeus_next() const { return std::min({ m_zint_at, m_zvs_start_at, m_zvs_stop_at }); }
	void zeus_service(bool act);
	std::vector<std::pair<uint32_t, int>> m_unhandled_counts;
};

extern board *g_board;
