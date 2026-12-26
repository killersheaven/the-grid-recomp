// zeus2host: runs The Grid's boot on the host board model.
//
// usage: zeus2host <image dir> [options]
//   <image dir>       folder with maindata.bin and bankeddata.bin built from the
//                     player's own ROM set by tools/build_images.py
//   --nvram <dir>     start from these NVRAM files (nvram, m48t35, ioasic); read only
//   --out <dir>       write frames (PPM) and the NVRAM at exit here
//   --frames <n>      run n frames, then exit (default 600 headless, no limit with --window)
//   --snap <n>        write a frame every n frames (default 60)
//   --dips <hex>      DS1 value (default ffff; 0xff7f selects the test mode switch)
//   --render-threads <n>  drawing threads (default: half the CPU's, at most 8)
//   --video ours|mame draw with our own Zeus 2 chip (default) or the MAME-derived one
//   --scale <n>       with our chip: draw at n x 512x400 (1-8, default 1)
//   --flat-full       with --scale: draw the 2D layer (text, HUD) at full scale too,
//                     instead of at 512x400 scaled up (ZEUS2.md 42)
//   --render-all      draw every frame even without a window (for timing)
//   --time-from <n>   on exit: mean, 95th percentile and most of the game step and
//                     the picture hand-over, frame n on (with --render-all for timing)
//   --tween / --no-tween  with our chip: draw a picture between each two frames
//                     and show it half a frame before the newer one, for twice
//                     the frame rate (PLAN.md 3b; on by default with --window)
//   --zeus-shadow     answer the game from the MAME-derived chip, check ours beside it
//                     (reads and event times; counts on exit). --shadow-reads: reads only
//   --mame-rules      with our chip: MAME's pixel and texel rules instead of the
//                     cabinet's (ZEUS2.md 46), for comparing pictures with MAME
//   --lighting        with our chip: light the 3D models as the cabinet does, which MAME
//                     leaves out (ZEUS2-MICROCODE.md 75); off by default, still a test
//   --zcap <path> --zcap-at <n>...  record 30 frames of Zeus 2 writes from frame n on (zeus2_capture.h)
//   --snap-from <n>   no snapshots before this frame
//   --window          play in a window: keyboard, mouse and a gamepad (see README.md)
//   --controls <file> key and pad bindings and sensitivity
//   --volume <0-200>  live sound volume with --window and --sound (default 100; 0 is silent)
//   --settings <file> the options menu's settings (default with --window: <out>/settings.ini).
//                     They go over --controls; options given here go over them
//   --overlap       with --render-all: draw as the window does, beside the game's next frame
//   --default-pacing original|smooth  frame pacing until the player picks one (default smooth)
//   --no-splash       start without the Killers' Heaven screen
//   --skip-test       start without the arcade board's own system test (the window does unless the options say otherwise)
//   --fast <n>        with --window: run the first n frames at full speed, without sound
//   --background      don't take the keyboard focus when the window opens
//   --script <file>   scripted input for tests (format in controls.cpp)
//   --watch <a>[,<b>...]  write these words (hex addresses) to <out>/watch.txt after every
//                     frame; tools/mame/grid_watch.lua logs the same from MAME
//   --text <sharp|original>  the game's letters in --snap pictures (default original)
//   --rescale-at <f>,<n>  change to scale n before frame f, as the options menu does
//   --ram-at <n>      write RAM 0-3FFFF to <out>/ram_<n>.bin after n frames (may be repeated)
//   --log-io          log I/O ASIC accesses
//   --poke <frame>,<addr>,<value>  write a word (hex) before that frame, for tests
//   --sound <dir>     run the sound board with the player's the_grid.u2/.u3/.u4
//   --no-sound        leave the sound board out again (after --sound; for the app's options.txt)
//   --wav <file>      with --sound: record the sound to a WAV file (nothing is played)
//   --raise-volume    set the game's own volume from the factory's 40 to 90 (the window does it once by itself)
//   --dips-at <frame>,<hex>  change the DIP switches while it runs
//   --log-sound       log the words passed between the game and the sound board

#include "board.h"
#include "controls.h"
#include "cores.h"
#include "audio_out.h"
#ifdef __ANDROID__
#include <android/log.h>
#endif
#include "frontend.h"
#include "menu.h"
#include "title_text.h"
#include "version.h"

#ifdef ZEUS2_LIFTED_CPU
#include "lifted_cpu.h"
#else
#include "tms320c3x.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <string>

