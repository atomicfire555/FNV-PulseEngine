// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Streams, kills and pools (Pulse Engine's DeathStream and BloodPool):
//   * every hit on a living actor remembers its wound in the nearest bone's own space, so it moves
//     with the ragdoll; when the actor dies, a pulsing fountain pours from the killing wound;
//   * a cut-off limb pours a steady stream from its stump, thinning to drips;
//   * hard hits, kills and one-shot kills throw extra bouncers;
//   * once a corpse has settled, a pool spreads from under it.
// Kills come from xNVSE's OnDeath; limbs from JohnnyGuitarNVSE's OnLimbGone when it is installed,
// otherwise by watching hit actors' dismembered-limb data (both as in the DBF port).
#pragma once

#include "pe_drops.h"

namespace pe::streams
{
	constexpr float kTickSeconds = 0.04f;
	constexpr float kStumpDripPoint = 3.0f;      // below 1 / this of its flow a stump turns to drips
	constexpr float kFirstPaintSeconds = 0.1f;
	constexpr float kPaintedShare = 0.75f;
	constexpr double kKillWindow = 3.0;           // how recent the killing wound must be
	constexpr UInt32 kDeathLimb = 0xFF;

	// ---------------------------------------------------------------------------------------------
	// Wounds in bone space
	// ---------------------------------------------------------------------------------------------
	struct Wound
	{
		UInt32 actor = 0;
		std::string bone;      // resolved by name each time: the actor's 3D can be rebuilt
		Vec3 point, normal;    // in the bone's frame, unscaled
		float scale = 1.0f;    // the bone's size when the wound was made
		float seconds = 0.0f;  // a stream's own longest run (melee kills), 0 for the usual
		bool valid = false;
	};

	// Weapons, hair, clothing and the camera hang off the skeleton too.
	inline bool IsBodyBone(const char* name)
	{
		static const char* const notBody[] = { "Weapon", "WEAPON", "AnimObject", "Camera", "Cloth", "CLOTH", "Hair", "Prn", "Quiver", "Holster", "Bip01 L Finger", "Bip01 R Finger", "Arrow" };
		if (!name || !*name) return false;
		for (const char* part : notBody)
			if (std::strstr(name, part)) return false;
		return std::strncmp(name, "Bip01", 5) == 0 || std::strstr(name, "Bone") || std::strstr(name, "bone");
	}

	inline void NearestBone(void* obj, const Vec3& p, void*& best, float& bestD2, int depth)
	{
		if (!obj || depth > 64 || !eng::IsNode(obj)) return;
		if (IsBodyBone(eng::Name(obj))) {
			const float d2 = Dist2(eng::WorldPos(obj), p);
			if (d2 < bestD2) {
				bestD2 = d2;
				best = obj;
			}
		}
		const UInt16 n = eng::ChildSlots(obj);
		for (UInt16 i = 0; i < n; ++i) NearestBone(eng::Child(obj, i), p, best, bestD2, depth + 1);
	}

	inline bool MakeWound(TESObjectREFR* actor, const Vec3& point, const Vec3& normal, Wound& w, float seconds = 0.0f)
	{
		void* root = actor ? eng::RefNiNode(actor) : nullptr;
		if (!root) return false;
		void* skeleton = eng::FindByName(root, "Bip01");
		void* bone = nullptr;
		float best = 1e30f;
		NearestBone(skeleton ? skeleton : root, point, bone, best, 0);
		if (!bone) return false;
		const float* r = eng::WorldRot(bone);
		const float scale = eng::WorldScale(bone);
		w.actor = actor->refID;
		w.bone = eng::Name(bone);
		w.point = MulTransposed(r, point - eng::WorldPos(bone)) * (1.0f / scale);
		w.normal = MulTransposed(r, normal);
		w.scale = scale;
		w.seconds = seconds;
		w.valid = true;
		return true;
	}

	inline bool WoundInWorld(const Wound& w, TESObjectREFR*& actor, Vec3& origin, Vec3& normal)
	{
		actor = eng::LiveRef(w.actor, true);
		void* root = actor ? eng::RefNiNode(actor) : nullptr;
		void* bone = root ? eng::FindByName(root, w.bone.c_str()) : nullptr;
		if (!bone || !actor->parentCell || !eng::CellObjectNode(actor->parentCell)) return false;
		const float* r = eng::WorldRot(bone);
		normal = MulMatrix(r, w.normal);
		origin = eng::WorldPos(bone) + MulMatrix(r, w.point) * w.scale;
		return true;
	}

