// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Blood on the world. Pulse Engine hands its drops' landings to Fallout 4's decal system through
// impact records; New Vegas' decal manager has no safe call for that from a plugin, so the marks are
// the plugin's own flat meshes laid on the surface (the DBF port's technique), with Pulse Engine's
// textures, sizes and rules: per-actor caps, a rate limit, spacing, splat variety, wall splatters
// turned upright and animated, and pools that spread under the dead.
#pragma once

#include "pe_live.h"
#include "pe_render.h"

#include <list>

namespace pe::decals
{
	enum class Shape { kDot, kBigDot, kFlyer, kHeavy, kStump, kWall, kPool };

	// Whose decal it is, for the per-actor caps: the drop kind that painted it.
	enum class Owner : std::uint8_t { kFlyer, kBouncer, kDeathStream, kStump, kMeleeBouncer, kWeaponDrip, kOther };

	struct Decal
	{
		render::NodeSet ns;
		TESObjectCELL* cell = nullptr;
		Vec3 pos, normal;
		double born = 0.0;
		float size = 1.0f, age = 0.0f, life = 0.0f, fadeOut = -1.0f;  // fadeOut >= 0: being removed
		Shape shape = Shape::kDot;
		int liveSlot = -1;  // pool slot, released when the pool goes
		std::uint64_t ownerKey = 0;
	};
	inline std::list<Decal> g_decals;  // stable addresses: the per-actor caps point into it

	inline RateBudget g_rate;
	inline double g_nextUpdate = 0.0;
	inline UInt32 g_shortSplats = 0;

	// Only change the lifetime of a new mark. Never shorten another mod's decals
	// or revisit engine pointers for this budget. A dedicated life wins (walls, pools).
	inline float SplatLifetime(float dedicated, std::size_t resident)
	{
		if (dedicated > 0.0f) return dedicated;
		const Settings& s = S();
		if (s.busyThreshold > 0 && resident >= static_cast<std::size_t>(s.busyThreshold) && s.busyLifetime < s.decalLifetime) {
			++g_shortSplats;
			return s.busyLifetime;
		}
		return s.decalLifetime;
	}
	inline std::unordered_map<std::uint64_t, std::deque<Decal*>> g_owned;  // per actor and kind, oldest first

	inline int CapFor(Owner o)
	{
		switch (o) {
		case Owner::kMeleeBouncer: return S().maxMeleeDecalsPerActor;
		case Owner::kWeaponDrip: return S().maxWeaponDripDecals;
		default: return S().maxDecalsPerActor;
		}
	}

	// Each landing beyond the rate leaves no mark (Pulse Engine's TakeDecalSlot).
	inline bool TakeSlot() { return g_rate.Take(1, S().decalsPerSecond) > 0; }

	inline std::string ModelFor(Shape shape, blood::Type b, int variant)
	{
		const std::string dir = render::kDir + "Decals\\";
		char name[64];
		switch (shape) {
		case Shape::kWall: sprintf_s(name, "LiveWall%02d.nif", variant); return dir + name;
		case Shape::kPool: sprintf_s(name, "LivePool%02d.nif", variant); return dir + name;
		default: break;
		}
		const char* stem = shape == Shape::kDot ? "Dot" : shape == Shape::kBigDot ? "DotBig" : shape == Shape::kFlyer ? "Splat" : shape == Shape::kHeavy ? "Heavy" : "Stump";
		sprintf_s(name, "%s%s%d.nif", blood::Suffix(b), stem, variant + 1);
		return dir + name;
	}
	inline int Variants(Shape shape)
	{
		switch (shape) {
		case Shape::kDot: return 3;
		case Shape::kBigDot: return 2;
		case Shape::kFlyer: return 8;
		default: return 4;
		}
	}
	// Pulse Engine's decal record sizes (min and max width, square), before its scale settings.
	inline void SizeRange(Shape shape, int variant, float& lo, float& hi)
	{
		switch (shape) {
		case Shape::kDot: lo = variant == 0 ? 4.0f : 6.0f; hi = variant == 0 ? 10.0f : 14.0f; break;
		case Shape::kBigDot: lo = 40.0f; hi = 64.0f; break;
		case Shape::kFlyer: lo = 12.0f * S().flyerDecalScale; hi = 22.0f * S().flyerDecalScale; break;
		case Shape::kHeavy: lo = 26.0f * S().flyerDecalScale; hi = 40.0f * S().flyerDecalScale; break;
		case Shape::kStump: lo = 8.0f * S().stumpDecalScale; hi = 16.0f * S().stumpDecalScale; break;
		case Shape::kWall: lo = 34.0f; hi = 68.0f; break;
		default: lo = hi = 84.0f; break;
		}
	}

