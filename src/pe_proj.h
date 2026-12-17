// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Engine projectiles and engine decals: Pulse Engine's own way of doing blood, in New Vegas.
//
// Drops are real projectiles from PulseEngine.esp, launched with the engine's projectile spawn
// (0x9BCA60, as ShowOff NVSE's SpawnTracingProjectile and lStewieAl's Tweaks call it). As Pulse Engine
// does, each launch first sets the record's speed (BGSProjectile +0x68). Their weapon's impacts paint
// nothing; the landing comes through ShowOff NVSE's "ShowOff:OnProjectileImpact" event and the plugin
// paints what Pulse Engine would (pe_drops.h Paint), as engine decals through the decal manager
// (DecalManager::AddGeometryDecal, 0x4A10D0, as NewVegasDrivables and itr-nvse place theirs):
//   * on objects: type 2 with no target, from the landing into the surface, so the engine finds the
//     geometry itself, the way its blood spray decals are placed (decompiled BGSDecalManager::AddDecal);
//   * on terrain, which that search skips: the land under the landing, picked with NiPick, given a
//     BGSDecalNode if it has none, then a simple decal (NewVegasDrivables' tyre marks).
// Pools and wall splatters stay the plugin's meshes (pools follow the ground; wall splatters must run
// down the wall, and an engine decal's turn on a wall cannot be set from here).
//
// Without ShowOff NVSE or PulseEngine.esp the drops fly as the plugin's own meshes (pe_drops.h).
#pragma once

#include "pe_drops.h"

#include <deque>

namespace pe::proj
{
	// Form IDs in PulseEngine.esp (tools/make_esp.py).
	constexpr UInt32 kIdWeapon = 0x802, kProjBase = 0x900, kTxstBase = 0xA00;
	constexpr int kSlots = 18, kShapes = 21;

	// The first projectile slot of each drop kind (make_esp.py PROJECTILES order).
	inline int FirstSlot(drops::Kind k)
	{
		static const int first[static_cast<int>(drops::Kind::kCount)] = { 0, 3, 5, 7, 9, 11, 13, 15, 16, 17 };
		return first[static_cast<int>(k)];
	}

	struct Info
	{
		drops::Kind kind = drops::Kind::kFlyer;
		int record = 0;
		blood::Type blood = blood::Type::kRed;
	};

	inline bool g_haveShowOff = false;  // the impact event is ours
	inline bool g_haveEsp = false;
	inline TESForm* g_weapon = nullptr;
	inline UInt32 g_weaponID = 0;
	inline TESForm* g_proj[3][kSlots] = {};
	inline float g_gravity[3][kSlots] = {};  // as the records ship
	inline void* g_txst[3][kShapes] = {};
	inline std::unordered_map<const TESForm*, Info> g_byBase;

	inline int BloodIndex(blood::Type b) { return b == blood::Type::kInsect ? 1 : (b == blood::Type::kGlow ? 2 : 0); }

	inline bool Active() { return g_haveShowOff && g_haveEsp && S().engineProjectiles; }
	inline bool EngineDecals() { return Active() && S().engineDecals; }

	// Counts for the log ([Debug] iLevel=1): where drops go between launch and splat.
	struct Stats
	{
		UInt32 launched = 0, launchFailed = 0, events = 0, landings = 0, lost = 0, water = 0, onActor = 0, painted = 0;
		UInt32 decalAsked = 0, decalMade = 0, decalNone = 0, decalNoTarget = 0, decalNoTxst = 0;
	};
	inline Stats g_stats;
	inline double g_statsAt = 0.0;

