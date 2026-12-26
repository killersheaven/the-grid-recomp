// Plays a tone through host/audio_out.cpp while the game runs at a given share of
// real speed, against a stand-in sound device that takes 512 samples at a time.
// Needs no SDL, game files or sound card. From the repo root (SOUND_SIM picks
// the SDL half of audio_out.cpp on Windows too):
//   g++ -std=c++20 -O2 -DHOST_SDL -DSOUND_SIM -Itools/bench/sound_sim -Ihost tools/bench/sound_sim/sim.cpp host/audio_out.cpp -o build/sound_sim
// Fails if the sound breaks up at 80% speed or above, or more than once in the bursts of the NOVA's log.
#include "SDL.h"
#include "audio_out.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
int64_t fake_now = 0;
// The NOVA's R14o log: mostly 60 frames a second, with 1 to 3 s in which frames take
// 20 ms or so. ms: a frame in those, n: how many follow each other.
static int bursts(double ms, int n, unsigned seed)
{
	audio_out a; fake_q.clear(); fake_played.clear(); fake_empty = 0; a.open(31250, 1); srand(seed);
	double now = 0, dev = 0, ph = 0; int f = 0;
	a.set_speed(60 / 57.135);
	auto run = [&](int count, double took) {
		while (count--)
		{
			now += took * (took > 0.017 ? 0.75 + (rand() % 100) / 200. : 1) + (took > 0.017 && rand() % 33 == 0 ? 0.010 : 0);
			fake_now = int64_t(now * 1e9);
			while (dev < now) { fake_play(512); dev += 512 / 31250.; }
			std::vector<int16_t> s;
			for (int i = 0; i < 547; i++) { ph += 2 * 3.14159265 * 440 / 31250; int16_t v = int16_t(8000 * sin(ph)); s.push_back(v); s.push_back(v); }
			a.push(s);
			f++;
		}
	};
	while (f < 5700)
	{
		run(150 + rand() % 250, 1 / 60.);
		run(n, ms / 1000);
	}
	printf("bursts of %3d frames at %.1f ms: gaps %d, dropped %d; %s\n", n, ms, a.gaps, a.dropped, a.report().c_str());
	return a.gaps;
}
#ifndef OLD_AUDIO
// the menu, or the app put away: a break that isn't one, and no more delay after it
static int still()
{
	audio_out a; fake_q.clear(); fake_played.clear(); a.open(31250, 1);
	std::vector<int16_t> s(547 * 2, 1000);
	auto run = [&](int n) { while (n--) { fake_now += 17500000; fake_play(547); a.push(s); } };
	run(200); fake_play(31250); a.pause(); run(200); fake_play(31250); fake_now += 1000000000; run(200);
	printf("standing still: gaps %d, waiting %.0f ms\n", a.gaps, a.queued() * 1000);
	return a.gaps || a.queued() > 0.12;
}
#endif
int main(){ int bad=0;
 for (unsigned seed : { 1, 2, 3 }) { bursts(18.5, 60, seed); int g = bursts(19.8, 95, seed); bursts(20.5, 190, seed); bad |= g > 1; }
#ifndef OLD_AUDIO
 bad |= still();
#endif
 for(double speed:{1.0,0.98,0.95,0.9,0.85,0.8,0.7}) for(int jitter:{0,40}){
 audio_out a; fake_q.clear();fake_played.clear();fake_empty=0; a.open(31250,1); srand(1);
 double t=0,dev=0,ph=0; int big=0;
 for(int f=0;f<57*60;f++){ t+=1/57.135/speed; fake_now=int64_t(t*1e9); double now=t+(jitter&&f%97==0?jitter/1000.:0)+(rand()%4)/1000.;
  while(dev<now){fake_play(512);dev+=512/31250.;}
  std::vector<int16_t> s; for(int i=0;i<547;i++){ph+=2*3.14159265*440/31250;int16_t v=int16_t(8000*sin(ph));s.push_back(v);s.push_back(v);} a.push(s);}
 for(size_t i=2;i<fake_played.size();i+=2) big+=abs(fake_played[i]-fake_played[i-2])>1500;
 size_t zero=0; for(size_t i=0;i<fake_played.size();i+=2) zero+=fake_played[i]==0&&(i<2||fake_played[i-2]==0);
 printf("speed %3.0f%% hitch %2d ms: gaps %4d, clicks %4d, silent %5.2f s of %.0f\n",speed*100,jitter,a.gaps,big,zero/31250.,fake_played.size()/62500.);
  if(speed>=0.8&&(a.gaps||big)) bad=1;
 } return bad; }
