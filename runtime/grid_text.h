// The Grid's in-game lettering drawn again, sharp, at the scale of the picture.
//
// The game draws its text letter by letter from small pictures in the video chip's memory.
// A letter is known by a hash of its picture (grid_text_table.h: hashes, no game data) and
// drawn from our own strokes instead, in the same box, with the colours the game's palette
// gives the original at that moment, so fades and colour changes stay the game's own.
// Some words are part of a larger picture (HEALTH on its plate): there only the letters
// are replaced, and what was behind them is filled in from around them.
#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

struct grid_art
{
	int w, h, n;                    // size in the game's texels, and our pixels to a texel
	std::vector<uint32_t> px;       // alpha << 24 | rgb, w * n across
};

class grid_text
{
public:
	// a picture as the game keeps it
	struct source
	{
		const uint8_t *wave;    // the chip's memory
		uint32_t mask;          // its size - 1
		uint32_t base;          // where the picture starts, in bytes
		int texwidth;           // texels to a row (4 bits: halved, as the chip counts them)
		bool bits4;             // 4-bit colours, else 8-bit colour and 8-bit alpha
		int w, h;
		uint32_t transparent;
		bool bits8 = false;     // 8-bit colours without alpha
	};
	// our picture for it, or nothing if it isn't one of the letters
	std::shared_ptr<const grid_art> find(const source &from, const uint32_t *pal, int n);

	void next_frame() { m_drawn = false; }

private:
	bool m_drawn = false;           // a picture with words was drawn in this frame
	// a picture with words on it: the words drawn again on the game's own picture
	std::shared_ptr<const grid_art> find_plate(const source &from, const uint32_t *pal, int n);
	void keep(uint64_t key, std::shared_ptr<const grid_art> art);
	struct shape;
	struct coloured { std::shared_ptr<const grid_art> art; uint32_t used; };
	std::unordered_map<uint64_t, std::shared_ptr<const shape>> m_shapes;
	std::unordered_map<uint64_t, coloured> m_art;
	uint32_t m_clock = 0;
};
