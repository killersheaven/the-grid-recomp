// Shows the pictures on its own thread, so an in-between picture can go up half
// a frame before the newer one while the game works on its next frame.

#pragma once

#include "frontend.h"
#include "title_text.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <thread>

struct presenter
{
	using clock = frontend::clock;
	std::function<void(bitmap_rgb32 &)> show;   // may swap the picture for a spare
	double show_ms = 0, show_most = 0;          // what putting a picture up takes
	int show_n = 0;
	zeus2_video *video = nullptr;
	std::atomic<int> shown{ 0 }, tweens{ 0 }, late{ 0 };

	void start() { m_thread = std::thread([this] { run(); }); }
	void stop()
	{
		{
			std::lock_guard<std::mutex> lock(m_mx);
			m_quit = true;
		}
		m_cv.notify_all();
		if (!m_thread.joinable())
			return;
		m_thread.join();
		fprintf(stderr, "pictures shown %d, in-between %d, too late %d\n", shown.load(), tweens.load(), late.load());
		if (show_n)
			fprintf(stderr, "putting up a picture: %.1f ms on average, %.1f at most\n", show_ms / show_n, show_most);
	}
	// the chip was replaced (another scale): waits for a copy from the old one to end
	void set_video(zeus2_video *v)
	{
		std::lock_guard<std::mutex> lock(m_mx);
		std::lock_guard<std::mutex> copying(m_copy);
		video = v;
		m_ticket.ok = false;        // its in-between picture was the old chip's
	}
	void post(bitmap_rgb32 &pic, zeus2_video::tween_ticket ticket, clock::time_point when, clock::duration half)
	{
		std::lock_guard<std::mutex> lock(m_mx);
		std::swap(m_next, pic);
		m_ticket = ticket;
		m_drawn = 0;
		m_timed = true;
		m_at = when;
		m_half = half;
		m_has = true;
		m_cv.notify_all();
	}
	void post_later(bitmap_rgb32 &pic, uint64_t drawn, clock::time_point when, bool timed)
	{
		std::lock_guard<std::mutex> lock(m_mx);
		std::swap(m_next, pic);
		m_ticket = {};
		m_drawn = drawn;
		m_timed = timed;
		m_at = when;
		m_half = {};
		m_has = true;
		m_cv.notify_all();
	}
	void settle()
	{
		std::unique_lock<std::mutex> lock(m_mx);
		if (m_thread.joinable())
			m_cv.wait(lock, [this] { return (!m_has && !m_working) || m_quit; });
	}

private:
	std::thread m_thread;
	std::mutex m_mx, m_copy;    // m_copy: held while the chip is being read; taken inside m_mx
	std::condition_variable m_cv;
	bool m_has = false, m_quit = false, m_working = false, m_timed = true;
	uint64_t m_drawn = 0;       // the picture's number while it may still be being drawn
	bitmap_rgb32 m_next, m_pic, m_mid, m_title;
	zeus2_video::tween_ticket m_ticket;
	clock::time_point m_at;
	clock::duration m_half{};

	void put(bitmap_rgb32 &b)
	{
		auto t = clock::now();
		show(b);
		double ms = std::chrono::duration<double, std::milli>(clock::now() - t).count();
		show_ms += ms;
		show_most = std::max(show_most, ms);
		show_n++;
	}
	void run()
	{
		for (;;)
		{
			zeus2_video::tween_ticket t;
			clock::time_point at;
			clock::duration half;
			uint64_t drawn;
			bool timed;
			std::unique_lock<std::mutex> copying(m_copy, std::defer_lock);
			{
				std::unique_lock<std::mutex> lock(m_mx);
				m_working = false;
				m_cv.notify_all();
				m_cv.wait(lock, [this] { return m_has || m_quit; });
				if (m_quit)
					return;
				std::swap(m_pic, m_next);
				t = m_ticket;
				at = m_at;
				half = m_half;
				drawn = m_drawn;
				timed = m_timed;
				m_has = false;
				m_working = true;
				copying.lock();
			}
			if (drawn && video)
				video->wait_drawn(drawn);
			if (t.ok && video)
			{
				if (m_mid.w != m_pic.w || m_mid.h != m_pic.h)
					m_mid.resize(m_pic.w, m_pic.h);
				video->copy_tween(t, m_mid.data.data());
				copying.unlock();
				if (clock::now() > at + half / 2)
					late++;         // the newer picture is nearly due: skip it
				else
				{
					frontend::sleep_until(at);
					put(m_mid);
					tweens++;
				}
			}
			if (copying)
				copying.unlock();
			at += half;     // always half a frame behind, so pausing in-betweens doesn't jolt
			if (drawn && title_text(m_pic, m_title))
				std::swap(m_pic, m_title);
			if (timed)
				frontend::sleep_until(at);
			put(m_pic);
			shown++;
		}
	}
};
