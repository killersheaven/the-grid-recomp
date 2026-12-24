// The title screen's copyright notice is part of a finished 512x400 picture in the ROMs, so it
// can't get sharper with a higher --scale. When that picture is up, this gives a finer copy of
// it to show, with the same notice drawn again and our credit line over it. The game and the
// chip never see it, and recordings and --snap pictures keep the original.

#pragma once

#include "mame_video_shim.h"

// false: this isn't the title screen, show the picture as it is
bool title_text(const bitmap_rgb32 &in, bitmap_rgb32 &out);
