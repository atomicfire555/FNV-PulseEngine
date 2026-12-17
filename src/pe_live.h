// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Live decals: blood marks that keep changing after they are painted. Every live slot names its own
// texture file. The plugin plays a sprite sheet's frames into that texture while the mark bleeds out,
// so every mark painted with the slot animates: bullet wounds soak outward and the killing one runs
// down the body, pools spread, wall splatters swell and run, melee gashes well up.
//
// Fallout 4 (Pulse Engine): slot texture sets in the ESP, D3D11 textures swapped on the render
// thread. New Vegas: no ESP. Wound and gash slots are copies of a vanilla blood texture set made in
// memory (eng::CloneTextureSet) that the flesh impacts point at; pools and wall drips are the
// plugin's own meshes, one per slot. Whoever loads a slot's file (the engine for a body decal, the
// model loader for our meshes), its NiSourceTexture shows up in the game's global texture list. The
// plugin finds every such texture by file name, gives it a full-size D3D9 texture of its own and
// writes frames into it with LockRect. Everything runs on the main thread, which is also the render
// thread in New Vegas.
#pragma once

#include <unordered_set>

#include "pe_blood.h"
#include "pe_burst.h"
#include "pe_settings.h"

#include <d3d9.h>
#include <fstream>
#include <iterator>

namespace pe::live
{
	enum class Kind { kWound, kPool, kWall, kGash };

	constexpr int kMaxWounds = 16, kMaxPools = 8, kMaxWalls = 12, kMaxGashes = 8;
	constexpr double kKillWindow = 3.0;      // how recent the killing shot's wound must be
	constexpr double kWallShareSeconds = 0.5; // flyers from one hit land within this
	constexpr int kWallGroup = 3;             // slots one hit's flyers take turns across

	// A sprite sheet: square BGRA frames, each packed on its own so one can be unpacked when it is
	// drawn. Kept packed in memory: New Vegas is a 32-bit game, and unpacked, Pulse Engine's sheets
	// would hold tens of megabytes.
	struct Sheet
	{
		std::vector<std::uint8_t> packed;
		std::vector<std::uint32_t> offsets;  // frames + 1 entries into `packed`
		std::uint32_t size = 0;
		std::uint32_t frames = 0;
		bool Ok() const { return size > 0 && frames > 0; }
	};
	inline Sheet g_soak, g_drip, g_pool, g_wall, g_gash;

	struct Slot
	{
		Kind kind = Kind::kWound;
		int index = 0;
		std::string tail;  // lower-case file name ending, e.g. "pulseengine\live\wound03_d.dds"
		void* textureSet = nullptr;  // wound / gash: the in-memory texture set
		IDirect3DTexture9* live = nullptr;
		bool dynamicPool = false;  // created in D3DPOOL_DEFAULT (D3D9Ex): lock with DISCARD
		blood::Type blood = blood::Type::kRed;
		std::uint32_t layout = 0b11100100;  // wall: which splatter each quarter shows, and mirroring
		float pace = 1.0f;   // wall: run speed
		float tilt = 0.0f;   // gash: radians off level
		bool drip = false;   // wound: plays the dripper
		double started = 0.0, shown = -1.0, primed = -1.0, keepUntil = 0.0;
		float drawn = -1.0f;
		UInt32 owner = 0;
	};
	inline std::vector<Slot> g_slots;  // wounds, then pools, walls, gashes
	inline int g_woundBase = 0, g_woundCount = 0, g_poolBase = 0, g_poolCount = 0, g_wallBase = 0, g_wallCount = 0, g_gashBase = 0, g_gashCount = 0;
	inline bool g_on = false;
	inline bool g_broken = false;   // a fault turned live decals off for good
	inline std::vector<std::uint8_t> g_pixels;
	inline int g_uploadBudget = 0;
	inline UInt32 g_scans = 0, g_uploads = 0, g_uploadFailures = 0;

	// A burst can start many marks at once. Coalesce the full texture-list walks and
	// retry at increasing intervals while the renderer streams in new textures.
	struct ScanClock
	{
		double lastStart = 0.0, lastScan = -1.0, next = 0.0;
		unsigned retries = 0;
		bool Due(double now, double newest)
		{
			if (newest > lastStart) {
				lastStart = newest;
				next = lastScan + 0.16;
				retries = 6;
			}
			if (!retries || now < next) return false;
			lastScan = now;
			next = now + 0.16 * (1u << (6 - retries));
			--retries;
			return true;
		}
	};
	inline ScanClock g_scanClock;
	inline burst::Batch g_woundBatch;
	inline bool g_deferred = false;
	inline int g_nextWound = 0, g_currentWound = 0, g_nextPool = 0, g_nextWall = 0, g_nextGash = 0, g_currentGash = 0;

	// Impacts whose decal is a live slot, with the texture set and decal size they had.
	struct Pointed
	{
		void* impact;
		void* original;
		float size[4];
	};
	inline std::vector<Pointed> g_woundImpacts, g_gashImpacts;

