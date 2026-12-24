// The Killers' Heaven splash, the options menu and the settings file. Drawn into a picture
// by our own code and shown like the game's, so it's the same on Windows, Linux and Android.
// The game never sees any of it: it stands still while the menu is open.

#pragma once

#include "controls.h"
#include "mame_video_shim.h"

#include <functional>
#include <string>
#include <vector>

struct settings
{
	int scale = 1;              // internal resolution, x 512x400
	int aspect = 0;             // frontend::aspect
	bool fullscreen = false;
	bool smooth = true;         // a picture between each two of the game's (PLAN.md 3b)
	bool vsync = false;
	int volume = 100;

	// reads and writes `ctl` too. A line it can't read is skipped, with a note in the log.
	bool load(const std::string &path, controls &ctl);
	bool save(const std::string &path, const controls &ctl) const;
};

bool draw_splash(bitmap_rgb32 &pic, double seconds);    // 4:3; false when it's over

class menu
{
public:
	menu(settings &s, controls &c, bool has_window, bool can_toggle_vsync);
	void open();
	bool frame(double now);     // once per picture: takes the input; false when it closes
	void draw(bitmap_rgb32 &pic, const bitmap_rgb32 &behind);
	bool quit = false;          // "quit game" was chosen

private:
	enum page { MAIN, STICKS, KEYS, PAD };
	struct row
	{
		std::string label;
		std::function<std::string()> value;
		std::function<void(int)> change;    // left / right
		std::function<void()> press;
		const char *hint = "";
		controls::action act = controls::NONE;
	};
	void go(page p);
	void back();

	settings &m_set;
	settings m_standard;
	controls &m_ctl;
	bool m_window;
	bool m_can_toggle_vsync;
	page m_page = MAIN;
	std::vector<row> m_rows;
	int m_at = 0, m_main_at = 0;
	bool m_open = false, m_waiting = false;     // waiting: for the key or button to bind
	uint16_t m_last = 0;
	uint16_t m_dir = 0;
	double m_repeat = 0;
};
