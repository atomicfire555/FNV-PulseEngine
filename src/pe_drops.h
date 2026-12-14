// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Blood drops. Pulse Engine launches its drops as missile projectiles from its ESP. New Vegas has no
// safe way for a plugin to spawn projectiles at run time, so here every drop is a mesh the plugin
// flies itself under gravity and tests against the world with Havok rays (the DBF port's technique),
// with Pulse Engine's nine drop kinds, their record speeds, gravities, meshes and launch shapes, and
// its landing rules: what each kind paints, splat variety, wall splatters, stump pools, pools under
// the dead, caps per actor, the rate limits and water.
#pragma once

#include "pe_decals.h"
#include "pe_sounds.h"
#include "pe_water.h"

namespace pe::drops
{
	enum class Kind
	{
		kFlyer,         // spray along the bullet's path
		kDrip,          // falls from the wound
		kBouncer,       // thrown out of the wound in every direction
		kMeleeBouncer,  // thrown the way a melee blow drove the victim
		kWeaponDrip,    // shed by a bloody melee weapon
		kFountain,      // a death stream's thin drops
		kStump,         // a cut limb's thick stream
		kStumpPainter,  // the stump drop that always paints
		kPoolPainter,   // dropped under a settled corpse: a pool spreads where it lands
		kSplash,        // a water splash's crown (paints nothing)
		kCount
	};

	// Pulse Engine's projectile records: base speeds (one per record), gravity (times the engine's
	// 686 units/s^2), whether the menu's gravity scales them, and their meshes.
	struct Spec
	{
		float speeds[3];
		int records;
		float gravity[3];
		bool menuGravity;
		const char* models[3];
	};
	inline const Spec& SpecOf(Kind k)
	{
		static const Spec specs[static_cast<int>(Kind::kCount)] = {
			{ { 620, 760, 900 }, 3, { 0.8f, 0.8f, 0.8f }, true, { "DropletsHeavy", "DropletsMedium", "DropletsFine" } },
			{ { 70, 110, 0 }, 2, { 1.2f, 1.0f, 0 }, true, { "DripsHeavy", "DripsFine", nullptr } },
			{ { 90, 150, 0 }, 2, { 1.0f, 1.0f, 0 }, true, { "BouncersSlow", "BouncersFast", nullptr } },
			{ { 90, 150, 0 }, 2, { 1.0f, 1.0f, 0 }, false, { "BouncersSlow", "BouncersFast", nullptr } },
			{ { 190, 260, 0 }, 2, { 1.0f, 1.0f, 0 }, false, { "FountainThin", "FountainFine", nullptr } },
			{ { 190, 260, 0 }, 2, { 1.0f, 1.0f, 0 }, false, { "FountainThin", "FountainFine", nullptr } },
			{ { 70, 110, 0 }, 2, { 1.0f, 1.0f, 0 }, false, { "StumpThick", "StumpThick", nullptr } },
			{ { 90, 0, 0 }, 1, { 1.0f, 0, 0 }, false, { "StumpThick", nullptr, nullptr } },
			{ { 260, 0, 0 }, 1, { 1.0f, 0, 0 }, false, { "StumpThick", nullptr, nullptr } },
			{ { 100, 0, 0 }, 1, { 1.0f, 0, 0 }, false, { "BouncersSlow", nullptr, nullptr } },
		};
		return specs[static_cast<int>(k)];
	}

	inline water::Source SplashSource(Kind k)
	{
		switch (k) {
		case Kind::kFlyer: case Kind::kBouncer: case Kind::kMeleeBouncer: return water::Source::kDrop;
		case Kind::kFountain: return water::Source::kDeathStream;
		case Kind::kStump: case Kind::kStumpPainter: return water::Source::kStump;
		default: return water::Source::kNone;
		}
	}

	struct Particle
	{
		Kind kind = Kind::kFlyer;
		blood::Type blood = blood::Type::kRed;
		TESObjectCELL* cell = nullptr;
		UInt32 owner = 0;  // the actor whose blood it is (the attacker for weapon drips)
		Vec3 pos, vel, tested;
		float scale = 1.0f, age = 0.0f, life = 4.0f, gravity = kGravity, travelled = 0.0f;
		int record = 0;
		bool started = false, dead = false;
		render::NodeSet ns;
	};
	inline std::vector<Particle> g_parts;
	inline RateBudget g_dropBudget;
	inline std::size_t g_rayCursor = 0;