namespace {

void write_ppm(const std::string &path, bitmap_rgb32 &bmp)
{
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return;
	fprintf(f, "P6\n%d %d\n255\n", bmp.w, bmp.h);
	std::vector<uint8_t> row(size_t(bmp.w) * 3);
	for (int y = 0; y < bmp.h; y++)
	{
		for (int x = 0; x < bmp.w; x++)
		{
			uint32_t c = bmp.pix(y, x);
			row[x * 3 + 0] = c >> 16;
			row[x * 3 + 1] = c >> 8;
			row[x * 3 + 2] = c;
		}
		fwrite(row.data(), 1, row.size(), f);
	}
	fclose(f);
}

void write_wav(const std::string &path, const std::vector<int16_t> &s, int rate)
{
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return;
	uint32_t bytes = uint32_t(s.size() * 2);
	uint32_t h[11] = { 0x46464952, bytes + 36, 0x45564157, 0x20746d66, 16, 1 | (2 << 16), uint32_t(rate),
		uint32_t(rate) * 4, 4 | (16 << 16), 0x61746164, bytes };
	fwrite(h, 1, sizeof h, f);
	fwrite(s.data(), 1, bytes, f);
	fclose(f);
}

}

// the log, and on Android the system log too, where adb can read it
#ifdef __ANDROID__
extern "C" const char *SDL_AndroidGetExternalStoragePath(void);

// The system's own log only goes back a few minutes. This one stays in the app's
// folder on the shared storage (Android/data/<app>/files), this and the last megabyte.
static void keep_note(const std::string &s)
{
	static FILE *f = [] {
		const char *dir = SDL_AndroidGetExternalStoragePath();
		if (!dir)
			return static_cast<FILE *>(nullptr);
		std::string path = std::string(dir) + "/log.txt";
		FILE *old = fopen(path.c_str(), "r");
		if (old)
		{
			fseek(old, 0, SEEK_END);
			long size = ftell(old);
			fclose(old);
			if (size > 1000000)
				rename(path.c_str(), (std::string(dir) + "/log-old.txt").c_str());
		}
		return fopen(path.c_str(), "a");
	}();
	if (!f)
		return;
	time_t now = time(nullptr);
	char when[32] = "";
	tm local = {};
	if (localtime_r(&now, &local))
		strftime(when, sizeof when, "%m-%d %H:%M:%S", &local);
	fprintf(f, "%s %s\n", when, s.c_str());
	fflush(f);
}
#endif

static void sound_note(const std::string &s)
{
	fprintf(stderr, "%s\n", s.c_str());
#ifdef __ANDROID__
	__android_log_print(ANDROID_LOG_INFO, "GridSound", "%s", s.c_str());
	keep_note(s);
#endif
}

