// Pulse Engine, New Vegas port. GPL-3.0-or-later, see LICENSE.
#pragma once

#include "pe_base.h"

namespace pe::surface
{
	// The live texture is mapped across a small 8x8 grid. Each grid point is bound
	// to one triangle on the actual posed surface. Keep all fitting math relative
	// to the contact to preserve precision far from the world origin.
	constexpr int kSide = 9, kCount = kSide * kSide, kCenter = kCount / 2;
	struct Face { unsigned a, b, c; };
	struct Sample { Face tri{}; Vec3 weights{}; };
	struct Contact
	{
		float cost = 1.e20f;
		Vec3 at{}, normal{};
		Sample sample{};
		bool Valid() const { return cost < 1.e19f; }
	};
	inline bool Finite(Vec3 v)
	{
		return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
	}
	inline Vec3 Mix(Vec3 a, Vec3 b, Vec3 c, Vec3 w)
	{
		return a * w.x + b * w.y + c * w.z;
	}

	// Barycentric coordinates of the closest point to zero. Check the three edges
	// when the orthogonal projection lies beyond the triangle.
	inline Vec3 Closest(Vec3 a, Vec3 b, Vec3 c)
	{
		const Vec3 ab = b - a, ac = c - a, n = Cross(ab, ac);
		const float nn = Dot(n, n);
		if (nn > 1.e-10f) {
			const float y = Dot(Cross(-a, ac), n) / nn;
			const float z = Dot(Cross(ab, -a), n) / nn;
			if (y >= 0 && z >= 0 && y + z <= 1) return { 1 - y - z, y, z };
		}
		float best = 1.e30f;
		Vec3 w{};
		const auto edge = [&](Vec3 p, Vec3 d, Vec3 first, Vec3 last) {
			const float t = Clamp(-Dot(p, d) / std::max(1.e-10f, Dot(d, d)), 0, 1);
			const Vec3 v = p + d * t;
			if (Dot(v, v) < best) { best = Dot(v, v); w = first * (1 - t) + last * t; }
		};
		const Vec3 x{ 1, 0, 0 }, y{ 0, 1, 0 }, z{ 0, 0, 1 };
		edge(a, ab, x, y);
		edge(b, c - b, y, z);
		edge(c, -ac, z, x);
		return w;
	}

	// Prefer a surface on the shot line, facing the shooter. A collision shape
	// can be slightly larger or smaller than the drawn model.
	inline void Consider(Contact& best, Face f, Vec3 a, Vec3 b, Vec3 c, Vec3 outward)
	{
		const Vec3 cross = Cross(b - a, c - a);
		const float len = Length(cross);
		if (!(len > 1.e-4f)) return;
		const Vec3 n = cross * (1 / len);
		const float facing = Dot(n, outward);
		if (!(facing > 0.02f)) return;
		const auto flatten = [&](Vec3 v) { return v - outward * (0.74f * Dot(v, outward)); };
		const Vec3 w = Closest(flatten(a), flatten(b), flatten(c));
		const Vec3 p = Mix(a, b, c, w);
		const Vec3 q = flatten(p);
		const float cost = Dot(q, q) + 0.35f * (1 - facing);
		if (cost < best.cost && cost <= 49 && Dot(p, p) <= 256)
			best = { cost, p, n, { f, w } };
	}

	struct Grid
	{
		std::array<Sample, kCount> map{};
		std::array<float, kCount> cost{};
		Vec3 center{}, normal{}, x{}, y{};
		float step = 0;
		void Start(const Contact& hit, float size)
		{
			center = hit.at;
			normal = hit.normal;
			Basis(normal, x, y);
			step = size / (kSide - 1);
			map.fill(hit.sample);
			cost.fill(1.e20f);
			cost[kCenter] = 0;
		}
		void Add(Face f, Vec3 a, Vec3 b, Vec3 c)
		{
			const Vec3 n = Cross(b - a, c - a);
			if (!(Dot(n, normal) > 0.05f * Length(n))) return;
			const auto local = [&](Vec3 v) {
				v = v - center;
				return Vec3{ Dot(v, x), Dot(v, y), 0.25f * Dot(v, normal) };
			};
			a = local(a); b = local(b); c = local(c);
			for (int i = 0; i < kCount; ++i) {
				const Vec3 t{ (i % kSide - kSide / 2) * step, (i / kSide - kSide / 2) * step, 0 };
				const Vec3 w = Closest(a - t, b - t, c - t);
				const Vec3 v = Mix(a, b, c, w);
				const float d = Dist2(t, v);
				if (d < cost[i] && std::fabs(v.z) < step) {
					cost[i] = d;
					map[i] = { f, w };
				}
			}
		}
	};
}
