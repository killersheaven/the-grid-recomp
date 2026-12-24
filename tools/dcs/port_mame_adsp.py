"""Generate a standalone build of MAME's ADSP-21xx core for the DCS2 sound board.

MAME's core (src/devices/cpu/adsp2100, BSD-3-Clause, Aaron Giles) runs the
game's own sound program. This copies the ADSP-2104 parts from a MAME checkout
and swaps the device framework for host/adsp_shim.h and a small host API. The
output goes in a build folder and is not committed; the licence is in
runtime/LICENSE-MAME.txt.

usage: python -I port_mame_adsp.py <mame checkout> <out dir>
"""
import os
import re
import sys

HOST_API = '''
public:
	// ---- host API (added by port_mame_adsp.py) ----
	explicit adsp21xx_device(adsp_bus &bus);
	void host_reset() { device_reset(); }
	int host_run(int cycles)
	{
		m_slice = m_icount = cycles;
		execute_run();
		int done = m_slice - (m_icount > 0 ? m_icount : 0);
		m_total += done;
		m_slice = m_icount = 0;
		return done;
	}
	// stop after the current instruction (an event was rescheduled)
	void host_end_slice() { if (m_icount > 1) { m_slice -= m_icount - 1; m_icount = 1; } }
	int host_elapsed() const { return m_slice - m_icount; }     // within this slice
	uint64_t host_total_cycles() const { return m_total + (m_slice - m_icount); }
	void host_set_input(int line, int state) { execute_set_input(line, state); }
	uint32_t host_pc() const { return m_pc; }
	bool host_idle() const { return m_idle != 0; }
	uint32_t host_i(int r) const { return m_i[r]; }
	void host_set_i(int r, uint32_t v) { m_i[r] = v & 0x3fff; m_base[r] = m_i[r] & m_lmask[r]; }
	int32_t host_m(int r) const { return m_m[r]; }
	uint32_t host_l(int r) const { return m_l[r]; }
	uint32_t host_base(int r) const { return m_base[r]; }

private:
	adsp_bus &m_bus;
	int m_slice = 0;
	uint64_t m_total = 0;
'''


def func(src, sig):
    """Return the definition starting with the line that contains sig."""
    a = src.index('\n' + sig) + 1
    b = src.index('\n}\n', a) + 3
    return src[a:b]


def once(pat, rep, text):
    text, n = re.subn(pat, rep, text, flags=re.S)
    assert n >= 1, pat
    return text


def port_header(h):
    a = h.index('const int ADSP2101_IRQ0 ')
    lines = h[a:h.index('\nenum\n', a)]     # interrupt lines; the 2181's are named in shared code
    c = h.index('class adsp21xx_device : public cpu_device')
    d = h.index('\n};\n', c)
    cls = h[c:d]
    cls = once(r'\tadsp21xx_device\(const machine_config &mconfig.*?;\n', '', cls)
    cls = once(r'\tauto sport_rx\(\).*?auto dmovlay\(\)[^\n]*\n', '', cls)
    cls = once(r'\tvirtual void device_start\(\)[^\n]*\n', '', cls)
    cls = once(r'\tvirtual void device_post_load\(\)[^\n]*\n', '', cls)
    cls = once(r'\tvirtual void state_import[^\n]*\n', '', cls)
    cls = once(r'\tvirtual void state_string_export[^\n]*\n', '', cls)
    cls = once(r'\tvirtual std::unique_ptr<util::disasm_interface>[^\n]*\n', '', cls)
    cls = cls.replace('(int which, int indx = 0) = 0;', '(int which, int indx = 0);')
    cls = cls.replace('check_irqs() = 0;', 'check_irqs();')
    cls = once(r'\tconst address_space_config +m_(program|data)_config;\n', '', cls)
    cls = once(r'\tmemory_access<14, 2.*?m_io;\n', '', cls)
    cls = once(r'\tdevcb_read32 .*?m_dmovlay_cb;[^\n]*\n', '', cls)
    return ('#pragma once\n#include "adsp_shim.h"\n\n' + lines + '\n' + cls + HOST_API + '};\n')


