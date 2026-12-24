// On-screen controls for a touch screen: a move stick that starts where the thumb lands
// (left), dragging to aim like the trackball (right, also from a held button), fire, jump,
// supermove, start, coin, the cabinet's keypad and the options menu.
//
// Every control can be moved and resized by the player (edit()). The places count from the nearer
// side of the screen, so a layout made on one screen fits another.
//
// Where things are and what the fingers do; controls.cpp turns it into cabinet inputs and
// frontend_sdl.cpp puts the sprites up. No system calls, so it can be tested without a screen.
// Lengths are in window heights: y runs 0..1, x 0..wide.

#pragma once

#include <cstdint>
#include <vector>

class touch
{
public:
	enum part { MENU, COIN, KEYS, START, FIRE, JUMP, SUPERMOVE, KEY, WELL = KEY + 12, KNOB,     // KEY + i: keypad overlay order
		SMALLER, BIGGER, FAINTER, CLEARER, RESET, DONE, HINT, PARTS };                              // the editor's own
	enum { AUTO, ON, OFF };             // auto: hidden while a gamepad is in use, until the screen is touched
	enum phase { DOWN, MOVE, UP };

	int mode = AUTO;
	struct spot { float x, y, size; };  // the middle (x below 0: from the right side), 1 = the size we picked
	enum { MOVABLE = KEY + 1 };         // MENU to SUPERMOVE, then the stick
	struct layout
	{
		spot at[MOVABLE] = { { 0.115f, 0.085f, 1 }, { 0.315f, 0.085f, 1 }, { -0.315f, 0.085f, 1 }, { -0.115f, 0.085f, 1 },
			{ -0.17f, 0.72f, 1 }, { -0.345f, 0.885f, 1 }, { -0.12f, 0.475f, 1 }, { 0.22f, 0.72f, 1 } };
		float opacity = 0.8f;
		bool set(int i, spot s);        // false: not numbers that make sense
	} plan;
	static const char *const NAMES[MOVABLE];    // as in the settings file

	void edit(bool on);                 // the layout editor: fingers move controls and press nothing
	bool editing() const { return m_editing; }

	float speed = 150;                  // trackball counts for a drag as long as the window is high

	void finger(int64_t id, phase p, float x, float y, float wide, bool keypad);
	void release();                     // lets go of everything
	void pad(bool connected, bool used);
	bool visible() const { return mode == ON || (mode == AUTO && (m_shown || !m_pad)); }

	bool held(int part) const;
	uint32_t take_taps();               // parts pressed since the last call, one bit each
	bool stick(float &x, float &y) const;   // -1..1, right and down positive; false: no thumb on it
	void take_drag(float &x, float &y);     // in window heights, right and down positive

	// what to draw
	struct view { bool visible = false, keypad = false, stick = false; uint32_t held = 0; float x = 0, y = 0, dx = 0, dy = 0;
		layout plan; bool editing = false; int chosen = FIRE; };
	view look(bool keypad) const;
	struct place { float x, y, w, h; };     // the middle, and half the width and height
	static bool where(int part, const view &v, float wide, place &p);   // false: not up now
	struct sprite { int w = 0, h = 0; std::vector<uint32_t> px; };      // ARGB, just as large as it is shown
	static bool lit(int part, const view &v);
	static sprite draw(int part, bool lit, const place &at, float high);    // high: the window, in pixels

private:
	struct contact { int64_t id; int on; float x, y, x0, y0; };     // on: a part, WELL, AIM or NOTHING
	enum { AIM = PARTS, NOTHING };
	void edit_finger(int64_t id, phase p, float x, float y, float wide);
	std::vector<contact> m_fingers;
	bool m_editing = false;
	int m_chosen = FIRE;
	uint32_t m_taps = 0;
	float m_dx = 0, m_dy = 0;
	bool m_shown = false, m_pad = true;
};
