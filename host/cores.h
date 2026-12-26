// Phones mix fast and slow processor cores. A picture is drawn by several threads that
// wait for each other, so one of them on a slow core holds up the whole frame.
#pragma once
#include <string>

#ifdef __ANDROID__
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <vector>

// Keeps this thread, and the ones it starts from now on, off the slowest kind of core
// where at least four faster ones are left, and ahead of background work.
// Says what it did; if the system refuses, everything stays as it was.
// `drawers` becomes the number of drawing threads: one for each fast core, as the game's
// own thread mostly waits while they draw.
inline std::string use_fast_cores(int &drawers)
{
	std::vector<long> speed;
	for (int i = 0; i < 64; i++)
	{
		FILE *f = fopen(("/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpufreq/cpuinfo_max_freq").c_str(), "r");
		if (!f)
			break;
		long khz = 0;
		if (fscanf(f, "%ld", &khz) != 1)
			khz = 0;
		fclose(f);
		speed.push_back(khz);
	}
	if (speed.empty())
		return "cores: speeds not known, left alone";
	long slowest = *std::min_element(speed.begin(), speed.end());
	cpu_set_t set;
	CPU_ZERO(&set);
	int fast = 0;
	for (size_t i = 0; i < speed.size(); i++)
		if (speed[i] > slowest)
		{
			CPU_SET(i, &set);
			fast++;
		}
	bool kept = fast >= 4 && sched_setaffinity(0, sizeof set, &set) == 0;
	if (kept)
		drawers = std::min(fast, 6);
	bool ahead = setpriority(PRIO_PROCESS, gettid(), -8) == 0;
	return "cores: " + std::to_string(speed.size()) + ", of them " + std::to_string(fast) + " fast, "
		+ (kept ? "using only those" : "using all") + (ahead ? ", higher priority" : "");
}
#else
inline std::string use_fast_cores(int &) { return ""; }
#endif
