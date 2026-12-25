// Stand-in for the few SDL sound calls host/audio_out.cpp makes (see sim.cpp).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>
#define AUDIO_S16SYS 0x8010
typedef uint32_t SDL_AudioDeviceID;
struct SDL_AudioSpec { int freq; uint16_t format; uint8_t channels; uint16_t samples; };
inline std::vector<int16_t> fake_q, fake_played; inline size_t fake_empty;
inline SDL_AudioDeviceID SDL_OpenAudioDevice(const char*,int,const SDL_AudioSpec*w,SDL_AudioSpec*h,int){*h=*w;return 2;}
inline void SDL_PauseAudioDevice(SDL_AudioDeviceID,int){} inline void SDL_CloseAudioDevice(SDL_AudioDeviceID){}
inline const char*SDL_GetCurrentAudioDriver(){return "fake";}
inline uint32_t SDL_GetQueuedAudioSize(SDL_AudioDeviceID){return uint32_t(fake_q.size()*2);}
inline int SDL_QueueAudio(SDL_AudioDeviceID,const void*p,uint32_t n){auto*s=(const int16_t*)p;fake_q.insert(fake_q.end(),s,s+n/2);return 0;}
inline void fake_play(size_t frames){for(size_t i=0;i<frames*2;i++){if(i<fake_q.size())fake_played.push_back(fake_q[i]);else{fake_played.push_back(0);fake_empty+=!(i&1);}}fake_q.erase(fake_q.begin(),fake_q.begin()+std::min(fake_q.size(),frames*2));}
