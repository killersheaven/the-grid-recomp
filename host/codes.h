// The game's own keypad codes, chosen in the options and typed for the player at the
// character select, one key after the other as a hand would. Only the cabinet's keypad is
// used; the game decides what each code does.
//
// The rules are the program's (v1.2, code table at 34CF4): five entries a select, each #
// uses one up, "play as" wants 847 and 392 first, the heads want 774, and the giant head
// wants the big one.
//
// Left out: the arenas (900 to 930), the "all ..." weapons and the handicaps (441 to 444).
// The game takes them and shows their names, but the solo match tried (tower 1, level 1) came
// out the same; likely for linked cabinets. Also the tower levels, which ask for a player's PIN.

#pragma once

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <string>
#include <vector>

struct code_item { int code; const char *name; };
struct code_group { const char *label; const code_item *items; int count; int before[2]; const char *hint; };

namespace codes {

inline constexpr int MOST = 5;

inline constexpr code_item PLAY_AS[] = { { 226, "CAMERAMAN" }, { 265, "BLUE NINJA" }, { 253, "CLEO" }, { 375, "DARLA" }, { 474, "GRIDMAN" }, { 467, "HOST" },
	{ 574, "KRISTY" }, { 529, "LAWYER" }, { 767, "NOOB" }, { 733, "RED DOG" }, { 726, "SCORPION" }, { 782, "SUB-ZERO" }, { 876, "TROM" } };
inline constexpr code_item HEADS[] = { { 864, "ALLEN" }, { 860, "BRIAN" }, { 857, "DAN" }, { 852, "ED" }, { 856, "EDDIE" }, { 861, "HERMAN" }, { 866, "JOHN" }, { 853, "MIKE 1" },
	{ 863, "MIKE 2" }, { 865, "MIKE 3" }, { 854, "NIGEL" }, { 858, "PAULO" }, { 851, "STEVE" }, { 862, "TAARON" }, { 850, "TODD" }, { 859, "TONY" } };
inline constexpr code_item TEAM[] = { { 238, "ALAN V." }, { 352, "ED B." }, { 528, "JOHN V." }, { 628, "MIKE B." }, { 698, "MIKE T." }, { 784, "NIGEL C." }, { 722, "STEVE B." },
	{ 872, "TODD A." }, { 894, "TONY G." } };
inline constexpr code_item BIG_HEAD[] = { { 244, "BIG" }, { 324, "GIANT" } };
inline constexpr code_item BIG_HANDS[] = { { 245, "ON" } };
inline constexpr code_item BIG_FEET[] = { { 246, "ON" } };
inline constexpr code_item KIDZ[] = { { 543, "ON" } };
inline constexpr code_item FREE_LOOK[] = { { 373, "ON" } };
inline constexpr code_item GUN[] = { { 937, "ON" } };
inline constexpr code_item RETURN[] = { { 327, "ON" } };
inline constexpr code_item TOASTY[] = { { 878, "ON" } };
inline constexpr code_item CRISPY[] = { { 274, "ON" } };

#define CODE_ITEMS(a) a, int(std::size(a))
// in the order they are typed
inline constexpr code_group GROUPS[] = {
	{ "START WITH A GUN", CODE_ITEMS(GUN), { 0, 0 }, "CODE 937." },
	{ "FREE LOOK", CODE_ITEMS(FREE_LOOK), { 0, 0 }, "CODE 373. AIM UP AND DOWN TOO." },
	{ "FAST RETURN", CODE_ITEMS(RETURN), { 0, 0 }, "CODE 327." },
	{ "HEAD SIZE", CODE_ITEMS(BIG_HEAD), { 0, 0 }, "CODES 244 AND 324. GIANT TAKES TWO OF THE FIVE." },
	{ "BIG HANDS", CODE_ITEMS(BIG_HANDS), { 0, 0 }, "CODE 245." },
	{ "BIG FEET", CODE_ITEMS(BIG_FEET), { 0, 0 }, "CODE 246." },
	{ "GRID KIDZ", CODE_ITEMS(KIDZ), { 0, 0 }, "CODE 543. BIG HEAD, HANDS AND FEET IN ONE." },
	{ "TOASTY", CODE_ITEMS(TOASTY), { 0, 0 }, "CODE 878." },
	{ "CRISPY", CODE_ITEMS(CRISPY), { 0, 0 }, "CODE 274." },
	{ "TEAM MEMBER'S OPTIONS", CODE_ITEMS(TEAM), { 0, 0 }, "THE GAME'S OWN SETS OF OPTIONS, NAMED AFTER ITS MAKERS." },
	{ "TEAM MEMBER'S HEAD", CODE_ITEMS(HEADS), { 774, 0 }, "TAKES TWO OF THE FIVE." },
	{ "PLAY AS", CODE_ITEMS(PLAY_AS), { 847, 392 }, "HIDDEN FIGHTERS. TAKES THREE OF THE FIVE." },
};
#undef CODE_ITEMS

// the codes for these picks, as typed: what each one needs comes first
inline std::vector<int> typed(const std::vector<int> &picks)
{
	std::vector<int> out;
	for (auto &g : GROUPS)
		for (int i = 0; i < g.count; i++)
			if (std::find(picks.begin(), picks.end(), g.items[i].code) != picks.end())
			{
				for (int b : g.before)
					if (b)
						out.push_back(b);
				if (g.items[i].code == 324)
					out.push_back(244);
				out.push_back(g.items[i].code);
				break;              // one of a group
			}
	return out;
}

// which of a group is picked, -1 for none
inline int picked(const code_group &g, const std::vector<int> &picks)
{
	for (int i = 0; i < g.count; i++)
		if (std::find(picks.begin(), picks.end(), g.items[i].code) != picks.end())
			return i;
	return -1;
}

// the next choice up or down that still fits in the five; false: none does
inline bool change(const code_group &g, std::vector<int> &picks, int d)
{
	const int n = g.count + 1, at = picked(g, picks) + 1;
	std::vector<int> rest;
	for (int c : picks)
		if (std::none_of(g.items, g.items + g.count, [c](const code_item &i) { return i.code == c; }))
			rest.push_back(c);
	for (int step = 1; step < n; step++)
	{
		int to = ((at + (d < 0 ? -step : step)) % n + n) % n;
		auto next = rest;
		if (to)
			next.push_back(g.items[to - 1].code);
		if (int(typed(next).size()) <= MOST)
		{
			picks = next;
			return true;
		}
	}
	return false;
}

// "529 900" from the settings file; anything unknown or too much is left out
inline std::vector<int> read(const std::string &s)
{
	std::vector<int> picks;
	for (size_t at = 0; at < s.size();)
	{
		size_t end = std::min(s.find(' ', at), s.size());
		const int code = atoi(s.substr(at, end - at).c_str());
		at = end + 1;
		for (auto &g : GROUPS)
			if (picked(g, picks) < 0)
				for (int i = 0; i < g.count; i++)
					if (g.items[i].code == code)
					{
						picks.push_back(code);
						if (int(typed(picks).size()) > MOST)
							picks.pop_back();
					}
	}
	return picks;
}

inline std::string write(const std::vector<int> &picks)
{
	std::string s;
	for (int c : picks)
		s += (s.empty() ? "" : " ") + std::to_string(c);
	return s;
}

// What the running game's code entry is doing (board::code_entry).
struct entry
{
	bool select = false;        // the character select with its keypad is up, and nobody is chosen yet
	bool ready = false;         // and it is reading keys
	int left = 0;               // entries left
	int digit = 0;              // the newest digit it has
};

// Types the picks once for each character select. Call once per game frame.
class typist
{
public:
	// the key to hold for the next frame: 0-9, 10 for *, 11 for #, or -1.
	// other: the player is on the keypad, so it is theirs until the next select
	int frame(const entry &e, const std::vector<int> &picks, bool other)
	{
		if (!e.select)
		{
			// the fifth # closes the game's code entry at once
			if (m_on && !m_done && m_step != WAIT && m_at + 1 == int(m_keys.size()))
			{
				typed_all++;
				m_done = true;
			}
			// between two entries the game takes its keypad down for a moment
			if (++m_away > 60)
				m_on = false, m_done = false;
			m_settle = 0;
			return -1;
		}
		m_away = 0;
		if (m_done)
			return -1;
		if (!m_on)
		{
			if (picks.empty() || e.left != MOST)
				return -1;
			if (++m_settle < 20)        // the screen has just come up
				return -1;
			m_keys.clear();
			for (int c : typed(picks))
				for (int k : { c / 100, c / 10 % 10, c % 10, 11 })
					m_keys.push_back(k);
			m_on = true;
			m_at = 0;
			m_tries = 0;
			next_key();
		}
		if (other)
			return stop();
		const int key = m_keys[m_at];
		switch (m_step)
		{
		case WAIT:                      // for the game to read keys again
			if (!e.ready)
				return ++m_frames > 120 ? stop() : -1;
			m_step = PRESS;
			m_frames = 0;
			m_left = e.left;
			[[fallthrough]];
		case PRESS:
			if (m_frames++ < HOLD)
				return key;
			m_step = LET_GO;
			m_frames = 0;
			[[fallthrough]];
		case LET_GO:                    // the game wants two readings without the key first
			if (++m_frames < HOLD + 1)
				return -1;
			if (key == 11 ? e.left < m_left : e.digit == key)
			{
				if (++m_at == int(m_keys.size()))
				{
					typed_all++;
					m_done = true;
					return -1;
				}
				m_tries = 0;
				next_key();
				return -1;
			}
			if (m_frames < 30)
				return -1;
			// a digit that didn't get there can be typed again; a # might have
			if (key == 11 || ++m_tries > 2)
				return stop();
			next_key();
		}
		return -1;
	}
	int typed_all = 0, gave_up = 0;     // selects

private:
	enum step { WAIT, PRESS, LET_GO };
	static constexpr int HOLD = 3;      // frames; the game reads the keypad once in one
	void next_key() { m_step = WAIT; m_frames = 0; }
	int stop() { gave_up++; m_done = true; return -1; }
	std::vector<int> m_keys;
	step m_step = WAIT;
	bool m_on = false, m_done = false;
	int m_at = 0, m_frames = 0, m_tries = 0, m_left = 0, m_away = 0, m_settle = 0;
};

}
