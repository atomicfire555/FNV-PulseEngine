// Pulse Engine - Blood Overhaul, New Vegas port
// Copyright (C) 2026 Ethnet (original Fallout 4 plugin), New Vegas port by atomicfire555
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
// Basics shared by every part: vectors, random numbers, the simulation clock, the game-thread
// scheduler and logging. Everything in the plugin runs on the game's main thread (xNVSE's main loop
// message) except the hit / death handlers, which only queue what they saw.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace pe
{
	constexpr float kPi = 3.14159265358979323846f;
	// Engine gravity in game units per second squared (the projectile records' gravity multiplies it).
	constexpr float kGravity = 686.0f;

	inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

	struct Vec3
	{
		float x = 0, y = 0, z = 0;
	};
	inline Vec3 operator+(Vec3 a, Vec3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	inline Vec3 operator-(Vec3 a, Vec3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	inline Vec3 operator*(Vec3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
	inline Vec3 operator-(Vec3 a) { return { -a.x, -a.y, -a.z }; }
	inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	inline Vec3 Cross(Vec3 a, Vec3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
	inline float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }
	inline float Dist2(Vec3 a, Vec3 b) { const Vec3 d = a - b; return Dot(d, d); }
	inline Vec3 Normalize(Vec3 a, Vec3 fallback = { 0, 0, 1 })
	{
		const float l = Length(a);
		return l < 1e-4f ? fallback : a * (1.0f / l);
	}

	// xorshift32: small, fast and good enough for spray variety.
	struct Rand
	{
		std::uint32_t s = 0x9E3779B9u;
		explicit Rand(std::uint32_t seed = 0x9E3779B9u) : s(seed ? seed : 1u) {}
		std::uint32_t Next()
		{
			s ^= s << 13;
			s ^= s >> 17;
			s ^= s << 5;
			return s;
		}
		float F() { return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f); }  // [0,1)
		float R(float a, float b) { return b <= a ? a : a + (b - a) * F(); }
		int I(int a, int b) { return b <= a ? a : a + static_cast<int>(Next() % static_cast<std::uint32_t>(b - a + 1)); }
		bool Chance(float pct) { return pct >= 100.0f || F() * 100.0f < pct; }
	};
	inline Rand g_rng{ 0x1234567u };

	// Two axes square to `axis`.
	inline void Basis(Vec3 axis, Vec3& u, Vec3& v)
	{
		const Vec3 a = std::fabs(axis.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
		u = Normalize(Cross(a, axis));
		v = Cross(axis, u);
	}

	// Pulse Engine's cone: a power of 1 fills the cone evenly, higher powers pack toward the middle.
	inline Vec3 RandomInCone(Vec3 axis, float coneRadians, float spreadPower, Rand& r = g_rng)
	{
		axis = Normalize(axis);
		const float spread = std::pow(r.F(), spreadPower);
		const float cosCone = std::cos(coneRadians);
		const float cosAngle = 1.0f - spread * (1.0f - cosCone);
		const float sinAngle = std::sqrt(std::max(0.0f, 1.0f - cosAngle * cosAngle));
		const float spin = r.F() * 2.0f * kPi;
		Vec3 t, b;
		Basis(axis, t, b);
		return axis * cosAngle + t * (sinAngle * std::cos(spin)) + b * (sinAngle * std::sin(spin));
	}

	// Row-major NiMatrix3 whose columns are the given axes (local X, Y, Z in world space).
	inline void BasisToMatrix(Vec3 x, Vec3 y, Vec3 z, float m[9])
	{
		m[0] = x.x; m[1] = y.x; m[2] = z.x;
		m[3] = x.y; m[4] = y.y; m[5] = z.y;
		m[6] = x.z; m[7] = y.z; m[8] = z.z;
	}
	inline Vec3 MulMatrix(const float m[9], Vec3 v)
	{
		return { m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z };
	}
	inline Vec3 MulTransposed(const float m[9], Vec3 v)
	{
		return { m[0] * v.x + m[3] * v.y + m[6] * v.z, m[1] * v.x + m[4] * v.y + m[7] * v.z, m[2] * v.x + m[5] * v.y + m[8] * v.z };
	}
	// Local +X along `dir`.
	inline void AlongMatrix(Vec3 dir, float m[9])
	{
		const Vec3 x = Normalize(dir, { 0, 0, -1 });
		Vec3 y, z;
		Basis(x, y, z);
		BasisToMatrix(x, y, z, m);
	}

	inline Vec3 CatmullRom(Vec3 a, Vec3 b, Vec3 c, Vec3 d, float t)
	{
		const float t2 = t * t, t3 = t2 * t;
		const auto blend = [&](float pa, float pb, float pc, float pd) {
			return 0.5f * ((2.0f * pb) + (-pa + pc) * t + (2.0f * pa - 5.0f * pb + 4.0f * pc - pd) * t2 + (-pa + 3.0f * pb - 3.0f * pc + pd) * t3);
		};
		return { blend(a.x, b.x, c.x, d.x), blend(a.y, b.y, c.y, d.y), blend(a.z, b.z, c.z, d.z) };
	}

	// ---------------------------------------------------------------------------------------------
	// Clock and scheduler. g_now advances with game time only while the game runs (not in menus),
	// so streams, pools and animations pause with the game, as Pulse Engine's game-thread tasks did.
	// ---------------------------------------------------------------------------------------------
	inline double g_now = 0.0;
	inline std::uint64_t g_frame = 0;

	struct Task
	{
		double due = 0.0;
		std::function<void()> run;
	};
	inline std::vector<Task> g_tasks;

	inline void After(float seconds, std::function<void()> fn) { g_tasks.push_back({ g_now + std::max(0.0f, seconds), std::move(fn) }); }

	inline void RunDueTasks()
	{
		if (g_tasks.empty()) return;
		std::vector<Task> due;
		const auto later = std::partition(g_tasks.begin(), g_tasks.end(), [](const Task& t) { return t.due > g_now; });
		due.assign(std::make_move_iterator(later), std::make_move_iterator(g_tasks.end()));
		g_tasks.erase(later, g_tasks.end());
		for (auto& t : due) t.run();  // a task may schedule another; it lands in g_tasks for a later frame
	}

	// Refills over time: at most `perSecond` a second, banked up to one second's worth.
	struct RateBudget
	{
		double last = 0.0;
		float bank = -1.0f;
		int Take(int wanted, float perSecond)
		{
			if (bank < 0.0f) bank = perSecond;
			bank = std::min(perSecond, bank + static_cast<float>(g_now - last) * perSecond);
			last = g_now;
			const int granted = std::max(0, std::min(wanted, static_cast<int>(bank)));
			bank -= static_cast<float>(granted);
			return granted;
		}
	};
}

// Logging. Level 0 says only that the mod loaded; 1 is Pulse Engine's "Detailed - TRACE".
inline int g_peTrace = 0;
#define PE_LOG(...) _MESSAGE(__VA_ARGS__)
#define PE_TRACE(...) do { if (g_peTrace >= 1) _MESSAGE(__VA_ARGS__); } while (0)
#define PE_ERROR(...) _ERROR(__VA_ARGS__)