	// Call at DeferredInit.
	inline void Resolve()
	{
		g_haveEsp = false;
		g_byBase.clear();
		DataHandler* dh = DataHandler::Get();
		const UInt8 mod = dh ? dh->GetModIndex("PulseEngine.esp") : 0xFF;
		if (mod == 0xFF) {
			PE_LOG("projectiles: PulseEngine.esp is not loaded; drops fly as the plugin's own meshes");
			return;
		}
		const auto form = [mod](UInt32 local) { return LookupFormByID((static_cast<UInt32>(mod) << 24) | local); };
		g_weapon = form(kIdWeapon);
		if (!g_weapon || g_weapon->typeID != kFormType_TESObjectWEAP) {
			PE_ERROR("projectiles: PulseEngine.esp has no drop weapon at %02X%06X", mod, kIdWeapon);
			return;
		}
		g_weaponID = g_weapon->refID;
		for (int b = 0; b < 3; ++b) {
			for (int s = 0; s < kSlots; ++s) {
				TESForm* p = form(kProjBase + b * 0x20 + s);
				if (!p || p->typeID != kFormType_BGSProjectile) {
					PE_ERROR("projectiles: PulseEngine.esp is missing projectile %02X%06X", mod, kProjBase + b * 0x20 + s);
					return;
				}
				g_proj[b][s] = p;
				g_gravity[b][s] = eng::At<float>(p, 0x64);
			}
			for (int t = 0; t < kShapes; ++t) {
				TESForm* x = form(kTxstBase + b * 0x20 + t);
				g_txst[b][t] = x && x->typeID == kFormType_BGSTextureSet ? x : nullptr;
			}
		}
		for (int k = 0; k < static_cast<int>(drops::Kind::kCount); ++k) {
			const auto kind = static_cast<drops::Kind>(k);
			for (int r = 0; r < drops::SpecOf(kind).records; ++r)
				for (int b = 0; b < 3; ++b)
					g_byBase[g_proj[b][FirstSlot(kind) + r]] = { kind, r, b == 1 ? blood::Type::kInsect : (b == 2 ? blood::Type::kGlow : blood::Type::kRed) };
		}
		g_haveEsp = true;
		PE_LOG("projectiles: PulseEngine.esp at %02X, %d projectile records; %s", mod, 3 * kSlots,
			g_haveShowOff ? "drops fly as engine projectiles" : "ShowOff NVSE's impact event is missing, so drops fly as the plugin's own meshes");
	}

