// Pulse Engine - Blood Overhaul, New Vegas port (xNVSE plugin, FalloutNV.exe 1.4.0.525)
// Copyright (C) 2026 Ethnet (original Fallout 4 F4SE plugin)
// New Vegas port by atomicfire555, building on the Dynamic Bloodpool Framework New Vegas port.
//
// This program is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License as published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
// even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
// General Public License for more details.
//
// You should have received a copy of the GNU General Public License along with this program.
// If not, see <https://www.gnu.org/licenses/>.
//
// How the parts fit:
//   pe_base / pe_engine / pe_settings   basics, the engine layer, the INI
//   pe_blood     blood types (red, insect, glowing; robots none)
//   pe_render    the plugin's meshes in each cell's scene graph
//   pe_live      live (animated) decals: wounds, pools, wall splatters, gashes
//   pe_decals    blood on the world
//   pe_water     blood in water
//   pe_drops     the nine kinds of drop, their flight and their landings
//   pe_streams   death streams, stump streams, hard hits, pools under the dead, limbs
//   pe_melee     melee blood, weapon drips, the blade ribbon
//   pe_vanilla   game tweaks and the vanilla flesh impacts
//   main         xNVSE events and the per-frame loop (everything runs on the main thread)

#include "nvse/PluginAPI.h"
#include "nvse/GameAPI.h"
#include "nvse/GameForms.h"
#include "nvse/GameObjects.h"
#include "nvse/GameExtraData.h"
#include "nvse/GameData.h"
#include "nvse/Utilities.h"

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include "pe_melee.h"
#include "pe_proj.h"
#include "pe_vanilla.h"
#include "pe_wound_trace.h"
#include "pe_surface.h"

IDebugLog gLog("PulseEngine.log");

#define PE_VERSION 0x00010003  // 1.0.3 surface wound test

namespace
{
	using namespace pe;

	bool g_inGame = false;
	bool g_ready = false;  // DeferredInit done
	std::uint64_t g_iniStamp = 0;
	double g_nextIniCheck = 0.0;
	bool g_testDown = false;

	// ---------------------------------------------------------------------------------------------
	// Events from xNVSE (any thread): copy only
	// ---------------------------------------------------------------------------------------------
	using HitEvent = burst::Hit;
	burst::Filter g_hitFilter;
	std::vector<HitEvent> g_repeatQueue;

	CRITICAL_SECTION g_lock;
	bool g_lockInit = false;
	std::vector<HitEvent> g_hitQueue;
	std::vector<UInt32> g_deathQueue;
	std::vector<streams::LimbEvent> g_limbQueue;
	std::unordered_map<UInt32, double> g_deathTime;

	struct Locked
	{
		Locked() { EnterCriticalSection(&g_lock); }
		~Locked() { LeaveCriticalSection(&g_lock); }
	};

	void OnHitHandler(TESObjectREFR* /*thisObj*/, void* parameters)
	{
		auto** args = static_cast<void**>(parameters);  // { target, attacker }
		if (!args || !g_lockInit) return;
		auto* victim = static_cast<TESObjectREFR*>(args[0]);
		if (!victim || (victim->typeID != kFormType_Character && victim->typeID != kFormType_Creature)) return;
		HitEvent e;
		e.victim = victim->refID;
		if (auto* attacker = static_cast<TESObjectREFR*>(args[1])) e.attacker = attacker->refID;
		if (void* hd = eng::HitData(victim)) {
			e.damage = eng::At<float>(hd, 0x14);
			e.location = eng::At<int>(hd, 0x10);
			if (TESForm* w = eng::At<TESForm*>(hd, 0x30)) {
				e.weapon = w->refID;
				e.ranged = w->typeID == kFormType_TESObjectWEAP && !eng::IsMeleeWeaponType(eng::WeaponType(w));
			}
			if (e.weapon && e.weapon == proj::g_weaponID) return;  // one of our own drops: no blood from blood
			// ActorHitData +0x08: the projectile (or explosion) that hit. Our drops come with no weapon.
			if (auto* projectile = eng::At<TESObjectREFR*>(hd, 0x08)) {
				if (projectile->typeID >= kFormType_MissileProjectile && projectile->typeID <= kFormType_FlameProjectile) {
					if (projectile->baseForm && proj::g_byBase.count(projectile->baseForm)) return;
					e.projectile = projectile->refID;
				}
			}
			e.pos = { eng::At<float>(hd, 0x38), eng::At<float>(hd, 0x3C), eng::At<float>(hd, 0x40) };
			e.angle = { eng::At<float>(hd, 0x44), eng::At<float>(hd, 0x48), eng::At<float>(hd, 0x4C) };
			e.flags = eng::At<UInt32>(hd, 0x58);
			if (e.flags & 0x2000) e.ranged = false;
			if (!e.attacker)
				if (auto* src = eng::At<TESObjectREFR*>(hd, 0x00)) e.attacker = src->refID;
		}
		// No one, nothing and no damage: a drop or a bit of gore landing on the body, not a wound.
		if (!e.attacker && !e.weapon && e.damage <= 0.0f) return;
		Locked lock;
		e.tick = GetTickCount();
		if (g_hitFilter.Duplicate(e)) {
			// Keep callbacks free of file I/O. Inspect duplicates on the main thread.
			if (g_repeatQueue.size() < 64) g_repeatQueue.push_back(e);
			return;
		}
		if (g_hitQueue.size() < 256) g_hitQueue.push_back(e);
	}