	struct Variation
	{
		float coneDegrees, scaleMin, scaleMax, speedMin, speedMax, spreadPower;
	};

	struct Source
	{
		UInt32 owner = 0;
		TESObjectCELL* cell = nullptr;
		blood::Type blood = blood::Type::kRed;
	};

	// Set by pe_proj.h while drops fly as engine projectiles and splats are engine decals.
	inline bool (*g_launchHook)(Kind kind, int record, const Source& src, const Vec3& origin, const Vec3& dir, float speed, float scale) = nullptr;
	inline bool (*g_engineDecalHook)(const decals::Request& rq, bool onObject) = nullptr;
	inline bool g_landingOnObject = false;  // the landing being painted struck an object (not terrain)

	inline std::string ModelFor(const Particle& p)
	{
		const Spec& sp = SpecOf(p.kind);
		const char* name = sp.models[std::min(p.record, sp.records - 1)];
		return render::kDir + "Drops\\" + blood::Suffix(p.blood) + name + ".nif";
	}

	// Each hit asks for fewer drops with distance, down to a quarter at the maximum.
	inline float DistanceFactor(const Vec3& at)
	{
		const Settings& s = S();
		PlayerCharacter* pc = eng::Player();
		if (!pc || s.maxDistance <= s.fullDetailDistance) return 1.0f;
		const float d = std::sqrt(Dist2(at, eng::RefPos(pc)));
		return 1.0f - 0.75f * Clamp((d - s.fullDetailDistance) / (s.maxDistance - s.fullDetailDistance), 0.0f, 1.0f);
	}

	inline int TakeFromBudget(int wanted) { return g_dropBudget.Take(wanted, S().maxPerSecond); }

	// Launches `count` drops of a kind from `origin` around `axis`. Returns how many flew.
	inline int LaunchGroup(Kind kind, int count, const Source& src, const Vec3& origin, const Vec3& axis, const Variation& v)
	{
		if (!src.cell || count <= 0 || src.blood == blood::Type::kNone) return 0;
		const Spec& sp = SpecOf(kind);
		const float cone = v.coneDegrees * kPi / 180.0f;
		const float gravityScale = sp.menuGravity ? std::max(0.05f, S().particleGravity) : 1.0f;
		int made = 0;
		for (int i = 0; i < count; ++i) {
			if (static_cast<int>(g_parts.size()) >= S().maxParticles) break;
			Particle p;
			p.kind = kind;
			p.blood = src.blood;
			p.cell = src.cell;
			p.owner = src.owner;
			p.record = g_rng.I(0, sp.records - 1);
			const float speed = sp.speeds[p.record] * g_rng.R(v.speedMin, std::max(v.speedMin, v.speedMax));
			p.pos = p.tested = origin;
			p.vel = RandomInCone(axis, cone, v.spreadPower) * speed;
			p.scale = g_rng.R(v.scaleMin, std::max(v.scaleMin, v.scaleMax));
			if (g_launchHook) {
				if (g_launchHook(kind, p.record, src, origin, p.vel, speed, p.scale)) ++made;
				continue;
			}
			p.gravity = kGravity * sp.gravity[p.record] * gravityScale;
			p.life = kind == Kind::kPoolPainter ? 2.0f : 4.0f;
			g_parts.push_back(std::move(p));
			++made;
		}
		return made;
	}

	// ---------------------------------------------------------------------------------------------
	// What each event throws (Pulse Engine's Droplets::Launch* functions)
	// ---------------------------------------------------------------------------------------------
	inline Variation BouncerVariation()
	{
		const Settings& s = S();
		return { s.bouncerConeDegrees, s.bouncerScaleMin, s.bouncerScaleMax, s.bouncerSpeedMin, s.bouncerSpeedMax, 2.0f };
	}
	inline Vec3 BouncerAxis(const Vec3& normal) { return Normalize({ normal.x, normal.y, normal.z + S().bouncerUpwardBias }); }
	inline Variation SprayVariation()
	{
		const Settings& s = S();
		const float distance = std::max(0.05f, s.flyerDistance);
		return { s.coneDegrees, s.scaleMin, s.scaleMax, s.speedMin * distance, s.speedMax * distance, 2.0f };
	}

