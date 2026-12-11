// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Sounds for blood bursts: one each time a burst of a kind starts, where it starts. Pulse Engine
// plays them through SOUN records; this port plays the wav files directly (no ESP), the way the DBF
// port does. The engine's play-by-path call takes no volume, so each sound ships at five loudness
// levels (Sound\PulseEngine\<Event>_<20..100>.wav) and the INI volume picks the nearest.
#pragma once

#include "pe_settings.h"

namespace pe::sounds
{
	enum class Event { kShotBouncers, kMeleeBouncers, kDeathStream, kStumpStream };

	inline const char* FileStem(Event e)
	{
		switch (e) {
		case Event::kShotBouncers: return "ShotBouncerSpawn";
		case Event::kMeleeBouncers: return "MeleeBouncerSpawn";
		case Event::kDeathStream: return "DeathStreamSpawn";
		default: return "StumpStreamSpawn";
		}
	}

	inline int g_pathForm = -1;  // which path form the engine accepted (-2: none works)
	inline double g_lastAny = -100.0, g_lastShot = -100.0;

	inline bool PlayFile(const std::string& file, const Vec3& pos)
	{
		if (g_pathForm == -2) return false;
		const std::string forms[3] = { "Data\\Sound\\PulseEngine\\" + file, "Sound\\PulseEngine\\" + file, "PulseEngine\\" + file };
		const UInt32 flags = eng::kSnd_3D | eng::kSnd_RandomFreq;
		if (g_pathForm >= 0) return eng::PlaySoundPath(forms[g_pathForm].c_str(), flags, &pos);
		for (int i = 0; i < 3; ++i)
			if (eng::PlaySoundPath(forms[i].c_str(), flags, &pos)) {
				g_pathForm = i;
				PE_LOG("sounds: the engine accepted path form %d (%s)", i, forms[i].c_str());
				return true;
			}
		g_pathForm = -2;
		PE_ERROR("sounds: the engine accepted none of the path forms for %s - sounds off (are the Sound files installed?)", file.c_str());
		return false;
	}

	inline void Play(Event e, const Vec3& pos)
	{
		const Settings& s = S();
		if (!s.sounds || !s.enabled) return;
		bool on = false;
		float volume = 0.0f;
		switch (e) {
		case Event::kShotBouncers: on = s.shotBouncerSound; volume = s.shotBouncerVolume; break;
		case Event::kMeleeBouncers: on = s.meleeBouncerSound; volume = s.meleeBouncerVolume; break;
		case Event::kDeathStream: on = s.deathStreamSound; volume = s.deathStreamVolume; break;
		case Event::kStumpStream: on = s.stumpStreamSound; volume = s.stumpStreamVolume; break;
		}
		if (!on || volume < 0.1f) return;
		if (g_now - g_lastAny < s.soundMinGap) return;
		if (e == Event::kShotBouncers && g_now - g_lastShot < s.shotBouncerSoundCooldown) return;
		if (PlayerCharacter* pc = eng::Player())
			if (Dist2(pos, eng::RefPos(pc)) > 3000.0f * 3000.0f) return;
		const int level = std::clamp(static_cast<int>(std::lround(volume * 5.0f)), 1, 5) * 20;
		char file[64];
		sprintf_s(file, "%s_%d.wav", FileStem(e), level);
		if (PlayFile(file, pos)) {
			g_lastAny = g_now;
			if (e == Event::kShotBouncers) g_lastShot = g_now;
		}
	}
}