	inline std::string Lower(std::string s)
	{
		for (char& c : s) c = (c == '/') ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}
	inline bool EndsWith(const std::string& path, const std::string& tail)
	{
		return path.size() >= tail.size() && path.compare(path.size() - tail.size(), tail.size(), tail) == 0;
	}

	// "PEBF", frame size, frame count, frame offsets (count + 1, from the end of the table), then each
	// frame as runs of BGRA pixels: a count with the top bit set is one pixel repeated, otherwise that
	// many pixels follow (Pulse Engine's packing, one frame at a time). tools/make_assets.py writes it.
	inline bool LoadSheet(const std::string& path, Sheet& out, const Sheet* match = nullptr)
	{
		out = Sheet{};
		std::ifstream file(path, std::ios::binary);
		if (!file) {
			PE_ERROR("live decals: %s not found", path.c_str());
			return false;
		}
		std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		std::uint32_t size = 0, frames = 0;
		if (bytes.size() < 12 || std::memcmp(bytes.data(), "PEBF", 4) != 0) {
			PE_ERROR("live decals: %s is not a packed sprite sheet", path.c_str());
			return false;
		}
		std::memcpy(&size, bytes.data() + 4, 4);
		std::memcpy(&frames, bytes.data() + 8, 4);
		const std::size_t table = 12 + (static_cast<std::size_t>(frames) + 1) * 4;
		if (size == 0 || size > 1024 || frames == 0 || frames > 256 || bytes.size() < table) {
			PE_ERROR("live decals: %s has a bad header (%u frames of %u)", path.c_str(), frames, size);
			return false;
		}
		if (match && (size != match->size || frames != match->frames)) {
			PE_ERROR("live decals: %s does not match the soak sheet", path.c_str());
			return false;
		}
		out.offsets.resize(frames + 1);
		std::memcpy(out.offsets.data(), bytes.data() + 12, (frames + 1) * 4);
		out.packed.assign(bytes.begin() + static_cast<std::ptrdiff_t>(table), bytes.end());
		for (std::uint32_t i = 0; i < frames; ++i)
			if (out.offsets[i] > out.offsets[i + 1] || out.offsets[i + 1] > out.packed.size()) {
				PE_ERROR("live decals: %s is cut short", path.c_str());
				out = Sheet{};
				return false;
			}
		out.size = size;
		out.frames = frames;
		PE_TRACE("live decals: %s has %u frames of %ux%u, %u KB packed", path.c_str(), frames, size, size, static_cast<unsigned>(out.packed.size() / 1024));
		return true;
	}

	// One frame, unpacked. The last few are kept, since every slot in a family draws from the same
	// sheet and neighbouring frames are blended.
	struct FrameCache
	{
		const Sheet* sheet = nullptr;
		std::uint32_t frame = 0;
		std::vector<std::uint8_t> pixels;
		std::uint64_t used = 0;
	};
	inline FrameCache g_frameCache[12];  // ~3-7 MB; with many marks animating, 6 kept unpacking the same frames
	inline std::uint64_t g_frameUse = 0;

	inline const std::uint8_t* Frame(const Sheet& sheet, std::uint32_t frame)
	{
		for (auto& c : g_frameCache)
			if (c.sheet == &sheet && c.frame == frame && !c.pixels.empty()) {
				c.used = ++g_frameUse;
				return c.pixels.data();
			}
		FrameCache* slot = &g_frameCache[0];
		for (auto& c : g_frameCache)
			if (c.used < slot->used) slot = &c;
		const std::size_t total = static_cast<std::size_t>(sheet.size) * sheet.size * 4;
		slot->pixels.assign(total, 0);
		const std::uint8_t* at = sheet.packed.data() + sheet.offsets[frame];
		const std::uint8_t* end = sheet.packed.data() + sheet.offsets[frame + 1];
		std::size_t put = 0;
		while (put < total && at + 4 <= end) {
			std::uint32_t run;
			std::memcpy(&run, at, 4);
			at += 4;
			const std::size_t count = static_cast<std::size_t>(run & 0x7FFFFFFFu) * 4;
			if (put + count > total) break;
			if (run & 0x80000000u) {
				if (at + 4 > end) break;
				for (std::size_t i = 0; i < count; i += 4) std::memcpy(slot->pixels.data() + put + i, at, 4);
				at += 4;
			} else {
				if (at + count > end) break;
				std::memcpy(slot->pixels.data() + put, at, count);
				at += count;
			}
			put += count;
		}
		slot->sheet = &sheet;
		slot->frame = frame;
		slot->used = ++g_frameUse;
		return slot->pixels.data();
	}

	inline const Sheet& SheetOf(const Slot& s)
	{
		switch (s.kind) {
		case Kind::kPool: return g_pool;
		case Kind::kWall: return g_wall;
		case Kind::kGash: return g_gash;
		default: return (s.drip && g_drip.Ok()) ? g_drip : g_soak;
		}
	}

