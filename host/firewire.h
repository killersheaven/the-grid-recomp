// FireWire link controller (TI TSB12LV01A) and its PHY (IBM 21S851), one
// cabinet, nothing on the bus. Register behaviour follows MAME's skeleton
// devices tsb12lv01a.cpp and ibm21s850.cpp (BSD-3-Clause, Ryan Holtz; same
// licence text as runtime/LICENSE-MAME.txt). Our own code.
//
// The game stops for good at 03B424 / 03B428 if register 0 is not 0x30313042.

#pragma once

#include <cstdint>
#include <cstring>
#include <functional>

class firewire_link
{
public:
	std::function<void(int)> irq;

	void reset()
	{
		m_ctrl = m_mask = m_fifo = m_phy_access = m_atf = m_itf = m_grf = 0;
		m_status = PHRST;                  // the PHY's power-on bus reset
		memset(m_phy, 0, sizeof m_phy);
		m_phy[0] = 0x03;                   // root, cable power
		m_phy[1] = 0x3f;                   // gap count
		m_phy[2] = 0x80 | 0x20 | 3;        // 400 Mbit/s, enhanced map, 3 ports
		m_phy[3] = 0x04;                   // port 1 connected
		m_phy[6] = 0x40 | 0x0b;            // cable environment, 11 more registers
		check();
	}

	uint32_t read(uint32_t reg) const
	{
		switch (reg)
		{
		case 0x00: return 0x30313042;      // version/revision
		case 0x04: return 0xffff0000;      // node address
		case 0x08: return m_ctrl;
		case 0x0c: return m_status;
		case 0x10: return m_mask;
		case 0x1c: return m_fifo;
		case 0x24: return m_phy_access;
		case 0x30: return m_atf;
		case 0x34: return m_itf;
		case 0x3c: return m_grf;
		}
		return 0;
	}

	void write(uint32_t reg, uint32_t d)
	{
		switch (reg)
		{
		case 0x08:
			if (d & 0x00200000)            // reset transmitter
			{
				m_status |= TXRDY;
				check();
			}
			m_ctrl = d & ~0x00300000u;     // reset bits clear themselves
			break;
		case 0x0c: m_status &= ~d; check(); break;
		case 0x10: m_mask = d; check(); break;
		case 0x1c:
		{
			m_fifo = d & 0x07ffffff;
			uint32_t atf = (m_fifo >> 9) & 0x1ff, itf = m_fifo & 0x1ff;
			if (d & 0x80000000) m_atf = (m_atf & 0x1c000000) | 0x40000000 | atf;
			if (d & 0x40000000) m_itf = 0x40000000 | itf;
			if (d & 0x20000000) m_grf = 0x80000000 | (((0x200 - (atf + itf)) & 0x3ff) << 9);
			break;
		}
		case 0x24:
		{
			uint32_t a = (d >> 24) & 0xf;
			if (d & 0x40000000)
				phy_write(a, uint8_t(d >> 16));
			if (d & 0x80000000)
			{
				m_phy_access = (m_phy_access & ~0xfffu) | (a << 8) | m_phy[a];
				m_status |= PHYRRX;
				check();
			}
			m_phy_access = (m_phy_access & ~0x0fff0000u) | (d & 0x0fff0000);
			break;
		}
		}
	}

private:
	enum : uint32_t { INT = 0x80000000, PHYRRX = 0x20000000, PHRST = 0x10000000, TXRDY = 0x04000000 };

	void check()
	{
		if (m_status & m_mask & 0x7fffffff) m_status |= INT;
		else m_status &= ~INT;
		if (irq)
			irq((m_status & m_mask & INT) ? 1 : 0);
	}

	void phy_write(uint32_t a, uint8_t d)
	{
		if (a == 0x01) m_phy[a] = d & ~0x40;
		else if (a == 0x0d || a == 0x0e) m_phy[a] = d;
		else if (a == 0x0f)
		{
			m_phy[a] = d & 0x7f;
			if (d & 0x80)                  // soft power-on reset
			{
				m_status |= PHRST;
				check();
			}
		}
	}

	uint32_t m_ctrl = 0, m_status = 0, m_mask = 0, m_fifo = 0, m_phy_access = 0;
	uint32_t m_atf = 0, m_itf = 0, m_grf = 0;
	uint8_t m_phy[16] = {};
};
