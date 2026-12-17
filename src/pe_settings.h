// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Settings. Every value starts as the default built in here (Pulse Engine 1.0.0's), then is read
// from Data\NVSE\Plugins\PulseEngine.ini (the shipped defaults) and then PulseEngine_Custom.ini
// (the player's own changes, optional). Both files are watched: saving either while the game runs
// applies the change within a second. The keys are Pulse Engine's, plus a few New Vegas ones.
#pragma once

#include "pe_base.h"

#include <cstddef>

namespace pe
{
	struct Settings
	{
		// [General]
		int enabled{ 1 };
		int debugLevel{ 0 };
		int woundTrace{ 1 };          // bounded player-only diagnostics in the burst test build
		int performanceLog{ 1 };       // 10-second summaries in this test build, independent of per-hit tracing
		// Feature switches
		int gameTweaks{ 1 };
		int particles{ 1 };
		int bulletHoles{ 1 };
		int surfaceWounds{ 1 };
		int deathStreams{ 1 };
		int deathStreamDecals{ 1 };
		int stumpStreams{ 1 };
		int stumpStreamDecals{ 1 };
		float meleeDeathSeconds{ 6.0f };
		float shotBouncerVolume{ 0.3f };
		float meleeBouncerVolume{ 1.0f };
		float deathStreamVolume{ 1.0f };
		float stumpStreamVolume{ 1.0f };
		// [Droplets] flyers: the spray along the bullet's path
		int dropletCount{ 18 };
		float coneDegrees{ 5.0f };
		float lift{ 0.0f };
		float streamSeconds{ 0.3f };
		float scaleMin{ 1.3f };
		float scaleMax{ 2.2f };
		float speedMin{ 0.85f };
		float speedMax{ 1.15f };
		float flyerDistance{ 0.7f };
		float particleGravity{ 1.85f };
		float surfaceOffset{ 4.0f };
		// [Drips]
		int dripCount{ 16 };
		float dripConeDegrees{ 25.0f };
		float dripPush{ 0.3f };
		float dripScaleMin{ 1.2f };
		float dripScaleMax{ 1.85f };
		// [Bouncers]
		int bouncerCount{ 12 };
		float bouncerConeDegrees{ 85.0f };
		float bouncerUpwardBias{ 0.25f };
		float bouncerScaleMin{ 1.7f };
		float bouncerScaleMax{ 2.7f };
		float bouncerSpeedMin{ 0.7f };
		float bouncerSpeedMax{ 1.3f };
		float heavyHitShare{ 0.5f };
		float heavyHitBouncers{ 1.6f };
		float killBouncers{ 2.0f };
		float oneShotBouncers{ 2.5f };
		// [DeathStream]
		float deathSecondsMin{ 3.0f };
		float deathSecondsMax{ 6.0f };
		int deathPerTick{ 3 };
		float deathPulsesMin{ 1.2f };
		float deathPulsesMax{ 2.6f };
		float deathConeDegrees{ 7.0f };
		float deathUpward{ 0.9f };
		float deathScaleMin{ 1.0f };
		float deathScaleMax{ 1.5f };
		int deathMaxStreams{ 6 };
		// [StumpStream]
		float stumpSecondsMin{ 4.0f };
		float stumpSecondsMax{ 6.7f };
		int stumpPerTick{ 2 };
		float stumpConeDegrees{ 4.0f };
		float stumpUpward{ 0.0f };
		float stumpScaleMin{ 2.6f };
		float stumpScaleMax{ 3.5f };
		float stumpShrinkTo{ 0.25f };
		float stumpShrinkDistance{ 70.0f };
		float stumpInset{ 5.0f };
		int stumpDecalEvery{ 5 };
		int stumpMaxDecals{ 0 };
		float stumpDecalScale{ 2.1f };
		float stumpPoolRadius{ 8.0f };
		float stumpDecalSpacing{ 0.08f };
		// [Decals]
		float bigDropPercent{ 1.0f };
		float flyerDecalScale{ 3.0f };
		float flyerDecalSpacing{ 0.12f };
		int maxDecalsPerActor{ 32 };
		// [GameTweaks] the game's own caps while the mod runs; 0 leaves one as it is
		int gameMaxDecals{ 1000 };
		int gameMaxSkinDecals{ 600 };
		int gameMaxSkinDecalsPerActor{ 50 };  // kept under the per-frame limit, as the engine expects
		int gameMaxDecalsPerFrame{ 150 };
		int gameMaxSkinDecalsPerFrame{ 64 };
		float gameSkinDecalLifetime{ 180.0f };
		float gameDecalDistance{ 5000.0f };
		// [LiveDecals]
		int liveDecals{ 1 };
		int liveDecalSlots{ 16 };
		float liveDecalSeconds{ 7.0f };
		float liveDecalDelay{ 2.5f };
		int liveDrippers{ 1 };
		float liveDripAngle{ 0.0f };
		float liveDripLifetime{ 900.0f };
		// [BloodPools]
		int pools{ 1 };
		int poolSlots{ 8 };
		float poolSeconds{ 10.0f };
		float poolLifetime{ 900.0f };
		// [WallDrips]
		int wallDrips{ 1 };
		int wallSlots{ 12 };
		float wallDelay{ 1.0f };
		float wallSeconds{ 10.0f };
		float wallLifetime{ 120.0f };
		float wallSteepness{ 0.5f };
		// Splat variety
		float heavySplatPercent{ 10.0f };
		float mediumSplatPercent{ 20.0f };
		float mediumSplatScale{ 1.6f };
		float largeWallPercent{ 8.0f };
		float largeWallScale{ 2.1f };
		float woundSize{ 14.0f * 1.38f };  // a live wound's decal, in game units (Pulse Engine's slot size)
		// [Melee]
		int melee{ 1 };
		int meleeSplatter{ 1 };
		int meleeGashes{ 1 };
		int gashSlots{ 8 };
		float gashDelay{ 0.4f };
		float gashSeconds{ 8.0f };
		float gashSize{ 16.0f };
		float meleeBouncerShare{ 8.0f };
		float meleeHeavyBouncers{ 1.9f };
		int maxMeleeDecalsPerActor{ 128 };
		float meleeBouncerSpeed{ 1.3f };
		float meleeBouncerCone{ 45.0f };
		float meleeBouncerDrop{ 1.5f };
		float meleeBouncerLower{ 0.3f };
		int weaponDrips{ 1 };
		int creatureWeaponDrips{ 0 };
		int weaponTrail{ 1 };
		float trailSeconds{ 6.0f };
		float trailLife{ 0.35f };
		float trailWidth{ 9.0f };
		float trailMinSpeed{ 150.0f };
		float weaponDripSeconds{ 6.0f };
		float weaponDripRate{ 5.2f };
		int meleeDeathStreams{ 1 };
		int maxWeaponDripDecals{ 24 };
		float poolStillSeconds{ 2.0f };
		float poolStillDistance{ 1.5f };
		float poolCreatureDelay{ 3.5f };
		float poolMinDelay{ 3.0f };
		float poolMaxWait{ 30.0f };
		// [Performance]
		float maxPerSecond{ 1200.0f };
		float decalsPerSecond{ 120.0f };
		float fullDetailDistance{ 2500.0f };
		float maxDistance{ 6000.0f };
		int liveDecalUploadsPerFrame{ 4 };
		// [WaterSplashes]
		int waterSplashes{ 1 };
		float waterSplashChance{ 40.0f };
		float waterSplashStreamChance{ 12.0f };
		float waterSplashDeathStreamChance{ 100.0f };
		int maxStreamWaterSplashes{ 16 };
		int maxWaterSplashes{ 24 };
		float waterSplashScaleMin{ 0.7f };
		float waterSplashScaleMax{ 1.2f };
		// [Sounds]
		int sounds{ 1 };
		int shotBouncerSound{ 1 };
		int meleeBouncerSound{ 1 };
		int deathStreamSound{ 1 };
		int stumpStreamSound{ 1 };
		float soundMinGap{ 0.08f };
		float shotBouncerSoundCooldown{ 0.15f };

