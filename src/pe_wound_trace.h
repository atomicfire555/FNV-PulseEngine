// Pulse Engine, New Vegas port. GPL-3.0-or-later, see LICENSE.
// Read-only diagnostics for short bursts. Counters and log output are main-thread only.
#pragma once

#include "pe_live.h"

namespace pe::woundtrace
{
	constexpr UInt32 kMaxImpacts = 96, kMaxEvents = 192;
	struct State
	{
		UInt32 impacts = 0, events = 0;
		UInt32 target = 0, followup = 0;
		double lastHit = 0.0;
		std::uint64_t lastSample = 0;
		bool fault = false;
	};
	inline State state;

	// ShowOff:OnProjectileImpact parameters are source, weapon, struck reference.
	// The first projectile contact can be for a different surface on multi-hit projectiles.
	// Use coordinates only if it names the same reference as the event.
	inline void Impact(TESObjectREFR* projectile, void* params)
	{
		if (!S().woundTrace || !projectile || !params || state.impacts >= kMaxImpacts) return;
		auto** args = static_cast<void**>(params);
		if (!args[0] || args[0] != eng::Player()) return;
		auto* weapon = static_cast<TESForm*>(args[1]);
		auto* target = static_cast<TESObjectREFR*>(args[2]);
		const bool actor = target && (target->typeID == kFormType_Character || target->typeID == kFormType_Creature);
		void* data = eng::At<void*>(projectile, 0x88);
		const bool known = data && target && eng::At<void*>(data, 0) == target;
		Vec3 p = eng::RefPos(projectile);
		if (known) p = { eng::At<float>(data, 4), eng::At<float>(data, 8), eng::At<float>(data, 12) };
		++state.impacts;
		PE_LOG("wound/impact %u tick=%u projectile=%08X target=%08X actor=%d weapon=%08X part=%d material=%d %s=%.2f,%.2f,%.2f",
			state.impacts, static_cast<UInt32>(GetTickCount()), projectile->refID, target ? target->refID : 0u, actor ? 1 : 0,
			weapon ? weapon->refID : 0u, known ? eng::At<int>(data, 0x24) : -1, known ? eng::At<int>(data, 0x20) : -1,
			known ? "contact" : "projectilePos", p.x, p.y, p.z);
	}

	// JIP Gamebryo types: NiGeometry::shaderProp, skinInstance; GeometryDecalShaderProperty
	// vtable from internal/class_vtbls.h. Count only exact matches, never retain node pointers.
	// This is an actor-subtree sample. Some renderer paths keep decals elsewhere.
	struct Counts
	{
		int nodes = 0, geometry = 0, skinned = 0, excluded = 0, decals = 0, skinDecals = 0;
		bool partial = false;
	};
	inline void Walk(void* obj, Counts& c, int depth)
	{
		if (!obj) return;
		if (depth > 48 || c.nodes >= 1024) { c.partial = true; return; }
		++c.nodes;
		if (eng::IsGeometry(obj)) {
			++c.geometry;
			const bool skin = eng::At<void*>(obj, 0xBC) != nullptr;
			if (skin) ++c.skinned;
			if (skin && (eng::At<UInt32>(obj, 0x30) & 0x400)) ++c.excluded;
			void* shader = eng::At<void*>(obj, 0xA8);
			if (shader && eng::At<UInt32>(shader, 0) == 0x10B9828) {
				++c.decals;
				if (skin) ++c.skinDecals;
			}
			return;
		}
		if (!eng::IsNode(obj)) return;
		const UInt16 n = eng::ChildSlots(obj);
		if (n > 1024) { c.partial = true; return; }
		for (UInt16 i = 0; i < n && !c.partial; ++i) Walk(eng::Child(obj, i), c, depth + 1);
	}
	inline bool TryWalk(void* root, Counts& counts)
	{
		__try {
			Walk(root, counts, 0);
			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	inline void Sample(void* root, const char* phase)
	{
		if (state.fault || !root || state.lastSample == g_frame) return;
		state.lastSample = g_frame;
		Counts c;
		if (!TryWalk(root, c)) {
			state.fault = true;
			PE_ERROR("wound/scene read failed, actor sampling suspended until next load");
			return;
		}
		PE_LOG("wound/scene %s target=%08X dt=%.2f geometry=%d skin=%d skinNoDecals=%d decalGeometry=%d skinnedDecalGeometry=%d partial=%d",
			phase, state.target, g_now - state.lastHit, c.geometry, c.skinned, c.excluded, c.decals, c.skinDecals, c.partial ? 1 : 0);
	}

	inline void Event(const burst::Hit& h, const char* result, int slot = -1, void* root = nullptr)
	{
		if (!S().woundTrace || state.events >= kMaxEvents || !eng::Player() || h.attacker != eng::Player()->refID) return;
		++state.events;
		PE_LOG("wound/hit %u frame=%u tick=%u %s target=%08X weapon=%08X projectile=%08X part=%d damage=%.2f flags=%08X pos=%.2f,%.2f,%.2f slot=%d keptByNewFilter=%d",
			state.events, static_cast<UInt32>(g_frame), h.tick, result, h.victim, h.weapon, h.projectile, h.location, h.damage, h.flags,
			h.pos.x, h.pos.y, h.pos.z, slot, h.rescued ? 1 : 0);
		if (!root) return;
		state.target = h.victim;
		state.lastHit = g_now;
		state.followup = 1;
		Sample(root, "hit");
	}

	// Sample the latest target only, twice after a burst. Resolve it afresh after motion or death.
	inline void AfterBurst()
	{
		if (!state.followup || !S().woundTrace || state.fault) return;
		if (g_now - state.lastHit < (state.followup == 1 ? 0.35 : 10.0)) return;
		auto* ref = eng::LiveRef(state.target, true);
		void* root = ref ? eng::RefNiNode(ref) : nullptr;
		if (root) Sample(root, "after");
		else PE_LOG("wound/scene target=%08X unavailable", state.target);
		state.followup = state.followup == 1 ? 2 : 0;
	}
}
