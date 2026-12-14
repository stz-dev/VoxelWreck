// Procedural sound: every sound is synthesized at startup, mixed in software on a
// background thread and played through waveOut (no files, no external libraries).
#pragma once
#include <vector>
#include "vmath.h"

enum SoundId {
    SND_EXPLODE, SND_SHOT, SND_SHOTGUN, SND_HAMMER, SND_CRASH, SND_GLASS, SND_STEP, SND_LAND,
    SND_ROCKET, SND_THUNDER, SND_SPLASH, SND_CLICK, SND_THROW, SND_METAL, SND_WOOD,
    SND_RICOCHET, SND_CREAK, SND_WHOOSH, SND_ZAP, SND_THUNK, SND_SNIPER, SND_SMG, SND_DEBRIS, SND_DOOR,
    // loops
    SND_L_FIRE, SND_L_ENGINE, SND_L_PLANE, SND_L_RAIN, SND_L_TORCH, SND_L_FLAME, SND_L_LASER, SND_L_WIND, SND_L_ROTOR,
    SND_COUNT
};
// loop channels (each plays one looping sound, controlled every frame)
enum LoopCh { LC_FIRE, LC_VEHICLE, LC_RAIN, LC_TOOL, LC_WIND, LC_COUNT };

void audioInit();
const char* soundName(int id);  // file name a mod uses to replace it: sounds/<name>.wav
void audioSetSound(int id, const std::vector<float>& mono44k);
void audioResetSounds();
void audioSetListener(V3 pos, V3 fwd);
void audioSetMaster(float v);
void play2D(int id, float vol = 1.f, float pitch = 1.f);
void playAt(int id, V3 p, float vol = 1.f, float pitch = 1.f);  // distance attenuation + stereo pan
void setLoop(int ch, int id, float vol, float pitch = 1.f);    // vol 0 silences the channel
void setLoopAt(int ch, int id, V3 p, float vol, float pitch = 1.f);  // loop with distance attenuation
// impact sound chosen by material (masonry crumble, wood knock, metal clang, glass, soft thud)
void playImpact(unsigned char mat, V3 p, float vol, float pitch = 1.f);
