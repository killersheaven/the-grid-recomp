// Midway second-generation serial-number PIC (security PIC with NVRAM and
// clock), as seen through the I/O ASIC. Behaviour follows MAME's
// midway_serial_pic2_device and generate_serial_data() in midwayic.cpp
// (BSD-3-Clause, Aaron Giles; see runtime/LICENSE-MAME.txt). Our own code.

#pragma once

#include <cstdint>
#include <cstring>
#include <ctime>
#include <vector>

class serial_pic2
{
public:
	// upper: the game's serial-number prefix (The Grid: 474); year: release year
	void configure(int upper, int year, int yearoffs, int low_digit = 6)
	{
		m_upper = upper;
		m_year = year;
		m_yearoffs = yearoffs;
		m_low_digit = low_digit;
	}

	std::vector<uint8_t> nvram = std::vector<uint8_t>(0x100, 0xff);

	void reset()
	{
		generate_serial_data();
		m_latch = 0;
		m_state = 0;
		m_index = m_total = 0;
	}

	uint8_t status_r(double now)
	{
		if (m_latch & 0xf00)
		{
			if (now > m_latch_expire)
				m_latch &= 0xff;
			else
				m_latch -= 0x100;
			return 1;
		}
		return 0;
	}

	uint8_t read() const
	{
		if (m_latch & 0xf00)
			return m_latch & 0xff;
		if (m_index < m_total)
			return 0xff;
		return 0;
	}

	void write(uint8_t data, double now, time_t clock)
	{
		m_latch = (data & 0x00f) | 0x480;
		m_latch_expire = now + 0.001;
		if (now > m_time_written_until)
			m_time_just_written = false;
		if (!(data & 0x10))
			return;
		int cmd = m_state ? (m_state & 0x0f) : (m_latch & 0x0f);
		switch (cmd)
		{
		case 0:
			if (m_index < m_total)
				m_latch = 0x400 | m_buffer[m_index++];
			break;
		case 1:
			if (m_index < m_total)
				m_latch = 0x400 | m_buffer[m_index++];
			else
			{
				memcpy(m_buffer, m_data, 16);
				m_total = 16;
				m_index = 0;
			}
			break;
		case 3:
			m_index = 0;
			m_total = 0;
			if (!m_time_just_written)
			{
				time_t t = clock;
				struct tm lt;
#ifdef _WIN32
				localtime_s(&lt, &t);
#else
				localtime_r(&t, &lt);
#endif
				m_buffer[m_total++] = bcd(lt.tm_sec);
				m_buffer[m_total++] = bcd(lt.tm_min);
				m_buffer[m_total++] = bcd(lt.tm_hour);
				m_buffer[m_total++] = bcd(lt.tm_wday + 1);
				m_buffer[m_total++] = bcd(lt.tm_mday);
				m_buffer[m_total++] = bcd(lt.tm_mon + 1);
				m_buffer[m_total++] = bcd(lt.tm_year - m_yearoffs);
			}
			else
				for (int i = 0; i < 7; i++)
					m_buffer[m_total++] = m_time_buf[i];
			break;
		case 4:
			if (m_state == 0)
			{
				m_state = 0x14;
				m_time_index = 0;
			}
			else if (m_state == 0x14)
			{
				m_time_buf[m_time_index] = m_latch & 0x0f;
				m_state = 0x24;
			}
			else if (m_state == 0x24)
			{
				m_time_buf[m_time_index++] |= uint8_t(m_latch << 4);
				if (m_time_index < 7)
					m_state = 0x14;
				else
				{
					m_time_just_written = true;
					m_time_written_until = now + 0.5;
					m_state = 0;
				}
			}
			break;
		case 5:
			if (m_state == 0)
				m_state = 0x15;
			else if (m_state == 0x15)
			{
				m_nvram_addr = m_latch & 0x0f;
				m_state = 0x25;
			}
			else if (m_state == 0x25)
			{
				m_state = 0x35;
				m_nvram_addr |= uint8_t(m_latch << 4);
			}
			else if (m_state == 0x35)
			{
				m_state = 0x45;
				nvram[m_nvram_addr] = m_latch & 0x0f;
			}
			else if (m_state == 0x45)
			{
				m_state = 0;
				nvram[m_nvram_addr] |= uint8_t(m_latch << 4);
			}
			break;
		case 6:
			if (m_state == 0)
				m_state = 0x16;
			else if (m_state == 0x16)
			{
				m_nvram_addr = m_latch & 0x0f;
				m_state = 0x26;
			}
			else if (m_state == 0x26)
			{
				m_state = 0;
				m_nvram_addr |= uint8_t(m_latch << 4);
				m_total = 0;
				m_index = 0;
				m_buffer[m_total++] = nvram[m_nvram_addr];
			}
			break;
		case 8:
			m_latch = 0x400 | (~cmd & 0xff);
			break;
		}
	}

private:
	static uint8_t bcd(int v) { return uint8_t(((v / 10) << 4) | (v % 10)); }

	void generate_serial_data()
	{
		int month = 12, day = 11;
		uint32_t serial_number = 123450 + uint32_t(m_upper) * 1000000 + (m_low_digit & 0x0f);
		uint8_t d[9];
		for (int i = 0; i < 9; i++)
		{
			uint32_t div = 1;
			for (int k = 0; k < 8 - i; k++)
				div *= 10;
			d[i] = (serial_number / div) % 10;
		}
		// MAME uses machine().rand() for bytes 12 and 13; fixed here so runs repeat
		m_data[12] = 0;
		m_data[13] = 0;
		m_data[14] = 0;
		m_data[15] = 0;
		uint32_t temp = 0x174 * (m_year - 1980) + 0x1f * (month - 1) + day;
		m_data[10] = (temp >> 8) & 0xff;
		m_data[11] = temp & 0xff;
		temp = d[4] + d[7] * 10 + d[1] * 100;
		temp = (temp + 5 * m_data[13]) * 0x1bcd + 0x1f3f0;
		m_data[7] = temp & 0xff;
		m_data[8] = (temp >> 8) & 0xff;
		m_data[9] = (temp >> 16) & 0xff;
		temp = d[6] + d[8] * 10 + d[0] * 100 + d[2] * 10000;
		temp = (temp + 2 * m_data[13] + m_data[12]) * 0x107f + 0x71e259;
		m_data[3] = temp & 0xff;
		m_data[4] = (temp >> 8) & 0xff;
		m_data[5] = (temp >> 16) & 0xff;
		m_data[6] = (temp >> 24) & 0xff;
		temp = d[5] * 10 + d[3] * 100;
		temp = (temp + m_data[12]) * 0x245 + 0x3d74;
		m_data[0] = temp & 0xff;
		m_data[1] = (temp >> 8) & 0xff;
		m_data[2] = (temp >> 16) & 0xff;
	}

	int m_upper = 0, m_year = 2000, m_yearoffs = 0, m_low_digit = 6;
	uint8_t m_data[16] = {};
	uint16_t m_latch = 0;
	double m_latch_expire = 0;
	uint8_t m_state = 0, m_index = 0, m_total = 0;
	uint8_t m_buffer[0x10] = {};
	uint8_t m_nvram_addr = 0;
	uint8_t m_time_buf[8] = {};
	uint8_t m_time_index = 0;
	bool m_time_just_written = false;
	double m_time_written_until = 0;
};
