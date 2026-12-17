// Pulse Engine, New Vegas port. GPL-3.0-or-later, see LICENSE.
// A second route for player bullet wounds. The ordinary lighting mesh is owned
// by Pulse's cell container. We never add or modify nodes on a loaded actor.
#pragma once

#include "pe_skin_read.h"
#include "pe_streams.h"

namespace pe::surface
{
	constexpr unsigned kLimit = 32, kPerActor = 8, kPerFrame = 3;
	struct Mark
	{
		TESObjectCELL* cell = nullptr;
		UInt32 actor = 0;
		double born = 0;
		int slot = 0;
		render::NodeSet mesh;
		Path path;
		streams::Wound rigid;
		std::vector<Vertex> sources;
		std::vector<unsigned> joints;
		std::vector<Transform> last;
		std::array<Sample, kCount> grid{};
		Vec3 center{}, initialNormal{};
		bool drawn = false;

		// Compact the 81 samples down to just the vertices and bones they touch.
		void Bind(const Search& search)
		{
			Grid fit;
			search.Fit(fit, S().woundSize);
			initialNormal = fit.normal;
			path = search.best;
			grid = fit.map;
			std::array<int, 256> joint;
			joint.fill(-1);
			std::vector<int> remap(search.selected.size(), -1);
			const auto vertex = [&](unsigned& i) {
				if (remap[i] < 0) {
					remap[i] = static_cast<int>(sources.size());
					Vertex v = search.selected[i];
					for (int j = 0; j < v.count; ++j) {
						unsigned& b = v.links[j].bone;
						if (joint[b] < 0) {
							joint[b] = static_cast<int>(joints.size());
							joints.push_back(b);
						}
						b = static_cast<unsigned>(joint[b]);
					}
					sources.push_back(v);
				}
				i = static_cast<unsigned>(remap[i]);
			};
			for (auto& sample : grid) {
				vertex(sample.tri.a); vertex(sample.tri.b); vertex(sample.tri.c);
			}
			last.resize(joints.size());
		}

		bool ReadPose(void* root, bool& changed)
		{
			Skin s;
			if (!s.Read(path.Resolve(root))) return false;
			for (std::size_t i = 0; i < joints.size(); ++i) {
				const unsigned j = joints[i];
				if (j >= s.count || !s.nodes[j]) return false;
				const auto& pose = World(s.nodes[j]);
				if (!pose.Valid()) return false;
				if (!drawn || std::memcmp(&last[i], &pose, sizeof(Transform))) {
					last[i] = pose;
					changed = true;
				}
			}
			return true;
		}

		bool Deform()
		{
			for (Vertex& v : sources) {
				v.p = {};
				for (int j = 0; j < v.count; ++j) {
					const auto& link = v.links[j];
					v.p = v.p + last[link.bone].Apply(link.local) * link.weight;
				}
			}
			Vec3 points[kCount];
			for (int i = 0; i < kCount; ++i) {
				const Face f = grid[i].tri;
				points[i] = Mix(sources[f.a].p, sources[f.b].p, sources[f.c].p, grid[i].weights);
			}
			center = points[kCenter];
			const float size = S().woundSize;
			if (!Finite(center) || !(size > 0)) return false;
			const Face f = grid[kCenter].tri;
			const Vec3 a = sources[f.a].p;
			const Vec3 n = Normalize(Cross(sources[f.b].p-a, sources[f.c].p-a), initialNormal);
			Vec3 x, y;
			Basis(n, x, y);
			float rot[9];
			BasisToMatrix(x, y, n, rot);
			Vec3* verts = eng::At<Vec3*>(mesh.data, 0x20);
			if (!verts) return false;
			for (int i = 0; i < kCount; ++i) {
				const Vec3 delta = points[i] - center;
				if (!Finite(delta) || Dot(delta, delta) > size * size * 2.25f) return false;
				verts[i] = MulTransposed(rot, delta + n * 0.18f) * (1 / size);
			}
			eng::At<UInt16>(mesh.data, 0x0E) |= 1;
			eng::SetLocalTransform(mesh.root, center, rot, size);
			return true;
		}

		bool Move(TESObjectREFR* ref)
		{
			if (!ref || ref->parentCell != cell) return false;
			if (rigid.valid) {
				TESObjectREFR* target = nullptr;
				Vec3 n, x, y;
				if (!streams::WoundInWorld(rigid, target, center, n) || !Finite(center) || !Finite(n)) return false;
				n = Normalize(n);
				Basis(n, x, y);
				float rot[9];
				BasisToMatrix(x, y, n, rot);
				eng::SetLocalTransform(mesh.root, center + n * 0.28f, rot, S().woundSize * 0.8f);
			} else {
				bool changed = false;
				if (!ReadPose(eng::RefNiNode(ref), changed)) return false;
				if (!changed) return true;
				if (!Deform()) return false;
			}
			drawn = true;
			return true;
		}
	};