	inline bool IsKilled(TESObjectREFR* actor)
	{
		const UInt32 life = eng::LifeState(actor);
		return life == 1 || life == 2;  // dying, dead
	}

	// ---------------------------------------------------------------------------------------------
	// Streams
	// ---------------------------------------------------------------------------------------------
	struct Stream
	{
		Wound wound;
		std::uint64_t key = 0;
		double start = 0.0, next = 0.0;
		bool stump = false;
		int paintsLeft = 0;
		float nextPaint = 0.0f, paintInterval = 1.0f;
		int perTick = 1;
		float upward = 0.0f, duration = 1.0f, pulseRate = 1.0f, phase = 0.0f;
		blood::Type blood = blood::Type::kRed;
	};
	inline std::vector<Stream> g_streams;
	inline std::unordered_set<std::uint64_t> g_bledOut;  // each wound gets one stream

	inline std::uint64_t Key(UInt32 actor, UInt32 limb) { return (static_cast<std::uint64_t>(actor) << 8) | limb; }

	// Two waves at unrelated rates drift in and out of step, so gushes never fall into a regular
	// beat: from about 0.1 to 1 (Pulse Engine's Gush).
	inline float Gush(const Stream& s, float elapsed)
	{
		const float angle = 2.0f * kPi * s.pulseRate * elapsed;
		return 0.55f + 0.45f * (0.65f * std::sin(angle) + 0.35f * std::sin(angle * 1.73f + s.phase));
	}

	inline bool Claim(std::uint64_t key)
	{
		int active = 0;
		for (const auto& s : g_streams)
			if (!s.stump) ++active;
		const bool stump = (key & 0xFF) != kDeathLimb;
		if ((!stump && active >= S().deathMaxStreams) || !g_bledOut.insert(key).second) return false;
		return true;
	}

	inline void Start(Wound&& w, std::uint64_t key, bool stump, float secondsMin, float secondsMax, int perTick, float upward, blood::Type b)
	{
		Stream s;
		s.wound = std::move(w);
		s.key = key;
		s.start = s.next = g_now;
		s.stump = stump;
		s.paintsLeft = stump ? S().stumpMaxDecals : 0;
		s.nextPaint = kFirstPaintSeconds;
		s.perTick = perTick;
		s.upward = upward;
		s.duration = g_rng.R(secondsMin, secondsMax);
		s.paintInterval = s.duration * kPaintedShare / static_cast<float>(std::max(1, s.paintsLeft));
		s.pulseRate = g_rng.R(S().deathPulsesMin, S().deathPulsesMax);
		s.phase = g_rng.R(0.0f, 2.0f * kPi);
		s.blood = b;
		g_streams.push_back(std::move(s));
	}