	// A bullet hit: flyers stream out along the bullet's path in waves, drips fall from the wound,
	// bouncers leave its outward side.
	inline void Spray(const Source& src, const Vec3& point, const Vec3& direction, const Vec3& normal)
	{
		const Settings& s = S();
		if (!s.enabled || !s.particles || !src.cell) return;
		const float factor = DistanceFactor(point);
		const int sprayWanted = static_cast<int>(static_cast<float>(s.dropletCount) * factor);
		const int dripWanted = static_cast<int>(static_cast<float>(s.dripCount) * factor);
		const int bouncerWanted = static_cast<int>(static_cast<float>(s.bouncerCount) * factor);
		const int total = sprayWanted + dripWanted + bouncerWanted;
		const int granted = TakeFromBudget(total);
		if (granted <= 0) return;
		// A short budget shrinks every group evenly, so a hit never loses one entirely.
		const int spray = sprayWanted * granted / std::max(1, total);
		const int bouncers = bouncerWanted * granted / std::max(1, total);
		const int drips = granted - spray - bouncers;
		const Vec3 axis = Normalize(direction);
		// Flyers cross the body unseen and pour out of its back.
		const Vec3 sprayOrigin = point + axis * s.surfaceOffset;
		const Vec3 sprayAxis = Normalize({ axis.x, axis.y, axis.z + s.lift });
		constexpr float kWave = 0.03f;
		const int waves = std::clamp(static_cast<int>(s.streamSeconds / kWave), 1, std::max(1, spray));
		const int perWave = spray / waves;
		LaunchGroup(Kind::kFlyer, perWave + spray % waves, src, sprayOrigin, sprayAxis, SprayVariation());
		for (int wave = 1; wave < waves; ++wave)
			After(kWave * static_cast<float>(wave), [src, sprayOrigin, sprayAxis, perWave]() {
				if (eng::CellObjectNode(src.cell)) LaunchGroup(Kind::kFlyer, perWave, src, sprayOrigin, sprayAxis, SprayVariation());
			});
		// Drips leave with a little of the bullet's push, then mostly fall.
		const Vec3 dripAxis = Normalize({ axis.x * s.dripPush, axis.y * s.dripPush, -1.0f });
		LaunchGroup(Kind::kDrip, drips, src, point, dripAxis, { s.dripConeDegrees, s.dripScaleMin, s.dripScaleMax, 1.0f, 1.0f, 2.0f });
		if (LaunchGroup(Kind::kBouncer, bouncers, src, point, BouncerAxis(normal), BouncerVariation()) > 0) sounds::Play(sounds::Event::kShotBouncers, point);
	}

	// A share of a normal bouncer count on top of what a hit already threw: hard hits and kills.
	inline void ExtraBouncers(const Source& src, const Vec3& point, const Vec3& normal, float share)
	{
		const Settings& s = S();
		const int wanted = static_cast<int>(std::lround(static_cast<float>(s.bouncerCount) * share * DistanceFactor(point)));
		if (LaunchGroup(Kind::kBouncer, TakeFromBudget(wanted), src, point, BouncerAxis(normal), BouncerVariation()) > 0) sounds::Play(sounds::Event::kShotBouncers, point);
	}

	inline void MeleeBouncers(const Source& src, const Vec3& point, const Vec3& axis, float share, float speed, float cone)
	{
		const Settings& s = S();
		const int wanted = static_cast<int>(std::lround(static_cast<float>(s.bouncerCount) * share * DistanceFactor(point)));
		Variation v = BouncerVariation();
		v.speedMin *= speed;
		v.speedMax *= speed;
		v.coneDegrees = cone;
		if (LaunchGroup(Kind::kMeleeBouncer, TakeFromBudget(wanted), src, point, axis, v) > 0) sounds::Play(sounds::Event::kMeleeBouncers, point);
	}