	void OnDeathHandler(TESObjectREFR* /*thisObj*/, void* parameters)
	{
		auto** args = static_cast<void**>(parameters);  // { dying actor, killer }
		if (!args || !args[0] || !g_lockInit) return;
		Locked lock;
		g_deathQueue.push_back(static_cast<TESObjectREFR*>(args[0])->refID);
	}

	// JohnnyGuitarNVSE JG_OnLimbGone: {Actor*, ExtraDismemberedLimbs*, UInt32 limb, bool exploded}
	void JohnnyGuitarHandler(NVSEMessagingInterface::Message* msg)
	{
		struct DismemberData { TESObjectREFR* actor; void* limbData; UInt32 limb; bool exploded; };
		if (msg->type != streams::kJG_OnLimbGone || !msg->data || msg->dataLen < sizeof(DismemberData) || !g_lockInit) return;
		const auto* d = static_cast<const DismemberData*>(msg->data);
		if (!d->actor || d->limb > 14) return;
		Locked lock;
		if (g_limbQueue.size() < 128) g_limbQueue.push_back({ d->actor->refID, static_cast<int>(d->limb) });
	}

	// ---------------------------------------------------------------------------------------------
	// Hits and deaths (main thread)
	// ---------------------------------------------------------------------------------------------
	bool WasAliveAt(UInt32 id, TESObjectREFR* victim)
	{
		if (!streams::IsKilled(victim)) return true;
		const auto dt = g_deathTime.find(id);
		return dt == g_deathTime.end() || g_now - dt->second < 0.35;  // the hit that killed, or one right after
	}

