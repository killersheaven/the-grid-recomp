// Minimal stand-ins for the parts of MAME's device framework that the
// TMS320C3x core uses, so the core (BSD-3-Clause, Aaron Giles; see
// runtime/LICENSE-MAME.txt) can be built on its own as a temporary CPU for
// the Zeus 2 host. Everything here is ours; nothing in it is MAME code.
//
// The core is generated from a pinned MAME checkout by
// tools/c3x/port_mame_core.py, which swaps MAME's includes for this file.

#pragma once

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <functional>
#include <type_traits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

typedef uint32_t offs_t;
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef int64_t s64;

#define ATTR_COLD

// 16-bit word swap on a little-endian host (MAME emucore.h semantics)
#define BYTE_XOR_BE(a) ((a) ^ 1)

enum { CLEAR_LINE = 0, ASSERT_LINE = 1 };
enum endianness_t { ENDIANNESS_LITTLE, ENDIANNESS_BIG };

// The bus the host implements: every CPU read, write and opcode fetch goes here.
struct c3x_bus
{
	virtual ~c3x_bus() = default;
	virtual uint32_t read(offs_t addr) = 0;
	virtual void write(offs_t addr, uint32_t data) = 0;
	virtual uint32_t fetch(offs_t addr) { return read(addr); }
	// true: until this run ends, reading it changes nothing and gives the same again
	virtual bool steady(offs_t addr) const { (void)addr; return false; }
	virtual void iack(offs_t addr) { (void)addr; }
	virtual void xf(int which, int state) { (void)which; (void)state; }
};

template <int Width, int AddrShift, int Shift, endianness_t E>
struct memory_access
{
	struct cache
	{
		c3x_bus *bus = nullptr;
		uint32_t read_dword(offs_t a) { return bus->fetch(a & 0xffffff); }
	};
	struct specific
	{
		c3x_bus *bus = nullptr;
		uint32_t read_dword(offs_t a) { return bus->read(a & 0xffffff); }
		void write_dword(offs_t a, uint32_t d) { bus->write(a & 0xffffff, d); }
		// MCBL boot-loader mode is never used by the Zeus 2 boards
		struct no_space { void install_rom(offs_t, offs_t, void *) { } void unmap_read(offs_t, offs_t) { } };
		no_space space() { return {}; }
	};
};

// Types the core's declarations mention; the generated core never uses them.
struct machine_config;
struct device_t;
struct address_map;
struct tiny_rom_entry;
struct device_state_entry;
typedef const void *device_type;
struct address_map_constructor { };
struct address_space_config { };
namespace util { struct disasm_interface { virtual ~disasm_interface() = default; }; }

struct optional_memory_region
{
	template <typename T> optional_memory_region(T &, const char *) { }
	const optional_memory_region *operator->() const { return this; }
	uint8_t *base() const { return nullptr; }
};

// devcb_write8 m_xf0_cb(offs_t, u8), m_iack_cb(addr, state); devcb_write_line holda(state)
struct devcb_write8
{
	template <typename T> devcb_write8(T &) { }
	std::function<void(offs_t, uint8_t)> fn;
	void operator()(offs_t a, uint8_t d) { if (fn) fn(a, d); }
	devcb_write8 &bind() { return *this; }
};
struct devcb_write_line
{
	template <typename T> devcb_write_line(T &) { }
	std::function<void(int)> fn;
	void operator()(int s) { if (fn) fn(s); }
	devcb_write_line &bind() { return *this; }
};

struct shim_machine { void debug_break() { } };

[[noreturn]] inline void fatalerror(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	throw std::runtime_error(buf);
}

class cpu_device
{
public:
	using space_config_vector = std::vector<std::pair<int, const address_space_config *>>;
	virtual ~cpu_device() = default;

protected:
	virtual void device_start() { }
	virtual void device_reset() { }
	virtual uint32_t execute_min_cycles() const noexcept { return 1; }
	virtual uint32_t execute_max_cycles() const noexcept { return 1; }
	virtual uint64_t execute_clocks_to_cycles(uint64_t c) const noexcept { return c; }
	virtual uint64_t execute_cycles_to_clocks(uint64_t c) const noexcept { return c; }
	virtual void execute_run() { }
	virtual void execute_set_input(int, int) { }
	virtual space_config_vector memory_space_config() const { return {}; }
	virtual void state_import(const device_state_entry &) { }
	virtual void state_export(const device_state_entry &) { }
	virtual void state_string_export(const device_state_entry &, std::string &) const { }
	virtual std::unique_ptr<util::disasm_interface> create_disassembler() { return nullptr; }

	void set_icountptr(int &) { }
	void standard_irq_callback(int, offs_t) { }
	bool debugger_enabled() const { return false; }
	void debugger_instruction_hook(offs_t) { }
	void debugger_wait_hook() { }
	shim_machine &machine() { static shim_machine m; return m; }
	void logerror(const char *fmt, ...)
	{
		va_list ap;
		va_start(ap, fmt);
		vfprintf(stderr, fmt, ap);
		va_end(ap);
	}
};

namespace util {
template <typename T> constexpr std::make_signed_t<T> sext(T value, unsigned width)
{
	return std::make_signed_t<T>(value << (8 * sizeof(T) - width)) >> (8 * sizeof(T) - width);
}
}

template <typename T, typename U> constexpr T BIT(T x, U n) { return (x >> n) & T(1); }

constexpr int64_t mul_32x32(int32_t a, int32_t b) { return int64_t(a) * int64_t(b); }