		// New Vegas only
		int raysPerFrame{ 160 };       // [Performance] Havok rays a frame for drops and decals
		int maxParticles{ 1500 };      // [Performance] live drops at once
		int maxEngineDrops{ 150 };     // [Performance] engine-projectile drops in flight at once
		int launchesPerFrame{ 6 };     // [Performance] engine-projectile drops spawned per frame (the rest wait a few frames)
		int liveDecalSteps{ 1 };       // [Performance] animation steps per sheet frame (1..4)
		int maxDecals{ 1200 };         // [Performance] the plugin's own world decals at once
		float decalLifetime{ 600.0f }; // [Performance] seconds a world splat stays (pools and walls have their own)
		int busyThreshold{ 192 };     // resident decals before additional ordinary splats use the short lifetime
		float busyLifetime{ 15.0f };
		int vanillaHitPuff{ 1 };       // [VanillaBlood] 1 keeps the game's (or EVE's) flesh-hit puff, 0 hides it
		int vanillaSprayDecals{ 0 };   // [VanillaBlood] 0 stops the game's blood spray decals on nearby walls and floors
		int dbfMode{ 1 };              // [Compatibility] 1 hands overlapping features to Dynamic Bloodpool Framework
		int testKey{ 0 };              // [Debug] a virtual-key code: sprays a test hit in front of you
		int engineProjectiles{ 1 };    // [Particles] drops are engine projectiles (needs ShowOff NVSE and PulseEngine.esp)
		int engineDecals{ 1 };         // [Particles] their splats are engine decals