	void ProcessHit(const HitEvent& e)
	{
		const Settings& s = S();
		TESObjectREFR* victim = eng::LiveRef(e.victim, true);
		if (!victim || victim == eng::Player() || !victim->parentCell || !eng::CellObjectNode(victim->parentCell))
			return woundtrace::Event(e, "skip-reference");
		const blood::Type b = blood::Of(victim);
		if (b == blood::Type::kNone) return woundtrace::Event(e, "skip-blood");
		TESObjectREFR* attacker = eng::LiveRef(e.attacker, false);
		void* root = eng::RefNiNode(victim);
		if (!root) return woundtrace::Event(e, "skip-3d");

		// Where: the impact point, or the chest when the engine left it empty (some melee hits).
		Vec3 point = e.pos;
		if (std::fabs(point.x) + std::fabs(point.y) + std::fabs(point.z) < 1.0f) {
			void* chest = eng::FindByName(root, "Bip01 Spine2");
			point = chest ? eng::WorldPos(chest) : eng::RefPos(victim) + Vec3{ 0, 0, 64.0f };
		}
		if (PlayerCharacter* pc = eng::Player())
			if (Dist2(point, eng::RefPos(pc)) > s.maxDistance * s.maxDistance) return woundtrace::Event(e, "skip-distance");
		// The bullet's path, which is where an exit wound sprays: the engine's impact vector when it
		// is a direction, otherwise from the attacker. The wound's normal faces back along it.
		Vec3 dir;
		const float al = Length(e.angle);
		if (al > 0.5f && al < 1.5f) dir = e.angle * (1.0f / al);
		else if (attacker) dir = Normalize(point - (eng::RefPos(attacker) + Vec3{ 0, 0, 100.0f }), { 1, 0, 0 });
		else dir = Normalize(point - eng::RefPos(victim), { 1, 0, 0 });
		const Vec3 normal = -dir;

		TESForm* weapon = e.weapon ? LookupFormByID(e.weapon) : nullptr;
		const bool isWeapon = weapon && weapon->typeID == kFormType_TESObjectWEAP;
		const bool explosion = (e.flags & 0x2000) != 0;
		const bool melee = !explosion && ((isWeapon && eng::IsMeleeWeaponType(eng::WeaponType(weapon))) || (!isWeapon && attacker));
		const bool alive = WasAliveAt(e.victim, victim);
		const drops::Source src{ victim->refID, victim->parentCell, b };
		const float maxHp = eng::PermanentActorValue(victim, 16);
		const float hpNow = eng::ActorValue(victim, 16);

		if (melee) {
			woundtrace::Event(e, "melee-path");
			// Blocked blows and blacklisted weapons draw nothing.
			if (!s.melee || (e.flags & 1) || (isWeapon && melee::g_blacklist.count(weapon->refID)) || !attacker) return;
			melee::Blow blow;
			blow.target = victim;
			blow.attacker = attacker;
			blow.point = e.pos;
			blow.heavy = (e.flags & 4) != 0 || (maxHp > 0.0f && e.damage >= maxHp * 0.25f);
			blow.fatal = (e.flags & 0x10) != 0;
			blow.wasAlive = alive;
			blow.blood = b;
			// People's melee weapons and fists drip; a gun bash is melee but no blade.
			blow.blade = (!isWeapon || eng::IsMeleeWeaponType(eng::WeaponType(weapon))) && (blood::IsPerson(attacker) || s.creatureWeaponDrips);
			melee::OnBlow(blow);
			streams::WatchLimbs(victim, false);
			if (g_peTrace) PE_TRACE("melee hit on %08X by %08X (weapon %08X): blood %s, damage %.1f, flags %X", e.victim, e.attacker, e.weapon, blood::Name(b), e.damage, e.flags);
			return;
		}

		const bool shared = live::g_woundBatch.slot >= 0 && live::g_woundBatch.frame == g_frame;
		const int slot = live::OnBloodyHit(victim->refID, b);
		woundtrace::Event(e, slot < 0 ? "original" : (shared ? "shared" : "started"), slot, root);
		surface::Place(victim, e, normal, slot);
		drops::Spray(src, point, dir, normal);
		if (alive) {
			streams::RememberWound(victim, point, normal);
			streams::WatchStrength(victim, point, normal, hpNow + std::max(0.0f, e.damage), maxHp, b);
		}
		streams::WatchLimbs(victim, !alive);
		if (g_peTrace) PE_TRACE("hit on %08X by %08X (weapon %08X): blood %s, damage %.1f, hp %.0f/%.0f, flags %X, at %.0f %.0f %.0f dir %.2f %.2f %.2f",
			e.victim, e.attacker, e.weapon, blood::Name(b), e.damage, hpNow, maxHp, e.flags, point.x, point.y, point.z, dir.x, dir.y, dir.z);
	}

	void ProcessDeath(UInt32 id)
	{
		if (!g_deathTime.count(id)) g_deathTime[id] = g_now;
		TESObjectREFR* victim = eng::LiveRef(id, true);
		if (!victim || victim == eng::Player() || !S().enabled) return;
		const blood::Type b = blood::Of(victim);
		if (b == blood::Type::kNone) return;
		live::OnKilled(id);
		streams::DeathStream(victim, b);
		streams::PoolOnKilled(victim, b);
		streams::WatchLimbs(victim, true);
	}

