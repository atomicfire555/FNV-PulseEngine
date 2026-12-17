// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// What the plugin changes in the game itself, all in memory and put back when switched off:
//   * Game tweaks: the decal limits and lifetime (Pulse Engine's [GameTweaks]), as INI settings at
//     their fixed addresses. Each is written only after its name at that address checks out.
//   * The flesh impacts (organic, organic bug, organic glow in every impact data set): bullets'
//     wounds become live wound slots, melee weapons' and creature attacks' become gash slots.
//   * Optionally the vanilla flesh-hit puff (iHitPuff) and the vanilla blood spray decals that the
//     game throws on nearby walls and floors (bSprayDecals, GMST fSprayDecalsDistance).
#pragma once

#include "pe_live.h"

namespace pe::vanilla
{
	struct Tweak
	{
		UInt32 address;
		const char* name;
		char kind;      // 'u', 'i', 'f', 'b'
		bool raiseOnly; // never lowers the game's own value
		UInt32 original = 0;
		bool checked = false, valid = false;
	};
	inline std::vector<Tweak> g_tweaks = {
		{ 0x11C57FC, "uMaxDecals", 'u', false },
		{ 0x11C58E4, "uMaxSkinDecals", 'u', false },
		{ 0x11C589C, "uMaxSkinDecalPerActor", 'u', false },
		{ 0x11C5890, "iMaxDecalsPerFrame", 'i', false },
		{ 0x11C5858, "iMaxSkinDecalsPerFrame", 'i', false },
		{ 0x11C5874, "fDecalLifetime", 'f', false },
		{ 0x11C7428, "fDecalLOD2", 'f', true },
		{ 0x11C7344, "fSkinnedDecalLOD2", 'f', true },
		// Wounds on bodies need all three switches on. Some launcher presets and INI guides turn them
		// off; with any one off, neither the game's wounds nor Pulse Engine's live ones appear.
		{ 0x11C5834, "bDecals", 'b', true },
		{ 0x11C58BC, "bSkinnedDecals", 'b', true },
		{ 0x11C76F8, "bDecalsOnSkinnedGeometry", 'b', true },
		{ 0x11C7588, "fSkinnedDecalLOD0", 'f', true },
		{ 0x11C72FC, "fSkinnedDecalLOD1", 'f', true },
	};
	inline Tweak g_sprayDecals{ 0x11C5818, "fSprayDecalsDistance", 'f', false };

	// "uMaxDecals:Decals" or "uMaxDecals": compares the part before any colon.
	inline bool NameMatches(const char* actual, const char* wanted)
	{
		if (!actual) return false;
		const std::size_t n = std::strlen(wanted);
		return _strnicmp(actual, wanted, n) == 0 && (actual[n] == 0 || actual[n] == ':');
	}
	inline bool Check(Tweak& t)
	{
		if (t.checked) return t.valid;
		t.checked = true;
		__try {
			t.valid = NameMatches(eng::SettingName(t.address), t.name);
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			t.valid = false;
		}
		if (t.valid) t.original = eng::SettingBits(t.address);
		else PE_ERROR("game tweak %s: no such setting at %08X, left alone", t.name, t.address);
		return t.valid;
	}

	inline void Write(Tweak& t, float value)
	{
		if (!Check(t)) return;
		UInt32& bits = eng::SettingBits(t.address);
		if (t.kind == 'f') {
			float v = value;
			float orig;
			std::memcpy(&orig, &t.original, 4);
			if (t.raiseOnly) v = std::max(v, orig);
			std::memcpy(&bits, &v, 4);
		} else if (t.kind == 'b') {
			// A bool setting is its low byte; leave the other three as they are.
			bits = (t.original & ~0xFFu) | ((value > 0.0f || (t.raiseOnly && (t.original & 0xFF))) ? 1u : 0u);
		} else {
			UInt32 v = static_cast<UInt32>(std::max(0.0f, value));
			if (t.raiseOnly) v = std::max(v, t.original);
			bits = v;
		}
	}
	inline void Restore(Tweak& t)
	{
		if (t.checked && t.valid) eng::SettingBits(t.address) = t.original;
	}

	inline void ApplyGameTweaks()
	{
		const Settings& s = S();
		const bool on = s.enabled && s.gameTweaks;
		const float values[] = { static_cast<float>(s.gameMaxDecals), static_cast<float>(s.gameMaxSkinDecals), static_cast<float>(s.gameMaxSkinDecalsPerActor),
			static_cast<float>(s.gameMaxDecalsPerFrame), static_cast<float>(s.gameMaxSkinDecalsPerFrame), s.gameSkinDecalLifetime, s.gameDecalDistance, s.gameDecalDistance,
			1.0f, 1.0f, 1.0f, 3200.0f, 6400.0f };
		static_assert(sizeof(values) / sizeof(values[0]) == 13, "one value per tweak");
		for (std::size_t i = 0; i < g_tweaks.size(); ++i) {
			// 0 leaves a limit as the game has it.
			if (on && values[i] > 0.0f) Write(g_tweaks[i], values[i]);
			else Restore(g_tweaks[i]);
		}
		if (s.enabled && !s.vanillaSprayDecals) Write(g_sprayDecals, 0.0f);
		else Restore(g_sprayDecals);
	}