	inline void Fountain(const Source& src, const Vec3& origin, const Vec3& axis, int count, float speedFactor)
	{
		const Settings& s = S();
		LaunchGroup(Kind::kFountain, TakeFromBudget(count), src, origin, axis, { s.deathConeDegrees, s.deathScaleMin, s.deathScaleMax, speedFactor * 0.85f, speedFactor * 1.15f, 2.0f });
	}
	inline void WeaponDrips(const Source& src, const Vec3& origin, const Vec3& axis, int count, float speedFactor)
	{
		const Settings& s = S();
		LaunchGroup(Kind::kWeaponDrip, TakeFromBudget(count), src, origin, axis, { s.deathConeDegrees, s.deathScaleMin, s.deathScaleMax, speedFactor * 0.85f, speedFactor * 1.15f, 2.0f });
	}
	inline void Stump(const Source& src, const Vec3& origin, const Vec3& axis, int count, float speedFactor)
	{
		const Settings& s = S();
		LaunchGroup(Kind::kStump, TakeFromBudget(count), src, origin, axis, { s.stumpConeDegrees, s.stumpScaleMin, s.stumpScaleMax, speedFactor * 0.85f, speedFactor * 1.15f, 2.0f });
	}
	inline void StumpPainter(const Source& src, const Vec3& origin, const Vec3& axis, float speedFactor)
	{
		const Settings& s = S();
		LaunchGroup(Kind::kStumpPainter, TakeFromBudget(1), src, origin, axis, { s.stumpConeDegrees, s.stumpScaleMin, s.stumpScaleMax, speedFactor * 0.85f, speedFactor * 1.15f, 2.0f });
	}
	// Straight down, outside the drop budget: one per corpse.
	inline void PoolPainter(const Source& src, const Vec3& origin)
	{
		LaunchGroup(Kind::kPoolPainter, 1, src, origin, { 0, 0, -1 }, { 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f });
	}

	// ---------------------------------------------------------------------------------------------
	// Landing
	// ---------------------------------------------------------------------------------------------
	struct Pending
	{
		decals::Request rq;
		bool fit = true;       // check the corners are on the surface first
		bool engine = false;   // an engine decal (pe_proj.h)
		bool onObject = false; // ... on an object rather than terrain
	};
	inline std::vector<Pending> g_pending;
	inline int g_stumpLandings = 0;

	// Do the mark's corners lie on the surface? (Engine decals clip to the geometry; these meshes
	// would overhang a ledge.) `budget` counts rays.
	inline bool FitsSurface(const Vec3& p, const Vec3& n, float size, int& budget)
	{
		Vec3 u, v;
		Basis(Normalize(n), u, v);
		const float r = size * 0.38f;
		const Vec3 corners[4] = { p + u * r + v * r, p + u * r - v * r, p - u * r + v * r, p - u * r - v * r };
		int ok = 0;
		for (const Vec3& q : corners) {
			if (budget <= 0) return false;
			--budget;
			auto h = eng::RayCastWorld(q + n * 3.0f, q - n * 4.0f, g_collisionLayer);
			if (h && h->layer != eng::kL_Water && std::fabs(Dot(h->pos - q, n)) < 2.0f) ++ok;
		}
		return ok >= 3;
	}