	inline void Remove(Decal& d)
	{
		if (d.liveSlot >= 0 && d.shape == Shape::kPool) live::EndPool(d.liveSlot);
		if (d.ns.root) render::ReleaseDecal(d.cell, d.ns);
		d.cell = nullptr;
	}

	inline void ForgetOwned(Decal* d)
	{
		if (!d->ownerKey) return;
		auto it = g_owned.find(d->ownerKey);
		if (it == g_owned.end()) return;
		auto& q = it->second;
		q.erase(std::remove(q.begin(), q.end(), d), q.end());
		if (q.empty()) g_owned.erase(it);
	}

	// Is there already a mark here this new one would only crowd? `spacing` is Pulse Engine's: a
	// share of the two marks' combined size (the engine's default is a quarter).
	inline bool Crowded(TESObjectCELL* cell, const Vec3& pos, float size, float spacing)
	{
		if (spacing <= 0.002f) return false;
		int looked = 0;
		for (auto it = g_decals.rbegin(); it != g_decals.rend() && looked < 96; ++it, ++looked) {
			if (it->cell != cell || it->fadeOut >= 0.0f || it->shape == Shape::kPool) continue;
			const float reach = (it->size + size) * 0.5f * spacing;
			if (Dist2(it->pos, pos) < reach * reach) return true;
		}
		return false;
	}

	// The mark's axes. Floors and ceilings: any turn. Walls: the texture's bottom (local -Y) points
	// down the wall, leaning up to `tilt` radians, so splatters run downward (Pulse Engine's
	// PrepareDecal turn).
	inline void Frame(const Vec3& normal, bool upright, float tilt, Vec3& x, Vec3& y, Vec3& z)
	{
		z = Normalize(normal);
		if (upright && std::fabs(z.z) < 0.9f) {
			const Vec3 down = Normalize(Vec3{ 0, 0, -1 } - z * Dot(Vec3{ 0, 0, -1 }, z), { 0, 0, -1 });
			y = -down;
			x = Cross(y, z);
			if (tilt != 0.0f) {
				const float c = std::cos(tilt), s = std::sin(tilt);
				const Vec3 nx = x * c + y * s, ny = y * c - x * s;
				x = nx;
				y = ny;
			}
			return;
		}
		Vec3 u, v;
		Basis(z, u, v);
		const float a = g_rng.R(0.0f, 2.0f * kPi), c = std::cos(a), s = std::sin(a);
		x = u * c + v * s;
		y = Cross(z, x);
	}

	// Lays a 9 x 9 pool grid over the ground: each vertex is dropped onto the floor below it, so a
	// pool follows the terrain instead of floating over a dip or sinking into a bump.
	inline void ConformPool(Decal& d, const float m[9], int& budget)
	{
		void* data = d.ns.data;
		if (!data) return;
		const int n = eng::At<UInt16>(data, 0x08);
		float* v = eng::At<float*>(data, 0x20);
		if (!v || n < 4) return;
		for (int i = 0; i < n; ++i) {
			const Vec3 local{ v[i * 3], v[i * 3 + 1], 0.0f };
			const Vec3 world = d.pos + MulMatrix(m, local * d.size);
			float dz = 0.0f;
			if (budget > 0) {
				--budget;
				if (auto h = eng::RayCastWorld(world + d.normal * 12.0f, world - d.normal * 24.0f, g_collisionLayer))
					if (h->layer != eng::kL_Water) dz = Dot(h->pos - world, d.normal);
			}
			v[i * 3 + 2] = Clamp(dz, -20.0f, 12.0f) / d.size + 0.15f / d.size;
		}
		eng::At<UInt16>(data, 0x0E) |= 0x0001;  // vertices changed
	}

	struct Request
	{
		TESObjectCELL* cell = nullptr;
		Vec3 pos, normal;
		Shape shape = Shape::kDot;
		blood::Type blood = blood::Type::kRed;
		float sizeScale = 1.0f;
		float spacing = 0.25f;
		float life = 0.0f;
		float tilt = 0.0f;  // walls
		int variant = -1;   // live slot for walls / pools
		UInt32 owner = 0;
		Owner ownerKind = Owner::kOther;
		bool limited = false;
	};

