// Tells the CPU we're spinning on a flag (x86 pause, ARM yield).

#pragma once

inline void spin_hint()
{
#if defined(__x86_64__) || defined(__i386__)
	__builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
	asm volatile("yield");
#endif
}