	// Bullet-hit drops fall harder with the menu's gravity (Pulse Engine's ApplyGravity).
	inline void ApplyGravity()
	{
		if (!g_haveEsp) return;
		const float factor = std::max(0.05f, S().particleGravity);
		for (int k = 0; k < static_cast<int>(drops::Kind::kCount); ++k) {
			const auto kind = static_cast<drops::Kind>(k);
			const bool menu = drops::SpecOf(kind).menuGravity;
			for (int r = 0; r < drops::SpecOf(kind).records; ++r)
				for (int b = 0; b < 3; ++b) {
					const int s = FirstSlot(kind) + r;
					eng::At<float>(g_proj[b][s], 0x64) = g_gravity[b][s] * (menu ? factor : 1.0f);
				}
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Launching and flight
	// ---------------------------------------------------------------------------------------------
	struct Pt3 { float x, y, z; };

	struct Live
	{
		Info info;
		UInt32 owner = 0;
		TESObjectCELL* cell = nullptr;
		Vec3 last, dir;
		float scale = 1.0f, travelled = 0.0f;
		double born = 0.0;
	};
	inline std::unordered_map<UInt32, Live> g_live;  // by the projectile's reference ID

	inline TESObjectREFR* Spawn(TESForm* projectile, const Vec3& at, float rotZ, float rotX, TESObjectCELL* cell)
	{
		// (projectile, source actor, combat controller, source weapon, position, rotZ, rotX, 0, 0, 0,
		// ignore gravity, angular momentum Z, angular momentum X, cell). No source actor: a drop that
		// strikes someone is no one's attack.
		const Pt3 pos{ at.x, at.y, at.z };
		return CdeclCall<TESObjectREFR*>(0x9BCA60, projectile, static_cast<void*>(nullptr), static_cast<void*>(nullptr), g_weapon, pos, rotZ, rotX, 0u, 0u, 0u,
			false, 0.0f, 0.0f, cell);
	}

	inline bool SpawnNow(drops::Kind kind, int record, const drops::Source& src, const Vec3& origin, const Vec3& dir, float speed, float scale)
	{
		if (!src.cell) return false;
		TESForm* projectile = g_proj[BloodIndex(src.blood)][FirstSlot(kind) + std::min(record, drops::SpecOf(kind).records - 1)];
		// The engine applies a projectile's record speed at launch, so each launch sets it first.
		eng::At<float>(projectile, 0x68) = speed;
		const Vec3 d = Normalize(dir);
		TESObjectREFR* ref = Spawn(projectile, origin, std::atan2(d.x, d.y), -std::asin(Clamp(d.z, -1.0f, 1.0f)), src.cell);
		if (!ref) {
			++g_stats.launchFailed;
			return false;
		}
		++g_stats.launched;
		ref->scale = scale;
		if (void* node = eng::RefNiNode(ref)) eng::At<float>(node, 0x64) = scale;
		Live l;
		l.info = g_byBase[projectile];
		l.owner = src.owner;
		l.cell = src.cell;
		l.last = origin;
		l.dir = d;
		l.scale = scale;
		l.born = g_now;
		g_live[ref->refID] = l;
		return true;
	}

	// Spawning an engine projectile loads its model and makes its physics body, so a burst of 30 in one
	// frame was a visible hitch. Launches queue here and go out a few per frame; ones that waited too
	// long (the wound has moved on) are dropped.
	struct Request
	{
		drops::Kind kind;
		int record;
		drops::Source src;
		Vec3 origin, dir;
		float speed, scale;
		double at;
	};
	inline std::deque<Request> g_queue;

	inline bool Launch(drops::Kind kind, int record, const drops::Source& src, const Vec3& origin, const Vec3& dir, float speed, float scale)
	{
		const int cap = std::min(S().maxParticles, S().maxEngineDrops);
		if (!src.cell || static_cast<int>(g_live.size() + g_queue.size()) >= cap) return false;
		g_queue.push_back({ kind, record, src, origin, dir, speed, scale, g_now });
		return true;
	}

	inline void LaunchQueued()
	{
		int budget = std::max(1, S().launchesPerFrame);
		while (!g_queue.empty() && budget > 0) {
			Request r = g_queue.front();
			g_queue.pop_front();
			if (g_now - r.at > 0.25) continue;
			SpawnNow(r.kind, r.record, r.src, r.origin, r.dir, r.speed, r.scale);
			--budget;
		}
	}

	// Each frame: follow every drop in flight (its direction for the landing, a stump drop's shrink).
	inline void UpdateFlight()
	{
		const Settings& s = S();
		for (auto it = g_live.begin(); it != g_live.end();) {
			TESForm* f = LookupFormByID(it->first);
			if (!f || (f->typeID < kFormType_MissileProjectile || f->typeID > kFormType_FlameProjectile) || (f->flags & 0x20) || g_now - it->second.born > 8.0) {
				it = g_live.erase(it);
				continue;
			}
			auto* ref = static_cast<TESObjectREFR*>(f);
			Live& l = it->second;
			const Vec3 pos = eng::RefPos(ref);
			const Vec3 step = pos - l.last;
			const float len = Length(step);
			if (len > 0.01f) {
				l.dir = step * (1.0f / len);
				l.travelled += len;
				l.last = pos;
			}
			if (l.info.kind == drops::Kind::kStump || l.info.kind == drops::Kind::kStumpPainter) {
				const float progress = Clamp(l.travelled / std::max(1.0f, s.stumpShrinkDistance), 0.0f, 1.0f);
				const float scale = l.scale * (1.0f + (s.stumpShrinkTo - 1.0f) * progress);
				ref->scale = scale;
				if (void* node = eng::RefNiNode(ref)) eng::At<float>(node, 0x64) = scale;
			}
			++it;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Landings
	// ---------------------------------------------------------------------------------------------
	struct Landing
	{
		UInt32 projectile = 0;
		const TESForm* base = nullptr;
		Vec3 pos, contact;
		UInt32 material = 0;
		UInt32 hit = 0;
		bool hitActor = false;
		TESObjectCELL* cell = nullptr;
	};
	inline std::vector<Landing> g_landings;

	// ShowOff NVSE's "ShowOff:OnProjectileImpact" (main thread, as the projectile registers a new
	// impact): the projectile, then { source, weapon, what it hit }. Copy only.
	inline void OnImpactEvent(TESObjectREFR* projectile, void* /*parameters*/)
	{
		++g_stats.events;
		if (!projectile || !projectile->baseForm || !g_byBase.count(projectile->baseForm)) return;
		Landing l;
		l.projectile = projectile->refID;
		l.base = projectile->baseForm;
		l.cell = projectile->parentCell;
		l.pos = eng::RefPos(projectile);
		// Projectile +0x88: its impacts; the first: +0x00 what it hit, +0x04 where, +0x10 the contact
		// normal, +0x20 material (JIP's ImpactData).
		if (void* impact = eng::At<void*>(projectile, 0x88)) {
			l.pos = { eng::At<float>(impact, 0x04), eng::At<float>(impact, 0x08), eng::At<float>(impact, 0x0C) };
			l.contact = { eng::At<float>(impact, 0x10), eng::At<float>(impact, 0x14), eng::At<float>(impact, 0x18) };
			l.material = eng::At<UInt32>(impact, 0x20);
			if (auto* hit = eng::At<TESObjectREFR*>(impact, 0x00)) {
				l.hit = hit->refID;
				l.hitActor = hit->typeID == kFormType_Character || hit->typeID == kFormType_Creature;
			}
		}
		if (g_landings.size() < 512) g_landings.push_back(l);
	}

	// ---------------------------------------------------------------------------------------------
	// Engine decals
	// ---------------------------------------------------------------------------------------------
	constexpr UInt32 kAddr_DecalManager = 0x11C57F8, kAddr_AddDecal = 0x4A10D0, kAddr_DecalCtor = 0x4A37B0;
	constexpr UInt32 kVtbl_BGSDecalNode = 0x1023734;

	// JIP's Decal (0x7C).
	struct alignas(4) Decal
	{
		float worldPos[3];     // 00
		float rotation[3];     // 0C
		float point18[3];      // 18
		void* actor;           // 24
		void* node;            // 28
		UInt32 unk2C;          // 2C
		void* textureSet;      // 30
		SInt32 index;          // 34
		float width, height;   // 38
		float depth;           // 40
		float rng44;           // 44
		TESObjectCELL* cell;   // 48
		float parallaxScale;   // 4C
		void* skinnedDecal;    // 50
		float specular;        // 54
		float epsilon;         // 58
		float placementRadius; // 5C
		float color[3];        // 60
		UInt32 hitLocationFlags;  // 6C
		UInt8 whichUVQuadrant, byte71, byte72, isParallax, isAlphaTest, alphaBlend, parallaxPasses, modelSpace, forceFade, twoSided;  // 70
		UInt8 pad7A[2];
	};
	static_assert(sizeof(Decal) == 0x7C, "Decal");

	inline void* DecalManager() { return *reinterpret_cast<void**>(kAddr_DecalManager); }
	// DecalManager +0x08: its decals (first, last, count; node: next, prev, data).
	inline UInt32 DecalCount(void* mgr) { return eng::At<UInt32>(mgr, 0x10); }

	// The game owns these objects. Drop expired handles without dereferencing them.
	// Even before expiry verify the node, object and lifetime before ending a capped mark.
	struct OwnedDecal
	{
		void* node;
		void* decal;
		TESObjectCELL* cell;
		float life;
		double until;
	};
	inline std::unordered_map<std::uint64_t, std::deque<OwnedDecal>> g_ownedDecals;
	inline double g_pruneAt = 0.0;
	inline void PruneDecals(TESObjectCELL* detached = nullptr)
	{
		if (g_ownedDecals.empty() || (!detached && g_now < g_pruneAt)) return;
		if (!detached) g_pruneAt = g_now + 5.0;
		for (auto it = g_ownedDecals.begin(); it != g_ownedDecals.end();) {
			auto& q = it->second;
			q.erase(std::remove_if(q.begin(), q.end(), [detached](const OwnedDecal& d) {
				return d.until <= g_now || (detached && d.cell == detached);
			}), q.end());
			if (q.empty()) it = g_ownedDecals.erase(it);
			else ++it;
		}
	}

	inline bool IsLiveDecal(void* mgr, const OwnedDecal& d)
	{
		if (d.until <= g_now) return false;
		int guard = 0;
		for (void* node = eng::At<void*>(mgr, 0x08); node && guard < 20000; node = eng::At<void*>(node, 0x00), ++guard)
			if (node == d.node) return eng::At<void*>(node, 0x08) == d.decal && eng::At<float>(d.decal, 0x08) == d.life;
		return false;
	}

	// Performance samples include the whole game decal list, even when no drops land.
	inline int SampleDecalCount()
	{
		__try {
			void* mgr = DecalManager();
			return mgr ? static_cast<int>(DecalCount(mgr)) : -1;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return -1;
		}
	}

	// Terrain: the land under a point, its geometry under the point, and a BGSDecalNode beside it
	// (NewVegasDrivables' GroundDecalTarget / ResolveDecalGeometry).
	struct NiPickRaw
	{
		UInt8 raw[0x34];
	};
	inline bool IsTriGeometry(void* obj) { return obj && (ThisStdCall<void*>(eng::VFunc(obj, 0x20), obj) || ThisStdCall<void*>(eng::VFunc(obj, 0x24), obj)); }
	inline bool HasDecalNode(void* parent)
	{
		if (!parent || !eng::IsNode(parent)) return false;
		const UInt16 n = eng::ChildSlots(parent);
		for (UInt16 i = 0; i < n; ++i)
			if (void* c = eng::Child(parent, i))
				if (eng::At<UInt32>(c, 0) == kVtbl_BGSDecalNode) return true;
		return false;
	}
	inline void* ResolveDecalGeometry(void* geometry)
	{
		if (!IsTriGeometry(geometry)) return nullptr;
		void* parent = eng::Parent(geometry);
		if (HasDecalNode(parent)) return geometry;
		void* memory = parent ? CdeclCall<void*>(eng::kAddr_NiAlloc, 0xB4u) : nullptr;
		return memory && ThisStdCall<void*>(0x4EE120, memory, parent, false) ? geometry : nullptr;
	}
	inline void* TerrainTarget(const Vec3& at)
	{
		void* tes = *reinterpret_cast<void**>(eng::kAddr_TES);
		if (!tes) return nullptr;
		float xy[2] = { at.x, at.y };
		void* land = ThisStdCall<void*>(0x457620, tes, xy);
		if (!land) return nullptr;
		if (IsTriGeometry(land)) return ResolveDecalGeometry(land);
		NiPickRaw pick;
		ThisStdCall<void>(0xE98F20, &pick, 0u, 8u);
		eng::IncRef(land);
		eng::At<void*>(&pick, 0x14) = land;
		const float start[3] = { at.x, at.y, at.z + 48.0f }, direction[3] = { 0.0f, 0.0f, -96.0f };
		void* best = nullptr;
		float bestRadius = -1.0f;
		if (ThisStdCall<bool>(0xE98E20, &pick, start, direction, false)) {
			void** results = eng::At<void**>(&pick, 0x1C);
			const UInt32 count = eng::At<UInt32>(&pick, 0x28);
			for (UInt32 i = 0; results && i < count && i < 64; ++i) {
				void* r = results[i];
				void* geom = r ? eng::At<void*>(r, 0x00) : nullptr;
				if (!IsTriGeometry(geom) || std::fabs(eng::At<float>(r, 0x10) - at.z) > 16.0f) continue;
				const float* bound = eng::WorldBound(geom);
				const float radius = bound ? bound[3] : 0.0f;
				if (radius > bestRadius) { best = geom; bestRadius = radius; }
			}
		}
		ThisStdCall<void>(0xE98FA0, &pick);
		return ResolveDecalGeometry(best);
	}

	inline int ShapeIndex(decals::Shape shape, int variant)
	{
		switch (shape) {
		case decals::Shape::kDot: return variant;
		case decals::Shape::kBigDot: return 3 + variant;
		case decals::Shape::kFlyer: return 5 + variant;
		case decals::Shape::kHeavy: return 13 + variant;
		case decals::Shape::kStump: return 17 + variant;
		default: return -1;
		}
	}

	// Places Pulse Engine's mark as an engine decal. False when it could not (the caller then lays a mesh).
	inline bool PlaceUnguarded(const decals::Request& rq, bool onObject)
	{
		void* mgr = DecalManager();
		if (!mgr) return false;
		const int variant = g_rng.I(0, decals::Variants(rq.shape) - 1);
		const int shape = ShapeIndex(rq.shape, variant);
		void* textureSet = shape >= 0 ? g_txst[BloodIndex(rq.blood)][shape] : nullptr;
		if (!textureSet) {
			++g_stats.decalNoTxst;
			return false;
		}
		float lo, hi;
		decals::SizeRange(rq.shape, variant, lo, hi);
		const float size = g_rng.R(lo, hi) * rq.sizeScale;
		const Vec3 n = Normalize(rq.normal);
		alignas(16) Decal d;
		std::memset(&d, 0, sizeof(d));
		ThisStdCall<void>(kAddr_DecalCtor, &d);
		void* target = nullptr;
		int type = 2;
		Vec3 at = rq.pos + n * 4.0f, facing = -n;
		if (!onObject) {
			target = TerrainTarget(rq.pos);
			if (!target) {
				++g_stats.decalNoTarget;
				return false;
			}
			type = 1;
			at = rq.pos + n * 0.5f;
			facing = n;
		}
		d.worldPos[0] = at.x; d.worldPos[1] = at.y; d.worldPos[2] = at.z;
		d.rotation[0] = d.point18[0] = facing.x;
		d.rotation[1] = d.point18[1] = facing.y;
		d.rotation[2] = d.point18[2] = facing.z;
		d.actor = nullptr;
		d.node = target;
		d.textureSet = textureSet;
		d.index = -1;
		d.width = d.height = size;
		d.depth = std::max(16.0f, size * 0.5f);
		d.rng44 = g_rng.R(0.0f, 2.0f * kPi);
		d.cell = rq.cell;
		d.epsilon = 180.0f;
		// The engine's own spacing test (Pulse Engine's t_decalSpacing): a decal closer to another than
		// their combined size over sqrt(this) is dropped.
		d.placementRadius = rq.spacing > 0.002f ? 1.0f / (rq.spacing * rq.spacing) : 0.0f;
		d.color[0] = d.color[1] = d.color[2] = 1.0f;
		d.whichUVQuadrant = 4;  // the whole texture (0..3 would take a quarter of it)
		d.alphaBlend = 1;
		const UInt32 before = DecalCount(mgr);
		++g_stats.decalAsked;
		ThisStdCall<void>(kAddr_AddDecal, mgr, &d, static_cast<UInt32>(type), true);
		const UInt32 after = DecalCount(mgr);
		if (after <= before) {  // spaced out or no surface: nothing made, nothing to do
			++g_stats.decalNone;
			return true;
		}
		g_stats.decalMade += after - before;
		// The last (after - before) nodes were just added. No per-impact scratch vector.
		const std::uint64_t key = (static_cast<std::uint64_t>(rq.owner) << 8) | static_cast<std::uint64_t>(rq.ownerKind);
		auto* q = rq.limited && rq.owner ? &g_ownedDecals[key] : nullptr;
		void* node = eng::At<void*>(mgr, 0x0C);
		for (UInt32 i = before; i < after && node; ++i, node = eng::At<void*>(node, 0x04)) {
			if (void* decal = eng::At<void*>(node, 0x08)) {
				const float life = decals::SplatLifetime(rq.life, i);
				eng::At<float>(decal, 0x08) = life;
				if (q) q->push_back({ node, decal, rq.cell, life, g_now + life });
			}
		}
		if (q) {
			const int cap = decals::CapFor(rq.ownerKind);
			while (cap > 0 && static_cast<int>(q->size()) > cap) {
				const OwnedDecal old = q->front();
				q->pop_front();
				if (IsLiveDecal(mgr, old)) eng::At<float>(old.decal, 0x10) = old.life + 1.0f;
			}
		}
		return true;
	}

	inline bool PlaceGuarded(const decals::Request& rq, bool onObject, bool& ok)
	{
		__try {
			ok = PlaceUnguarded(rq, onObject);
			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	inline bool g_decalsBroken = false;
	inline bool PlaceEngineDecal(const decals::Request& rq, bool onObject)
	{
		if (g_decalsBroken) return false;
		bool ok = false;
		if (!PlaceGuarded(rq, onObject, ok)) {
			g_decalsBroken = true;
			PE_ERROR("engine decals: placing one faulted; splats are the plugin's meshes for this session");
			return false;
		}
		return ok;
	}

	// Pulse Engine's landing (PaintLanding), from an engine projectile's impact.
	inline void ProcessLandings(int& rayBudget)
	{
		PruneDecals();
		if (g_landings.empty()) return;
		static std::vector<Landing> landings;
		landings.swap(g_landings);
		for (const Landing& l : landings) {
			++g_stats.landings;
			auto found = g_live.find(l.projectile);
			Live live;
			if (found != g_live.end()) {
				live = found->second;
				g_live.erase(found);
			} else {
				auto info = g_byBase.find(l.base);
				if (info == g_byBase.end()) {
					++g_stats.lost;
					continue;
				}
				live.info = info->second;
				live.cell = l.cell;
			}
			if (!l.cell || !eng::CellObjectNode(l.cell)) {
				++g_stats.lost;
				continue;
			}
			drops::Particle p;
			p.kind = live.info.kind;
			p.blood = live.info.blood;
			p.cell = l.cell;
			p.owner = live.owner;
			p.vel = live.dir * 300.0f;
			// Into water: a splash, and nothing on the bed below.
			if (l.material == 8) {
				++g_stats.water;
				drops::Splash(p, l.pos);
				continue;
			}
			// On someone: nothing, as in Pulse Engine.
			if (l.hitActor || l.material == 6 || l.material == 10 || l.material == 11) {
				++g_stats.onActor;
				continue;
			}
			// Drips and splash crowns never paint. Skip their surface probes.
			if (p.kind == drops::Kind::kDrip || p.kind == drops::Kind::kSplash) continue;
			++g_stats.painted;
			// The surface: a short ray along the drop's path, else the contact normal, else facing it.
			Vec3 normal = -live.dir;
			const float cl = Length(l.contact);
			if (cl > 0.5f && cl < 1.5f) normal = l.contact * (1.0f / cl);
			if (rayBudget > 6) {  // reserve enough for PlacePending to run even in a burst
				--rayBudget;
				if (auto h = eng::RayCastOnce(l.pos - live.dir * 6.0f, l.pos + live.dir * 6.0f, g_collisionLayer, true); h && h->hasNormal) normal = h->normal;
			}
			if (Dot(normal, live.dir) > 0.0f) normal = -normal;
			drops::g_landingOnObject = l.hit != 0;
			drops::Paint(p, l.pos, normal);
		}
		landings.clear();
	}

	// Every 10 s while anything happened, at [Debug] iLevel=1.
	inline void LogStats()
	{
		if (g_peTrace < 1 || g_now - g_statsAt < 10.0) return;
		g_statsAt = g_now;
		const Stats& t = g_stats;
		if (!t.launched && !t.launchFailed && !t.events) return;
		PE_LOG("projectiles (10 s): launched %u, failed %u, in flight %u | impact events %u, ours %u, lost %u, water %u, on actors %u, painted %u",
			t.launched, t.launchFailed, static_cast<UInt32>(g_live.size()), t.events, t.landings, t.lost, t.water, t.onActor, t.painted);
		PE_LOG("engine decals (10 s): asked %u, made %u, none made %u, no terrain target %u, no texture set %u%s",
			t.decalAsked, t.decalMade, t.decalNone, t.decalNoTarget, t.decalNoTxst, g_decalsBroken ? " (switched off after a fault)" : "");
		g_stats = Stats{};
	}

	inline void ReleaseAll()
	{
		g_queue.clear();
		g_live.clear();
		g_landings.clear();
		g_ownedDecals.clear();
		g_pruneAt = g_statsAt = g_now;
		g_stats = Stats{};
	}
}
