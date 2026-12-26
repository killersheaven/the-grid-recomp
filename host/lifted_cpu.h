// Native lifted TMS320C32 CPU wrapper for zeus2host (killersheaven).
//
// Exposes the same tms320c3x_device host API used by host/board.cpp and
// host/main.cpp, dispatching directly into the lifted C basic blocks
// produced by tools/c3x/lift.py with no MAME CPU core at runtime.

#pragma once

#include <cstdint>
#include <vector>
#include "c3x_cpu.h"
#include "mame_shim.h"

class tms320c3x_device
{
public:
	explicit tms320c3x_device(c3x_bus &bus);
	~tms320c3x_device();

	void host_reset();
	void host_run(int cycles);
	int host_icount() const { return m_c.icount; }
	void host_eat_cycles(int n) { m_c.icount -= n; }
	void host_set_input(int line, int state);
	uint32_t &host_pc() { return m_c.pc; }
	uint32_t &host_reg(int r) { return m_c.r[r].man; }
	bool host_idling() const { return m_c.idling != 0; }
	// each time the program enters the routine at pc, its argument AR2 is value instead
	void host_argument(uint32_t pc, uint32_t value) { m_arg_pc = pc; m_arg_value = value; m_blocks[pc & (BLOCK_SLOTS - 1)] = {}; }
	uint32_t host_bus_control_r() const { return m_primary_bus_control; }
	void host_bus_control_w(uint32_t d) { m_primary_bus_control = d; }

	c3x_bus &bus() { return m_bus; }

	// the board's plain memory: 0-3FFFF, 400000-43FFFF and 87FE00-87FFFF
	void host_memory(uint32_t *ram0, uint32_t *ram1, uint32_t *iram) { m_ram0 = ram0; m_ram1 = ram1; m_iram = iram; }
	uint32_t mem_read(uint32_t a)
	{
		if (const uint32_t *p = plain(a))
			return *p;
		if (a < 0xa00000 && !m_bus.steady(a))       // above is ROM
			m_mark_dirty = true;
		return m_bus.read(a);
	}
	void mem_write(uint32_t a, uint32_t d)
	{
		uint32_t *p = plain(a);
		if (!p)
		{
			m_mark_dirty = true;
			m_bus.write(a, d);
			return;
		}
		if (*p != d && !m_mark_dirty)
		{
			if (m_mark_writes < MARK_WRITES)
				m_mark_log[m_mark_writes++] = { p, *p };
			else
				m_mark_dirty = true;
		}
		*p = d;
	}
	uint32_t irq_state() const { return m_irq_state; }

	// TI 32-bit float -> IEEE float conversion (used by zeus2.h)
	static float fp_to_float(uint32_t floatdata);

private:
	void check_irqs();
	void mark(uint32_t pc);
	void skip_wait();
	uint32_t *plain(uint32_t a) const
	{
		if (a < 0x40000)
			return m_ram0 ? m_ram0 + a : nullptr;
		if (a - 0x87fe00u < 0x200)
			return m_iram ? m_iram + (a - 0x87fe00) : nullptr;
		if (a - 0x400000u < 0x40000)
			return m_ram1 ? m_ram1 + (a - 0x400000) : nullptr;
		return nullptr;
	}

	c3x_bus &m_bus;
	c3x_cpu m_c;
	uint32_t *m_ram0 = nullptr, *m_ram1 = nullptr, *m_iram = nullptr;
	static constexpr uint32_t NO_MARK = 0xFFFFFFFFu;
	static constexpr int MARK_WRITES = 16;
	c3x_cpu m_mark = {};
	uint32_t m_mark_pc = NO_MARK;
	int m_mark_left = 0, m_mark_writes = 0;
	bool m_mark_dirty = false;
	struct { uint32_t *at; uint32_t was; } m_mark_log[MARK_WRITES];
	struct block_slot { uint32_t pc = 0xFFFFFFFFu; uint32_t (*fn)(c3x_cpu *) = nullptr; };
	static constexpr uint32_t BLOCK_SLOTS = 1 << 16;
	std::vector<block_slot> m_blocks = std::vector<block_slot>(BLOCK_SLOTS);
	uint32_t m_irq_state = 0;
	uint32_t m_arg_pc = 0xFFFFFFFFu, m_arg_value = 0;
	uint32_t m_primary_bus_control = 0x000010f8u;
};