int host_main(int argc, char **argv)
{
	if (argc < 2)
	{
		fprintf(stderr, "usage: zeus2host <image dir> [--nvram dir] [--out dir] [--frames n] [--snap n] [--dips hex] [--window] [--log-io] [--controls file] [--volume n] [--background] [--script file] [--sound dir] [--wav file] [--log-sound]\n");
		return 1;
	}
	std::string images = argv[1], nvram, out, sound, wav, bindings, script;
	std::string settings_file;
	settings set;
	bool splash = true, front = true, scale_given = false, volume_given = false, dips_given = false, raise_volume = false;
	int dips_at = -1;
	unsigned dips_to = 0xffff;
	bool background = false;
	int snap_from = 0, fast = 0;
	bool skip_test = false;
	std::string zcap;
	std::vector<int> zcap_at;
	controls ctl;
	audio_out audio;
	int frames = -1, snap = 60;
	bool window = false, our_video = true, flat_full = false, mame_rules = false, lighting = false, sharp_text = false, render_all = false;
	int tween = -1, time_from = -1;
	std::vector<double> times_game, times_draw;
	std::vector<std::string> peeks;
	struct poke { int frame; uint32_t addr, data; };
	std::vector<poke> pokes;
	std::vector<uint32_t> watch;
	std::vector<int> ram_at;
	int rescale_at = -1, rescale_to = 1;
	int reset_at = -1;
	bool overlap_test = false;
	int solo_clock = 0;         // --solo-clock: for test runs without a settings file
	std::vector<int> pick_codes;
	std::string cores = use_fast_cores(render_pool::threads);     // before the board starts its drawing threads
	board b;
	for (int i = 2; i < argc; i++)
	{
		std::string a = argv[i];
		auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
		if (a == "--nvram") nvram = next();
		else if (a == "--out") out = next();
		else if (a == "--frames") frames = std::stoi(next());
		else if (a == "--snap") snap = std::stoi(next());
		else if (a == "--dips") { b.in.dips = uint16_t(std::stoul(next(), nullptr, 16)); dips_given = true; }
		else if (a == "--window") window = true;
		else if (a == "--no-sound") sound.clear();
		else if (a == "--log-io") b.log_io = true;
		else if (a == "--sound") sound = next();
		else if (a == "--render-threads") render_pool::threads = std::stoi(next());
		else if (a == "--fast") fast = std::stoi(next());
		else if (a == "--skip-test") skip_test = true;
		else if (a == "--zcap") zcap = next();
		else if (a == "--zcap-at") zcap_at.push_back(std::stoi(next()));
		else if (a == "--snap-from") snap_from = std::stoi(next());
		else if (a == "--controls") bindings = next();
		else if (a == "--script") script = next();
		else if (a == "--volume") { set.volume = std::clamp(std::stoi(next()), 0, settings::VOLUME_MAX); volume_given = true; }
		else if (a == "--background") background = true;
		else if (a == "--wav") wav = next();
		else if (a == "--raise-volume") raise_volume = true;
		else if (a == "--dips-at") { if (sscanf(next().c_str(), "%d,%x", &dips_at, &dips_to) != 2) dips_at = -1; }
		else if (a == "--log-sound") b.dcs.log_io = true;
		else if (a == "--peek") peeks.push_back(next());
		else if (a == "--reset-game-at") reset_at = std::stoi(next());      // Options, Reset game, at frame n
		else if (a == "--rescale-at") sscanf(next().c_str(), "%d,%d", &rescale_at, &rescale_to);
		else if (a == "--ram-at") ram_at.push_back(std::stoi(next()));
		else if (a == "--watch")
		{
			std::string list = next();
			for (size_t at = 0; at < list.size();)
			{
				size_t end = std::min(list.find(',', at), list.size());
				watch.push_back(uint32_t(std::stoul(list.substr(at, end - at), nullptr, 16)));
				at = end + 1;
			}
		}
		else if (a == "--poke")
		{
			std::string p = next();
			auto c1 = p.find(','), c2 = p.find(',', c1 + 1);
			if (c1 == std::string::npos || c2 == std::string::npos)
			{
				fprintf(stderr, "--poke wants frame,address,value\n");
				return 1;
			}
			pokes.push_back({ std::stoi(p), uint32_t(std::stoul(p.substr(c1 + 1), nullptr, 16)), uint32_t(std::stoul(p.substr(c2 + 1), nullptr, 16)) });
		}
		else if (a == "--video") our_video = next() != "mame";
		else if (a == "--scale") { set.scale = std::clamp(std::stoi(next()), 1, 8); scale_given = true; }
		else if (a == "--overlap") overlap_test = true;
		else if (a == "--solo-clock") solo_clock = std::stoi(next());
		else if (a == "--codes") pick_codes = codes::read(next());
		else if (a == "--flat-full") flat_full = true;
		else if (a == "--text") sharp_text = next() != "original";
		else if (a == "--mame-rules") mame_rules = true;
		else if (a == "--lighting") lighting = true;
		else if (a == "--shadow-reads") b.shadow_reads = true;
		else if (a == "--zeus-shadow") b.zeus_shadow = b.shadow_reads = true;
		else if (a == "--render-all") render_all = true;
		else if (a == "--time-from") time_from = std::stoi(next());
		else if (a == "--settings") settings_file = next();
		else if (a == "--default-pacing") set.smooth = next() != "original";
		else if (a == "--no-splash") splash = false;
		else if (a == "--no-menu") front = false;
		else if (a == "--tween") tween = 1;
		else if (a == "--no-tween") tween = 0;
	}
	std::string err;
	if ((!bindings.empty() && !ctl.load(bindings, err)) || (!script.empty() && !ctl.load_script(script, err)))
	{
		fprintf(stderr, "%s\n", err.c_str());
		return 1;
	}
	// headless runs keep the defaults, so tests don't depend on what a player chose
	menu options(set, ctl, frontend::has_window);
	if (settings_file.empty() && window && !out.empty())
		settings_file = out + "/settings.ini";
	if (!settings_file.empty())
	{
		int scale = set.scale, volume = set.volume;
		set.load(settings_file, ctl);
		if (scale_given)
			set.scale = scale;
		if (volume_given)
			set.volume = volume;
	}
	if (tween >= 0)
		set.smooth = tween != 0;
	// recordings compare against the MAME-derived chip's pictures, so it draws then
	if (our_video && zcap_at.empty())
	{
		b.use_our_video(set.scale, render_pool::threads, !flat_full);
		b.our_video()->set_cabinet_rules(!mame_rules);
		b.our_video()->set_lighting(lighting || (window && set.lighting));
		b.our_video()->set_sharp_text(sharp_text || (window && set.game_text));
		if (tween < 0 ? window && set.smooth : tween)
			b.our_video()->set_auto_tween(true);
	}
	bool tweening = b.our_video() && (tween < 0 ? window && set.smooth : tween);
	if (!b.load(images, nvram))
	{
		fprintf(stderr, "could not load images from %s\n", images.c_str());
		return 1;
	}
	if (!sound.empty() && !b.dcs.load(sound))
	{
		fprintf(stderr, "could not load the sound ROMs from %s\n", sound.c_str());
		return 1;
	}
	if (window && !sound.empty())
	{
		b.dcs.keep_live = audio.open(int(dcs2_board::OUT_RATE), set.live_volume());
		if (!b.dcs.keep_live)
			fprintf(stderr, "no sound device; playing without sound\n");
	}
	if (b.dcs.keep_live)
		sound_note("sound device: " + audio.device());
	if (!cores.empty())
		sound_note(cores);
	if (window)
		sound_note(std::string("The Grid ") + GRID_VERSION + ", scale " + std::to_string(set.scale) + ", in-betweens " + (set.smooth ? "on" : "off") + ", run at 60 Hz " + (set.sixty ? "on" : "off")
			+ ", ROM check at start " + (set.rom_check ? "on" : "off") + ", solo clock " + std::to_string(set.clock_frames()) + ", codes " + (set.codes.empty() ? "none" : codes::write(set.codes)));
	bool test_skipped = false;
	std::string arcade_noted;
	if (skip_test || (window && !set.rom_check && fast))
	{
		if ((test_skipped = b.skip_system_test()))
			fast = std::max(fast - board::SYSTEM_TEST_FRAMES, 0);
		else
			sound_note("the arcade board's own test can't be skipped in this version");
	}
	b.dcs.keep_samples = !wav.empty();
	if (window && !dips_given)
		b.in.dips = set.dips;
	// loud enough for speakers, once; after that the game's own setting is the player's
	if (window && !set.volume_raised)
		raise_volume = true;
	// It holds the cabinet's own Volume Up button, so the game does the rest itself.
	int settled = 0, raising = 0, raised_at = -1;
	auto raise = [&](int frame) {
		if (!raise_volume)
			return;
		int now = b.operator_volume(!raising);
		settled = now >= 0 ? settled + 1 : 0;
		if (frame < fast + 100 || settled < 120 || (!raising && now < 40))
			return;
		// 40 is the factory's; in between, the game was closed while this was raising it.
		// An older version noted it as done too early, so there it may be the player's own.
		if (!raising && now > 40 && now < 90 && set.volume_tried)
		{
			raise_volume = false;
			set.volume_raised = true;
			return;
		}
		if (now < 90 && raising++ < 3600)
		{
			if (raising % 120 < 110)            // let go now and then: held since before the game was up, it is ignored
				ctl.press_for(controls::VOLUP, 2);
			return;
		}
		if (raised_at < 0)
		{
			raised_at = frame;
			sound_note("arcade volume raised to " + std::to_string(now));
		}
		// give the game's last step time to settle, then save both at once: an app
		// that is closed the hard way saves nothing any more
		if (now >= 90 && frame < raised_at + 120)
			return;
		raise_volume = false;
		if (!window || now < 90)
			return;
		if (!out.empty())
			b.save_nvram(out);
		sound_note("arcade volume saved");
		set.volume_raised = true;
		set.volume_tried = false;
		if (!settings_file.empty())
			set.save(settings_file, ctl);
	};
	b.reset();
	if (frames < 0)
		frames = window ? INT32_MAX : 600;

	frontend::prepare();
#ifdef ZEUS2_LIFTED_CPU
	const char *title = "The Grid - zeus2host (lifted native CPU)";
#else
	const char *title = "The Grid - zeus2host (temporary CPU core)";
#endif
	if (window && !frontend::open(ctl, b.our_video(), title, background))
	{
		fprintf(stderr, "could not open a window\n");
		return 1;
	}
	if (window && !out.empty())
		frontend::set_saver([&] {
			b.save_nvram(out);
			if (!settings_file.empty())
				set.save(settings_file, ctl);
		});
	bool leaving = false;
	if (window)
	{
		frontend::set_view(frontend::ASPECT_43, set.fullscreen);    // the splash's own shape
		if (splash && frames == INT32_MAX)
		{
			bitmap_rgb32 pic;
			auto start = frontend::clock::now();
			ctl.grab = true;            // any key or button skips it
			frontend::read_pad(ctl.pad);
			for (uint16_t held = ctl.pad_down(); !leaving;)
			{
				double t = std::chrono::duration<double>(frontend::clock::now() - start).count();
				frontend::read_pad(ctl.pad);
				uint16_t down = ctl.pad_down();
				if (!ctl.presses.empty() || (down & ~held))
					break;
				held &= down;
				if (!draw_splash(pic, t))
					break;
				frontend::show(pic);
				leaving = !frontend::pump();
				frontend::sleep_until(frontend::clock::now() + std::chrono::milliseconds(16));
			}
			ctl.grab = false;
			ctl.presses.clear();
			ctl.release_all();
			ctl.swallow_held();
		}
		frontend::set_view(frontend::aspect(set.aspect), set.fullscreen);
	}
	// what the menu changed takes effect at once
	auto apply = [&] {
		if (window)
			frontend::set_view(frontend::aspect(set.aspect), set.fullscreen);
		audio.set_volume(set.live_volume());
		if (window && !dips_given)
			b.in.dips = set.dips;
		if (!b.our_video())
			return;
		b.our_video()->set_lighting(lighting || (window && set.lighting));
		b.our_video()->set_sharp_text(sharp_text || (window && set.game_text));
		if (set.scale != b.our_video()->scale())
		{
			if (window)
				frontend::settle();     // no picture may still wait for the old one
			auto old = b.rescale_video(set.scale, render_pool::threads);
			frontend::set_video(b.our_video());     // the old one goes after this
		}
		if (window && set.smooth != tweening)
		{
			tweening = set.smooth;
			b.our_video()->set_auto_tween(tweening);
			if (!tweening)
				b.our_video()->set_recording(false);
		}
	};
	// Free Play, Blood and Difficulty are the arcade game's own settings: shown as the board has them
	// (its test menu changes them too), and written back when changed here
	int blood_running = set.blood_shown();
	auto arcade_read = [&] {
		int blood = b.adjusted(board::BLOOD), free = b.adjusted(board::FREE_PLAY);
		if (!set.arcade_wanted && blood >= 0 && free >= 0)
		{
			set.blood = std::min(blood, 2);
			set.free_play = free == 1;
			set.difficulty = std::clamp(b.adjusted(board::DIFFICULTY), 0, 4) + 1;
		}
		blood_running = set.blood_shown();
	};
	auto arcade_write = [&] {
		if (set.blood_shown() != blood_running)
		{
			b.blood_now(blood_running, set.blood_shown());
			blood_running = set.blood_shown();
		}
		int blood = b.adjusted(board::BLOOD), free = b.adjusted(board::FREE_PLAY);
		if (blood == set.blood && free == int(set.free_play) && b.adjusted(board::DIFFICULTY) == set.difficulty - 1)
			return false;
		set.arcade_wanted = !(b.adjust(board::BLOOD, set.blood) && b.adjust(board::FREE_PLAY, set.free_play) && b.adjust(board::DIFFICULTY, set.difficulty - 1));
		return !set.arcade_wanted;
	};
	// the arcade game's save cleared and the game started over, as on a first start.
	// The options stay: volume, Blood, Free Play and Difficulty go into the new save once it is set up.
	const int start_up = fast;
	auto start_over = [&](int frame) {
		b.factory_reset();
		b.dcs.live.clear();
		fast = frame + start_up;
		settled = raising = 0;
		raised_at = -1;
		raise_volume = window;
		set.volume_raised = set.volume_tried = false;
		set.arcade_wanted = true;
		blood_running = 1;              // the factory's
		if (!out.empty())
			b.save_nvram(out);
		if (!settings_file.empty())
			set.save(settings_file, ctl);
		sound_note("the arcade game's save was cleared, starting over");
	};
	// the options over the game, or the menu before it; false: leave the program
	auto run_menu = [&](bool before, const bitmap_rgb32 &behind, int frame) {
		auto start = std::chrono::steady_clock::now();
		bitmap_rgb32 pic;
		arcade_read();
		options.open(before);
		for (;;)
		{
			auto now = std::chrono::steady_clock::now();
			frontend::read_pad(ctl.pad);
			if (!options.frame(std::chrono::duration<double>(now - start).count()))
				break;
			if (ctl.fullscreen_wanted)
			{
				ctl.fullscreen_wanted = false;
				set.fullscreen = !set.fullscreen;
			}
			apply();
			options.draw(pic, behind);
			frontend::show(pic);
			if (!frontend::pump())
			{
				leaving = true;
				break;
			}
			frontend::sleep_until(now + std::chrono::milliseconds(16));
		}
		apply();
		if (options.reset_wanted && !leaving)
			start_over(frame);
		else if (arcade_write() && !out.empty())
			b.save_nvram(out);
		if (!settings_file.empty())
			set.save(settings_file, ctl);
		ctl.capture_wanted = options.clicked && !options.quit;
		return !options.quit && !leaving;
	};
	// before the game, for a player only: a run with --frames starts at once
	if (window && front && frames == INT32_MAX && !leaving && !run_menu(true, {}, 0))
		leaving = true;
	FILE *watched = watch.empty() || out.empty() ? nullptr : fopen((out + "/watch.txt").c_str(), "w");
	int tween_frames = 0, tween_pause = 0, tween_paused = 0, tween_wait = 57, tween_ran = 0;
	bitmap_rgb32 half_pic, title_pic;

	codes::typist codes_typist;
	int codes_noted = 0, codes_gave_up = 0;
	auto t0 = std::chrono::steady_clock::now();
	bitmap_rgb32 bmp;
	uint64_t drawn = 0;         // the number of a picture that may still be being drawn
	// Run at 60 Hz: how far the game's clock is moved from its own time, and what a frame takes
	double shift = 0, emulated = b.now(), frame_s = 1 / 57.135;
	auto due = [&] { return t0 + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(b.now() + shift)); };
	int f = 0, late = 0;
	bool open_test = options.test_wanted;       // from the menu before the game: once it is up
	auto last = t0;
	double slowest = 0, last_sound = 0;
	double speed_sum = 0, speed_most = 0, speed_draw = 0;       // for the 10-second note
	auto speed_from = t0;
	int speed_f = 0, speed_late = 0;
	std::string speed_worst;
	for (; f < frames && !leaving; f++)
	{
		if (window)
			frontend::read_pad(ctl.pad);
		if (ctl.fullscreen_wanted)
		{
			ctl.fullscreen_wanted = false;
			set.fullscreen = !set.fullscreen;
			frontend::set_view(frontend::aspect(set.aspect), set.fullscreen);
			if (!settings_file.empty())
				set.save(settings_file, ctl);
		}
		ctl.frame(b.in);
		if (window && ctl.menu_wanted)
		{
			auto start = std::chrono::steady_clock::now();
			frontend::settle();
			if (drawn)
				frontend::last_shown(bmp);
			if (!run_menu(false, bmp, f))
				break;
			ctl.frame(b.in);                    // nothing held from before the menu
			open_test |= options.test_wanted;
			tween_pause = 0;
			if (tweening)
				b.our_video()->set_auto_tween(true);
			auto away = std::chrono::steady_clock::now() - start;
			t0 += away;                         // the game's clock stood still
			audio.pause();
			last += away;
		}
		if (window || !pick_codes.empty())
		{
			const auto &picks = window && pick_codes.empty() ? set.codes : pick_codes;
			const int key = codes_typist.frame(b.code_entry(), picks, b.in.keypad != 0);
			if (key >= 0)
				b.in.keypad = controls::keypad_bit(key);
			if (int n = codes_typist.typed_all + codes_typist.gave_up; n != codes_noted)
			{
				codes_noted = n;
				sound_note("codes " + codes::write(picks) + (codes_typist.gave_up != codes_gave_up ? ": gave up typing" : ": typed"));
				codes_gave_up = codes_typist.gave_up;
			}
		}
		b.solo_clock(solo_clock ? solo_clock : window ? set.clock_frames() : board::CLOCK_ARCADE);
		if (open_test && f >= fast + 100)
		{
			ctl.press_for(controls::TEST, 8);
			open_test = false;
		}
		if (f == reset_at)
			start_over(f);
		if (f == dips_at)
			b.in.dips = uint16_t(dips_to);
		raise(f);
		// chosen before the arcade game had set up its battery RAM: once that is long done
		if (window && set.arcade_wanted && f >= fast + 100 && f % 60 == 0 && b.adjusted(board::BLOOD) >= 0)
		{
			arcade_write();
			b.blood_now(1, set.blood_shown());      // it started with the factory's
			set.arcade_wanted = false;
			if (!out.empty())
				b.save_nvram(out);
			if (!settings_file.empty())
				set.save(settings_file, ctl);
		}
		if (f == rescale_at)
		{
			set.scale = std::clamp(rescale_to, 1, 8);
			apply();
		}
		for (auto &p : pokes)
			if (p.frame == f)
				b.write(p.addr, p.data);
		if (window && f == fast && f)
			frontend::clear_counts();       // count from real time on
		auto work = std::chrono::steady_clock::now();
		if (!b.run_frame())
		{
			fprintf(stderr, "frame %d: CPU fault at %06X: %s\n", f, b.cpu().host_pc(), b.fault.c_str());
			break;
		}
		slowest = std::max(slowest, std::chrono::duration<double>(std::chrono::steady_clock::now() - work).count());
		b.capture_frame();
		{
			const double own = b.now() - emulated;
			emulated = b.now();
			frame_s = 1 / 57.135;
			double speed = 1;
			if (window && set.sixty && f >= fast && own > 0.015 && own < 0.020)
			{
				frame_s = 1 / 60.0;
				shift += frame_s - own;
				double period = 0;
				std::chrono::steady_clock::time_point at;
				// in step with a screen of about 60 Hz or a multiple: one frame for each refresh
				// (or each second one), with the picture put up half way between two
				if (frontend::refresh(at, period))
				{
					const double n = std::round(frame_s / period);
					if (n >= 1 && std::abs(n * period / frame_s - 1) < 0.03)
					{
						shift += n * period - frame_s;
						frame_s = n * period;
						double phase = (std::chrono::duration<double>(due() - at).count() + frame_s / 2) / period;
						shift += std::clamp((0.5 - (phase - std::floor(phase))) * period * 0.05, -0.0003, 0.0003);
					}
				}
				speed = own / frame_s;
			}
			audio.set_speed(speed);
		}
		if (watched)
		{
			fprintf(watched, "%d", f + 1);
			for (uint32_t a : watch)
				fprintf(watched, " %08X", b.read(a));
			fputc('\n', watched);
		}
		if (!out.empty() && std::find(ram_at.begin(), ram_at.end(), f + 1) != ram_at.end())
			if (FILE *r = fopen((out + "/ram_" + std::to_string(f + 1) + ".bin").c_str(), "wb"))
			{
				for (uint32_t a = 0; a < 0x40000; a++)
				{
					uint32_t v = b.read(a);
					fwrite(&v, 4, 1, r);
				}
				fclose(r);
			}
		for (int at : zcap_at)
		{
			if (f + 1 == at)
				b.capture_start(zcap + "_" + std::to_string(at) + ".z2cap");
			if (f + 1 == at + 30)
				b.zeus_capture.stop();
		}
		bool want_snap = !out.empty() && snap > 0 && (f + 1) % snap == 0 && f + 1 >= snap_from;
		zeus2_video::tween_ticket ticket;
		auto ms_since = [](std::chrono::steady_clock::time_point a) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); };
		double ms_game = ms_since(work), ms_draw = 0, ms_msgs = 0, ms_sound = 0;
		if (want_snap || window || render_all)
		{
			auto t = std::chrono::steady_clock::now();
			// Frames without in-betweens are drawn beside the game's next one, so a frame
			// takes as long as the slower of the two, not both together. Also while the
			// in-betweens are paused: that is when the time is short
			const bool later = b.our_video() && (!tweening || (window && tween_pause)) && (window ? !want_snap : overlap_test);
			drawn = 0;
			if (later)
				drawn = b.render_later(bmp);
			else
			{
				if (window && !tweening)
					frontend::settle();
				b.render(bmp);
			}
			if (later && want_snap)
				b.our_video()->wait_drawn(drawn);
			ms_draw = ms_since(t);
			if (time_from >= 0 && f >= time_from)
			{
				times_game.push_back(ms_game);
				times_draw.push_back(ms_draw);
			}
			if (tweening)
				ticket = b.our_video()->take_tween();
			tween_frames += ticket.ok;
		}
		if (want_snap && ticket.ok)
		{
			half_pic.resize(bmp.w, bmp.h);
			b.our_video()->copy_tween(ticket, half_pic.data.data());
			char name[64];
			snprintf(name, sizeof name, "/frame_%05d_half.ppm", f + 1);
			write_ppm(out + name, half_pic);
		}
		if (want_snap)
		{
			char name[64];
			snprintf(name, sizeof name, "/frame_%05d.ppm", f + 1);
			write_ppm(out + name, bmp);
		}
		if ((f + 1) % 60 == 0)
		{
			auto now = std::chrono::steady_clock::now();
			double wall = std::chrono::duration<double>(now - last).count();
			fprintf(stderr, "frame %d pc=%06X cycles=%llu, 60 frames in %.0f ms, slowest %.1f, sound %.0f\n", f + 1, b.cpu().host_pc(),
				(unsigned long long)b.cycles(), wall * 1000, slowest * 1000, (b.sound_seconds - last_sound) * 1000);
			last = now;
			last_sound = b.sound_seconds;
			slowest = 0;
		}
		if (window)
		{
			auto shown_at = due();
			const auto half = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(frame_s / 2));
			bool title = !drawn && title_text(bmp, title_pic);
			if (title)
				ticket = {};        // the in-between picture would have the old text
			if (drawn)
				frontend::post_later(bmp, drawn, shown_at + half, tweening || (set.sixty && f >= fast));
			else if (tweening)
				frontend::post(title ? title_pic : bmp, ticket, shown_at, half);
			else
				frontend::show(title ? title_pic : bmp);
			auto t_msgs = std::chrono::steady_clock::now();
			bool quit = !frontend::pump();
			ms_msgs = ms_since(t_msgs);
			if (quit)
				break;
			auto t_sound = std::chrono::steady_clock::now();
			if (f >= fast)
				audio.push(b.dcs.live);
			ms_sound = ms_since(t_sound);
			b.dcs.live.clear();
			double ms_work = ms_game + ms_draw + ms_msgs + ms_sound;
			speed_sum += ms_work;
			speed_draw += ms_draw;
			if (ms_work > speed_most)
			{
				char s[120];
				snprintf(s, sizeof s, "game %.1f, picture %.1f, window %.1f, sound %.1f", ms_game, ms_draw, ms_msgs, ms_sound);
				speed_worst = s;
				speed_most = ms_work;
			}
			speed_late += ms_work > 1000 * frame_s;
			if (f == fast)
				sound_note("start-up done in " + std::to_string(int(ms_since(speed_from))) + " ms");
			if (f >= fast && (f - fast) % 570 == 0)         // every 10 s
			{
				// the game's own settings as the board has them, when they change
				int blood = b.adjusted(board::BLOOD), free = b.adjusted(board::FREE_PLAY);
				std::string now = "the game's settings: blood " + (blood < 0 ? std::string("not set up yet") : std::to_string(blood) + " (0 none, 1 normal, 2 max)") +
					", free play " + (free == 1 ? "on" : "off") + ", its own test at the start " + (test_skipped ? "skipped" : "run");
				if (now != arcade_noted)
					sound_note(arcade_noted = now);
				if (b.dcs.keep_live && f > fast)
					sound_note(audio.report() + ", master volume " + std::to_string(b.dcs.master_volume));
				char s[400];
				int n = f - speed_f;
				if (f > fast)
				{
					snprintf(s, sizeof s, "speed: %.1f of %.1f frames a second, a frame's work %.1f ms (picture %.1f), drawing %.1f ms by %d threads, %d too long, the longest %.1f (%s), scale %d, in-betweens %s, paused %d times",
						n * 1000 / ms_since(speed_from), 1 / frame_s, speed_sum / n, speed_draw / n,
						b.our_video() ? b.our_video()->take_draw_ms() / n : 0.0, b.our_video() ? b.our_video()->threads() : 0, speed_late, speed_most, speed_worst.c_str(), set.scale, tweening ? "on" : "off", tween_paused);
					sound_note(s);
				}
				speed_sum = speed_most = speed_draw = 0;
				speed_late = 0;
				speed_from = std::chrono::steady_clock::now();
				speed_f = f;
			}
			// pace to the board's frame rate; after a stall, carry on from here
			auto now = std::chrono::steady_clock::now();
			auto want = due();
			// up to the first real-time frame (which also starts the sound device,
			// 150 ms or so): may move the clock back as well as forward
			if (f <= fast)
				t0 += now - want;
			else if (now > want + std::chrono::milliseconds(100))
			{
				late++;
				fprintf(stderr, "frame %d: %.0f ms behind, carrying on from here (this frame: game %.1f, picture %.1f, window messages %.1f, sound %.1f ms)\n",
					f + 1, std::chrono::duration<double, std::milli>(now - want).count(), ms_game, ms_draw, ms_msgs, ms_sound);
				t0 += now - want;
			}
			else
				frontend::sleep_until(want);
			// falling behind (in-betweens double the drawing; busy scenes at
			// --scale 2 and up): go without them for a second rather than slow the game,
			// and longer each time they don't last, up to ten seconds
			if (tweening && f > fast)
			{
				if (now > want + std::chrono::milliseconds(4))
				{
					if (!tween_pause)
					{
						b.our_video()->set_auto_tween(false);
						tween_wait = tween_ran < 114 ? std::min(tween_wait * 2, 570) : 57;
						tween_ran = 0;
					}
					tween_pause = std::max(tween_pause, tween_wait);
					tween_paused++;
				}
				else if (tween_pause && !--tween_pause)
					b.our_video()->set_auto_tween(true);
				else if (!tween_pause)
					tween_ran++;
			}
		}
	}
	if (watched)
		fclose(watched);
	if (drawn && !window)
		b.our_video()->wait_drawn(drawn);
	if (window)
		frontend::close();
	if (tweening)
		fprintf(stderr, "frames with an in-between picture: %d; behind, in-betweens paused %d times\n", tween_frames, tween_paused);
	for (auto *v : { &times_game, &times_draw })
		if (!v->empty())
		{
			std::vector<double> s = *v;
			std::sort(s.begin(), s.end());
			double sum = 0;
			for (double x : s)
				sum += x;
			fprintf(stderr, "%s ms over %zu frames: mean %.2f, 95%% %.2f, most %.2f\n", v == &times_game ? "game step" : "picture",
				s.size(), sum / s.size(), s[s.size() * 95 / 100], s.back());
		}
	if (b.zeus_shadow)
		fprintf(stderr, "zeus shadow: %llu event-time checks, %llu differ\n", (unsigned long long)b.zeus_shadow_checks, (unsigned long long)b.zeus_shadow_diffs);
	if (b.shadow_reads)
		for (int r = 0; r < 0x80; r++)
			if (b.shadow_count[r][0] || b.shadow_count[r][1])
				fprintf(stderr, "shadow reads of %02X: %llu same, %llu differ\n", r, (unsigned long long)b.shadow_count[r][0], (unsigned long long)b.shadow_count[r][1]);
	double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	fprintf(stderr, "ran %d frames (%.2f emulated s) in %.2f s\n", f, b.now(), secs);
	if (window)
	{
		fprintf(stderr, "stalls %d, sound gaps %d, sound blocks dropped %d\n", late, audio.gaps, audio.dropped);
		if (audio.delay_n)
			fprintf(stderr, "sound delay ms: least %.1f, average %.1f, most %.1f\n", audio.delay_min * 1000, audio.delay_sum / audio.delay_n * 1000, audio.delay_max * 1000);
	}
	fprintf(stderr, "PC=%06X DP=%02X SP=%06X ST=%08X IE=%08X IF=%08X\n", b.cpu().host_pc(), b.cpu().host_reg(16),
		b.cpu().host_reg(20), b.cpu().host_reg(21), b.cpu().host_reg(22), b.cpu().host_reg(23));
	for (int r = 0; r < 16; r++)
		fprintf(stderr, "%s%d=%08X%s", r < 8 ? "R" : "AR", r & 7, b.cpu().host_reg(r), (r & 7) == 7 ? "\n" : " ");
	for (auto &p : peeks)
	{
		uint32_t addr = std::stoul(p, nullptr, 16), count = 8;
		if (auto c = p.find(','); c != std::string::npos)
			count = std::stoul(p.substr(c + 1), nullptr, 16);
		for (uint32_t i = 0; i < count; i++)
			fprintf(stderr, "%06X: %08X\n", addr + i, b.read(addr + i));
	}
	if (!wav.empty())
		write_wav(wav, b.dcs.samples, int(dcs2_board::OUT_RATE));
	if (b.dcs.log_io && !out.empty())
		b.dcs.dump(out + "/dcs_program.bin");
	if (!out.empty() && f)        // nothing to save if the game never ran
		b.save_nvram(out);
	return b.fault.empty() ? 0 : 2;
}