def port_cpp(c, ops):
    p = 'adsp21xx_device::'
    ctor = func(c, 'adsp21xx_device::adsp21xx_device(')
    init, body = ctor.split('\n{\n', 1)
    init = init[init.index('\tm_chip_type(chiptype)'):].replace('m_chip_type(chiptype)', 'm_chip_type(CHIP_TYPE_ADSP2104)')
    init = init[:init.index(',\n\tm_sport_rx_cb')]
    out = ['#include "adsp2100.h"\n#include <algorithm>\n#include <bit>\n',
           '// host constructor, from MAME\'s device constructor',
           'adsp21xx_device::adsp21xx_device(adsp_bus &bus) :\n' + init + ',\n\tm_bus(bus)\n{\n' + body,
           'adsp21xx_device::~adsp21xx_device()\n{\n}\n']
    for sig in ('void adsp21xx_device::load_boot_data', 'void adsp21xx_device::device_reset'):
        out.append(func(c, sig))
    # memory accessors through the host bus, then the opcode helpers
    out.append('''inline uint16_t adsp21xx_device::data_read(uint32_t addr) { return m_bus.data_read(addr & 0x3fff); }
inline void adsp21xx_device::data_write(uint32_t addr, uint16_t data) { m_bus.data_write(addr & 0x3fff, data); }
inline uint16_t adsp21xx_device::io_read(uint32_t addr) { return 0xffff; }
inline void adsp21xx_device::io_write(uint32_t addr, uint16_t data) { }
inline uint32_t adsp21xx_device::program_read(uint32_t addr) { return m_bus.program_read(addr & 0x3fff); }
inline void adsp21xx_device::program_write(uint32_t addr, uint32_t data) { m_bus.program_write(addr & 0x3fff, data & 0xffffff); }
inline uint32_t adsp21xx_device::opcode_read() { return m_bus.program_read(m_pc & 0x3fff); }
''')
    ops = ops.replace('m_timer_fired_cb(', 'm_bus.timer_enable(')
    ops = ops.replace('m_dmovlay_cb(m_dmovlay);', '')
    ops = re.sub(r'm_sport_tx_cb\((\d), val, 0xffff\)', r'm_bus.sport_tx(\1, val)', ops)
    ops = re.sub(r'm_sport_rx_cb\((\d)\)', r'm_bus.sport_rx(\1)', ops)
    assert '_cb' not in ops
    out.append(ops)
    for sig in ('bool adsp2101_device::generate_irq', 'void adsp2101_device::check_irqs'):
        out.append(func(c, sig).replace('adsp2101_device::', p))
    for sig in ('void adsp21xx_device::create_tables', 'uint32_t adsp21xx_device::execute_min_cycles',
                'uint32_t adsp21xx_device::execute_max_cycles', 'void adsp21xx_device::execute_set_input'):
        out.append(func(c, sig))
    # execute_run's body has no line that is just "}" before its end
    run = func(c, 'void adsp21xx_device::execute_run')
    out.append(once(r'\tif \(input_line_state\(INPUT_LINE_HALT\)\) \{.*?\n\t\}\n', '', run))
    for sig in ('void adsp21xx_device::timer_enable_changed', 'void adsp21xx_device::sport_tx_written'):
        out.append(func(c, sig))
    return '\n'.join(out)


def main():
    mame, out = sys.argv[1], sys.argv[2]
    core = os.path.join(mame, 'src', 'devices', 'cpu', 'adsp2100')

    def get(name):
        with open(os.path.join(core, name), encoding='utf-8') as f:
            return f.read().replace('\r\n', '\n')
    note = ('// Generated by tools/dcs/port_mame_adsp.py from MAME (BSD-3-Clause,\n'
            '// Aaron Giles). Do not edit; see runtime/LICENSE-MAME.txt.\n')
    os.makedirs(out, exist_ok=True)
    for name, text in (('adsp2100.h', port_header(get('adsp2100.h'))),
                       ('adsp2100.cpp', port_cpp(get('adsp2100.cpp'), get('2100ops.hxx')))):
        with open(os.path.join(out, name), 'w', encoding='utf-8', newline='\n') as f:
            f.write(note + text)
    print('wrote', out)


if __name__ == '__main__':
    main()