	// ---------------------------------------------------------------------------------------------
	// Compatibility with the Dynamic Bloodpool Framework port
	// ---------------------------------------------------------------------------------------------
	void ApplyCompatibility()
	{
		streams::g_poolsForDBF = false;
		streams::g_stumpsForDBF = false;
		const int mode = S().dbfMode;
		if (mode == 0 || !GetModuleHandleA("DynamicBloodpoolFramework.dll")) return;
		const std::string ini = g_dataPath + "NVSE\\Plugins\\DynamicBloodpoolFramework.ini";
		auto on = [&](const char* sec, const char* key) { return GetPrivateProfileIntA(sec, key, 1, ini.c_str()) != 0; };
		const bool dbf = on("General", "bEnabled");
		// 1: its pools (they follow the ground and stop at walls) replace Pulse Engine's.
		streams::g_poolsForDBF = dbf && on("Triggers", "bOnDeath");
		// 2: its limb sprays replace the stump streams too.
		if (mode >= 2) streams::g_stumpsForDBF = dbf && on("LimbSprays", "bStatus");
		PE_LOG("compatibility: Dynamic Bloodpool Framework found; pools %s, stump streams %s", streams::g_poolsForDBF ? "left to it" : "Pulse Engine's",
			streams::g_stumpsForDBF ? "left to it" : "Pulse Engine's");
		if (dbf && on("BloodSpray", "bStatus") && S().particles)
			PE_LOG("compatibility: both plugins spray blood on every hit. Turn one off: [BloodSpray] bStatus=0 in DynamicBloodpoolFramework.ini, or [Particles] bEnabled=0 here.");
	}

	bool LaunchThunk(drops::Kind kind, int record, const drops::Source& src, const Vec3& origin, const Vec3& dir, float speed, float scale)
	{
		return proj::Launch(kind, record, src, origin, dir, speed, scale);
	}

	void ApplyAll()
	{
		proj::ApplyGravity();
		drops::g_launchHook = proj::Active() ? &LaunchThunk : nullptr;
		drops::g_engineDecalHook = proj::EngineDecals() ? &proj::PlaceEngineDecal : nullptr;
		vanilla::Apply();
		ApplyCompatibility();
		g_collisionLayer = 1;
	}

	void ReloadIfChanged()
	{
		if (g_now < g_nextIniCheck) return;
		g_nextIniCheck = g_now + 1.0;
		const std::uint64_t stamp = IniStamp();
		if (stamp == g_iniStamp) return;
		g_iniStamp = stamp;
		LoadSettings();
		ApplyAll();
		PE_LOG("settings reloaded from the INI");
		Console_Print("Pulse Engine: settings reloaded");
	}

	// A test hit in front of the player: [Debug] iTestKey.
	void TestHit()
	{
		PlayerCharacter* pc = eng::Player();
		if (!pc || !pc->parentCell) return;
		const float yaw = pc->rotZ;
		const Vec3 fwd{ std::sin(yaw), std::cos(yaw), 0.0f };
		const Vec3 at = eng::RefPos(pc) + fwd * 80.0f + Vec3{ 0, 0, 90.0f };
		drops::Spray({ 0, pc->parentCell, blood::Type::kRed }, at, fwd, -fwd);
		Console_Print("Pulse Engine: test spray");
	}

	// ---------------------------------------------------------------------------------------------
	// Lifetime
	// ---------------------------------------------------------------------------------------------
	// One sample per 10 seconds of unpaused game time. Callback elapsed time includes
	// synchronous engine calls. The interval between callbacks includes the rest of the game.
	struct PerfWindow
	{
		double elapsed = 0.0, total = 0.0, peak = 0.0, liveTotal = 0.0;
		double previous = 0.0, intervals = 0.0;
		UInt32 frames = 0, samples = 0, hits = 0, deaths = 0;
	};
	PerfWindow g_perf;

	double TimerMS()
	{
		static const double scale = []() {
			LARGE_INTEGER hz{};
			QueryPerformanceFrequency(&hz);
			return 1000.0 / static_cast<double>(hz.QuadPart);
		}();
		LARGE_INTEGER t{};
		QueryPerformanceCounter(&t);
		return static_cast<double>(t.QuadPart) * scale;
	}