	// ---------------------------------------------------------------------------------------------
	// Flesh impacts
	// ---------------------------------------------------------------------------------------------
	struct Puff
	{
		void* impact;
		char* path;
		UInt16 len, size;
	};
	inline std::vector<Puff> g_puffs;  // bullet flesh impacts' models, for iHitPuff
	inline char* g_emptyModel = nullptr;

	inline void CollectImpacts()
	{
		live::g_woundImpacts.clear();
		live::g_gashImpacts.clear();
		g_puffs.clear();
		// Impact sets used by melee: melee weapons' and creatures' (their claws and bites).
		std::unordered_set<void*> meleeSets, rangedSets;
		eng::ForEachBoundObject([&](TESForm* f) {
			if (f->typeID == kFormType_TESObjectWEAP) {
				if (void* set = eng::WeaponImpactSet(f)) (eng::IsMeleeWeaponType(eng::WeaponType(f)) ? meleeSets : rangedSets).insert(set);
			} else if (f->typeID == kFormType_TESCreature) {
				if (void* set = eng::CreatureImpactSet(f)) meleeSets.insert(set);
			}
		});
		std::unordered_set<void*> wounds, gashes;
		eng::ForEachImpactDataSet([&](void* set) {
			const bool melee = meleeSets.count(set) && !rangedSets.count(set);
			for (int material : { 6, 10, 11 }) {
				void* impact = eng::ImpactOf(set, material);
				if (!impact || eng::At<UInt8>(impact, 0x44) || !eng::ImpactTextureSet(impact)) continue;
				(melee ? gashes : wounds).insert(impact);
			}
		});
		// An impact both kinds use paints bullet wounds.
		for (void* impact : wounds) gashes.erase(impact);
		const auto add = [](std::vector<live::Pointed>& list, void* impact) {
			live::Pointed p{ impact, eng::ImpactTextureSet(impact), {} };
			std::memcpy(p.size, eng::ImpactDecalSize(impact), sizeof(p.size));
			list.push_back(p);
		};
		for (void* impact : wounds) {
			add(live::g_woundImpacts, impact);
			g_puffs.push_back({ impact, eng::At<char*>(impact, 0x1C), eng::At<UInt16>(impact, 0x20), eng::At<UInt16>(impact, 0x22) });
		}
		for (void* impact : gashes) add(live::g_gashImpacts, impact);
		PE_LOG("vanilla blood: %u bullet flesh impacts, %u melee flesh impacts (from %u melee and %u ranged impact sets)",
			static_cast<unsigned>(wounds.size()), static_cast<unsigned>(gashes.size()), static_cast<unsigned>(meleeSets.size()), static_cast<unsigned>(rangedSets.size()));
	}

	// iHitPuff 0: bullet flesh hits spawn an empty model instead of the vanilla (or EVE) puff.
	inline void ApplyHitPuff()
	{
		const bool hide = S().enabled && S().particles && !S().vanillaHitPuff;
		if (hide && !g_emptyModel) g_emptyModel = eng::HeapString((render::kDir + "Empty.nif").c_str());
		for (const Puff& p : g_puffs) {
			if (hide && g_emptyModel) {
				eng::At<char*>(p.impact, 0x1C) = g_emptyModel;
				eng::At<UInt16>(p.impact, 0x20) = static_cast<UInt16>(std::strlen(g_emptyModel));
				eng::At<UInt16>(p.impact, 0x22) = static_cast<UInt16>(std::strlen(g_emptyModel) + 1);
			} else {
				eng::At<char*>(p.impact, 0x1C) = p.path;
				eng::At<UInt16>(p.impact, 0x20) = p.len;
				eng::At<UInt16>(p.impact, 0x22) = p.size;
			}
		}
	}

	inline void Apply()
	{
		ApplyGameTweaks();
		ApplyHitPuff();
		live::ApplyToggles();
	}

	inline std::string ShowBits(const Tweak& t, UInt32 bits)
	{
		char buf[32];
		if (t.kind == 'f') {
			float v;
			std::memcpy(&v, &bits, 4);
			sprintf_s(buf, "%.1f", v);
		} else if (t.kind == 'b') {
			sprintf_s(buf, "%u", bits & 0xFF);
		} else {
			sprintf_s(buf, "%u", bits);
		}
		return buf;
	}

	// Always logged (iLevel 0 too): what the game had and what it has now, so a setting that some INI
	// or mod keeps at 0 shows up in a bug report.
	inline void LogTweaks(const char* when = "at startup")
	{
		for (auto& t : g_tweaks) {
			if (!Check(t)) continue;
			const UInt32 now = eng::SettingBits(t.address);
			if (now == t.original) PE_LOG("game setting %s = %s (%s)", t.name, ShowBits(t, now).c_str(), when);
			else PE_LOG("game setting %s = %s (%s; the game had %s)", t.name, ShowBits(t, now).c_str(), when, ShowBits(t, t.original).c_str());
		}
	}

	// After a save loads: if anything put a wound switch back to 0 since startup, say so and switch it on again.
	inline void RecheckSwitches()
	{
		if (!S().enabled || !S().gameTweaks) return;
		for (auto& t : g_tweaks) {
			if (t.kind != 'b' || !Check(t)) continue;
			UInt32& bits = eng::SettingBits(t.address);
			if ((bits & 0xFF) == 0) {
				PE_ERROR("game setting %s was switched off again after startup (another mod or a script); switching it back on", t.name);
				bits = 1;
			}
		}
	}
}
