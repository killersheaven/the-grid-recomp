// adspdasm <image> <cpu_base_hex> <start_hex> <count>: disassemble ADSP-21xx
// program words stored as 32-bit LE (one 24-bit opcode each). Build with
// MAME's 2100dasm.cpp and tools/c3xdasm/emu.h:
//   g++ -std=c++20 -Itools/c3xdasm -I<mame>/src/devices/cpu/adsp2100 \
//     tools/dcs/adspdasm/main.cpp -o build/adspdasm.exe -static
#include "emu.h"
template <typename T> constexpr T BIT(T x, unsigned n) { return (x >> n) & T(1); }
template <typename T> constexpr T BIT(T x, unsigned n, unsigned w) { return (x >> n) & ((T(1) << w) - 1); }
#include "2100dasm.cpp"
#include <fstream>
#include <iterator>
int main(int argc, char **argv)
{
	if (argc < 5)
	{
		std::fprintf(stderr, "usage: adspdasm image base start count\n");
		return 1;
	}
	std::ifstream f(argv[1], std::ios::binary);
	std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
	std::vector<u32> w(b.size() / 4);
	std::memcpy(w.data(), b.data(), w.size() * 4);
	u32 base = std::stoul(argv[2], 0, 16), pc = std::stoul(argv[3], 0, 16), n = std::stoul(argv[4], 0, 0);
	adsp21xx_disassembler d;
	util::disasm_interface::data_buffer db{ &w, base };
	for (u32 i = 0; i < n; i++, pc++)
	{
		std::ostringstream s;
		d.disassemble(s, pc, db, db);
		std::printf("%04X: %06X  %s\n", pc, db.r32(pc) & 0xffffff, s.str().c_str());
	}
}
