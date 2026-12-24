// Live sound: waveOut on Windows, SDL2 elsewhere. Queues short blocks and nudges the
// playback rate by up to 0.5% to hold a steady delay, so the sound card's
// clock and the game's don't drift apart.

#pragma once

#include <cstdint>
#include <vector>

class audio_out
{
public:
	~audio_out() { close(); }
	bool open(int rate, float volume);      // volume 0 plays silence
	void set_volume(float v) { m_volume = v; }
	void close();
	void push(const std::vector<int16_t> &stereo);
	double queued() const;                  // seconds waiting to be played
	int gaps = 0, dropped = 0;              // gaps: restarts after the queue ran dry
	// the delay seen at each push after the first second: least, sum, most, count
	double delay_min = 1e9, delay_sum = 0, delay_max = 0;
	int delay_n = 0, pushes = 0;

private:
	struct block;
	void send(std::vector<int16_t> &&s);
	void collect();
	void *m_dev = nullptr;      // waveOut
	uint32_t m_id = 0;          // SDL
	int m_rate = 0;
	float m_volume = 1;
	double m_pos = 0;
	int16_t m_last[2] = {};
	std::vector<block *> m_blocks;
	size_t m_waiting = 0;
};