		// One INI value.
		struct Entry
		{
			enum class Kind { kBool, kInt, kFloat };
			const char* section;
			const char* key;
			Kind kind;
			std::size_t offset;
			float min;
			float max;
			int& AsInt(Settings& s) const { return *reinterpret_cast<int*>(reinterpret_cast<char*>(&s) + offset); }
			float& AsFloat(Settings& s) const { return *reinterpret_cast<float*>(reinterpret_cast<char*>(&s) + offset); }
		};

		static const std::vector<Entry>& Entries();
		void Derive()
		{
			// A death stream's shortest run is half its longest; a stump's about three fifths.
			deathSecondsMin = deathSecondsMax * 0.5f;
			stumpSecondsMin = stumpSecondsMax * (4.0f / 6.7f);
		}
	};

#define PE_ENTRY(section, key, kind, member, mn, mx) \
	Settings::Entry { section, key, Settings::Entry::Kind::kind, offsetof(Settings, member), static_cast<float>(mn), static_cast<float>(mx) }

	inline const std::vector<Settings::Entry>& Settings::Entries()
	{
		static const std::vector<Entry> entries{
			PE_ENTRY("General", "bEnabled", kBool, enabled, 0, 1),
			PE_ENTRY("Debug", "iLevel", kInt, debugLevel, 0, 1),
			PE_ENTRY("Debug", "bWoundTrace", kBool, woundTrace, 0, 1),
			PE_ENTRY("Debug", "bPerformance", kBool, performanceLog, 0, 1),
			PE_ENTRY("Debug", "iTestKey", kInt, testKey, 0, 255),
			PE_ENTRY("GameTweaks", "bEnabled", kBool, gameTweaks, 0, 1),
			PE_ENTRY("GameTweaks", "iMaxDecals", kInt, gameMaxDecals, 0, 2000),
			PE_ENTRY("GameTweaks", "iMaxSkinDecals", kInt, gameMaxSkinDecals, 0, 1000),
			PE_ENTRY("GameTweaks", "iMaxSkinDecalsPerActor", kInt, gameMaxSkinDecalsPerActor, 0, 250),
			PE_ENTRY("GameTweaks", "iMaxDecalsPerFrame", kInt, gameMaxDecalsPerFrame, 0, 300),
			PE_ENTRY("GameTweaks", "iMaxSkinDecalsPerFrame", kInt, gameMaxSkinDecalsPerFrame, 0, 128),
			PE_ENTRY("GameTweaks", "fSkinDecalLifetime", kFloat, gameSkinDecalLifetime, 0, 600),
			PE_ENTRY("GameTweaks", "fDecalDistance", kFloat, gameDecalDistance, 0, 10000),
			PE_ENTRY("GameTweaks", "iSplatsPerActor", kInt, maxDecalsPerActor, 8, 96),
			PE_ENTRY("GameTweaks", "iMeleeSplatsPerActor", kInt, maxMeleeDecalsPerActor, 16, 256),
			PE_ENTRY("GameTweaks", "iWeaponDripSplats", kInt, maxWeaponDripDecals, 4, 64),
			PE_ENTRY("GameTweaks", "fDropsPerSecond", kFloat, maxPerSecond, 200, 2000),
			PE_ENTRY("GameTweaks", "fDecalsPerSecond", kFloat, decalsPerSecond, 30, 300),
			PE_ENTRY("GameTweaks", "fMaxDistance", kFloat, maxDistance, 2000, 10000),
			PE_ENTRY("GameTweaks", "iAnimationUpdatesPerFrame", kInt, liveDecalUploadsPerFrame, 1, 12),
			PE_ENTRY("Particles", "bEnabled", kBool, particles, 0, 1),
			PE_ENTRY("Particles", "iDropletCount", kInt, dropletCount, 2, 40),
			PE_ENTRY("Particles", "fDropletSpread", kFloat, coneDegrees, 1, 30),
			PE_ENTRY("Particles", "iDripCount", kInt, dripCount, 0, 40),
			PE_ENTRY("Particles", "fFlyingDistance", kFloat, flyerDistance, 0.25f, 3.0f),
			PE_ENTRY("Particles", "fGravity", kFloat, particleGravity, 0.25f, 3.0f),
			PE_ENTRY("Particles", "iBouncerCount", kInt, bouncerCount, 0, 40),
			PE_ENTRY("Particles", "bEngineProjectiles", kBool, engineProjectiles, 0, 1),
			PE_ENTRY("Particles", "bEngineDecals", kBool, engineDecals, 0, 1),
			PE_ENTRY("AnimatedDecals", "bEnabled", kBool, liveDecals, 0, 1),
			PE_ENTRY("AnimatedDecals", "fBigDropChance", kFloat, bigDropPercent, 0, 10),
			PE_ENTRY("AnimatedDecals", "fHeavySplatChance", kFloat, heavySplatPercent, 0, 50),
			PE_ENTRY("AnimatedDecals", "bWallDrips", kBool, wallDrips, 0, 1),
			PE_ENTRY("AnimatedDecals", "bBulletHoles", kBool, bulletHoles, 0, 1),
			PE_ENTRY("AnimatedDecals", "bSurfaceWounds", kBool, surfaceWounds, 0, 1),
			PE_ENTRY("BloodStreams", "bDeathStreams", kBool, deathStreams, 0, 1),
			PE_ENTRY("BloodStreams", "iMaxStreams", kInt, deathMaxStreams, 1, 12),
			PE_ENTRY("BloodStreams", "fDeathDuration", kFloat, deathSecondsMax, 1, 15),
			PE_ENTRY("BloodStreams", "bDeathDecals", kBool, deathStreamDecals, 0, 1),
			PE_ENTRY("BloodStreams", "bStumpStreams", kBool, stumpStreams, 0, 1),
			PE_ENTRY("BloodStreams", "fStumpDuration", kFloat, stumpSecondsMax, 1, 15),
			PE_ENTRY("BloodStreams", "bStumpDecals", kBool, stumpStreamDecals, 0, 1),
			PE_ENTRY("BloodPooling", "bEnabled", kBool, pools, 0, 1),
			PE_ENTRY("BloodPooling", "fSpreadTime", kFloat, poolSeconds, 3, 30),
			PE_ENTRY("BloodPooling", "fLifetime", kFloat, poolLifetime, 60, 1800),
			PE_ENTRY("MeleeEngine", "bEnabled", kBool, melee, 0, 1),
			PE_ENTRY("MeleeEngine", "bDeathStreams", kBool, meleeDeathStreams, 0, 1),
			PE_ENTRY("MeleeEngine", "fDeathDuration", kFloat, meleeDeathSeconds, 1, 15),
			PE_ENTRY("MeleeEngine", "bGashes", kBool, meleeGashes, 0, 1),
			PE_ENTRY("MeleeEngine", "bBladeRibbon", kBool, weaponTrail, 0, 1),
			PE_ENTRY("MeleeEngine", "bWeaponDrips", kBool, weaponDrips, 0, 1),
			PE_ENTRY("MeleeEngine", "bCreatureDrips", kBool, creatureWeaponDrips, 0, 1),
			PE_ENTRY("WaterAbsorption", "bEnabled", kBool, waterSplashes, 0, 1),
			PE_ENTRY("WaterAbsorption", "fSplashChance", kFloat, waterSplashChance, 0, 100),
			PE_ENTRY("WaterAbsorption", "iMaxSplashes", kInt, maxWaterSplashes, 4, 64),
			PE_ENTRY("Sounds", "bEnabled", kBool, sounds, 0, 1),
			PE_ENTRY("Sounds", "bBallisticImpact", kBool, shotBouncerSound, 0, 1),
			PE_ENTRY("Sounds", "fBallisticImpactVolume", kFloat, shotBouncerVolume, 0, 1),
			PE_ENTRY("Sounds", "bOozingStream", kBool, deathStreamSound, 0, 1),
			PE_ENTRY("Sounds", "fOozingStreamVolume", kFloat, deathStreamVolume, 0, 1),
			PE_ENTRY("Sounds", "bStumpStream", kBool, stumpStreamSound, 0, 1),
			PE_ENTRY("Sounds", "fStumpStreamVolume", kFloat, stumpStreamVolume, 0, 1),
			PE_ENTRY("Sounds", "bMeleeImpact", kBool, meleeBouncerSound, 0, 1),
			PE_ENTRY("Sounds", "fMeleeImpactVolume", kFloat, meleeBouncerVolume, 0, 1),
			PE_ENTRY("Performance", "iRaysPerFrame", kInt, raysPerFrame, 20, 600),
			PE_ENTRY("Performance", "iMaxDrops", kInt, maxParticles, 100, 4000),
			PE_ENTRY("Performance", "iMaxEngineDrops", kInt, maxEngineDrops, 20, 1500),
			PE_ENTRY("Performance", "iLaunchesPerFrame", kInt, launchesPerFrame, 1, 64),
			PE_ENTRY("Performance", "iAnimationSteps", kInt, liveDecalSteps, 1, 4),
			PE_ENTRY("Performance", "iMaxDecals", kInt, maxDecals, 50, 4000),
			PE_ENTRY("Performance", "fDecalLifetime", kFloat, decalLifetime, 10, 3600),
			PE_ENTRY("Performance", "iBusyDecalThreshold", kInt, busyThreshold, 0, 4000),
			PE_ENTRY("Performance", "fBusyDecalLifetime", kFloat, busyLifetime, 5, 3600),
			PE_ENTRY("VanillaBlood", "iHitPuff", kInt, vanillaHitPuff, 0, 1),
			PE_ENTRY("VanillaBlood", "bSprayDecals", kBool, vanillaSprayDecals, 0, 1),
			PE_ENTRY("Compatibility", "iDynamicBloodpoolFramework", kInt, dbfMode, 0, 2),
		};
		return entries;
	}
#undef PE_ENTRY