	inline void Paint(const Particle& p, const Vec3& at, const Vec3& normal)
	{
		const Settings& s = S();
		const bool isFlyer = p.kind == Kind::kFlyer;
		const bool isMeleeBouncer = p.kind == Kind::kMeleeBouncer;
		const bool isBouncer = isMeleeBouncer || p.kind == Kind::kBouncer;
		const bool isPainter = p.kind == Kind::kStumpPainter;
		const bool isStump = isPainter || p.kind == Kind::kStump;
		const bool isWeaponDrip = p.kind == Kind::kWeaponDrip;
		const bool isDeathStream = isWeaponDrip || p.kind == Kind::kFountain;
		const bool isPool = p.kind == Kind::kPoolPainter;
		if (p.kind == Kind::kDrip || p.kind == Kind::kSplash) return;  // drips and splash crowns paint nothing (as in Pulse Engine)

		decals::Request rq;
		rq.cell = p.cell;
		rq.pos = at;
		rq.normal = normal;
		rq.blood = p.blood;
		rq.owner = p.owner;

		// One pool under the corpse, spreading through a live slot. Never refused for blood near it.
		if (isPool) {
			if (normal.z < 0.6f) return;  // landed on something steep: no pool
			const int slot = live::StartPool(p.blood);
			if (slot < 0) return;
			rq.shape = decals::Shape::kPool;
			rq.variant = slot;
			rq.spacing = 0.0f;
			rq.life = s.poolLifetime;
			g_pending.push_back({ rq, false });
			PE_TRACE("pool: painting at %.0f %.0f %.0f (slot %d)", at.x, at.y, at.z, slot);
			return;
		}
		if ((isStump && !s.stumpStreamDecals) || (isDeathStream && !isWeaponDrip && !s.deathStreamDecals)) return;
		// Ordinary stump drops paint one landing in so many; painters always paint.
		if (isStump && !isPainter) {
			if (s.stumpDecalEvery <= 0 || (g_stumpLandings++ % s.stumpDecalEvery) != 0) return;
		}
		// Melee bouncers always paint: they are few hits' worth, and each one counts.
		if (!isMeleeBouncer && !decals::TakeSlot()) return;

		rq.shape = isStump ? decals::Shape::kStump : (isFlyer ? decals::Shape::kFlyer : decals::Shape::kDot);
		// A stream falls on one spot, so its marks are spread around it into a pool.
		if (isStump) {
			Vec3 t, b;
			Basis(Normalize(normal), t, b);
			const float reach = s.stumpPoolRadius * std::sqrt(g_rng.F());
			const float angle = g_rng.R(0.0f, 2.0f * kPi);
			rq.pos = at + t * (reach * std::cos(angle)) + b * (reach * std::sin(angle));
		}
		// The big round stains are for bouncers; flyers get heavy splats below instead.
		if (isBouncer && g_rng.F() * 100.0f < s.bigDropPercent) rq.shape = decals::Shape::kBigDot;
		// A flyer on a wall leaves an animated splatter that swells and starts to run.
		bool onWall = false;
		if (isFlyer && s.wallDrips && std::fabs(Normalize(normal).z) < s.wallSteepness) {
			const int slot = live::StartWall(p.owner, p.blood);
			if (slot >= 0) {
				rq.shape = decals::Shape::kWall;
				rq.variant = slot;
				onWall = true;
			}
		}
		if (isFlyer) {
			const float roll = g_rng.F() * 100.0f;
			if (onWall) {
				if (roll < s.largeWallPercent) rq.sizeScale = s.largeWallScale;
				else if (roll < s.largeWallPercent + s.mediumSplatPercent) rq.sizeScale = s.mediumSplatScale;
			} else if (roll < s.heavySplatPercent) {
				rq.shape = decals::Shape::kHeavy;
			} else if (roll < s.heavySplatPercent + s.mediumSplatPercent) {
				rq.sizeScale = s.mediumSplatScale;
			}
		}
		// Whose cap it counts against: flyers, bouncers, melee bouncers and weapon drips. Streams
		// limit themselves by how long they pour.
		rq.ownerKind = isFlyer ? decals::Owner::kFlyer : isMeleeBouncer ? decals::Owner::kMeleeBouncer : isBouncer ? decals::Owner::kBouncer :
			isStump ? decals::Owner::kStump : isWeaponDrip ? decals::Owner::kWeaponDrip : isDeathStream ? decals::Owner::kDeathStream : decals::Owner::kOther;
		rq.limited = isFlyer || isBouncer || isWeaponDrip;
		// Melee bouncers land close together; the usual spacing would drop most of them.
		rq.spacing = isMeleeBouncer ? 0.0f : (isStump ? s.stumpDecalSpacing : (isFlyer ? s.flyerDecalSpacing : 0.25f));
		rq.life = onWall ? s.wallLifetime : 0.0f;
		rq.tilt = onWall ? g_rng.R(-0.22f, 0.22f) : 0.0f;
		// Small dots fit anywhere; big marks are checked against ledges first. Engine decals clip to
		// the surface themselves.
		const bool big = rq.shape != decals::Shape::kDot;
		const bool engine = g_engineDecalHook && rq.shape != decals::Shape::kWall && rq.shape != decals::Shape::kPool;
		g_pending.push_back({ rq, big && !engine, engine, g_landingOnObject });
	}

	inline void PlacePending(int& budget)
	{
		std::size_t done = 0;
		for (; done < g_pending.size() && budget >= 6; ++done) {
			Pending& pd = g_pending[done];
			if (pd.engine && g_engineDecalHook && g_engineDecalHook(pd.rq, pd.onObject)) continue;
			if (pd.engine) pd.fit = pd.rq.shape != decals::Shape::kDot;  // falls back to a mesh
			if (pd.fit) {
				float lo, hi;
				decals::SizeRange(pd.rq.shape, 0, lo, hi);
				const float size = 0.5f * (lo + hi) * pd.rq.sizeScale;
				if (!FitsSurface(pd.rq.pos, pd.rq.normal, size, budget)) {
					// Too big for this spot: try it smaller once, as the DBF port does.
					pd.rq.sizeScale *= 0.55f;
					if (!FitsSurface(pd.rq.pos, pd.rq.normal, size * 0.55f, budget)) continue;
				}
			}
			decals::Place(pd.rq, budget);
		}
		g_pending.erase(g_pending.begin(), g_pending.begin() + done);
		if (g_pending.size() > 96) g_pending.erase(g_pending.begin(), g_pending.end() - 96);
	}