	inline void UpdateStreams()
	{
		for (auto it = g_streams.begin(); it != g_streams.end();) {
			Stream& s = *it;
			const float elapsed = static_cast<float>(g_now - s.start);
			if (elapsed >= s.duration || !S().enabled) {
				it = g_streams.erase(it);
				continue;
			}
			if (g_now < s.next) {
				++it;
				continue;
			}
			s.next = g_now + kTickSeconds;
			TESObjectREFR* actor = nullptr;
			Vec3 origin, normal;
			if (!WoundInWorld(s.wound, actor, origin, normal)) {
				it = g_streams.erase(it);
				continue;
			}
			const drops::Source src{ actor->refID, actor->parentCell, s.blood };
			const Vec3 axis = Normalize({ normal.x, normal.y, normal.z + s.upward });
			const float progress = elapsed / s.duration;
			const float fade = 1.0f - progress * progress;
			if (s.stump) {
				// Flows evenly like a tap, then slows to a drip as it closes.
				if (g_rng.F() < fade * kStumpDripPoint) {
					const int count = std::max(1, static_cast<int>(std::lround(static_cast<float>(s.perTick) * fade)));
					drops::Stump(src, origin, axis, count, 0.6f + 0.4f * fade);
				}
				if (s.paintsLeft > 0 && elapsed >= s.nextPaint) {
					--s.paintsLeft;
					s.nextPaint += s.paintInterval;
					drops::StumpPainter(src, origin, axis, 0.6f + 0.4f * fade);
				}
			} else {
				// Gushes irregularly, weakening slowly at first and then quickly as it bleeds out.
				const float strength = fade * Gush(s, elapsed);
				const int count = std::max(1, static_cast<int>(std::lround(static_cast<float>(s.perTick) * strength)));
				drops::Fountain(src, origin, axis, count, 0.6f + 0.7f * strength);
			}
			++it;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Kills
	// ---------------------------------------------------------------------------------------------
	struct LastWound
	{
		Wound wound;
		double time = 0.0;
	};
	inline std::unordered_map<UInt32, LastWound> g_lastWound;  // the latest hit on each living actor

	// Call for a hit on an actor that was alive: later hits replace it, so the stream comes from
	// the shot that killed.
	inline void RememberWound(TESObjectREFR* actor, const Vec3& point, const Vec3& normal, float seconds = 0.0f)
	{
		LastWound lw;
		if (!MakeWound(actor, point, normal, lw.wound, seconds)) return;
		lw.time = g_now;
		g_lastWound[actor->refID] = std::move(lw);
		if (g_lastWound.size() > 512)
			for (auto it = g_lastWound.begin(); it != g_lastWound.end();) it = (g_now - it->second.time > 30.0) ? g_lastWound.erase(it) : std::next(it);
	}

	inline void DeathStream(TESObjectREFR* actor, blood::Type b)
	{
		const Settings& s = S();
		auto found = g_lastWound.find(actor->refID);
		if (found == g_lastWound.end() || g_now - found->second.time > kKillWindow) return;
		Wound w = found->second.wound;
		g_lastWound.erase(found);
		if (!s.deathStreams || s.deathSecondsMax <= 0.0f) return;
		if (w.seconds > 0.0f && !s.meleeDeathStreams) return;
		const std::uint64_t key = Key(actor->refID, kDeathLimb);
		if (!Claim(key)) return;
		TESObjectREFR* ref = nullptr;
		Vec3 at, normal;
		if (WoundInWorld(w, ref, at, normal)) sounds::Play(sounds::Event::kDeathStream, at);
		const float longest = w.seconds > 0.0f ? w.seconds : s.deathSecondsMax;
		const float shortest = w.seconds > 0.0f ? w.seconds * 0.5f : s.deathSecondsMin;
		PE_TRACE("death stream on %08X from %s", actor->refID, w.bone.c_str());
		Start(std::move(w), key, false, shortest, longest, s.deathPerTick, s.deathUpward, b);
	}

	// ---------------------------------------------------------------------------------------------
	// Hard hits and kills: extra bouncers (Pulse Engine's CheckStrength)
	// ---------------------------------------------------------------------------------------------
	struct Strength
	{
		float before = 0.0f, maximum = 0.0f;
		Wound wound;
		int checks = 3;
		blood::Type blood = blood::Type::kRed;
	};
	inline std::unordered_map<UInt32, Strength> g_strengths;

	inline void CheckStrength(UInt32 id)
	{
		auto found = g_strengths.find(id);
		if (found == g_strengths.end()) return;
		Strength& st = found->second;
		const Settings& s = S();
		TESObjectREFR* actor = eng::LiveRef(id, true);
		float extra = 0.0f;
		bool again = false;
		if (actor) {
			const float now = eng::ActorValue(actor, 16);
			if (IsKilled(actor)) {
				const bool oneShot = st.before >= st.maximum * 0.99f;
				extra = (oneShot ? s.oneShotBouncers : s.killBouncers) - 1.0f;
			} else if (st.maximum > 0.0f && (st.before - now) / st.maximum >= s.heavyHitShare) {
				extra = s.heavyHitBouncers - 1.0f;
			}
			again = extra <= 0.0f && --st.checks > 0;
		}
		if (again) {
			After(0.1f, [id]() { CheckStrength(id); });
			return;
		}
		Strength done = std::move(st);
		g_strengths.erase(found);
		TESObjectREFR* ref = nullptr;
		Vec3 origin, normal;
		if (extra > 0.0f && WoundInWorld(done.wound, ref, origin, normal)) {
			drops::ExtraBouncers({ ref->refID, ref->parentCell, done.blood }, origin, normal, extra);
			PE_TRACE("extra bouncers on %08X: %.1f times the normal count", id, extra);
		}
	}

	// `before` is the health the hit found (xNVSE's OnHit arrives after the damage, so the hit's own
	// damage is added back). Every pellet landing in the same moment counts as one shot.
	inline void WatchStrength(TESObjectREFR* actor, const Vec3& point, const Vec3& normal, float before, float maximum, blood::Type b)
	{
		Wound w;
		if (!MakeWound(actor, point, normal, w)) return;
		auto found = g_strengths.find(actor->refID);
		if (found != g_strengths.end()) {
			found->second.wound = std::move(w);
			return;
		}
		Strength st;
		st.before = before;
		st.maximum = maximum;
		st.wound = std::move(w);
		st.blood = b;
		g_strengths.emplace(actor->refID, std::move(st));
		const UInt32 id = actor->refID;
		After(0.1f, [id]() { CheckStrength(id); });
	}

	// ---------------------------------------------------------------------------------------------
	// Pools (Pulse Engine's BloodPool): watch the body until it holds still, then drop a painter
	// ---------------------------------------------------------------------------------------------
	constexpr float kPollSeconds = 0.1f;
	constexpr float kStillTurn = 0.2f;
	constexpr float kDropHeight = 6.0f;
	inline std::unordered_set<UInt32> g_pooled;
	inline bool g_poolsForDBF = false;  // Dynamic Bloodpool Framework makes the pools (compatibility)

	struct PoolWatch
	{
		UInt32 actor = 0;
		Vec3 lastPoint[3];
		float lastRot[3][9];
		bool sampled = false, human = true;
		float still = 0.0f, waited = 0.0f;
		blood::Type blood = blood::Type::kRed;
	};

	inline void* PoolBone(void* root)
	{
		for (const char* name : { "Bip01 Spine2", "Bip01 Spine1", "Bip01 Pelvis", "Bip01" })
			if (void* bone = eng::FindByName(root, name)) return bone;
		return root;
	}
	inline void* WatchedBone(void* root, int i)
	{
		static const char* const names[3] = { "Bip01 Pelvis", "Bip01 Spine2", "Bip01 Head" };
		void* bone = eng::FindByName(root, names[i]);
		return bone ? bone : PoolBone(root);
	}
	inline float TurnBetween(const float a[9], const float b[9])
	{
		// trace(a^T b)
		float trace = 0.0f;
		for (int i = 0; i < 3; ++i)
			for (int k = 0; k < 3; ++k) trace += a[k * 3 + i] * b[k * 3 + i];
		return std::acos(Clamp((trace - 1.0f) * 0.5f, -1.0f, 1.0f));
	}

	inline void Poll(PoolWatch w)
	{
		const Settings& s = S();
		TESObjectREFR* ref = eng::LiveRef(w.actor, true);
		void* root = ref && ref->parentCell ? eng::RefNiNode(ref) : nullptr;
		if (!root || !s.enabled) return;
		w.waited += kPollSeconds;
		bool stillNow = true;
		for (int i = 0; i < 3; ++i) {
			void* bone = WatchedBone(root, i);
			const Vec3 at = eng::WorldPos(bone);
			const float* rot = eng::WorldRot(bone);
			if (w.sampled) stillNow = stillNow && std::sqrt(Dist2(at, w.lastPoint[i])) <= s.poolStillDistance && TurnBetween(w.lastRot[i], rot) <= kStillTurn;
			w.lastPoint[i] = at;
			std::copy(rot, rot + 9, w.lastRot[i]);
		}
		const bool judged = w.sampled && w.waited >= s.poolMinDelay;
		w.still = judged && stillNow ? w.still + kPollSeconds : 0.0f;
		w.sampled = true;
		const Vec3 origin = eng::WorldPos(PoolBone(root)) + Vec3{ 0, 0, kDropHeight };
		// Creatures have other bones and twitch for long after death: they pool on a timer.
		if ((!w.human && w.waited >= s.poolCreatureDelay) || (w.human && w.still >= s.poolStillSeconds)) {
			drops::PoolPainter({ ref->refID, ref->parentCell, w.blood }, origin);
			return;
		}
		if (w.waited >= s.poolMaxWait) return;
		After(kPollSeconds, [w]() { Poll(w); });
	}

	inline void PoolOnKilled(TESObjectREFR* actor, blood::Type b)
	{
		const Settings& s = S();
		if (!s.pools || !s.enabled || g_poolsForDBF || !live::g_on || live::g_poolCount == 0) return;
		if (!g_pooled.insert(actor->refID).second) return;
		if (g_pooled.size() > 4096) g_pooled.clear();
		PoolWatch w;
		w.actor = actor->refID;
		w.human = blood::IsHuman(actor);
		w.blood = b;
		After(kPollSeconds, [w]() { Poll(w); });
	}

	// ---------------------------------------------------------------------------------------------
	// Limbs (the DBF port's detection; Pulse Engine's stump streams)
	// ---------------------------------------------------------------------------------------------
	constexpr UInt32 kJG_OnLimbGone = 10007;
	constexpr UInt16 kHeadBits = (1u << 1) | (1u << 2) | (1u << 13);
	constexpr UInt16 kIgnoredBits = (1u << 0) | (1u << 14) | 0x8000u;  // torso, weapon, unused

	struct LimbWatch
	{
		double until = 0.0, lastSeen = 0.0;
		UInt16 known = 0;
	};
	inline std::unordered_map<UInt32, LimbWatch> g_limbWatch;
	inline double g_nextLimbPoll = 0.0;

	// ExtraDismemberedLimbs (0x5F): +0x0C mask; array of 0x14-byte entries at +0x24 (count +0x28).
	inline bool ReadLimbs(void* xd, UInt16* mask)
	{
		*mask = 0;
		if (!xd) return false;
		__try {
			*mask = eng::At<UInt16>(xd, 0x0C);
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
		return true;
	}

	// The body part's node name from the actor base's body part data: TESActorBase vtbl +0x180
	// GetBodyPartData -> +0x34 BGSBodyPart*[15] -> +0x04 node name String.
	inline bool BodyPartNode(TESForm* base, int part, char* out, size_t outLen)
	{
		out[0] = 0;
		if (!base || part < 0 || part > 14) return false;
		if (base->typeID != kFormType_TESNPC && base->typeID != kFormType_TESCreature) return false;
		__try {
			void** vtbl = *reinterpret_cast<void***>(base);
			auto fn = reinterpret_cast<void* (__thiscall*)(void*)>(vtbl[0x180 / 4]);
			void* bpd = fn(base);
			if (!bpd) return false;
			void* bp = eng::At<void*>(bpd, 0x34 + part * 4);
			if (!bp) return false;
			const char* name = eng::At<const char*>(bp, 0x04);
			const UInt16 len = eng::At<UInt16>(bp, 0x08);
			if (!name || !len || len >= outLen) return false;
			std::memcpy(out, name, len);
			out[len] = 0;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			out[0] = 0;
			return false;
		}
		return out[0] != 0;
	}

	inline const char* FallbackLimbNode(int part)
	{
		switch (part) {
		case 1: case 2: case 13: return "Bip01 Neck1";
		case 3: return "Bip01 L UpperArm";
		case 4: return "Bip01 L Forearm";
		case 5: return "Bip01 R UpperArm";
		case 6: return "Bip01 R Forearm";
		case 7: return "Bip01 L Thigh";
		case 8: return "Bip01 L Calf";
		case 9: return "Bip01 L Foot";
		case 10: return "Bip01 R Thigh";
		case 11: return "Bip01 R Calf";
		case 12: return "Bip01 R Foot";
		default: return "";
		}
	}

	inline bool g_stumpsForDBF = false;  // Dynamic Bloodpool Framework's limb sprays have the stumps

	inline void OnLimbGone(TESObjectREFR* ref, LimbWatch& w, int part)
	{
		const UInt16 bit = static_cast<UInt16>(1u << part);
		const bool head = (bit & kHeadBits) != 0;
		const bool dup = (w.known & bit) || (head && (w.known & kHeadBits));
		w.known |= bit;
		const Settings& s = S();
		if (dup || (bit & kIgnoredBits) || !s.enabled || !s.stumpStreams || g_stumpsForDBF || s.stumpSecondsMax <= 0.0f) return;
		const blood::Type b = blood::Of(ref);
		if (b == blood::Type::kNone) return;
		void* root = eng::RefNiNode(ref);
		if (!root || !ref->parentCell || !eng::CellObjectNode(ref->parentCell)) return;
		char name[96];
		void* node = nullptr;
		if (BodyPartNode(ref->baseForm, part, name, sizeof(name))) node = eng::FindByName(root, name);
		if (!node) {
			std::strcpy(name, FallbackLimbNode(part));
			node = name[0] ? eng::FindByName(root, name) : nullptr;
		}
		void* parent = node ? eng::Parent(node) : nullptr;
		if (!node || !parent) return;
		// The stump: the joint where the limb came off, pouring away from the body.
		const Vec3 joint = eng::WorldPos(node);
		const Vec3 out = Normalize(joint - eng::WorldPos(parent), { 0, 0, 1 });
		const std::uint64_t key = Key(ref->refID, static_cast<UInt32>(part));
		if (!Claim(key)) return;
		Wound wound;
		const float* r = eng::WorldRot(parent);
		const float scale = eng::WorldScale(parent);
		wound.actor = ref->refID;
		wound.bone = eng::Name(parent);
		wound.point = MulTransposed(r, (joint - out * s.stumpInset) - eng::WorldPos(parent)) * (1.0f / scale);
		wound.normal = MulTransposed(r, out);
		wound.scale = scale;
		wound.valid = true;
		sounds::Play(sounds::Event::kStumpStream, joint);
		PE_TRACE("stump stream on %08X from %s (part %d)", ref->refID, name, part);
		Start(std::move(wound), key, true, s.stumpSecondsMin, s.stumpSecondsMax, s.stumpPerTick, s.stumpUpward, b);
	}

	// Watch a hit / killed actor's limbs for a few seconds.
	inline void WatchLimbs(TESObjectREFR* ref, bool freshDeath)
	{
		auto it = g_limbWatch.find(ref->refID);
		if (it == g_limbWatch.end()) {
			LimbWatch w;
			UInt16 m = 0;
			ReadLimbs(ref->extraDataList.GetByType(kExtraData_DismemberedLimbs), &m);
			w.known = freshDeath ? 0 : m;
			it = g_limbWatch.emplace(ref->refID, w).first;
		}
		it->second.until = std::max(it->second.until, g_now + 4.0);
		it->second.lastSeen = g_now;
	}

	struct LimbEvent { UInt32 refID; int part; };

	inline void UpdateLimbs(std::vector<LimbEvent>& events)
	{
		for (const auto& e : events) {
			auto* ref = eng::LiveRef(e.refID, true);
			if (!ref) continue;
			WatchLimbs(ref, true);
			OnLimbGone(ref, g_limbWatch[e.refID], e.part);
		}
		// JohnnyGuitar events above are immediate. Only the fallback poll is periodic.
		if (g_limbWatch.empty() || g_now < g_nextLimbPoll) return;
		g_nextLimbPoll = g_now + 0.10;
		for (auto it = g_limbWatch.begin(); it != g_limbWatch.end();) {
			LimbWatch& w = it->second;
			if (g_now - w.lastSeen > 120.0) {
				it = g_limbWatch.erase(it);
				continue;
			}
			if (g_now < w.until) {
				if (auto* ref = eng::LiveRef(it->first, true)) {
					UInt16 m = 0;
					if (ReadLimbs(ref->extraDataList.GetByType(kExtraData_DismemberedLimbs), &m)) {
						const UInt16 fresh = static_cast<UInt16>(m & ~w.known & ~kIgnoredBits);
						for (int part = 1; part < 14 && fresh; ++part)
							if (fresh & (1u << part)) OnLimbGone(ref, w, part);
						w.known |= m;
					}
				} else {
					w.until = 0.0;
				}
			}
			++it;
		}
	}

	inline void ReleaseAll()
	{
		g_streams.clear();
		g_bledOut.clear();
		g_lastWound.clear();
		g_strengths.clear();
		g_pooled.clear();
		g_limbWatch.clear();
		g_nextLimbPoll = 0.0;
	}
}
