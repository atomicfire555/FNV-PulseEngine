// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Melee engine: when a melee blow lands on an actor that bleeds, blood is thrown the way the blow
// drove them, an animated gash is cut where it landed (live gash slots, pe_live.h), a killing blow
// pours from the torso, and the weapon drips for a while, flinging drops as it swings and trailing a
// blood ribbon behind the blade.
//
// New Vegas differences: hits come from xNVSE's OnHit (melee = the weapon's type is hand to hand or
// melee, or no weapon); there is no power-attack flag, so a "heavy" blow is a critical or one that
// takes a quarter of the victim's health; the ribbon is the plugin's own strip mesh whose vertices
// are rewritten each frame (Pulse Engine bends the bones of a skinned temporary effect). First-person
// drips and ribbon (experimental and off by default in Pulse Engine) are not ported.
#pragma once

#include "pe_streams.h"

#include <fstream>

namespace pe::melee
{
	constexpr float kDripPoll = 0.05f;
	constexpr int kRibbonSegments = 24;  // as many as the mesh has (tools/make_assets.py)

	inline std::unordered_set<UInt32> g_blacklist;  // weapons that never trigger melee blood

	// Data\NVSE\Plugins\PulseEngine_MeleeBlacklist.ini: lines "Plugin.esp|0x00ABCDEF".
	inline void LoadBlacklist()
	{
		g_blacklist.clear();
		std::ifstream file(g_dataPath + "NVSE\\Plugins\\PulseEngine_MeleeBlacklist.ini");
		if (!file) return;
		DataHandler* dh = DataHandler::Get();
		std::string line;
		while (std::getline(file, line)) {
			line = line.substr(0, line.find_first_of(";#"));
			const auto bar = line.find('|');
			if (bar == std::string::npos || !dh) continue;
			auto trim = [](std::string t) {
				const auto a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
				return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
			};
			const std::string plugin = trim(line.substr(0, bar));
			const UInt8 index = dh->GetModIndex(plugin.c_str());
			if (index == 0xFF) continue;
			const UInt32 local = static_cast<UInt32>(std::strtoul(trim(line.substr(bar + 1)).c_str(), nullptr, 16)) & 0x00FFFFFF;
			g_blacklist.insert((static_cast<UInt32>(index) << 24) | local);
		}
		PE_TRACE("melee: %u weapons blacklisted", static_cast<unsigned>(g_blacklist.size()));
	}

	inline bool PlayerInFirstPerson(TESObjectREFR* actor)
	{
		PlayerCharacter* pc = eng::Player();
		return actor == pc && !eng::At<bool>(pc, 0x64A);
	}

	// Where the blade is now and roughly how long it is: the weapon node's bound when it sits near
	// the node, else the node itself. False when no weapon shows.
	inline bool LocateBlade(TESObjectREFR* actor, Vec3& centre, float& reach)
	{
		void* root = eng::RefNiNode(actor);
		void* node = root ? eng::FindByName(root, "Weapon") : nullptr;
		if (!node) return false;
		const Vec3 grip = eng::WorldPos(node);
		const float* bound = eng::WorldBound(node);
		if (bound && bound[3] > 1.0f && Dist2({ bound[0], bound[1], bound[2] }, grip) < 80.0f * 80.0f) {
			centre = { bound[0], bound[1], bound[2] };
			reach = std::min(bound[3], 60.0f);
		} else {
			centre = grip;
			reach = 20.0f;
		}
		return true;
	}

	// ---------------------------------------------------------------------------------------------
	// The ribbon
	// ---------------------------------------------------------------------------------------------
	struct Sample
	{
		Vec3 at;
		double time;
	};
	struct Ribbon
	{
		render::NodeSet ns;
		TESObjectCELL* cell = nullptr;
		std::deque<Sample> samples;  // newest first
		double feedUntil = 0.0, endAt = 0.0, lastTime = -1.0;
		Vec3 last;
	};
	inline std::unordered_map<UInt32, Ribbon> g_ribbons;

