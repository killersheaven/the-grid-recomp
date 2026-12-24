"""Generate a standalone build of MAME's TMS320C3x core for the Zeus 2 host.

MAME's core (src/devices/cpu/tms320c3x, BSD-3-Clause, Aaron Giles) is used as
a temporary CPU while the static lifter is being written. This script copies
it from a MAME checkout and cuts out the device-framework parts (device types,
address maps, boot ROM regions, save states, debugger state), swapping them
for host/mame_shim.h and a small host API. The output goes in a build folder
and is not committed; the licence is in runtime/LICENSE-MAME.txt.

Tested against MAME commit a73f65ad9f576c5cf33709c2ce78edafa25f0491 (0.289 era).

usage: python -I port_mame_core.py <mame checkout> <out dir>
"""
import os
import re
import sys


def cut(lines, start_marker, end_marker, keep_end=True):
    """Remove lines from the banner block holding start_marker up to the
    banner block holding end_marker (that block is kept)."""
    def banner_start(i):
        while i > 0 and lines[i - 1].startswith('//'):
            i -= 1
        return i
    a = next(i for i, l in enumerate(lines) if start_marker in l)
    b = next(i for i, l in enumerate(lines) if i > a and end_marker in l)
    a, b = banner_start(a), banner_start(b)
    return lines[:a], lines[b:]


HOST_API = '''
public:
	// ---- host API (added by port_mame_core.py) ----
	explicit tms320c3x_device(c3x_bus &bus);
	void host_reset() { device_reset(); }
	void host_run(int cycles) { m_icount = cycles; execute_run(); }
	int host_icount() const { return m_icount; }
	void host_eat_cycles(int n) { m_icount -= n; }
	void host_set_input(int line, int state) { execute_set_input(line, state); }
	uint32_t &host_pc() { return m_pc; }
	uint32_t &host_reg(int r) { return m_r[r].i32[0]; }
	bool host_idling() const { return m_is_idling; }
	uint32_t host_bus_control_r() { return primary_bus_control_r(); }
	void host_bus_control_w(uint32_t d) { primary_bus_control_w(0, d); }
'''

HOST_IMPL = '''
//-------------------------------------------------
//  host constructor (replaces MAME's device
//  constructors; added by port_mame_core.py)
//-------------------------------------------------

tms320c3x_device::tms320c3x_device(c3x_bus &bus)
	: m_program_config(),
		m_chip_type(CHIP_TYPE_TMS320C32),
		m_pc(0),
		m_bkmask(0),
		m_primary_bus_control(0),
		m_irq_state(0),
		m_delayed(false),
		m_irq_pending(false),
		m_is_idling(false),
		m_icount(0),
		m_clock_per_inst(2),
		m_internal_rom(*this, "internal_rom"),
		m_mcbl_mode(false),
		m_hold_state(false),
		m_is_lopower(false),
		m_xf0_cb(*this),
		m_xf1_cb(*this),
		m_iack_cb(*this),
		m_holda_cb(*this)
{
	memset(&m_r, 0, sizeof(m_r));
	m_cache.bus = &bus;
	m_program.bus = &bus;
	m_iack_cb.fn = [&bus](offs_t a, uint8_t s) { if (s) bus.iack(a); };
	m_xf0_cb.fn = [&bus](offs_t, uint8_t s) { bus.xf(0, s); };
	m_xf1_cb.fn = [&bus](offs_t, uint8_t s) { bus.xf(1, s); };
}

tms320c3x_device::~tms320c3x_device()
{
}

'''

HOST_STUBS = '''
void tms320c3x_device::device_start() { }
device_memory_interface_stub tms320c3x_device::memory_space_config() const { return {}; }
void tms320c3x_device::state_import(const device_state_entry &) { }
void tms320c3x_device::state_export(const device_state_entry &) { }
void tms320c3x_device::state_string_export(const device_state_entry &, std::string &) const { }
std::unique_ptr<util::disasm_interface> tms320c3x_device::create_disassembler() { return nullptr; }

'''.replace('device_memory_interface_stub', 'cpu_device::space_config_vector')


def port_header(src):
    lines = src.split('\n')
    lines = [l for l in lines if not l.startswith('DECLARE_DEVICE_TYPE')]
    a = next(i for i, l in enumerate(lines) if l.startswith('class tms320c30_device'))
    b = max(i for i, l in enumerate(lines) if l.startswith('#endif'))
    # the closing "};" of tms320c3x_device is the last one before class tms320c30_device
    close = max(i for i in range(a) if lines[i] == '};')
    lines = lines[:close] + HOST_API.split('\n') + lines[close:a] + lines[b:]
    out = '\n'.join(lines)
    out, n = re.subn(r'\n\ttms320c3x_device\(const machine_config &mconfig[^\n]*\n', '\n', out)
    assert n == 1, 'constructor declaration not found'
    return out


def port_cpp(src):
    lines = src.split('\n')
    inc = [i for i, l in enumerate(lines) if l.startswith('#include') and 'ipp' not in l]
    lines = lines[:inc[0]] + ['#include "mame_shim.h"', '#include "tms320c3x.h"'] + lines[inc[-1] + 1:]
    head, rest = cut(lines, '// device type definition', 'TMSREG REGISTER')
    lines = head + rest
    head, rest = cut(lines, 'tms320c3x_device - constructor', 'ROPCODE - fetch an opcode')
    lines = head + HOST_IMPL.split('\n') + rest
    head, rest = cut(lines, 'device_start - start up the device', 'device_reset - reset the device')
    lines = head + rest
    head, rest = cut(lines, 'memory_space_config - return the configuration', 'PUBLIC INTERFACES')
    lines = head + HOST_STUBS.split('\n') + rest
    return '\n'.join(lines)


def main():
    mame, out = sys.argv[1], sys.argv[2]
    core = os.path.join(mame, 'src', 'devices', 'cpu', 'tms320c3x')
    os.makedirs(out, exist_ok=True)
    note = ('// Generated by tools/c3x/port_mame_core.py from MAME (BSD-3-Clause,\n'
            '// Aaron Giles). Do not edit; see runtime/LICENSE-MAME.txt.\n')
    with open(os.path.join(core, 'tms320c3x.h'), encoding='utf-8') as f:
        h = port_header(f.read().replace('\r\n', '\n'))
    with open(os.path.join(core, 'tms320c3x.cpp'), encoding='utf-8') as f:
        c = port_cpp(f.read().replace('\r\n', '\n'))
    with open(os.path.join(core, '320c3x_ops.ipp'), encoding='utf-8') as f:
        ops = f.read().replace('\r\n', '\n')
    for name, text in (('tms320c3x.h', h), ('tms320c3x.cpp', c), ('320c3x_ops.ipp', ops)):
        with open(os.path.join(out, name), 'w', encoding='utf-8', newline='\n') as f:
            f.write(note + text)
    print('wrote', out)


if __name__ == '__main__':
    main()