	inline bool Place(const Request& rq, int& budget)
	{
		if (!rq.cell || !eng::CellObjectNode(rq.cell)) return false;
		if (static_cast<int>(g_decals.size()) >= S().maxDecals + 64) return false;
		const bool liveShape = rq.shape == Shape::kWall || rq.shape == Shape::kPool;
		const int variant = liveShape ? rq.variant : g_rng.I(0, Variants(rq.shape) - 1);
		if (variant < 0) return false;
		float lo, hi;
		SizeRange(rq.shape, variant, lo, hi);
		const float size = g_rng.R(lo, hi) * rq.sizeScale;
		if (Crowded(rq.cell, rq.pos, size, rq.spacing)) return false;
		Decal d;
		d.shape = rq.shape;
		if (!render::Acquire(ModelFor(rq.shape, rq.blood, variant), true, rq.shape == Shape::kPool, d.ns, true)) return false;
		d.cell = rq.cell;
		d.size = size;
		d.born = g_now;
		d.life = SplatLifetime(rq.life, g_decals.size());
		d.liveSlot = rq.shape == Shape::kPool ? variant : -1;
		Vec3 x, y, z;
		Frame(rq.normal, rq.shape == Shape::kWall || rq.shape == Shape::kFlyer, rq.tilt, x, y, z);
		d.normal = z;
		static std::uint32_t counter = 0;
		const float lift = (rq.shape == Shape::kPool ? 0.2f : 0.12f) + 0.02f * static_cast<float>(counter++ % 10);
		d.pos = rq.pos + z * lift;
		float m[9];
		BasisToMatrix(x, y, z, m);
		eng::SetLocalTransform(d.ns.root, d.pos, m, size);
		if (rq.shape == Shape::kPool) ConformPool(d, m, budget);
		render::SetAlpha(d.ns, 0.0f);
		if (rq.blood == blood::Type::kGlow && liveShape) render::SetEmissive(d.ns, 0.35f, 0.9f, 0.2f);
		if (!render::AttachDecal(rq.cell, d.ns)) {
			render::Recycle(d.ns, nullptr);
			return false;
		}
		g_nextUpdate = 0.0;
		g_decals.push_back(std::move(d));
		Decal* placed = &g_decals.back();
		// Each actor keeps only so many of each kind: a new one fades that actor's oldest.
		if (rq.limited && rq.owner) {
			const int cap = CapFor(rq.ownerKind);
			placed->ownerKey = (static_cast<std::uint64_t>(rq.owner) << 8) | static_cast<std::uint64_t>(rq.ownerKind);
			auto& q = g_owned[placed->ownerKey];
			q.push_back(placed);
			while (cap > 0 && static_cast<int>(q.size()) > cap) {
				Decal* old = q.front();
				q.pop_front();
				old->ownerKey = 0;
				if (old->fadeOut < 0.0f) old->fadeOut = 0.0f;
			}
		}
		return true;
	}

	inline float Alpha(const Decal& d)
	{
		const float fadeIn = Clamp(d.age / 0.08f, 0.0f, 1.0f);
		float a = fadeIn;
		if (d.life > 0.0f) a *= Clamp((d.life - d.age) / 4.0f, 0.0f, 1.0f);
		if (d.fadeOut >= 0.0f) a *= Clamp(1.0f - d.fadeOut, 0.0f, 1.0f);
		return a;
	}

	inline void Update(float dt)
	{
		if (g_decals.empty()) return;
		const int cap = S().maxDecals;
		if (static_cast<int>(g_decals.size()) > cap) {
			int live = 0;
			for (const auto& d : g_decals)
				if (d.fadeOut < 0.0f) ++live;
			for (auto& d : g_decals) {
				if (live <= cap) break;
				if (d.fadeOut < 0.0f) {
					d.fadeOut = 0.0f;
					--live;
				}
			}
		} else if (g_now < g_nextUpdate) {
			return;
		}
		// Fully visible meshes need no CPU work until the first fade is due.
		g_nextUpdate = g_now + 3600.0;
		for (auto it = g_decals.begin(); it != g_decals.end();) {
			Decal& d = *it;
			d.age = static_cast<float>(g_now - d.born);
			if (d.fadeOut >= 0.0f) d.fadeOut += dt;
			if (d.fadeOut >= 1.0f || (d.life > 0.0f && d.age >= d.life)) {
				ForgetOwned(&d);
				Remove(d);
				it = g_decals.erase(it);
				continue;
			}
			if (d.fadeOut >= 0.0f || d.age < 0.08f || d.age >= d.life - 4.0f)
				g_nextUpdate = 0.0;
			else
				g_nextUpdate = std::min(g_nextUpdate, d.born + d.life - 4.0);
			render::SetAlpha(d.ns, Alpha(d));
			++it;
		}
	}

	inline void OnCellDetach(TESObjectCELL* cell)
	{
		for (auto it = g_decals.begin(); it != g_decals.end();) {
			if (it->cell == cell) {
				ForgetOwned(&*it);
				Remove(*it);
				it = g_decals.erase(it);
			} else {
				++it;
			}
		}
	}

	inline void ReleaseAll()
	{
		for (auto& d : g_decals)
			if (d.cell) Remove(d);
		g_decals.clear();
		g_nextUpdate = 0.0;
		g_shortSplats = 0;
		g_owned.clear();
	}
}
