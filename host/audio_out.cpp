#include "audio_out.h"

#include <algorithm>
#include <cmath>

static constexpr double TARGET = 0.070;     // seconds of delay to hold

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

struct audio_out::block
{
	WAVEHDR h{};
	std::vector<int16_t> s;
};

bool audio_out::open(int rate, float volume)
{
	WAVEFORMATEX f{};
	f.wFormatTag = WAVE_FORMAT_PCM;
	f.nChannels = 2;
	f.nSamplesPerSec = rate;
	f.wBitsPerSample = 16;
	f.nBlockAlign = 4;
	f.nAvgBytesPerSec = rate * 4;
	HWAVEOUT d;
	if (waveOutOpen(&d, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
		return false;
	m_dev = d;
	m_rate = rate;
	m_volume = volume;
	return true;
}

void audio_out::close()
{
	if (!m_dev)
		return;
	waveOutReset(HWAVEOUT(m_dev));
	collect();
	waveOutClose(HWAVEOUT(m_dev));
	m_dev = nullptr;
	m_rate = 0;
}

void audio_out::collect()
{
	for (auto i = m_blocks.begin(); i != m_blocks.end();)
		if ((*i)->h.dwFlags & WHDR_DONE)
		{
			waveOutUnprepareHeader(HWAVEOUT(m_dev), &(*i)->h, sizeof(WAVEHDR));
			m_waiting -= (*i)->s.size() / 2;
			delete *i;
			i = m_blocks.erase(i);
		}
		else
			++i;
}

double audio_out::queued() const { return m_rate ? double(m_waiting) / m_rate : 0; }

void audio_out::send(std::vector<int16_t> &&s)
{
	if (s.empty())
		return;
	block *b = new block;
	b->s = std::move(s);
	b->h.lpData = LPSTR(b->s.data());
	b->h.dwBufferLength = DWORD(b->s.size() * 2);
	if (waveOutPrepareHeader(HWAVEOUT(m_dev), &b->h, sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
	{
		delete b;
		return;
	}
	if (waveOutWrite(HWAVEOUT(m_dev), &b->h, sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
	{
		waveOutUnprepareHeader(HWAVEOUT(m_dev), &b->h, sizeof(WAVEHDR));
		delete b;
		return;
	}
	m_waiting += b->s.size() / 2;
	m_blocks.push_back(b);
}

#elif defined(HOST_SDL)

#include <SDL.h>

struct audio_out::block { };

bool audio_out::open(int rate, float volume)
{
	SDL_AudioSpec want = {}, have;
	want.freq = rate;
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = 512;
	SDL_AudioDeviceID d = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);     // 0: SDL converts if it must
	if (!d)
		return false;
	m_id = d;
	m_rate = rate;
	m_volume = volume;
	SDL_PauseAudioDevice(d, 0);
	return true;
}

void audio_out::close()
{
	if (m_id)
		SDL_CloseAudioDevice(m_id);
	m_id = 0;
	m_rate = 0;
}

void audio_out::collect() { m_waiting = SDL_GetQueuedAudioSize(m_id) / 4; }
double audio_out::queued() const { return m_rate ? double(m_waiting) / m_rate : 0; }

void audio_out::send(std::vector<int16_t> &&s)
{
	if (!s.empty() && SDL_QueueAudio(m_id, s.data(), uint32_t(s.size() * 2)) == 0)
		m_waiting += s.size() / 2;
}

#else       // no sound device: the game runs silent; --wav still records

struct audio_out::block { };
bool audio_out::open(int, float) { return false; }
void audio_out::close() { }
double audio_out::queued() const { return 0; }
void audio_out::send(std::vector<int16_t> &&) { }
void audio_out::collect() { }

#endif

void audio_out::push(const std::vector<int16_t> &in)
{
	if (!m_rate || in.empty())
		return;
	collect();
	if (++pushes > 60)
	{
		double q = queued();
		delay_min = std::min(delay_min, q);
		delay_max = std::max(delay_max, q);
		delay_sum += q;
		delay_n++;
	}
	if (queued() <= 0)
	{
		// (re)start with a short silence so the next blocks arrive in time
		if (pushes > 1)
			gaps++;
		send(std::vector<int16_t>(size_t(TARGET * m_rate) * 2, 0));
	}
	if (queued() > 0.25)
	{
		dropped++;
		return;
	}
	double step = 1.0 + std::clamp((queued() - TARGET) * 0.1, -0.005, 0.005);
	std::vector<int16_t> out;
	size_t n = in.size() / 2;
	out.reserve(in.size() + 16);
	// m_pos counts from the last sample of the previous block
	for (; m_pos < double(n); m_pos += step)
	{
		size_t i = size_t(m_pos);
		float t = float(m_pos - i);
		for (int c = 0; c < 2; c++)
		{
			float a = i ? in[(i - 1) * 2 + c] : m_last[c], b = in[i * 2 + c];
			out.push_back(int16_t(std::lround((a + (b - a) * t) * m_volume)));
		}
	}
	m_pos -= double(n);
	m_last[0] = in[(n - 1) * 2];
	m_last[1] = in[(n - 1) * 2 + 1];
	send(std::move(out));
}
