#include "audio_out.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#ifdef __ANDROID__
static constexpr double TARGET = 0.090;     // seconds of delay to hold
#else
static constexpr double TARGET = 0.070;
#endif
static constexpr double HOLD_MORE = 0.030, HOLD_MOST = 0.180;   // more of it after each break in the sound, for this session

static int64_t clock_now()
{
#ifdef SOUND_SIM
	extern int64_t fake_now;        // nanoseconds
	return fake_now;
#else
	return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

#if defined(_WIN32) && !defined(SOUND_SIM)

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
	m_device = "waveOut " + std::to_string(rate) + " Hz";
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
		errors++;
		delete b;
		return;
	}
	if (waveOutWrite(HWAVEOUT(m_dev), &b->h, sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
	{
		errors++;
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
	const char *driver = SDL_GetCurrentAudioDriver();
	m_device = std::string(driver ? driver : "?") + ", asked for " + std::to_string(rate) + " Hz, got " + std::to_string(have.freq)
		+ " Hz, " + std::to_string(have.channels) + " channels, format " + std::to_string(have.format) + ", " + std::to_string(have.samples) + " samples a block";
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
	if (s.empty())
		return;
	if (SDL_QueueAudio(m_id, s.data(), uint32_t(s.size() * 2)) == 0)
		m_waiting += s.size() / 2;
	else
		errors++;
}

#else       // no sound device: the game runs silent; --wav still records

struct audio_out::block { };
bool audio_out::open(int, float) { return false; }
void audio_out::close() { }
double audio_out::queued() const { return 0; }
void audio_out::send(std::vector<int16_t> &&) { }
void audio_out::collect() { }

#endif

static constexpr size_t FADE = 64;          // samples, 2 ms

// Volumes over 100: loud peaks are rounded off instead of cut. Under 80% of full
// scale nothing changes.
static float round_off(float v)
{
	constexpr float KNEE = 0.8f * 32767, ROOM = 0.2f * 32767;
	const float a = std::abs(v);
	return a <= KNEE ? v : std::copysign(KNEE + ROOM * std::tanh((a - KNEE) / ROOM), v);
}

static float level_of(float v, float volume) { return volume > 1 ? round_off(v * volume) : v * volume; }

void audio_out::push(const std::vector<int16_t> &in)
{
	if (!m_rate || in.empty())
		return;
	collect();
	const double q = queued();
	if (!m_stat.from)
		m_stat.from = std::chrono::steady_clock::now().time_since_epoch().count();
	m_stat.blocks++;
	m_stat.in += double(in.size() / 2) / m_speed;
	m_stat.least = std::min(m_stat.least, q);
	m_stat.most = std::max(m_stat.most, q);
	m_stat.delay += q;
	if (++pushes > 60)
	{
		delay_min = std::min(delay_min, q);
		delay_max = std::max(delay_max, q);
		delay_sum += q;
		delay_n++;
	}
	const int64_t now = clock_now();
	const bool restart = q <= 0, stood_still = m_paused || now - m_last_push > 250000000;
	m_hold = std::max(m_hold, TARGET);
	m_last_push = now;
	m_paused = false;
	if (restart)
	{
		// (re)start with a short silence so the next blocks arrive in time,
		// faded from the last sound played so it doesn't click
		if (pushes > 1 && !stood_still)
		{
			gaps++;
			m_hold = std::min(m_hold + HOLD_MORE, HOLD_MOST);
		}
		std::vector<int16_t> quiet(size_t(m_hold * m_rate) * 2, 0);
		for (size_t i = 0; i < FADE; i++)
			for (int c = 0; c < 2; c++)
				quiet[i * 2 + c] = int16_t(level_of(m_last[c], m_volume) * (1 - float(i + 1) / FADE));
		send(std::move(quiet));
	}
	if (queued() > 0.25 + (m_hold - TARGET))
	{
		dropped++;
		return;
	}
	// well under the delay to hold, the game isn't keeping up: ease the rate
	// down until the queue fills again, and back up once it has
	const double low = (m_hold * 0.8 - q) / m_hold;
	m_slow = std::clamp(m_slow + low * (low > 0 ? 0.02 : 0.01), 0.0, 0.3);
	const double slow = std::clamp(m_slow + std::max(0.0, low) * 0.45, 0.0, 0.35);
	m_stat.slow += slow;
	double step = (1.0 + std::clamp((queued() - m_hold) * 0.1, -0.005, 0.005)) * (1.0 - slow) * m_speed;
	size_t made = 0;
	std::vector<int16_t> out;
	size_t n = in.size() / 2;
	out.reserve(size_t(in.size() / step) + 16);
	// m_pos counts from the last sample of the previous block
	for (; m_pos < double(n); m_pos += step)
	{
		size_t i = size_t(m_pos);
		float t = float(m_pos - i), level = restart && made < FADE ? m_volume * float(made + 1) / FADE : m_volume;
		made++;
		for (int c = 0; c < 2; c++)
		{
			float a = i ? in[(i - 1) * 2 + c] : m_last[c], b = in[i * 2 + c];
			int16_t v = int16_t(std::lround(level_of(a + (b - a) * t, level)));
			m_stat.peak = std::max(m_stat.peak, std::abs(int(v)));
			m_stat.square += double(v) * v;
			out.push_back(v);
		}
	}
	m_pos -= double(n);
	m_last[0] = in[(n - 1) * 2];
	m_last[1] = in[(n - 1) * 2 + 1];
	send(std::move(out));
}

std::string audio_out::report()
{
	auto now = std::chrono::steady_clock::now().time_since_epoch().count();
	auto &t = m_stat;
	std::string line;
	if (t.blocks && t.from && now > t.from)
	{
		double wall = std::chrono::duration<double>(std::chrono::steady_clock::duration(now - t.from)).count();
		char text[320];
		snprintf(text, sizeof text, "sound: game made %.1f%% of real time, waiting ms least %.0f average %.0f most %.0f of %.0f, gaps %d, dropped %d, refused %d, slowed %.1f%%, peak %d, level %.0f, volume %.0f%%",
			t.in / m_rate / wall * 100, t.least * 1000, t.delay / t.blocks * 1000, t.most * 1000, m_hold * 1000, gaps - t.gaps, dropped - t.dropped, errors - t.errors,
			t.slow / t.blocks * 100, t.peak, std::sqrt(t.square / std::max(1.0, t.in * 2)), m_volume * 100);
		line = text;
	}
	t = {};
	t.from = now;
	t.gaps = gaps;
	t.dropped = dropped;
	t.errors = errors;
	return line;
}
