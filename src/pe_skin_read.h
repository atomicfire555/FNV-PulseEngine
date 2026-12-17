// Pulse Engine, New Vegas port. GPL-3.0-or-later, see LICENSE.
// Read-only FalloutNV 1.4.0.525 geometry adapter. Layout references:
// JohnnyGuitarNVSE/JG/internal/Game/Gamebryo/NiSkin{Data,Instance,Partition}.hpp,
// JIP LN NVSE internal/netimmerse.h and internal/class_vtbls.h.
#pragma once

#include "pe_surface_fit.h"
#include "pe_engine.h"

namespace pe::surface
{
	struct Transform
	{
		float rot[9];
		Vec3 pos;
		float scale;
		Vec3 Apply(Vec3 p) const { return pos + MulMatrix(rot, p) * scale; }
		bool Valid() const
		{
			if (!(scale > 1.e-5f && scale < 1000) || !Finite(pos)) return false;
			for (float v : rot) if (!(std::fabs(v) < 1.01f)) return false;
			return true;
		}
	};
	struct BoneData
	{
		Transform bind;
		float bound[4];
		void* links;
		UInt16 count, pad;
	};
	struct Partition
	{
		void* table;
		UInt16* bones;
		float* weights;
		UInt16* vertices;
		UInt8* palette;
		UInt16* indices;
		UInt16* lengths;
		UInt16 nv, nt, nb, strips, stride, pad;
		void* buffer;
	};
	static_assert(sizeof(Transform) == 0x34);
	static_assert(sizeof(void*) != 4 || (sizeof(BoneData) == 0x4C && sizeof(Partition) == 0x2C));

	struct Link { Vec3 local; float weight; unsigned bone; };
	struct Vertex
	{
		Link links[4];
		int count = 0;
		Vec3 p{};
	};
	// Resolve the current path from a fresh actor lookup on every update. Identity
	// tokens are comparison-only. No borrowed pointers survive the hit callback.
	struct Path
	{
		UInt16 indices[40]{};
		int depth = 0;
		std::uintptr_t mesh = 0, skin = 0;
		void* Resolve(void* obj) const
		{
			for (int i = 0; i < depth; ++i) {
				if (!obj || !eng::IsNode(obj) || indices[i] >= eng::ChildSlots(obj) || (eng::At<UInt32>(obj, 0x30) & 1)) return nullptr;
				obj = eng::Child(obj, indices[i]);
			}
			if (!obj || reinterpret_cast<std::uintptr_t>(obj) != mesh || !eng::IsGeometry(obj) ||
				(eng::At<UInt32>(obj, 0x30) & 1)) return nullptr;
			void* cur = eng::At<void*>(obj, 0xBC);
			return reinterpret_cast<std::uintptr_t>(cur) == skin ? cur : nullptr;
		}
	};

	struct Skin
	{
		BoneData* bind = nullptr;
		void** nodes = nullptr;
		unsigned count = 0;
		bool Read(void* instance)
		{
			if (!instance) return false;
			const auto type = eng::At<UInt32>(instance, 0);
			if (type != 0x1069A84 && type != 0x1069B14) return false;
			void* data = eng::At<void*>(instance, 8);
			if (!data || eng::At<UInt32>(data, 0) != 0x109E574) return false;
			bind = eng::At<BoneData*>(data, 0x40);
			count = eng::At<UInt32>(data, 0x44);
			nodes = eng::At<void**>(instance, 0x14);
			return bind && nodes && count && count <= 256;
		}
	};
	inline const Transform& World(void* bone) { return eng::At<Transform>(bone, 0x68); }