	inline Search scratch;
	inline std::deque<Mark> marks;
	inline bool fault = false;
	inline unsigned used = 0, reports = 0;
	inline std::uint64_t frame = 0;
	inline void Disable()
	{
		fault = true;
		PE_ERROR("wound/surface read fault, projection disabled until reload");
	}
	inline bool Scan(void* root)
	{
		__try { scratch.Walk(root); return true; }
		__except (EXCEPTION_EXECUTE_HANDLER) { Disable(); return false; }
	}
	inline bool Move(Mark& m, TESObjectREFR* actor)
	{
		__try { return m.Move(actor); }
		__except (EXCEPTION_EXECUTE_HANDLER) { Disable(); return false; }
	}
	inline auto Remove(std::deque<Mark>::iterator it)
	{
		render::ReleaseDyn(it->cell, it->mesh);
		return marks.erase(it);
	}
	inline void Clear(TESObjectCELL* cell = nullptr)
	{
		for (auto it = marks.begin(); it != marks.end();)
			if (!cell || cell == it->cell) it = Remove(it); else ++it;
		if (!cell) { fault = false; used = reports = 0; }
	}
	inline void Update()
	{
		const double life = S().gameSkinDecalLifetime > 0 ? S().gameSkinDecalLifetime : 180.0;
		for (auto it = marks.begin(); it != marks.end();) {
			if (fault || !S().surfaceWounds || !live::WoundsActive() || g_now - it->born >= life ||
				!Move(*it, eng::LiveRef(it->actor, true))) {
				if (S().woundTrace && reports < 256) {
					++reports;
					PE_LOG("wound/surface released target=%08X slot=%d age=%.2f", it->actor, it->slot, g_now-it->born);
				}
				it = Remove(it);
			} else ++it;
		}
	}

	inline void Place(TESObjectREFR* ref, const burst::Hit& hit, Vec3 normal, int slot)
	{
		if (!S().surfaceWounds || slot < 0 || slot >= live::g_woundCount || !hit.ranged || !eng::Player() ||
			hit.attacker != eng::Player()->refID || !Finite(hit.pos) || Dot(hit.pos, hit.pos) < 1 || !Finite(normal)) return;
		if (frame != g_frame) { used = 0; frame = g_frame; }
		const Vec3 eye = eng::RefPos(eng::Player()) + Vec3{ 0, 0, 95 };
		const Vec3 view = Normalize(eye - hit.pos);
		if (Dot(view, normal) < 0.5f) normal = view;
		scratch.Start(hit.pos, normal);
		const auto report = [&](const char* what, float offset = 0.0f) {
			if (!S().woundTrace || reports >= 256) return;
			++reports;
			PE_LOG("wound/surface %s target=%08X base=%08X creature=%d slot=%d meshes=%d parts=%d triangles=%d offset=%.2f active=%u",
				what, ref->refID, ref->baseForm ? ref->baseForm->refID : 0u, ref->typeID == kFormType_Creature ? 1 : 0,
				slot, scratch.geometries, scratch.parts, scratch.tested, offset, static_cast<unsigned>(marks.size()));
		};
		if (fault) return report("disabled");
		if (used >= kPerFrame) return report("frame-limit");
		++used;
		if (!Scan(eng::RefNiNode(ref))) return;
		Mark m;
		// Keep moving wounds with the dynamic effects so a limb movement does not
		// force another update of all the stationary stains in the cell.
		m.actor = ref->refID; m.cell = ref->parentCell; m.born = g_now; m.slot = slot;
		if (scratch.hit.Valid()) m.Bind(scratch);
		else {
			// Some meshes discard CPU arrays. Only then approximate the impact
			// with the same named-bone fallback used by the death streams.
			if (scratch.tested) return report("no-near-face");
			if (!streams::MakeWound(ref, hit.pos, normal, m.rigid)) return report("no-bone");
		}
		char file[64];
		sprintf_s(file, "Decals\\LiveWound%02d.nif", slot);
		if (!render::Acquire(render::kDir + file, false, true, m.mesh, true)) return report("missing-model");
		if (!m.mesh.data || eng::At<UInt16>(m.mesh.data, 8) != kCount || !eng::At<Vec3*>(m.mesh.data, 0x20)) {
			render::Recycle(m.mesh, nullptr);
			return report("invalid-model");
		}
		eng::ApplyShaderFlags(m.mesh.geom, false, 4);
		eng::At<float>(m.mesh.data, 0x1C) = 1.6f;
		if (m.rigid.valid) {
			// Reset grid after reuse of a deformed mark. Slightly curve the edges inward.
			auto* verts = eng::At<Vec3*>(m.mesh.data, 0x20);
			for (int i = 0; i < kCount; ++i) {
				const float u = (i % kSide) / 8.0f - 0.5f, v = (i / kSide) / 8.0f - 0.5f;
				verts[i] = { u, v, -0.32f * (u*u+v*v) };
			}
			eng::At<UInt16>(m.mesh.data, 0x0E) |= 1;
		}
		if (!Move(m, ref) || !render::AttachDyn(m.cell, m.mesh)) {
			render::Recycle(m.mesh, nullptr);
			return report("attach-failed");
		}
		const auto same = [&](const Mark& old) { return old.actor == m.actor; };
		if (std::count_if(marks.begin(), marks.end(), same) >= kPerActor)
			Remove(std::find_if(marks.begin(), marks.end(), same));
		if (marks.size() >= kLimit) Remove(marks.begin());
		marks.push_back(std::move(m));
		report(marks.back().rigid.valid ? "bone" : "bound", Length(marks.back().center - hit.pos));
	}
}