	void SamplePerformance(double start, double liveMS, float dt, UInt32 hits, UInt32 deaths)
	{
		auto& w = g_perf;
		const double ms = TimerMS() - start;
		w.total += ms;
		w.peak = std::max(w.peak, ms);
		w.liveTotal += liveMS;
		if (w.previous > 0.0 && start > w.previous) {
			w.intervals += start - w.previous;
			++w.samples;
		}
		w.previous = start;
		++w.frames;
		w.hits += hits;
		w.deaths += deaths;
		w.elapsed += dt;
		if (w.elapsed < 10.0) return;
		UInt32 bound = 0;
		for (const auto& slot : live::g_slots) bound += slot.live ? 1u : 0u;
		PE_LOG("perf: %.1fs | frame %.2f ms | plugin avg %.3f peak %.3f ms, animation avg %.3f ms | hits %u deaths %u | game decals %d mesh decals %u shortened %u | drops %u streams %u pending %u tasks %u | scans %u matched (last) %u slots %u uploads %u failed %u",
			w.elapsed, w.samples ? w.intervals / w.samples : 0.0, w.total / w.frames, w.peak, w.liveTotal / w.frames,
			w.hits, w.deaths, proj::SampleDecalCount(), static_cast<UInt32>(decals::g_decals.size()), decals::g_shortSplats,
			static_cast<UInt32>(proj::g_live.size() + drops::g_parts.size()), static_cast<UInt32>(streams::g_streams.size()),
			static_cast<UInt32>(drops::g_pending.size()), static_cast<UInt32>(g_tasks.size()), live::g_scans, live::g_listStats.matched,
			bound, live::g_uploads, live::g_uploadFailures);
		w = PerfWindow{};
		w.previous = start;
		live::g_scans = live::g_uploads = live::g_uploadFailures = decals::g_shortSplats = 0;
	}

	void ReleaseEverything()
	{
		drops::ReleaseAll();
		proj::ReleaseAll();
		surface::Clear();
		decals::ReleaseAll();
		water::ReleaseAll();
		melee::ReleaseAll();
		streams::ReleaseAll();
		for (auto& r : render::g_roots) render::ReleaseRoot(*r, false);
		render::g_roots.clear();
		live::Reset();
		woundtrace::state = woundtrace::State{};
		g_tasks.clear();
		g_deathTime.clear();
		g_perf = PerfWindow{};
		if (g_lockInit) {
			Locked lock;
			g_hitQueue.clear();
			g_repeatQueue.clear();
			g_hitFilter = burst::Filter{};
			g_deathQueue.clear();
			g_limbQueue.clear();
		}
	}

	struct CellStateMsg { TESObjectCELL* cell; UInt32 newState; UInt32 prevState; };

	void OnCellState(const CellStateMsg& m)
	{
		// 6 attached, 5 attaching; anything else: the cell is leaving the scene.
		if (m.newState == 6 || m.newState == 5) return;
		const bool nodeAlive = m.newState == 4;  // detaching: the scene graph still exists
		proj::PruneDecals(m.cell);
		drops::OnCellDetach(m.cell);
		surface::Clear(m.cell);
		decals::OnCellDetach(m.cell);
		water::OnCellDetach(m.cell);
		melee::OnCellDetach(m.cell);
		for (auto it = render::g_roots.begin(); it != render::g_roots.end();) {
			if ((*it)->cell == m.cell) {
				render::ReleaseRoot(**it, nodeAlive);
				it = render::g_roots.erase(it);
			} else {
				++it;
			}
		}
	}

