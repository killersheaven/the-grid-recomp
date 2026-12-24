// Plays Zeus 2 recordings (zeus2_capture.h) without the game.
//   zeus2_replay <recording>... [--scale <n>] [--ppm <dir>] [--speed]
// Each frame is drawn by the MAME-derived chip, which must match the recording,
// and by our own chip (runtime/zeus2_video.h), which must match that at scale 1.
//   --scale <n>  our chip draws at n times 512x400; no comparison
//   --ppm <dir>  save our pictures, and the reference and differences where they differ
//   --speed      our chip only, for timing
//   --flat-full  draw the 2D layer at full scale too (default: native grid, scaled up)
//   --tween      check in-between pictures: t = 0 must give the picture shown, t = 1 the next one
//   --threads n  drawing threads (default: half the CPU's)
//   --light      light the 3D models (ZEUS2-MICROCODE.md 75); pictures then differ from MAME's
//   --cabinet    the cabinet's pixel and texel rules (ZEUS2.md 46); pictures then differ from MAME's

#include "zeus2_capture.h"

#include <algorithm>
#include <chrono>

double host_time_seconds() { return 0.0; }

namespace {

struct still_screen : screen_device
{
	rectangle vis{ 0, 511, 0, 399 };
	int vpos() const override { return 0; }
	bool vblank() const override { return false; }
	int height() const override { return 438; }
	const rectangle &visible_area() const override { return vis; }
	attotime time_until_pos(int) const override { return attotime::never; }
	attotime time_until_vblank_start() const override { return attotime::never; }
	attotime time_until_vblank_end() const override { return attotime::never; }
	void configure(int, int, const rectangle &v, const attotime &) override { vis = v; }
};

void save(const std::string &path, const std::vector<uint32_t> &pic, int w, int h)
{
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return;
	fprintf(f, "P6\n%d %d\n255\n", w, h);
	std::vector<uint8_t> b(pic.size() * 3);
	for (size_t i = 0; i < pic.size(); i++)
	{
		b[i * 3] = uint8_t(pic[i] >> 16);
		b[i * 3 + 1] = uint8_t(pic[i] >> 8);
		b[i * 3 + 2] = uint8_t(pic[i]);
	}
	fwrite(b.data(), 1, b.size(), f);
	fclose(f);
}

}

int main(int argc, char **argv)
{
	std::vector<std::string> files;
	std::string ppm;
	int scale = 1, threads = 0;
	bool speed = false, flat_full = false, cabinet = false, tween = false, light = false;
	for (int i = 1; i < argc; i++)
	{
		std::string a = argv[i];
		if (a == "--ppm" && i + 1 < argc) ppm = argv[++i];
		else if (a == "--scale" && i + 1 < argc) scale = std::clamp(atoi(argv[++i]), 1, 8);
		else if (a == "--speed") speed = true;
		else if (a == "--flat-full") flat_full = true;
		else if (a == "--cabinet") cabinet = true;
		else if (a == "--tween") tween = true;
		else if (a == "--light") light = true;
		else if (a == "--threads" && i + 1 < argc) threads = atoi(argv[++i]);
		else files.push_back(a);
	}
	int bad = 0;
	for (auto &path : files)
	{
		still_screen screen;
		zeus2_device ref(screen);
		ref.set_system_type(zeus2_device::THEGRID);
		ref.host_start();
		ref.host_reset();
		std::vector<zeus2_capture::event> ev;
		if (!zeus2_capture::load(ref, path, ev))
		{
			fprintf(stderr, "%s: not a recording\n", path.c_str());
			return 2;
		}
		zeus2_video our(scale, threads);
		our.set_flat_native(!flat_full);
		our.set_cabinet_rules(cabinet);
		our.set_lighting(light);
		our.set_recording(tween);
		zeus2_capture::hand_over(ref, our);
		std::string name = path.substr(path.find_last_of("/\\") + 1);
		name = name.substr(0, name.rfind('.'));
		std::vector<uint32_t> want, got(size_t(our.width()) * our.height());
		std::vector<uint32_t> tw_a(got.size()), tw_b(got.size()), tw_b_prev;
		int tw_frames = 0, tw0_bad = 0, tw1_bad = 0;
		size_t tw_px = 0;
		int frames = 0, wrong_ref = 0, wrong_our = 0;
		size_t pixels = 0;
		int worst = 0;
		double slowest = 0, total = 0;
		auto t0 = std::chrono::steady_clock::now();
		for (auto &e : ev)
		{
			if (e.what != zeus2_capture::FRAME_END)
			{
				if (!speed)
					ref.zeus2_w(e.what, e.value);
				our.write(e.what, e.value);
				continue;
			}
			our.picture(got.data());
			if (tween)
			{
				if (!tw_b_prev.empty())
				{
					size_t n = 0;
					for (size_t i = 0; i < got.size(); i++)
						n += got[i] != tw_b_prev[i];
					tw1_bad += n != 0;
					tw_px += n;
					if (n && !ppm.empty())
						save(ppm + "/" + name + "_tw1_" + std::to_string(frames) + ".ppm", tw_b_prev, our.width(), our.height());
				}
				tw_b_prev.clear();
				if (our.tween(0.0f, tw_a.data()) && our.tween(1.0f, tw_b.data()))
				{
					tw_frames++;
					tw0_bad += tw_b != got;       // t = 1 against the picture shown now
					tw_b_prev = tw_b;
					if (!ppm.empty() && our.tween(0.5f, tw_a.data()))
						save(ppm + "/" + name + "_" + std::to_string(1000 + frames).substr(1) + "_half.ppm", tw_a, our.width(), our.height());
				}
			}
			auto t1 = std::chrono::steady_clock::now();
			double ms = std::chrono::duration<double>(t1 - t0).count() * 1000;
			total += ms;
			slowest = std::max(slowest, ms);
			std::string base = ppm + "/" + name + "_" + std::to_string(1000 + frames).substr(1);
			if (!speed)
			{
				zeus2_capture::picture(ref, want);
				wrong_ref += zeus2_capture::hash(want) != e.value;
				size_t n = 0;
				if (scale == 1)
				{
					std::vector<uint32_t> diff(want.size());
					for (size_t i = 0; i < want.size(); i++)
						if (want[i] != got[i])
						{
							n++;
							diff[i] = 0xffffff;
							for (int sh = 0; sh < 24; sh += 8)
								worst = std::max(worst, std::abs(int((want[i] >> sh) & 0xff) - int((got[i] >> sh) & 0xff)));
						}
					if (n && !ppm.empty())
					{
						save(base + "_ref.ppm", want, 512, 400);
						save(base + "_diff.ppm", diff, 512, 400);
					}
				}
				pixels += n;
				wrong_our += n != 0;
			}
			if (!ppm.empty())
				save(base + ".ppm", got, our.width(), our.height());
			frames++;
			t0 = std::chrono::steady_clock::now();
		}
		printf("%s: %d frames, reference wrong %d, ours differ %d (%zu pixels, worst %d), %s%.1f ms a frame, slowest %.1f\n",
			name.c_str(), frames, wrong_ref, wrong_our, pixels, worst, speed ? "" : "both chips ", total / std::max(frames, 1), slowest);
		if (tween)
			printf("  tween: %d frames redrawn, t=1 differs from the picture shown now %d, from the next %d (%zu pixels)\n",
				tw_frames, tw0_bad, tw1_bad, tw_px);
		for (auto &u : our.unknown)
			printf("  not handled: %04X, %u times\n", u[0], u[1]);
		bad += wrong_ref + wrong_our;
	}
	return bad != 0;
}