	// The frame at `position` of `sheet`, blended toward the next, into g_pixels (BGRA). A nonzero
	// angle turns it about its middle; a wall layout swaps and mirrors its quarters; other bloods are
	// tinted. (Pulse Engine's BuildFrame.)
	inline void BuildFrame(const Sheet& sheet, float position, float angle, std::uint32_t layout, blood::Type bloodType)
	{
		const std::uint32_t size = sheet.size;
		const std::size_t count = static_cast<std::size_t>(size) * size;
		const std::size_t bytes = count * 4;
		g_pixels.resize(bytes);
		const float last = static_cast<float>(sheet.frames - 1);
		const float clamped = Clamp(position, 0.0f, last);
		const std::uint32_t first = static_cast<std::uint32_t>(clamped);
		const std::uint32_t second = std::min(first + 1, sheet.frames - 1);
		const std::int32_t weight = static_cast<std::int32_t>((clamped - static_cast<float>(first)) * 256.0f + 0.5f);
		const std::uint8_t* a = Frame(sheet, first);
		const std::uint8_t* b = weight ? Frame(sheet, second) : a;
		const blood::TintTables* tables = blood::TablesFor(bloodType);
		const bool turned = std::fabs(angle) > 0.001f;
		const bool shuffled = layout != 0b11100100;
		std::uint8_t* out = g_pixels.data();
		if (!turned && !shuffled && weight == 0 && !tables) {
			std::memcpy(out, a, bytes);
			return;
		}
		const auto put = [&](std::size_t o, std::size_t i) {
			std::uint32_t pa, pb;
			std::memcpy(&pa, a + i, 4);
			pb = pa;
			if (weight != 0) std::memcpy(&pb, b + i, 4);
			std::uint8_t c[4];
			if (((pa | pb) & 0xFF000000u) == 0 || weight == 0) {
				std::memcpy(c, &pa, 4);
			} else {
				for (int k = 0; k < 4; ++k) {
					const std::int32_t ca = static_cast<std::int32_t>((pa >> (k * 8)) & 0xFF);
					const std::int32_t cb = static_cast<std::int32_t>((pb >> (k * 8)) & 0xFF);
					c[k] = static_cast<std::uint8_t>(ca + (((cb - ca) * weight + 128) >> 8));
				}
			}
			if (tables) {
				const auto& t = tables->table;
				const std::uint32_t red = std::min<std::uint32_t>(255, t[0][0][c[2]] + t[0][1][c[1]] + t[0][2][c[0]]);
				const std::uint32_t green = std::min<std::uint32_t>(255, t[1][0][c[2]] + t[1][1][c[1]] + t[1][2][c[0]]);
				const std::uint32_t blue = std::min<std::uint32_t>(255, t[2][0][c[2]] + t[2][1][c[1]] + t[2][2][c[0]]);
				c[0] = static_cast<std::uint8_t>(blue);
				c[1] = static_cast<std::uint8_t>(green);
				c[2] = static_cast<std::uint8_t>(red);
			}
			std::memcpy(out + o, c, 4);
		};
		if (shuffled) {
			const std::uint32_t half = size / 2;
			for (std::uint32_t y = 0; y < size; ++y)
				for (std::uint32_t x = 0; x < size; ++x) {
					const std::uint32_t quarter = (y >= half ? 2u : 0u) + (x >= half ? 1u : 0u);
					const std::uint32_t source = (layout >> (quarter * 2)) & 3u;
					std::uint32_t lx = x % half;
					if ((layout >> (8 + quarter)) & 1u) lx = half - 1 - lx;
					const std::uint32_t sx = (source & 1u) * half + lx;
					const std::uint32_t sy = (source >> 1) * half + y % half;
					put((static_cast<std::size_t>(y) * size + x) * 4, (static_cast<std::size_t>(sy) * size + sx) * 4);
				}
		} else if (turned) {
			const float cs = std::cos(angle), sn = std::sin(angle), half = static_cast<float>(size) * 0.5f;
			const int limit = static_cast<int>(size);
			for (std::uint32_t y = 0; y < size; ++y) {
				const float dy = static_cast<float>(y) + 0.5f - half, dx0 = 0.5f - half;
				float fx = cs * dx0 + sn * dy + half, fy = -sn * dx0 + cs * dy + half;
				for (std::uint32_t x = 0; x < size; ++x, fx += cs, fy -= sn) {
					const std::size_t o = (static_cast<std::size_t>(y) * size + x) * 4;
					int sx = static_cast<int>(fx), sy = static_cast<int>(fy);
					sx -= fx < static_cast<float>(sx) ? 1 : 0;
					sy -= fy < static_cast<float>(sy) ? 1 : 0;
					if (sx < 0 || sy < 0 || sx >= limit || sy >= limit) {
						std::memset(out + o, 0, 4);
						continue;
					}
					put(o, (static_cast<std::size_t>(sy) * size + static_cast<std::size_t>(sx)) * 4);
				}
			}
		} else {
			for (std::size_t i = 0; i < count; ++i) put(i * 4, i * 4);
		}
	}