	inline Settings g_settings;
	inline const Settings& S() { return g_settings; }

	inline std::string g_dataPath;  // ...\Data\ with a trailing slash
	inline std::string IniPath() { return g_dataPath + "NVSE\\Plugins\\PulseEngine.ini"; }
	inline std::string CustomIniPath() { return g_dataPath + "NVSE\\Plugins\\PulseEngine_Custom.ini"; }

	inline void ReadSettingsFrom(Settings& s, const std::string& path)
	{
		for (const auto& e : Settings::Entries()) {
			char buf[64]{};
			GetPrivateProfileStringA(e.section, e.key, "\x01", buf, sizeof(buf), path.c_str());
			if (buf[0] == '\x01' || buf[0] == '\0') continue;
			char* stop = nullptr;
			float v = static_cast<float>(std::strtod(buf, &stop));
			if (stop == buf) continue;
			v = Clamp(v, e.min, e.max);
			if (e.kind == Settings::Entry::Kind::kFloat) e.AsFloat(s) = v;
			else e.AsInt(s) = static_cast<int>(std::lround(v));
		}
	}

	inline void LoadSettings()
	{
		Settings s;
		ReadSettingsFrom(s, IniPath());
		ReadSettingsFrom(s, CustomIniPath());
		s.Derive();
		g_settings = s;
		g_peTrace = s.debugLevel;
	}

	// Last-write times of both files, to notice a save while the game runs.
	inline std::uint64_t IniStamp()
	{
		std::uint64_t stamp = 0;
		for (const auto& path : { IniPath(), CustomIniPath() }) {
			WIN32_FILE_ATTRIBUTE_DATA data{};
			if (GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &data))
				stamp ^= (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32 | data.ftLastWriteTime.dwLowDateTime) + path.size();
		}
		return stamp;
	}
}
