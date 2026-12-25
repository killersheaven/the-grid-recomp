// Plays a tone through host/audio_out.cpp while the game runs at a given share of
// real speed, against a stand-in sound device that takes 512 samples at a time.
// Needs no SDL, game files or sound card. From the repo root (SOUND_SIM picks
// the SDL half of audio_out.cpp on Windows too):
//   g++ -std=c++20 -O2 -DHOST_SDL -DSOUND_SIM -Itools/bench/sound_sim -Ihost tools/bench/sound_sim/sim.cpp host/audio_out.cpp -o build/sound_sim
// Fails if the sound breaks up at 80% speed or above.
#include "SDL.h"
#include "audio_out.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
int main(){ int bad=0; for(double speed:{1.0,0.98,0.95,0.9,0.85,0.8,0.7}) for(int jitter:{0,40}){
 audio_out a; fake_q.clear();fake_played.clear();fake_empty=0; a.open(31250,1); srand(1);
 double t=0,dev=0,ph=0; int big=0;
 for(int f=0;f<57*60;f++){ t+=1/57.135/speed; double now=t+(jitter&&f%97==0?jitter/1000.:0)+(rand()%4)/1000.;
  while(dev<now){fake_play(512);dev+=512/31250.;}
  std::vector<int16_t> s; for(int i=0;i<547;i++){ph+=2*3.14159265*440/31250;int16_t v=int16_t(8000*sin(ph));s.push_back(v);s.push_back(v);} a.push(s);}
 for(size_t i=2;i<fake_played.size();i+=2) big+=abs(fake_played[i]-fake_played[i-2])>1500;
 size_t zero=0; for(size_t i=0;i<fake_played.size();i+=2) zero+=fake_played[i]==0&&(i<2||fake_played[i-2]==0);
 printf("speed %3.0f%% hitch %2d ms: gaps %4d, clicks %4d, silent %5.2f s of %.0f\n",speed*100,jitter,a.gaps,big,zero/31250.,fake_played.size()/62500.);
  if(speed>=0.8&&(a.gaps||big)) bad=1;
 } return bad; }
