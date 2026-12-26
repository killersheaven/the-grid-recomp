// The window, its input and the pictures put up in it: everything main.cpp needs
// from the system. frontend_win32.cpp is Windows, frontend_sdl.cpp the rest.
//
// All calls come from the thread that runs the game. The system file has main()
// and starts host_main(), which does everything else.

#pragma once

#include "controls.h"
#include "mame_video_shim.h"
#include "zeus2_video.h"

#include <chrono>
#include <functional>

int host_main(int argc, char **argv);

namespace frontend {

using clock = std::chrono::steady_clock;

void prepare();         // before the first frame, with or without a window
// video: the chip that draws the in-between pictures, or null if post() is never used
bool open(controls &ctl, zeus2_video *video, const char *title, bool background);
void set_video(zeus2_video *video);     // the chip was replaced; returns when the old one can go
// how the picture sits in the window: the cabinet's 4:3 monitor, all of the window, or
// square pixels (512:400); bars fill the rest
enum aspect { ASPECT_43, ASPECT_STRETCH, ASPECT_SQUARE };
void set_view(aspect a, bool fullscreen);
extern const bool has_touch;            // more than one finger at a time
extern const bool has_window;           // false: always full screen (Android)
void read_pad(pad_state &p);
void show(const bitmap_rgb32 &pic);     // put this picture up now
// with in-between pictures: pic goes up at when plus half, the in-between one at
// when. pic is taken (swapped for a spare).
void post(bitmap_rgb32 &pic, zeus2_video::tween_ticket ticket, clock::time_point when, clock::duration half);
// a picture still being drawn (zeus2_video::picture_later): goes up once it is done, and
// with timed not before when. pic is taken (swapped for a spare).
void post_later(bitmap_rgb32 &pic, uint64_t drawn, clock::time_point when, bool timed);
void settle();          // returns when every picture posted has gone up
void last_shown(bitmap_rgb32 &pic);     // a copy of the picture that is up
// the screen's own clock: when a refresh started, and seconds from one to the next.
// false: not known here
bool refresh(clock::time_point &at, double &period);
bool pump();            // hand waiting input to the controls; false: the window was closed
void sleep_until(clock::time_point when);
void clear_counts();
// called on the game thread when the settings should be saved now (Android:
// going to the background, where the app may be closed without warning)
void set_saver(std::function<void()> save);
void close();           // prints how many pictures were shown

}
