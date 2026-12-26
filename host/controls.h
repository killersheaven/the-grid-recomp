// Cabinet controls from a keyboard, a mouse and an XInput gamepad.
//
// This only fills in the board's input registers (struct inputs); the game's
// own input code is unchanged. No Windows calls here, so it can be tested and
// scripted without a window. Defaults follow PLAN.md section 6.

#pragma once

#include "touch.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct inputs;

// XInput's button bits; LT and RT are ours (XInput leaves those two free), set from the analog triggers
enum : uint16_t { PAD_UP = 1, PAD_DOWN = 2, PAD_LEFT = 4, PAD_RIGHT = 8, PAD_START = 0x10, PAD_BACK = 0x20,
	PAD_LS = 0x40, PAD_RS = 0x80, PAD_LB = 0x100, PAD_RB = 0x200, PAD_LT = 0x400, PAD_RT = 0x800, PAD_A = 0x1000, PAD_B = 0x2000,
	PAD_X = 0x4000, PAD_Y = 0x8000 };

struct pad_state
{
	bool connected = false;
	uint16_t buttons = 0;
	float lx = 0, ly = 0, rx = 0, ry = 0;   // -1..1, up and right positive
	float lt = 0, rt = 0;                   // 0..1
};

class controls
{
public:
	enum action { NONE, UP, DOWN, LEFT, RIGHT, HALF, TRIGGER, THUMB, SUPERMOVE, START, COIN,
		K0, K1, K2, K3, K4, K5, K6, K7, K8, K9, KSTAR, KHASH, TEST, SERVICE, VOLUP, VOLDOWN, COUNT };

	controls();
	static action find(const std::string &name);
	bool load(const std::string &path, std::string &err);           // name = value lines
	bool load_script(const std::string &path, std::string &err);    // see controls.cpp

	// front end events; keys are Windows virtual key codes (1, 2, 4 = mouse buttons)
	static constexpr int TAP = 255;         // a tap or first click on the window: skips the splash, nothing else
	void key(int vk, bool down);
	void mouse(int dx, int dy) { m_mx += dx; m_my += dy; }
	void press_for(action a, int frames) { m_pulse[a] = frames; }   // a timed press, from the next frame on
	void release_all() { m_keys.fill(false); m_mx = m_my = 0; fingers.release(); }
	pad_state pad;
	touch fingers;                          // the on-screen controls (touch.h)
	void finger(int64_t id, touch::phase p, float x, float y, float wide);

	void frame(inputs &in);     // once per game frame

	// The options menu (menu.h). Esc, F1 or Start + Back ask for it, F11 for full screen.
	// While it is open (grab) key presses go to `presses` instead of the game.
	bool menu_wanted = false, fullscreen_wanted = false, grab = false;
	std::vector<int> presses;
	// The mouse or a finger on the menu: 0..1 across and down the picture. Mouse buttons
	// come as presses too, so they can be bound.
	struct { float x = -1, y = -1; bool moved = false, click = false; int wheel = 0; } pointer;
	void point(float x, float y, bool click);
	bool capture_wanted = false;            // the front end takes the mouse for aiming, as a click does
	uint16_t pad_down() const;              // buttons and triggers held now
	void swallow_held() { m_swallow = pad_down(); }     // the game doesn't see these until let go
	void stick_step(int &x, int &y);        // the 49-way position the left stick gives now, -3..3

	// bindings
	bool set(const std::string &name, const std::string &value);    // one settings line
	std::string save() const;               // the same lines, all of them
	void reset_settings();
	std::string bound(action a, bool gamepad) const;    // "w, up", or empty
	void bind(action a, bool gamepad, int code);        // the only one for a; code < 0: none
	static const char *name(action a);
	static uint16_t keypad_bit(int key);                // 0-9, 10 for *, 11 for #

	// the keypad overlay: opened by holding Back
	bool overlay = false;
	int cursor = 4;             // 0-11: 1 2 3 / 4 5 6 / 7 8 9 / * 0 #
	static const char *overlay_label(int i);

	// settings
	// arcade_stick: the left stick's travel cut into seven equal parts per axis, like the
	// cabinet's 49-way stick. Off: dead zone, curve and sensitivity first, then the seven steps.
	bool arcade_stick = true;
	float stick_deadzone = 0.18f, stick_curve = 1.0f, stick_gain = 1.0f;
	// The right stick stands in for the trackball. pad_aim: counts a frame at full tilt. One
	// count turns the view 0.86 degrees (ZEUS2.md 50), so 4.5 is about 220 degrees a second.
	float aim_deadzone = 0.18f, pad_aim = 4.5f, aim_curve = 1.8f, mouse_aim = 0.35f;
	bool invert_y = false;

private:
	struct step { int frame, frames; char kind; int act; float x, y; };
	int band(float v, int &last) const;
	void move(float &x, float &y);
	std::array<bool, 256> m_keys{};
	std::map<int, action> m_key_map;
	std::map<uint16_t, action> m_pad_map;
	std::vector<step> m_script;
	std::array<int, COUNT> m_pulse{};       // frames left of a timed press
	uint16_t m_last_buttons = 0;
	int m_back_frames = 0;
	uint16_t m_swallow = 0;
	int m_step_x = 0, m_step_y = 0;
	int m_band_x = 0, m_band_y = 0;
	int m_touch_x = 0, m_touch_y = 0;
	float m_mx = 0, m_my = 0, m_fx = 0, m_fy = 0;
	int m_frame = 0;
};
