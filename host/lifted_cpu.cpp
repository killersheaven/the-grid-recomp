// Native lifted TMS320C32 CPU wrapper implementation (killersheaven).

#include "lifted_cpu.h"

#include "c3x_lifted.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>

extern "C" uint32_t c3x_host_read(c3x_cpu *c, uint32_t addr)
{
	auto *self = static_cast<tms320c3x_device *>(c->host);
	return self->bus().read(addr & 0x00FFFFFFu);
}

extern "C" void c3x_host_write(c3x_cpu *c, uint32_t addr, uint32_t data)
{
	auto *self = static_cast<tms320c3x_device *>(c->host);
	self->bus().write(addr & 0x00FFFFFFu, data);
}

extern "C" void c3x_host_special(c3x_cpu *c, int reg)
{
	auto *self = static_cast<tms320c3x_device *>(c->host);
	if (reg == C3X_IOF)
	{
		uint32_t iof = C3X_I(c, C3X_IOF);
		if (iof & 0x002u)
			self->bus().xf(0, (iof >> 2) & 1u);
		if (iof & 0x020u)
			self->bus().xf(1, (iof >> 6) & 1u);
	}
	else if (reg == C3X_ST || reg == C3X_IF || reg == C3X_IE)
	{
		// Keep level-sensitive external interrupts reflected in IF on TMS320C32
		// when ST bit 14 (edge/level) is clear.
		if ((C3X_I(c, C3X_ST) & 0x4000u) == 0)
			C3X_I(c, C3X_IF) |= self->irq_state() & 0x0fu;
	}
}

tms320c3x_device::tms320c3x_device(c3x_bus &bus)
	: m_bus(bus)
{
	memset(&m_c, 0, sizeof(m_c));
	m_c.host = this;
}

tms320c3x_device::~tms320c3x_device() = default;

void tms320c3x_device::host_reset()
{
	memset(m_c.r, 0, sizeof(m_c.r));
	m_c.bkmask = 0;
	m_c.idling = 0;
	m_c.lopower = 0;
	m_c.icount = 0;
	m_c.pc = m_bus.read(0) & 0x00FFFFFFu;

	C3X_I(&m_c, C3X_IE) = 0;
	C3X_I(&m_c, C3X_IF) = m_irq_state & 0x0fu;
	C3X_I(&m_c, C3X_ST) = 0;
	C3X_I(&m_c, C3X_IOF) = 0;
	m_primary_bus_control = 0x000010f8u;
}

void tms320c3x_device::host_set_input(int line, int state)
{
	if (line < 0 || line >= 16)
		return;
	uint32_t intmask = 1u << line;
	if (state == ASSERT_LINE)
	{
		m_irq_state |= intmask;
		C3X_I(&m_c, C3X_IF) |= intmask;
	}
	else
	{
		m_irq_state &= ~intmask;
	}

	if ((C3X_I(&m_c, C3X_ST) & 0x4000u) == 0)
		C3X_I(&m_c, C3X_IF) |= m_irq_state & 0x0fu;
}

void tms320c3x_device::check_irqs()
{
	uint32_t validints = C3X_I(&m_c, C3X_IF) & C3X_I(&m_c, C3X_IE) & 0x0fffu;
	if (validints == 0 || (C3X_I(&m_c, C3X_ST) & C3X_GIE) == 0)
		return;

	int whichtrap = 0;
	for (int i = 0; i < 12; i++)
	{
		if (validints & (1u << i))
		{
			whichtrap = i + 1;
			break;
		}
	}

	m_c.idling = 0;
	uint32_t intmask = 1u << (whichtrap - 1);
	C3X_I(&m_c, C3X_IF) &= ~intmask;
	c3x_push(&m_c, m_c.pc & 0x00FFFFFFu);
	C3X_I(&m_c, C3X_ST) &= ~C3X_GIE;
	uint32_t vec_addr = (((C3X_I(&m_c, C3X_IF) >> 16) << 8) + uint32_t(whichtrap)) & 0x00FFFFFFu;
	m_c.pc = m_bus.read(vec_addr) & 0x00FFFFFFu;
	c3x_burn(&m_c, 4);

	if ((C3X_I(&m_c, C3X_ST) & 0x4000u) == 0)
		C3X_I(&m_c, C3X_IF) |= m_irq_state & 0x0fu;
}

void tms320c3x_device::host_run(int cycles)
{
	m_c.icount = cycles;
	check_irqs();
	if (m_c.idling)
	{
		m_c.icount = 0;
		return;
	}

	while (m_c.icount > 0 && !m_c.idling)
	{
		if ((C3X_I(&m_c, C3X_ST) & C3X_RM) && ((m_c.pc & 0x00FFFFFFu) == ((C3X_I(&m_c, C3X_RE) + 1u) & 0x00FFFFFFu)))
		{
			if ((int32_t)(--C3X_I(&m_c, C3X_RC)) >= 0)
				m_c.pc = C3X_I(&m_c, C3X_RS) & 0x00FFFFFFu;
			else
				C3X_I(&m_c, C3X_ST) &= ~C3X_RM;
			continue;
		}
		check_irqs();
		uint32_t pc = m_c.pc & 0x00FFFFFFu;
		// a direct-mapped cache in front of the lifted code's binary search:
		// the game's wait loop alone enters about 200,000 blocks a frame
		block_slot &slot = m_blocks[pc & (BLOCK_SLOTS - 1)];
		if (slot.pc != pc)
			slot = { pc, c3x_lookup_block(pc) };
		c3x_block_fn fn = slot.fn;     // a pc never cached is 0xFFFFFFFF, outside the 24-bit space
		if (!fn)
		{
			char buf[128];
			snprintf(buf, sizeof(buf), "missing lifted block at PC=0x%06X", pc);
			throw std::runtime_error(buf);
		}
		uint32_t next_pc = fn(&m_c);
		if (next_pc == 0xFFFFFFFFu)
		{
			char buf[128];
			snprintf(buf, sizeof(buf), "lifted CPU trap/unhandled op at PC=0x%06X", m_c.pc & 0x00FFFFFFu);
			throw std::runtime_error(buf);
		}
		m_c.pc = next_pc & 0x00FFFFFFu;
	}

	if (m_c.idling)
		m_c.icount = 0;
}
