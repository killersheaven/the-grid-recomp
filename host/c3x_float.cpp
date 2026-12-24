// TMS320C3x float to IEEE float, apart from the CPU so zeus2_replay can use it.

#include "lifted_cpu.h"

#include <cstring>

float tms320c3x_device::fp_to_float(uint32_t floatdata)
{
	int32_t man = int32_t(floatdata << 8);
	int32_t exp = int32_t(floatdata) >> 24;
	if (man == 0 && exp == -128)
		return 0.0f;
	uint32_t bits;
	if (man >= 0)
		bits = uint32_t((exp + 127) << 23) + uint32_t(man >> 8);
	else
		bits = 0x80000000u + uint32_t((exp + 127) << 23) + (((0u - uint32_t(man)) >> 8) & 0x00ffffffu);
	float f;
	memcpy(&f, &bits, sizeof(f));
	return f;
}