	// A water splash: surface blood and a small crown of drops.
	inline void Splash(const Particle& p, const Vec3& at)
	{
		const water::Source source = SplashSource(p.kind);
		if (!water::Rolls(source)) return;
		if (!water::AddSurface(p.cell, at, p.blood, source != water::Source::kDrop)) return;
		Source src{ p.owner, p.cell, p.blood };
		LaunchGroup(Kind::kSplash, g_rng.I(3, 6), src, at + Vec3{ 0, 0, 1.0f }, { 0, 0, 1 }, { 30.0f, 0.4f, 0.7f, 0.6f, 1.4f, 1.0f });
	}

	// ---------------------------------------------------------------------------------------------
	// Per frame
	// ---------------------------------------------------------------------------------------------
	inline void Update(float dt, int& budget)
	{
		const Settings& s = S();
		const std::size_t n = g_parts.size();
		if (g_rayCursor >= n) g_rayCursor = 0;
		// Rays go round-robin from a moving start, so in a heavy fight no drop waits for long.
		for (std::size_t k = 0; k < n; ++k) {
			Particle& p = g_parts[(g_rayCursor + k) % n];
			if (p.dead) continue;
			if (!p.started) {
				if (!render::Acquire(ModelFor(p), false, false, p.ns) || !render::AttachDyn(p.cell, p.ns)) {
					if (p.ns.root) render::Recycle(p.ns, nullptr);
					p.dead = true;
					continue;
				}
				p.started = true;
			}
			p.age += dt;
			if (p.age >= p.life || !eng::CellObjectNode(p.cell)) {
				p.dead = true;
				continue;
			}
			p.vel.z -= p.gravity * dt;
			const Vec3 step = p.vel * dt;
			p.pos = p.pos + step;
			p.travelled += Length(step);
			if (budget > 0) {
				--budget;
				auto hit = eng::RayCastWorld(p.tested, p.pos, g_collisionLayer);
				if (hit) {
					const Vec3 normal = hit->hasNormal ? hit->normal : Normalize(-p.vel, { 0, 0, 1 });
					p.dead = true;  // Splash can add particles and reallocate g_parts
					if (hit->layer == eng::kL_Water) Splash(p, hit->pos);
					else Paint(p, hit->pos, normal);
					continue;
				}
				p.tested = p.pos;
			}
			// A stump drop shrinks the further it has flown.
			float scale = p.scale;
			if (p.kind == Kind::kStump || p.kind == Kind::kStumpPainter) {
				const float progress = Clamp(p.travelled / std::max(1.0f, s.stumpShrinkDistance), 0.0f, 1.0f);
				scale = p.scale * (1.0f + (s.stumpShrinkTo - 1.0f) * progress);
			}
			float m[9];
			AlongMatrix(p.vel, m);
			eng::SetLocalTransform(p.ns.root, p.pos, m, std::max(0.01f, scale));
		}
		g_rayCursor += std::max<std::size_t>(1, n / 3);
		for (auto& p : g_parts)
			if (p.dead && p.started) {
				render::ReleaseDyn(p.cell, p.ns);
				p.started = false;
			}
		g_parts.erase(std::remove_if(g_parts.begin(), g_parts.end(), [](const Particle& p) { return p.dead; }), g_parts.end());
		PlacePending(budget);
	}

	inline void OnCellDetach(TESObjectCELL* cell)
	{
		for (auto& p : g_parts)
			if (p.cell == cell) {
				if (p.started) render::ReleaseDyn(cell, p.ns);
				p.started = false;
				p.dead = true;
			}
		g_parts.erase(std::remove_if(g_parts.begin(), g_parts.end(), [](const Particle& p) { return p.dead; }), g_parts.end());
		g_pending.erase(std::remove_if(g_pending.begin(), g_pending.end(), [cell](const Pending& pd) { return pd.rq.cell == cell; }), g_pending.end());
	}

	inline void ReleaseAll()
	{
		for (auto& p : g_parts)
			if (p.started) render::ReleaseDyn(p.cell, p.ns);
		g_parts.clear();
		g_pending.clear();
	}
}