	inline void ShapeRibbon(Ribbon& r, const Vec3& eye)
	{
		void* data = r.ns.data;
		if (!data || eng::At<UInt16>(data, 0x08) < kRibbonSegments * 2) return;
		float* v = eng::At<float*>(data, 0x20);
		const auto& samples = r.samples;
		const std::size_t count = samples.size();
		const float width = S().trailWidth;
		for (int i = 0; i < kRibbonSegments; ++i) {
			Vec3 point, across{ 0, 0, 0 };
			float w = 0.0f;
			if (count >= 2) {
				const float t = static_cast<float>(i) / static_cast<float>(kRibbonSegments - 1) * static_cast<float>(count - 1);
				const std::size_t j = std::min(static_cast<std::size_t>(t), count - 2);
				const float f = t - static_cast<float>(j);
				const auto at = [&](std::ptrdiff_t k) { return samples[static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(k, 0, static_cast<std::ptrdiff_t>(count) - 1))].at; };
				const std::ptrdiff_t j0 = static_cast<std::ptrdiff_t>(j);
				point = CatmullRom(at(j0 - 1), at(j0), at(j0 + 1), at(j0 + 2), f);
				const Vec3 ahead = CatmullRom(at(j0 - 1), at(j0), at(j0 + 1), at(j0 + 2), std::min(1.0f, f + 0.05f));
				const Vec3 behind = CatmullRom(at(j0 - 1), at(j0), at(j0 + 1), at(j0 + 2), std::max(0.0f, f - 0.05f));
				const Vec3 along = Normalize(ahead - behind, { 0, 0, 1 });
				// Face the camera: across the path, square to the line of sight.
				across = Normalize(Cross(along, eye - point), { 0, 0, 1 });
				w = width * std::sqrt(1.0f - static_cast<float>(i) / static_cast<float>(kRibbonSegments));
			} else {
				point = count ? samples[0].at : Vec3{};
			}
			const Vec3 a = point + across * (0.5f * w), b = point - across * (0.5f * w);
			v[i * 6 + 0] = a.x; v[i * 6 + 1] = a.y; v[i * 6 + 2] = a.z;
			v[i * 6 + 3] = b.x; v[i * 6 + 4] = b.y; v[i * 6 + 5] = b.z;
		}
		// A fixed, generous bound around the newest sample (the strip is in cell space).
		if (count) {
			eng::At<float>(data, 0x10) = samples[0].at.x;
			eng::At<float>(data, 0x14) = samples[0].at.y;
			eng::At<float>(data, 0x18) = samples[0].at.z;
			eng::At<float>(data, 0x1C) = 200.0f;
		}
		eng::At<UInt16>(data, 0x0E) |= 0x0001;  // vertices changed
	}

	inline void FeedRibbon(TESObjectREFR* actor, blood::Type b)
	{
		Ribbon& r = g_ribbons[actor->refID];
		r.feedUntil = g_now + kDripPoll * 2.0;
		r.endAt = g_now + S().trailLife + 0.5;
		if (!r.ns.root) {
			char model[64];
			sprintf_s(model, "Ribbon%s.nif", blood::Suffix(b));
			if (!render::Acquire(render::kDir + model, true, true, r.ns)) return;
			r.cell = actor->parentCell;
			const float ident[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
			eng::SetLocalTransform(r.ns.root, { 0, 0, 0 }, ident, 1.0f);
			if (!render::AttachDyn(r.cell, r.ns)) render::Recycle(r.ns, nullptr);
		}
	}

	inline void UpdateRibbons()
	{
		const Vec3 eye = eng::CameraPos();
		const Settings& s = S();
		for (auto it = g_ribbons.begin(); it != g_ribbons.end();) {
			Ribbon& r = it->second;
			TESObjectREFR* actor = eng::LiveRef(it->first, true);
			if (actor && g_now < r.feedUntil && actor->parentCell == r.cell) {
				Vec3 centre;
				float reach = 0.0f;
				if (LocateBlade(actor, centre, reach)) {
					// Only a swing draws: the blade must be moving fast.
					const float dt = static_cast<float>(g_now - r.lastTime);
					const float speed = r.lastTime >= 0.0 && dt > 1e-4f ? std::sqrt(Dist2(centre, r.last)) / dt : 0.0f;
					if (speed >= s.trailMinSpeed && (r.samples.empty() || Dist2(centre, r.samples.front().at) > 0.25f)) r.samples.push_front({ centre, g_now });
					r.last = centre;
					r.lastTime = g_now;
				}
			}
			while (!r.samples.empty() && g_now - r.samples.back().time > s.trailLife) r.samples.pop_back();
			while (r.samples.size() > 64) r.samples.pop_back();
			const bool done = !actor || !r.ns.root || actor->parentCell != r.cell || (g_now > r.endAt && r.samples.empty());
			if (done) {
				if (r.ns.root) render::ReleaseDyn(r.cell, r.ns);
				it = g_ribbons.erase(it);
				continue;
			}
			eng::SetHidden(r.ns.root, r.samples.size() < 2);
			ShapeRibbon(r, eye);
			++it;
		}
	}

	inline void ClearRibbon(UInt32 attacker)
	{
		auto it = g_ribbons.find(attacker);
		if (it == g_ribbons.end()) return;
		if (it->second.ns.root) render::ReleaseDyn(it->second.cell, it->second.ns);
		g_ribbons.erase(it);
	}

	// ---------------------------------------------------------------------------------------------
	// The dripping weapon
	// ---------------------------------------------------------------------------------------------
	struct Dripping
	{
		float left = 0.0f, total = 1.0f, trail = 0.0f;
		Vec3 last;
		bool sampled = false;
		blood::Type blood = blood::Type::kRed;
	};
	inline std::unordered_map<UInt32, Dripping> g_dripping;

	inline void Drip(UInt32 attacker)
	{
		auto found = g_dripping.find(attacker);
		if (found == g_dripping.end()) return;
		Dripping& d = found->second;
		TESObjectREFR* actor = eng::LiveRef(attacker, false);
		Vec3 centre;
		float reach = 20.0f;
		const bool blade = actor && actor->parentCell && !PlayerInFirstPerson(actor) && LocateBlade(actor, centre, reach);
		// Putting the weapon away wipes it: no more drips, and the ribbon goes at once.
		const bool sheathed = actor && !eng::IsWeaponOut(actor);
		if (sheathed) ClearRibbon(attacker);
		d.left -= kDripPoll;
		d.trail -= kDripPoll;
		if (!blade || sheathed || (d.left <= 0.0f && d.trail <= 0.0f)) {
			g_dripping.erase(found);
			return;
		}
		const Settings& s = S();
		const Dripping state = d;
		d.last = centre;
		d.sampled = true;
		if (state.trail > 0.0f && s.weaponTrail) FeedRibbon(actor, state.blood);
		if (state.left > 0.0f && s.weaponDrips) {
			const float share = state.left / std::max(0.1f, state.total);  // fades from 1 to 0
			const float wanted = s.weaponDripRate * share * (kDripPoll / 0.1f);
			int count = static_cast<int>(wanted);
			if (g_rng.F() < wanted - static_cast<float>(count)) ++count;
			for (int i = 0; i < count; ++i) {
				const float r = reach * 0.6f;
				const Vec3 origin = centre + Vec3{ (g_rng.F() - 0.5f) * r, (g_rng.F() - 0.5f) * r, (g_rng.F() - 0.5f) * r * 0.5f };
				const Vec3 swing = state.sampled ? (centre - state.last) * (1.0f / kDripPoll) : Vec3{};
				const Vec3 axis = Normalize({ swing.x * 0.004f, swing.y * 0.004f, swing.z * 0.004f - 1.0f });
				drops::WeaponDrips({ attacker, actor->parentCell, state.blood }, origin, axis, 1, Clamp(Length(swing) / 400.0f, 0.15f, 1.6f));
			}
		}
		After(kDripPoll, [attacker]() { Drip(attacker); });
	}

	inline void StartDrips(TESObjectREFR* attacker, blood::Type b)
	{
		const Settings& s = S();
		Dripping& d = g_dripping[attacker->refID];
		const bool fresh = d.left <= 0.0f && d.trail <= 0.0f;
		d.left = s.weaponDrips ? s.weaponDripSeconds : 0.0f;
		d.total = std::max(0.1f, s.weaponDripSeconds);
		d.trail = s.weaponTrail ? s.trailSeconds : 0.0f;
		d.blood = b;
		if (fresh) {
			const UInt32 id = attacker->refID;
			After(kDripPoll, [id]() { Drip(id); });
		}
	}

	// ---------------------------------------------------------------------------------------------
	// The blow
	// ---------------------------------------------------------------------------------------------
	struct Blow
	{
		TESObjectREFR* target;
		TESObjectREFR* attacker;
		Vec3 point;
		bool heavy, fatal, wasAlive, blade;
		blood::Type blood;
	};

	inline void OnBlow(const Blow& b)
	{
		const Settings& s = S();
		void* root = eng::RefNiNode(b.target);
		if (!root || !b.target->parentCell) return;
		Vec3 point = b.point;
		if (std::fabs(point.x) + std::fabs(point.y) + std::fabs(point.z) < 1.0f) {
			void* chest = eng::FindByName(root, "Bip01 Spine2");
			if (!chest) return;
			point = eng::WorldPos(chest);
		}
		const Vec3 from = eng::RefPos(b.attacker), to = eng::RefPos(b.target);
		const Vec3 drive = Normalize({ to.x - from.x, to.y - from.y, 0.0f }, { 1, 0, 0 });
		// Bouncers: a tight cone thrown down and away, the way the blow drove the victim, from lower
		// on the body than the blow, so they fall close around the victim.
		if (s.meleeSplatter) {
			Vec3 origin = point;
			if (void* hips = eng::FindByName(root, "Bip01 Pelvis")) origin.z += (eng::WorldPos(hips).z - origin.z) * s.meleeBouncerLower;
			const Vec3 axis = Normalize({ drive.x, drive.y, -s.meleeBouncerDrop });
			drops::MeleeBouncers({ b.target->refID, b.target->parentCell, b.blood }, origin, axis, s.meleeBouncerShare * (b.heavy ? s.meleeHeavyBouncers : 1.0f), s.meleeBouncerSpeed, s.meleeBouncerCone);
		}
		// The gash the engine just laid starts welling; the next blow gets the next slot.
		live::OnGash(b.blood);
		// A killing blow pours from the middle of the torso, toward the attacker.
		if (b.wasAlive && s.meleeDeathStreams) {
			void* torso = nullptr;
			for (const char* name : { "Bip01 Spine2", "Bip01 Spine1", "Bip01 Spine", "Bip01 Pelvis" })
				if (!torso) torso = eng::FindByName(root, name);
			if (torso) {
				const Vec3 middle = eng::WorldPos(torso);
				streams::RememberWound(b.target, middle, Normalize({ from.x - middle.x, from.y - middle.y, 0.0f }, { 1, 0, 0 }), s.meleeDeathSeconds);
			}
		}
		// Only a melee weapon, fists or (if allowed) claws carry blood away: a gun bash splatters but
		// neither drips nor trails.
		if (b.blade && (s.weaponDrips || s.weaponTrail)) StartDrips(b.attacker, b.blood);
	}

	inline void ReleaseAll()
	{
		for (auto& [id, r] : g_ribbons)
			if (r.ns.root) render::ReleaseDyn(r.cell, r.ns);
		g_ribbons.clear();
		g_dripping.clear();
	}

	inline void OnCellDetach(TESObjectCELL* cell)
	{
		for (auto it = g_ribbons.begin(); it != g_ribbons.end();) {
			if (it->second.cell == cell) {
				if (it->second.ns.root) render::ReleaseDyn(cell, it->second.ns);
				it = g_ribbons.erase(it);
			} else {
				++it;
			}
		}
	}
}