	// A bounded scratch buffer shared between player hits on the main thread.
	// Partition indices and skins are consumed before returning to the game.
	struct Search
	{
		Vec3 point{}, out{};
		Contact hit{};
		Path best{}, path{};
		int nodes = 0, geometries = 0, parts = 0, tested = 0, remaining = 48000;
		std::vector<Vertex> work, selected;
		std::vector<Face> faces, chosen;
		void Start(Vec3 p, Vec3 n)
		{
			point = p; out = n; hit = {}; best = {}; path = {};
			nodes = geometries = parts = tested = 0; remaining = 48000;
			selected.clear(); chosen.clear();
		}
		void Triangle(unsigned a, unsigned b, unsigned c, Contact& cur)
		{
			if (a >= work.size() || b >= work.size() || c >= work.size() || a == b || b == c || a == c) return;
			const Vertex& va = work[a]; const Vertex& vb = work[b]; const Vertex& vc = work[c];
			if (!va.count || !vb.count || !vc.count) return;
			++tested;
			const Vec3 p = va.p, q = vb.p, r = vc.p;
			const auto away = [](float x, float y, float z) {
				return (x > 32 && y > 32 && z > 32) || (x < -32 && y < -32 && z < -32);
			};
			if (away(p.x, q.x, r.x) || away(p.y, q.y, r.y) || away(p.z, q.z, r.z)) return;
			const Face f{ a, b, c };
			Consider(cur, f, p, q, r, out);
			faces.push_back(f);
		}
		void Part(const Partition& p, const Skin& s, const Vec3* verts, unsigned nv)
		{
			if (!p.indices || !p.bones || !p.weights || !p.nv || !p.nt || p.nv > nv || !p.nb || p.nb > s.count ||
				p.stride < 1 || p.stride > 4 || p.strips > 2048 || (p.strips && !p.lengths)) return;
			const int cost = std::max<int>(p.nv, p.nt);
			if (cost > remaining) return;
			remaining -= cost;
			++parts;
			work.resize(p.nv);
			for (unsigned i = 0; i < p.nv; ++i) {
				auto& v = work[i];
				v.count = 0; v.p = {};
				const unsigned index = p.vertices ? p.vertices[i] : i;
				if (index >= nv || !Finite(verts[index])) continue;
				float total = 0;
				for (unsigned j = 0; j < p.stride; ++j) {
					const unsigned ix = i * p.stride + j;
					const float w = p.weights[ix];
					if (!(w > 0 && w <= 1.001f)) continue;
					const unsigned local = p.palette ? p.palette[ix] : j;
					if (local >= p.nb) continue;
					const unsigned b = p.bones[local];
					if (b >= s.count || !s.nodes[b]) continue;
					const Vec3 q = s.bind[b].bind.Apply(verts[index]);
					const Vec3 world = World(s.nodes[b]).Apply(q);
					if (!Finite(world)) continue;
					v.p = v.p + (world - point) * w;
					v.links[v.count++] = { q, w, b };
					total += w;
				}
				if (total < 0.98f || total > 1.02f) { v.count = 0; continue; }
				v.p = v.p * (1 / total);
				for (int k = 0; k < v.count; ++k) v.links[k].weight /= total;
			}
			Contact cur;
			faces.clear();
			const auto* ix = p.indices;
			if (!p.strips) {
				for (int i = 0; i < p.nt; ++i, ix += 3) Triangle(ix[0], ix[1], ix[2], cur);
			} else {
				unsigned used = 0;
				for (unsigned i = 0; i < p.strips; ++i) {
					const unsigned n = p.lengths[i];
					if (n < 3 || used + n - 2 > p.nt) return;
					used += n - 2;
					for (unsigned j = 2; j < n; ++j)
						Triangle(ix[j-2+(j&1)], ix[j-1-(j&1)], ix[j], cur);
					ix += n;
				}
			}
			if (cur.cost < hit.cost) {
				hit = cur; best = path;
				selected.swap(work);
				chosen.swap(faces);
			}
		}
		void Mesh(void* obj)
		{
			void* shader = eng::At<void*>(obj, 0xA8);
			if (shader && eng::At<UInt32>(shader, 0) == 0x10B9828) return;
			void* instance = eng::At<void*>(obj, 0xBC);
			void* data = eng::At<void*>(obj, 0xB8);
			Skin s;
			if (!s.Read(instance) || !data) return;
			++geometries;
			const unsigned nv = eng::At<UInt16>(data, 8);
			const auto* verts = eng::At<Vec3*>(data, 0x20);
			if (!verts || nv < 3) return;
			void* partition = eng::At<void*>(instance, 0x0C);
			if (!partition) partition = eng::At<void*>(eng::At<void*>(instance, 8), 8);
			if (!partition || eng::At<UInt32>(partition, 0) != 0x109E47C) return;
			const auto count = eng::At<UInt32>(partition, 8);
			auto* list = eng::At<Partition*>(partition, 0x0C);
			if (!list || count > 128) return;
			path.mesh = reinterpret_cast<std::uintptr_t>(obj);
			path.skin = reinterpret_cast<std::uintptr_t>(instance);
			for (unsigned i = 0; i < count && remaining > 0; ++i) Part(list[i], s, verts, nv);
		}
		void Walk(void* obj, int depth = 0)
		{
			if (!obj || nodes >= 1024 || !remaining || depth > 40) return;
			++nodes;
			if (eng::At<UInt32>(obj, 0x30) & 1) return;
			if (eng::IsGeometry(obj)) { path.depth = depth; Mesh(obj); return; }
			if (depth == 40 || !eng::IsNode(obj)) return;
			const UInt16 n = eng::ChildSlots(obj);
			if (n > 1024) return;
			for (UInt16 i = 0; i < n && nodes < 1024 && remaining; ++i) {
				path.indices[depth] = i;
				Walk(eng::Child(obj, i), depth + 1);
			}
		}

		void Fit(Grid& g, float size) const
		{
			g.Start(hit, size);
			const auto add = [&](Face t) { g.Add(t, selected[t.a].p, selected[t.b].p, selected[t.c].p); };
			add(hit.sample.tri);
			int budget = 384;
			for (Face t : chosen) {
				const Vec3 a = selected[t.a].p - hit.at, b = selected[t.b].p - hit.at, c = selected[t.c].p - hit.at;
				const float limit = size * 0.85f;
				const auto beyondPatch = [limit](float x, float y, float z) {
					return (x > limit && y > limit && z > limit) || (x < -limit && y < -limit && z < -limit);
				};
				if (beyondPatch(a.x,b.x,c.x) || beyondPatch(a.y,b.y,c.y) || beyondPatch(a.z,b.z,c.z)) continue;
				add(t);
				if (!--budget) break;
			}
		}
	};
}