	void Frame()
	{
		++g_frame;
		if (!g_inGame || !g_ready) return;
		if (eng::MenuMode()) { g_perf.previous = 0.0; return; }
		const float dt = eng::FrameSeconds();
		if (!(dt > 0.0f) || dt > 1.0f) { g_perf.previous = 0.0; return; }
		const bool timing = S().performanceLog != 0;
		const double start = timing ? TimerMS() : 0.0;
		g_now += dt;
		ReloadIfChanged();
		if (timing != (S().performanceLog != 0)) {
			g_perf = PerfWindow{};
			live::g_scans = live::g_uploads = live::g_uploadFailures = decals::g_shortSplats = 0;
		}
		if (S().testKey) {
			const bool down = (GetAsyncKeyState(S().testKey) & 0x8000) != 0;
			if (down && !g_testDown) TestHit();
			g_testDown = down;
		}
		// Keep both sides of the queue swap allocated across combat bursts.
		static std::vector<HitEvent> hits, repeats;
		static std::vector<UInt32> deaths;
		static std::vector<streams::LimbEvent> limbs;
		{
			Locked lock;
			hits.swap(g_hitQueue);
			repeats.swap(g_repeatQueue);
			deaths.swap(g_deathQueue);
			limbs.swap(g_limbQueue);
		}
		surface::Update();
		if (S().enabled) {
			for (UInt32 id : deaths)
				if (!g_deathTime.count(id)) g_deathTime[id] = g_now;
			// Hits first: the killing wound is remembered before the death asks for it.
			for (const auto& e : hits) ProcessHit(e);
			for (UInt32 id : deaths) ProcessDeath(id);
			streams::UpdateLimbs(limbs);
			if (S().woundTrace) {
				for (const auto& e : repeats) woundtrace::Event(e, "duplicate");
				woundtrace::AfterBurst();
			}
		}
		static double nextPrune = 0.0;
		if (g_deathTime.size() > 1024 && g_now >= nextPrune) {
			nextPrune = g_now + 5.0;
			for (auto it = g_deathTime.begin(); it != g_deathTime.end();) it = (g_now - it->second > 600.0) ? g_deathTime.erase(it) : std::next(it);
		}
		RunDueTasks();
		streams::UpdateStreams();
		proj::LaunchQueued();
		proj::UpdateFlight();
		int budget = S().raysPerFrame;
		proj::ProcessLandings(budget);
		proj::LogStats();
		drops::Update(dt, budget);
		decals::Update(dt);
		water::Update(dt);
		melee::UpdateRibbons();
		const double liveStart = start ? TimerMS() : 0.0;
		live::UpdateFrame();
		const double liveMS = start ? TimerMS() - liveStart : 0.0;
		render::UpdateRoots(dt);
		if (start && S().performanceLog) SamplePerformance(start, liveMS, dt, static_cast<UInt32>(hits.size()), static_cast<UInt32>(deaths.size()));
		hits.clear();
		repeats.clear();
		deaths.clear();
		limbs.clear();
	}

	NVSEMessagingInterface* g_messaging = nullptr;
	NVSEEventManagerInterface* g_events = nullptr;
	PluginHandle g_handle = kPluginHandle_Invalid;

	void OnImpact(TESObjectREFR* projectile, void* parameters)
	{
		proj::OnImpactEvent(projectile, parameters);
		if (g_ready && g_inGame && S().enabled) woundtrace::Impact(projectile, parameters);
	}

	// ShowOff NVSE registers OnProjectileImpact with xNVSE's flush-on-load flag: xNVSE drops every handler
	// of it, native ones included, as a save loads and on New Game. So the handler is set again after each.
	bool ListenToImpacts()
	{
		if (!g_events) return false;
		g_events->RemoveNativeEventHandler("ShowOff:OnProjectileImpact", OnImpact);
		return g_events->SetNativeEventHandler("ShowOff:OnProjectileImpact", OnImpact);
	}

