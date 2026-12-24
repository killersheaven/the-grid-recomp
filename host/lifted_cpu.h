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
	uint32_t host_bus_control_r() const { return m_primary_bus_control; }
	void host_bus_control_w(uint32_t d) { m_primary_bus_control = d; }

	c3x_bus &bus() { return m_bus; }
	uint32_t irq_state() const { return m_irq_state; }

	// TI 32-bit float -> IEEE float conversion (used by zeus2.h)
	static float fp_to_float(uint32_t floatdata);

private:
	void check_irqs();

	c3x_bus &m_bus;
	c3x_cpu m_c;
	struct block_slot { uint32_t pc = 0xFFFFFFFFu; uint32_t (*fn)(c3x_cpu *) = nullptr; };
	static constexpr uint32_t BLOCK_SLOTS = 1 << 16;
	std::vector<block_slot> m_blocks = std::vector<block_slot>(BLOCK_SLOTS);
	uint32_t m_irq_state = 0;
	uint32_t m_primary_bus_control = 0x000010f8u;
};
