#include <cstring>
// c3xdasm <image> <cpu_base_hex> <start_hex> <count>: disassemble a 32-bit LE word image (word addressed).
#include "emu.h"
#include "tms320c3x_dasm.h"
#include <sstream>
#include <iostream>
#include <fstream>
int main(int argc, char **argv) {
    if (argc < 5) { std::fprintf(stderr, "usage: c3xdasm image base start count\n"); return 1; }
    std::ifstream f(argv[1], std::ios::binary); std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
    std::vector<u32> w(b.size() / 4); std::memcpy(w.data(), b.data(), w.size() * 4);
    u32 base = std::stoul(argv[2], 0, 16), pc = std::stoul(argv[3], 0, 16), n = std::stoul(argv[4], 0, 0);
    tms320c3x_disassembler d; util::disasm_interface::data_buffer db{&w, base};
    for (u32 i = 0; i < n; i++, pc++) {
        std::ostringstream s; d.disassemble(s, pc, db, db);
        std::printf("%06X: %08X  %s\n", pc, db.r32(pc), s.str().c_str());
    }
}