	void MessageHandler(NVSEMessagingInterface::Message* msg)
	{
		switch (msg->type) {
		case NVSEMessagingInterface::kMessage_PostLoad:
			// ShowOff NVSE registers its events when it loads; every plugin has loaded by now.
			proj::g_haveShowOff = ListenToImpacts();
			PE_LOG(proj::g_haveShowOff ? "ShowOff NVSE found: listening to its OnProjectileImpact" : "ShowOff NVSE not found: drops fly as the plugin's own meshes");
			break;
		case NVSEMessagingInterface::kMessage_PostPostLoad:
			if (g_messaging && g_messaging->RegisterListener(g_handle, "JohnnyGuitarNVSE", JohnnyGuitarHandler))
				PE_LOG("JohnnyGuitarNVSE found: using its OnLimbGone events for stump streams");
			else
				PE_LOG("JohnnyGuitarNVSE not found: stump streams watch the dismembered limbs of hit actors");
			break;
		case NVSEMessagingInterface::kMessage_DeferredInit:
			g_rng = Rand(static_cast<std::uint32_t>(GetTickCount()) | 1u);
			if (!S().enabled) {
				PE_LOG("Pulse Engine - Blood Overhaul loaded, switched off in its settings");
				break;
			}
			proj::Resolve();
			vanilla::CollectImpacts();
			live::Install();
			melee::LoadBlacklist();
			ApplyAll();
			vanilla::LogTweaks();
			g_iniStamp = IniStamp();
			g_ready = true;
			PE_LOG("performance test: summaries %s, busy threshold %d, extra splats %.1f s, normal %.1f s",
				S().performanceLog ? "on" : "off", S().busyThreshold, S().busyLifetime, S().decalLifetime);
			PE_LOG("Pulse Engine - Blood Overhaul (New Vegas) %d.%d.%d loaded successfully", PE_VERSION >> 16, (PE_VERSION >> 8) & 0xFF, PE_VERSION & 0xFF);
			break;
		case NVSEMessagingInterface::kMessage_PostLoadGame:
		case NVSEMessagingInterface::kMessage_NewGame:
			ReleaseEverything();
			g_inGame = true;
			PE_LOG("wound/test 1.0.3 trace=%d animated=%d slots=%d VegasShadersModule=%d surface=%d",
				S().woundTrace, live::WoundsActive() ? 1 : 0, live::g_woundCount, GetModuleHandleA("VegasShaders.dll") ? 1 : 0, S().surfaceWounds);
			vanilla::RecheckSwitches();
			if (proj::g_haveShowOff && !ListenToImpacts()) PE_ERROR("ShowOff NVSE's OnProjectileImpact could not be listened to again after loading");
			break;
		case NVSEMessagingInterface::kMessage_PreLoadGame:
		case NVSEMessagingInterface::kMessage_ExitToMainMenu:
			ReleaseEverything();
			g_inGame = false;
			break;
		case NVSEMessagingInterface::kMessage_OnCellStateChange:
			if (msg->data && msg->dataLen >= sizeof(CellStateMsg)) OnCellState(*static_cast<CellStateMsg*>(msg->data));
			break;
		case NVSEMessagingInterface::kMessage_MainGameLoop:
			Frame();
			break;
		default:
			break;
		}
	}
}

// For other plugins: GetProcAddress(GetModuleHandleA("PulseEngine.dll"), "PulseEngine_GetVersion").
extern "C" __declspec(dllexport) UInt32 __cdecl PulseEngine_GetVersion() { return PE_VERSION; }

bool NVSEPlugin_Query(const NVSEInterface* nvse, PluginInfo* info)
{
	info->infoVersion = PluginInfo::kInfoVersion;
	info->name = "PulseEngine";
	info->version = PE_VERSION;
	if (nvse->isEditor) return false;
	if (nvse->runtimeVersion != RUNTIME_VERSION_1_4_0_525) {
		_ERROR("unsupported runtime %08X (addresses are for 1.4.0.525 only)", nvse->runtimeVersion);
		return false;
	}
	return true;
}

bool NVSEPlugin_Load(NVSEInterface* nvse)
{
	char path[MAX_PATH];
	GetModuleFileNameA(nullptr, path, MAX_PATH);
	if (char* slash = strrchr(path, '\\')) *(slash + 1) = 0;
	pe::g_dataPath = std::string(path) + "Data\\";
	pe::LoadSettings();
	if (!g_lockInit) {
		InitializeCriticalSection(&g_lock);
		g_lockInit = true;
	}

	g_messaging = static_cast<NVSEMessagingInterface*>(nvse->QueryInterface(kInterface_Messaging));
	g_handle = nvse->GetPluginHandle();
	if (!g_messaging || !g_messaging->RegisterListener(g_handle, "NVSE", MessageHandler)) {
		_ERROR("could not listen to xNVSE's messages - Pulse Engine is off");
		return true;
	}
	auto* events = static_cast<NVSEEventManagerInterface*>(nvse->QueryInterface(kInterface_EventManager));
	g_events = events;
	if (events && events->SetNativeEventHandler("OnDeath", OnDeathHandler)) _MESSAGE("OnDeath handler registered");
	else _ERROR("could not register the OnDeath handler (xNVSE too old?) - death streams and pools are off");
	if (events && events->SetNativeEventHandler("OnHit", OnHitHandler)) _MESSAGE("OnHit handler registered");
	else _ERROR("could not register the OnHit handler (xNVSE too old?) - blood on hits is off");
	return true;
}