	// Writes one BGRA frame into the slot's live texture.
	inline bool WriteLive(Slot& s, std::uint32_t size, const std::uint8_t* pixels)
	{
		if (!s.live) return false;
		D3DLOCKED_RECT rect{};
		if (FAILED(s.live->LockRect(0, &rect, nullptr, s.dynamicPool ? D3DLOCK_DISCARD : 0)) || !rect.pBits) return false;
		const std::size_t row = static_cast<std::size_t>(size) * 4;
		for (std::uint32_t y = 0; y < size; ++y)
			std::memcpy(static_cast<std::uint8_t*>(rect.pBits) + static_cast<std::size_t>(rect.Pitch) * y, pixels + row * y, row);
		return SUCCEEDED(s.live->UnlockRect(0));
	}

	inline bool Upload(Slot& s, float position)
	{
		const Sheet& sheet = SheetOf(s);
		const float angle = s.kind == Kind::kGash ? s.tilt : ((s.kind == Kind::kWound && s.drip) ? S().liveDripAngle / 57.2958f : 0.0f);
		const auto layout = s.kind == Kind::kWall ? s.layout : 0b11100100u;
		const std::uint8_t* pixels;
		if (s.blood == blood::Type::kRed && layout == 0b11100100u && std::fabs(angle) <= 0.001f && position == std::floor(position)) {
			pixels = Frame(sheet, static_cast<UInt32>(position));
		} else {
			BuildFrame(sheet, position, angle, layout, s.blood);
			pixels = g_pixels.data();
		}
		--g_uploadBudget;
		if (!WriteLive(s, sheet.size, pixels)) {
			++g_uploadFailures;
			return false;
		}
		++g_uploads;
		return true;
	}

	// Gives a slot texture found in the texture list the slot's live texture.
	inline UInt32 g_notReady = 0;  // matched slot textures the renderer had not prepared yet (for the log)

	inline void PatchOne(Slot& s, void* niTexture)
	{
		void* texData = eng::At<void*>(niTexture, 0x24);
		if (!texData) { ++g_notReady; return; }  // not prepared by the renderer yet: a later scan catches it
		auto*& d3d = eng::At<IDirect3DBaseTexture9*>(texData, 0x64);
		if (!d3d) { ++g_notReady; return; }
		if (d3d == s.live) return;
		const Sheet& sheet = SheetOf(s);
		if (!s.live) {
			if (!s.started || s.started > g_now) return;
			if (g_uploadBudget <= 0) { g_deferred = true; return; }
			IDirect3DDevice9* device = nullptr;
			if (FAILED(d3d->GetDevice(&device)) || !device) return;
			IDirect3DTexture9* tex = nullptr;
			HRESULT hr = device->CreateTexture(sheet.size, sheet.size, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr);
			if (FAILED(hr) || !tex) {
				// D3D9Ex (some renderer replacements) has no managed pool.
				hr = device->CreateTexture(sheet.size, sheet.size, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, nullptr);
				s.dynamicPool = SUCCEEDED(hr) && tex;
			}
			device->Release();
			if (FAILED(hr) || !tex) {
				PE_ERROR("live decals: could not create a %ux%u texture for %s (hr %08X)", sheet.size, sheet.size, s.tail.c_str(), static_cast<unsigned>(hr));
				return;
			}
			s.live = tex;
			// Seed once. Step will continue from here on the same animation clock.
			const float seed = 0.0f;
			if (!Upload(s, seed)) {
				tex->Release();
				s.live = nullptr;
				s.dynamicPool = false;
				return;
			}
			s.primed = s.started;
			s.drawn = seed;
		}
		s.live->AddRef();  // the engine's reference; it releases it with the texture
		IDirect3DBaseTexture9* old = d3d;
		d3d = s.live;
		eng::At<UInt32>(texData, 0x0C) = sheet.size;
		eng::At<UInt32>(texData, 0x10) = sheet.size;
		eng::At<UInt32>(texData, 0x68) = 1;  // mip levels
		old->Release();
		static int logged = 0;
		if (logged++ < 12) PE_LOG("live decals: %s is live (%ux%u%s)", s.tail.c_str(), sheet.size, sheet.size, s.dynamicPool ? ", dynamic" : "");
	}

	// POD part of the scan, guarded.
	struct ScanContext
	{
		void* found[128];
		int slot[128];
		int count;
	};
	// What the texture list held at the last scan, for the log ([Debug] iLevel=1).
	struct ListStats
	{
		UInt32 entries = 0, pulse = 0, matched = 0;
	};
	inline ListStats g_listStats;

