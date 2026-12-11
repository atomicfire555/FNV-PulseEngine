// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Blood in water: drops that reach water end at the surface and paint nothing on the bed below.
// Some throw up a splash where they broke the surface. Pulse Engine reuses Fallout 4's water splash
// in red, its spray a tenth the size and its surface blood spreading for eleven seconds; here the
// surface blood is the plugin's own disc (Meshes\PulseEngine\Water\Splash*.nif) spreading and fading
// over the same eleven seconds, and the spray is a crown of small drops (thrown by pe_drops.h).
#pragma once

#include "pe_blood.h"
#include "pe_render.h"

namespace pe::water
{
	enum class Source
	{
		kNone,
		kDrop,         // flyers and bouncers
		kStump,        // stump streams: many drops on one spot, so few splash
		kDeathStream,  // death streams: every drop by default, within their own cap
	};

	constexpr float kSpreadSeconds = 11.0f;

	struct Surface
	{
		render::NodeSet ns;
		TESObjectCELL* cell = nullptr;
		Vec3 pos;
		float age = 0.0f, size = 1.0f, spin = 0.0f;
		bool stream = false;
	};
	inline std::vector<Surface> g_surfaces;

	inline int StreamCount()
	{
		int n = 0;
		for (const auto& s : g_surfaces)
			if (s.stream) ++n;
		return n;
	}

	// Rolls whether a drop of `source` splashes. True when it should.
	inline bool Rolls(Source source)
	{
		const Settings& st = S();
		if (!st.waterSplashes || source == Source::kNone) return false;
		if (static_cast<int>(g_surfaces.size()) >= st.maxWaterSplashes) return false;
		switch (source) {
		case Source::kDrop: return g_rng.Chance(st.waterSplashChance);
		case Source::kStump: return StreamCount() < st.maxStreamWaterSplashes && g_rng.Chance(st.waterSplashStreamChance);
		default: return StreamCount() < st.maxStreamWaterSplashes && g_rng.Chance(st.waterSplashDeathStreamChance);
		}
	}

	inline bool AddSurface(TESObjectCELL* cell, const Vec3& at, blood::Type b, bool stream)
	{
		Surface s;
		char model[64];
		sprintf_s(model, "Water\\Splash%s.nif", blood::Suffix(b));
		if (!render::Acquire(render::kDir + model, true, false, s.ns)) return false;
		s.cell = cell;
		s.pos = at + Vec3{ 0, 0, 0.3f };
		s.size = g_rng.R(S().waterSplashScaleMin, S().waterSplashScaleMax) * 22.0f;
		s.spin = g_rng.R(0.0f, 2.0f * kPi);
		s.stream = stream;
		render::SetAlpha(s.ns, 0.0f);
		if (b == blood::Type::kGlow) render::SetEmissive(s.ns, 0.35f, 0.9f, 0.2f);
		if (!render::AttachDyn(cell, s.ns)) {
			render::Recycle(s.ns, nullptr);
			return false;
		}
		g_surfaces.push_back(std::move(s));
		return true;
	}

	inline void Update(float dt)
	{
		for (auto it = g_surfaces.begin(); it != g_surfaces.end();) {
			Surface& s = *it;
			s.age += dt;
			const float t = s.age / kSpreadSeconds;
			if (t >= 1.0f || !eng::CellObjectNode(s.cell)) {
				render::ReleaseDyn(s.cell, s.ns);
				it = g_surfaces.erase(it);
				continue;
			}
			// Spreads fast and then slowly, like ink in water, and thins as it goes.
			const float grow = 0.25f + 0.75f * (1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t));
			const float alpha = Clamp(s.age / 0.15f, 0.0f, 1.0f) * (1.0f - t) * (1.0f - t) * 0.85f;
			const float c = std::cos(s.spin), sn = std::sin(s.spin);
			float m[9];
			BasisToMatrix({ c, sn, 0 }, { -sn, c, 0 }, { 0, 0, 1 }, m);
			eng::SetLocalTransform(s.ns.root, s.pos, m, s.size * grow);
			render::SetAlpha(s.ns, alpha);
			++it;
		}
	}

	inline void OnCellDetach(TESObjectCELL* cell)
	{
		for (auto it = g_surfaces.begin(); it != g_surfaces.end();) {
			if (it->cell == cell) {
				render::ReleaseDyn(cell, it->ns);
				it = g_surfaces.erase(it);
			} else {
				++it;
			}
		}
	}
	inline void ReleaseAll()
	{
		for (auto& s : g_surfaces) render::ReleaseDyn(s.cell, s.ns);
		g_surfaces.clear();
	}
}
