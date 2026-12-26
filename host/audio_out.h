// Live sound: waveOut on Windows, SDL2 elsewhere. Queues short blocks and nudges the
// playback rate by up to 0.5% to hold a steady delay, so the sound card's
// clock and the game's don't drift apart. When the game itself runs slow, the
// sound slows with it (up to 35%) instead of breaking up; after a break it holds a little
// more sound, so the next slow moment is less likely to cause one.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

class audio_out
{
public:
	~audio_out() { close(); }
	bool open(int rate, float volume);      // volume 0 plays silence
	void set_volume(float v) { m_volume = v; }
	void close();
	void set_speed(double v) { m_speed = v; }   // 1.05: the game runs 5% fast, so the sound plays that much faster
	void push(const std::vector<int16_t> &stereo);
	void pause() { m_paused = true; }       // the game stands still: the break this makes isn't one
	double queued() const;                  // seconds waiting to be played
	int gaps = 0, dropped = 0;              // gaps: restarts after the queue ran dry
	// the delay seen at each push after the first second: least, sum, most, count
	double delay_min = 1e9, delay_sum = 0, delay_max = 0;
	int delay_n = 0, pushes = 0;
	int errors = 0;                         // blocks the sound device refused
	const std::string &device() const { return m_device; }
	std::string report();                   // levels and timing since the last call, one line


private:
	struct block;
	void send(std::vector<int16_t> &&s);
	void collect();
	void *m_dev = nullptr;      // waveOut
	uint32_t m_id = 0;          // SDL
	int m_rate = 0;
	float m_volume = 1;
	double m_pos = 0;
	double m_speed = 1;
	double m_hold = 0;          // seconds of sound to keep waiting
	bool m_paused = false;
	int64_t m_last_push = 0;
	double m_slow = 0;          // how much slower than normal it plays
	std::string m_device;
	struct
	{
		int blocks = 0, gaps = 0, dropped = 0, errors = 0, peak = 0;
		double in = 0, square = 0, least = 1e9, most = 0, delay = 0, slow = 0;
		int64_t from = 0;
	} m_stat;
	int16_t m_last[2] = {};
	std::vector<block *> m_blocks;
	size_t m_waiting = 0;
};