	inline std::vector<std::pair<std::string, int>> g_seenPaths;  // PulseEngine paths to log once each
	inline std::unordered_set<std::string> g_loggedPaths;

	inline bool HasPulseEngine(const char* path, std::size_t n)
	{
		for (std::size_t i = 0; i + 11 <= n; ++i)
			if (_strnicmp(path + i, "pulseengine", 11) == 0) return true;
		return false;
	}

	inline void ScanList(ScanContext& ctx)
	{
		ctx.count = 0;
		ListStats stats;
		eng::ForEachSourceTextureUnlocked([&](void* tex, const char* path, int field) {
			// Only the end of a path matters: every slot file is "...pulseengine\live\<name>NN_d.dds".
			const std::size_t n = strnlen(path, 520);
			++stats.entries;
			if (g_peTrace >= 1 && n < 520 && HasPulseEngine(path, n)) {
				++stats.pulse;
				if (g_seenPaths.size() < 24) g_seenPaths.emplace_back(std::string(path, n), field);
			}
			if (n < 24 || n >= 520 || ctx.count >= 128) return;
			// Filter before searching the matches. The two fields are visited consecutively.
			const char* end = path + n;
			if (end[-6] != '_' || _stricmp(end - 6, "_d.dds") != 0) return;
			if (ctx.count && ctx.found[ctx.count - 1] == tex) return;
			char lower[64];
			const std::size_t m = std::min<std::size_t>(n, sizeof(lower) - 1);
			const char* from = end - m;
			for (std::size_t i = 0; i < m; ++i) lower[i] = from[i] == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(from[i])));
			lower[m] = 0;
			if (!std::strstr(lower, "pulseengine\\live\\")) return;
			for (std::size_t i = 0; i < g_slots.size(); ++i) {
				const std::string& tail = g_slots[i].tail;
				if (m >= tail.size() && std::memcmp(lower + m - tail.size(), tail.c_str(), tail.size()) == 0) {
					ctx.found[ctx.count] = tex;
					ctx.slot[ctx.count] = static_cast<int>(i);
					++ctx.count;
					++stats.matched;
					return;
				}
			}
		});
		g_listStats = stats;
	}

	// Every 10 s at [Debug] iLevel=1: what the texture list holds, and each PulseEngine path once.
	inline void LogListStats()
	{
		static double at = 0.0;
		static UInt32 lastPulse = 0xFFFFFFFF, lastLive = 0xFFFFFFFF, lastNotReady = 0xFFFFFFFF;
		for (const auto& [path, field] : g_seenPaths)
			if (g_loggedPaths.size() < 64 && g_loggedPaths.insert(path).second) PE_LOG("texture list: holds \"%s\" (path field +0x%02X)", path.c_str(), field);
		g_seenPaths.clear();
		if (g_peTrace < 1 || g_now - at < 10.0) return;
		at = g_now;
		UInt32 live = 0;
		for (const Slot& sl : g_slots) live += sl.live ? 1 : 0;
		if (g_listStats.pulse == lastPulse && live == lastLive && g_notReady == lastNotReady) return;
		lastPulse = g_listStats.pulse;
		lastLive = live;
		lastNotReady = g_notReady;
		PE_LOG("texture list: %u paths, %u with PulseEngine in them, %u slot textures matched (%u times not ready yet); %u of %u slots live",
			g_listStats.entries, g_listStats.pulse, g_listStats.matched, g_notReady, live, static_cast<UInt32>(g_slots.size()));
	}
	inline bool GuardedScanUnlocked(ScanContext& ctx)
	{
		__try {
			ScanList(ctx);
			// Keep each matched NiTexture alive from the end of the locked walk
			// until its D3D work finishes outside the lock.
			for (int i = 0; i < ctx.count; ++i) eng::IncRef(ctx.found[i]);
			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}
	inline bool GuardedScan(ScanContext& ctx)
	{
		eng::LockTextureList();
		const bool ok = GuardedScanUnlocked(ctx);
		eng::UnlockTextureList();
		return ok;
	}
	inline bool GuardedPatch(Slot& s, void* tex)
	{
		__try {
			PatchOne(s, tex);
			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	// Draws a slot's current frame. A mark just started shows its first frame at once; the spread
	// itself is drawn only when `spreadNow`. (Pulse Engine's Step.)
	inline void Step(Slot& s, float delay, float seconds, bool spreadNow)
	{
		if (!s.live || s.started <= 0.0 || s.started == s.shown) return;
		const float t = static_cast<float>(g_now - s.started) - delay;
		if (g_now < s.started) return;  // a wall slot's own extra wait
		if (t <= 0.0f || s.primed != s.started) {
			if (s.primed != s.started) {
				if (g_uploadBudget <= 0 || !Upload(s, 0.0f)) return;
				s.primed = s.started;
				s.drawn = 0.0f;
			}
			return;
		}
		if (!spreadNow) return;
		const float last = static_cast<float>(SheetOf(s).frames - 1);
		const float pace = s.kind == Kind::kWall ? s.pace : 1.0f;
		// Steps per sheet frame ([Performance] iAnimationSteps): 1 draws whole frames only (cheapest:
		// no blending), 4 blends quarter steps as Pulse Engine does.
		const float steps = static_cast<float>(std::clamp(S().liveDecalSteps, 1, 4));
		const float position = std::min(last, std::floor(t * pace / std::max(0.1f, seconds) * last * steps) / steps);
		if (position != s.drawn) {
			if (g_uploadBudget <= 0 || !Upload(s, position)) return;
			s.drawn = position;
		}
		if (position >= last) s.shown = s.started;
	}

	inline void UpdateFrame()
	{
		if (!g_on || g_broken) return;
		const Settings& st = S();
		g_uploadBudget = st.liveDecalUploadsPerFrame;
		double newest = 0.0;
		for (const Slot& s : g_slots)
			if (s.started <= g_now) newest = std::max(newest, s.started);
		if (g_scanClock.Due(g_now, newest)) {
			++g_scans;
			g_deferred = false;
			ScanContext ctx;
			if (!GuardedScan(ctx)) {
				g_broken = true;
				PE_ERROR("live decals: reading the texture list faulted; animated decals are off for this session");
				return;
			}
			for (int i = 0; i < ctx.count; ++i) {
				if (!g_broken && !GuardedPatch(g_slots[ctx.slot[i]], ctx.found[i])) {
					g_broken = true;
					PE_ERROR("live decals: patching %s faulted; animated decals are off for this session", g_slots[ctx.slot[i]].tail.c_str());
				}
				eng::Release(ctx.found[i]);
			}
			if (g_broken) return;
			if (g_deferred && g_now - g_scanClock.lastStart < 8.0) {
				g_scanClock.next = g_now + 0.16;
				g_scanClock.retries = 5;
			}
		}
		LogListStats();
		const auto family = [&](int base, int count, float delay, float seconds, bool spreadNow) {
			for (int n = 0; n < count; ++n) Step(g_slots[base + (n + static_cast<int>(g_frame)) % count], delay, seconds, spreadNow);
		};
		for (int k = 0; k < 4; ++k) {
			switch ((k + static_cast<int>(g_frame)) % 4) {
			case 0: family(g_woundBase, g_woundCount, std::max(0.0f, st.liveDecalDelay), std::max(0.5f, st.liveDecalSeconds), true); break;
			case 1: family(g_poolBase, g_poolCount, 0.0f, std::max(1.0f, st.poolSeconds), g_frame % 3 == 0); break;
			case 2: family(g_wallBase, g_wallCount, st.wallDelay, std::max(0.5f, st.wallSeconds), g_frame % 2 == 0); break;
			default: family(g_gashBase, g_gashCount, st.gashDelay, std::max(0.5f, st.gashSeconds), true); break;
			}
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Starting marks
	// ---------------------------------------------------------------------------------------------
	inline bool WoundsActive() { return g_on && g_woundCount > 0 && S().enabled && S().bulletHoles && !g_woundImpacts.empty(); }
	inline bool GashesActive() { return g_on && g_gashCount > 0 && S().enabled && S().melee && S().meleeGashes && !g_gashImpacts.empty(); }

	inline void PointImpacts(std::vector<Pointed>& list, void* textureSet, float size)
	{
		for (auto& p : list) {
			eng::ImpactTextureSet(p.impact) = textureSet ? textureSet : p.original;
			float* d = eng::ImpactDecalSize(p.impact);
			for (int i = 0; i < 4; ++i) d[i] = textureSet ? size : p.size[i];
		}
	}

	// Puts the bullet hole and gash switches into effect.
	inline void ApplyToggles()
	{
		PointImpacts(g_woundImpacts, WoundsActive() ? g_slots[g_woundBase + g_currentWound].textureSet : nullptr, S().woundSize);
		PointImpacts(g_gashImpacts, GashesActive() ? g_slots[g_gashBase + g_currentGash].textureSet : nullptr, S().gashSize);
	}

	// A bullet hit on an actor was processed: the wound the engine just painted used the current
	// slot, so that slot's animation starts now and the impacts move on to the next slot. (Pulse
	// Engine does both just before the engine paints, from its impact hook; here hits arrive a frame
	// later through xNVSE's OnHit, so the order is turned round.) Hits in one frame share a slot.
	inline int OnBloodyHit(UInt32 actor, blood::Type bloodType)
	{
		if (!WoundsActive()) return -1;
		if (!g_woundBatch.Begin(g_frame, g_currentWound)) return g_woundBatch.slot;
		Slot& cur = g_slots[g_woundBase + g_currentWound];
		if (cur.started != g_now) {
			cur.drip = false;
			cur.blood = bloodType;
			cur.owner = actor;
			cur.started = g_now;
			cur.keepUntil = 0.0;
		}
		// The next wound takes the next slot whose dripper (if any) has finished.
		int index = (g_nextWound++) % g_woundCount;
		for (int tries = 1; tries < g_woundCount && (g_slots[g_woundBase + index].keepUntil > g_now || index == g_currentWound); ++tries)
			index = (g_nextWound++) % g_woundCount;
		g_currentWound = index;
		PointImpacts(g_woundImpacts, g_slots[g_woundBase + index].textureSet, S().woundSize);
		return g_woundBatch.slot;
	}

	// The actor was just killed: its newest wound, if recent, turns into a dripper.
	inline void OnKilled(UInt32 actor)
	{
		if (!g_on || !S().liveDrippers || !g_drip.Ok()) return;
		Slot* newest = nullptr;
		for (int i = 0; i < g_woundCount; ++i) {
			Slot& s = g_slots[g_woundBase + i];
			if (s.owner != actor || g_now - s.started > kKillWindow) continue;
			if (!newest || s.started > newest->started) newest = &s;
		}
		if (!newest || newest->drip) return;
		newest->drip = true;
		newest->primed = -1.0;  // redraw from the dripper's first frame
		newest->shown = -1.0;
		newest->keepUntil = g_now + S().liveDripLifetime;
		PE_TRACE("live decals: %08X's killing wound (slot %d) becomes a dripper", actor, newest->index);
	}

	// A melee hit: same as a bullet wound, for the gash slots, with a fresh tilt.
	inline void OnGash(blood::Type bloodType)
	{
		if (!GashesActive()) return;
		Slot& cur = g_slots[g_gashBase + g_currentGash];
		if (cur.started != g_now) {
			cur.blood = bloodType;
			cur.started = g_now;
		}
		g_currentGash = (g_nextGash++) % g_gashCount;
		g_slots[g_gashBase + g_currentGash].tilt = g_rng.R(-35.0f, 35.0f) / 57.2958f;
		PointImpacts(g_gashImpacts, g_slots[g_gashBase + g_currentGash].textureSet, S().gashSize);
	}

	// Takes the next pool slot (one whose pool is still on the floor is skipped while another is
	// free) and starts its spread. Returns the slot index within the pools, or -1.
	inline int StartPool(blood::Type bloodType)
	{
		if (!g_on || g_poolCount == 0 || !S().pools) return -1;
		int index = (g_nextPool++) % g_poolCount;
		for (int tries = 1; tries < g_poolCount && g_slots[g_poolBase + index].keepUntil > g_now; ++tries) index = (g_nextPool++) % g_poolCount;
		Slot& s = g_slots[g_poolBase + index];
		s.keepUntil = g_now + std::max(1.0f, S().poolLifetime);
		s.blood = bloodType;
		s.started = g_now;
		return index;
	}
	inline void EndPool(int index)
	{
		if (index >= 0 && index < g_poolCount) g_slots[g_poolBase + index].keepUntil = 0.0;
	}

	// A flyer landed on a wall: the slot to paint its animated splatter with. Flyers from one hit
	// take turns across a few fresh slots, so neighbouring splatters differ. -1 when off.
	inline int StartWall(UInt32 owner, blood::Type bloodType)
	{
		if (!g_on || g_wallCount == 0 || !S().wallDrips) return -1;
		static UInt32 groupOwner = 0;
		static blood::Type groupBlood = blood::Type::kRed;
		static double groupTime = -100.0;
		static int group[kWallGroup] = {};
		static int groupSize = 0, groupNext = 0;
		if (owner != groupOwner || bloodType != groupBlood || g_now - groupTime > kWallShareSeconds) {
			groupSize = 0;
			groupNext = 0;
		}
		int index = 0;
		if (groupSize < std::min(kWallGroup, g_wallCount)) {
			index = (g_nextWall++) % g_wallCount;
			for (int tries = 1; tries < g_wallCount && g_slots[g_wallBase + index].keepUntil > g_now; ++tries) index = (g_nextWall++) % g_wallCount;
			Slot& s = g_slots[g_wallBase + index];
			s.blood = bloodType;
			std::array<std::uint32_t, 4> order{ 0, 1, 2, 3 };
			for (int i = 3; i > 0; --i) std::swap(order[i], order[g_rng.I(0, i)]);
			std::uint32_t layout = 0;
			for (std::uint32_t q = 0; q < 4; ++q) {
				layout |= order[q] << (q * 2);
				layout |= (g_rng.Next() & 1u) << (8 + q);
			}
			s.layout = layout;
			s.pace = g_rng.R(0.7f, 1.3f);
			s.started = g_now + g_rng.R(0.0f, 3.5f);
			s.primed = s.shown = -1.0;
			s.keepUntil = g_now + std::max(1.0f, S().wallLifetime);
			group[groupSize++] = index;
		} else {
			index = group[groupNext++ % groupSize];
		}
		groupOwner = owner;
		groupBlood = bloodType;
		groupTime = g_now;
		return index;
	}

	// ---------------------------------------------------------------------------------------------
	// Setup
	// ---------------------------------------------------------------------------------------------
	inline std::string LiveDir() { return g_dataPath + "Textures\\PulseEngine\\Live\\"; }

	inline void AddSlots(Kind kind, int count, const char* stem, int& base, int& made)
	{
		base = static_cast<int>(g_slots.size());
		made = 0;
		for (int i = 0; i < count; ++i) {
			Slot s;
			s.kind = kind;
			s.index = i;
			char tail[96];
			sprintf_s(tail, "pulseengine\\live\\%s%02d_d.dds", stem, i);
			s.tail = Lower(tail);  // ScanList normalizes incoming paths before the byte comparison.
			g_slots.push_back(std::move(s));
			++made;
		}
	}

	// The texture set a wound / gash slot copies: the first wound impact's own.
	inline void* TemplateTextureSet(const std::vector<Pointed>& list)
	{
		for (const auto& p : list)
			if (p.original) return p.original;
		return nullptr;
	}

	// Call at DeferredInit, after the vanilla flesh impacts were collected (pe_vanilla.h).
	inline void Install()
	{
		const Settings& st = S();
		if (!st.liveDecals) {
			PE_LOG("live decals: off in the INI (animated decals)");
			return;
		}
		if (!LoadSheet(LiveDir() + "Soak.pebf", g_soak)) return;
		if (!LoadSheet(LiveDir() + "Drip.pebf", g_drip, &g_soak)) g_drip = Sheet{};
		LoadSheet(LiveDir() + "Pool.pebf", g_pool);
		LoadSheet(LiveDir() + "Wall.pebf", g_wall);
		LoadSheet(LiveDir() + "Gash.pebf", g_gash);

		g_slots.clear();
		g_slots.reserve(kMaxWounds + kMaxPools + kMaxWalls + kMaxGashes);
		AddSlots(Kind::kWound, std::clamp(st.liveDecalSlots, 1, kMaxWounds), "Wound", g_woundBase, g_woundCount);
		AddSlots(Kind::kPool, g_pool.Ok() ? std::clamp(st.poolSlots, 1, kMaxPools) : 0, "Pool", g_poolBase, g_poolCount);
		AddSlots(Kind::kWall, g_wall.Ok() ? std::clamp(st.wallSlots, 1, kMaxWalls) : 0, "Wall", g_wallBase, g_wallCount);
		AddSlots(Kind::kGash, g_gash.Ok() ? std::clamp(st.gashSlots, 1, kMaxGashes) : 0, "Gash", g_gashBase, g_gashCount);

		// Wound and gash slots: texture sets made in memory from the impacts' own.
		void* woundTemplate = TemplateTextureSet(g_woundImpacts);
		void* gashTemplate = TemplateTextureSet(g_gashImpacts);
		if (!gashTemplate) gashTemplate = woundTemplate;
		for (Slot& s : g_slots) {
			if (s.kind != Kind::kWound && s.kind != Kind::kGash) continue;
			void* tmpl = s.kind == Kind::kWound ? woundTemplate : gashTemplate;
			char diffuse[96];
			sprintf_s(diffuse, "PulseEngine\\Live\\%s%02d_d.dds", s.kind == Kind::kWound ? "Wound" : "Gash", s.index);
			const float size = s.kind == Kind::kWound ? st.woundSize : st.gashSize;
			s.textureSet = tmpl ? eng::CloneTextureSet(tmpl, diffuse, s.kind == Kind::kWound ? "PulseEngine\\Live\\Soak_n.dds" : "PulseEngine\\Live\\Gash_n.dds", size, size) : nullptr;
		}
		if (!woundTemplate) {
			g_woundCount = 0;
			PE_ERROR("live decals: no vanilla flesh impact with a decal was found, so bullet wounds stay vanilla");
		}
		if (!gashTemplate || g_gashImpacts.empty()) g_gashCount = 0;
		g_on = true;
		ApplyToggles();
		PE_LOG("live decals: %d wound, %d pool, %d wall and %d gash slots; %u wound impacts, %u melee impacts",
			g_woundCount, g_poolCount, g_wallCount, g_gashCount, static_cast<unsigned>(g_woundImpacts.size()), static_cast<unsigned>(g_gashImpacts.size()));
	}

	// Loading a save restarts every animation from its finished frame.
	inline void Reset()
	{
		g_scanClock = ScanClock{};
		g_woundBatch = burst::Batch{};
		g_listStats = ListStats{};
		g_notReady = g_scans = g_uploads = g_uploadFailures = 0;
		for (Slot& s : g_slots) {
			s.started = 0.0;
			s.keepUntil = 0.0;
			s.owner = 0;
			s.drip = false;
			s.primed = s.shown = -1.0;
		}
	}
}
