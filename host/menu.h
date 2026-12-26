// The Killers' Heaven splash, the front menu, the options menu and the settings file. Drawn into a picture
// by our own code and shown like the game's, so it's the same on Windows, Linux and Android.
// The game never sees any of it: it stands still while the menu is open.

#pragma once

#include "codes.h"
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
	bool sixty = false;         // 60 frames a second, in step with the screen, instead of the cabinet's 57.135
	static constexpr int VOLUME_MAX = 200;      // over 100 is louder than the cabinet's own sound
#ifdef __ANDROID__
	static constexpr int VOLUME_START = 150;    // 100 is hard to hear on a handheld's speakers; at 150 a whole match stayed below the soft limit
#else
	static constexpr int VOLUME_START = 100;
#endif
	int volume = VOLUME_START;
	bool sound_enabled = true;
	bool rom_check = false;     // run the arcade board's own system test at every start, as the cabinet does
	float live_volume() const { return sound_enabled ? volume / 100.0f : 0.0f; }
	bool game_text = true;      // the game's letters drawn again, sharp (runtime/grid_text.h)
	uint16_t dips = 0xffff;     // the board's DIP switches, a 0 is a switch turned on
	bool volume_raised = false; // the arcade game's own volume was raised once from the factory's 40, and saved (volume_raised, before, could be set without the save)
	bool volume_tried = false;  // an older version wrote that it was, maybe without the save
	int blood = 1;              // the arcade game's own Blood Level: 0 none, 1 default, 2 max
	bool free_play = false;     // and its Free Play; both live in the board's battery RAM
	int difficulty = 3;         // and its Game Difficulty, 1 very easy to 5 very hard
	bool arcade_wanted = false; // these still have to go there: it wasn't set up yet
	int blood_shown() const { return dips & 0x0100 ? blood : 0; }       // the DIP switch wins
	int solo_clock = 0;         // the match clock in solo games: 0 the arcade's, 1 slower, 2 about real seconds
	int clock_frames() const { return solo_clock == 1 ? 46 : solo_clock == 2 ? 57 : 34; }   // in one of its seconds
	std::vector<int> codes;     // typed at the character select (codes.h)
	bool lighting = false;      // 3D models lit as the cabinet does, still being checked (zeus2_video.h)

	// reads and writes `ctl` too. A line it can't read is skipped, with a note in the log.
	bool load(const std::string &path, controls &ctl);
	bool save(const std::string &path, const controls &ctl) const;
};

// the menus' letters, for the touch controls too; d: 5, 3 or 2, large to small
void menu_text(bitmap_rgb32 &p, int x, int y, int d, const std::string &s, uint32_t color);
int menu_text_width(const std::string &s, int d);

bool draw_splash(bitmap_rgb32 &pic, double seconds);    // 4:3; false when it's over

class menu
{
public:
	menu(settings &s, controls &c, bool has_window);
	void open(bool front = false);  // front: the menu before the game, else the options over it
	bool frame(double now);     // once per picture: takes the input; false when it closes
	void draw(bitmap_rgb32 &pic, const bitmap_rgb32 &behind);
	bool quit = false;          // "quit" was chosen
	bool test_wanted = false;   // the arcade game's own test menu was chosen; the host takes it
	bool reset_wanted = false;  // the arcade game's save is to be cleared and the game started over; the host does it
	bool clicked = false;       // closed with the mouse, so it can go on aiming

private:
	enum page { FRONT, MAIN, DIPS, STICKS, KEYS, PAD, CARD, CREDITS, RESET, CODES, PAGES };
	struct row
	{
		std::string label;
		std::function<std::string()> value;
		std::function<void(int)> change;    // left / right
		std::function<void()> press;
		const char *hint = "";
		controls::action act = controls::NONE;
	};
	void go(page p, int at = 0);
	void back();
	int m_full = -1;                            // the row that had no room for another code
	void place(int i, int &y, int &h) const;    // where row i is
	int shown() const;                          // rows that fit
	void draw_front(bitmap_rgb32 &pic) const;
	void draw_card(bitmap_rgb32 &pic) const;
	void draw_credits(bitmap_rgb32 &pic) const;
	void draw_reset(bitmap_rgb32 &pic) const;

	settings &m_set;
	settings m_standard;
	controls &m_ctl;
	bool m_window;
	page m_page = MAIN, m_up = FRONT;           // m_up: where Back goes
	std::vector<row> m_rows;
	int m_at = 0, m_first = 0;                  // the chosen row, the first one shown
	int m_was[PAGES] = {};                      // the row a page was left on
	bool m_front = false, m_open = false, m_waiting = false;     // waiting: for the key or button to bind
	bool m_editing = false;                     // the touch layout editor is up (touch.h)
	uint16_t m_last = 0;
	uint16_t m_dir = 0;
	double m_repeat = 0;
};
