// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Rendering: nothing the plugin draws is a game reference. Each loaded cell with blood in it gets
// two container nodes (moving things, decals) attached to its objects node; drops, decals, pools,
// ribbons and splashes are copies of the plugin's meshes (Meshes\PulseEngine\*.nif) attached to
// them and recycled through free lists. (The Dynamic Bloodpool Framework port's technique.)
#pragma once

#include "pe_engine.h"

namespace pe::render
{
	const std::string kDir = "PulseEngine\\";

	struct NodeSet
	{
		void* root = nullptr;
		void* geom = nullptr;
		void* mat = nullptr;   // private material (alpha fades) or null
		void* data = nullptr;  // private geometry data (ribbons, drips) or null
		std::string model;
	};

	inline std::unordered_map<std::string, std::vector<NodeSet>> g_free;
	inline std::unordered_map<std::string, bool> g_badModel;

	// Vegas Shaders / NVR light alpha-blended surfaces outdoors through their own path, where blood
	// came out pale; an alpha-tested cutout is drawn like any solid surface (the DBF port's finding).
	inline bool UseCutout() { return eng::RendererWantsCutout(); }

	inline bool Acquire(const std::string& model, bool uniqueMat, bool uniqueData, NodeSet& out, bool decal = false)
	{
		auto& fl = g_free[model];
		if (!fl.empty()) {
			out = fl.back();
			fl.pop_back();
			eng::SetHidden(out.root, false);
			return true;
		}
		if (g_badModel.count(model)) return false;
		void* root = eng::LoadModelCopy(model.c_str());
		if (!root) {
			PE_ERROR("could not load \"%s\" (Meshes\\%s missing?)", model.c_str(), model.c_str());
			g_badModel[model] = true;
			return false;
		}
		eng::IncRef(root);
		NodeSet ns;
		ns.root = root;
		ns.model = model;
		std::vector<void*> geoms;
		eng::CollectGeometry(root, "", geoms);
		ns.geom = geoms.empty() ? nullptr : geoms[0];
		if (ns.geom && uniqueData && eng::MakeDataUnique(ns.geom)) ns.data = eng::At<void*>(ns.geom, 0xB8);
		if (ns.geom && uniqueMat) ns.mat = eng::MakeMaterialUnique(ns.geom);
		if (ns.geom && decal) {
			eng::ApplyRenderMode(ns.geom, UseCutout(), 24);
			eng::ApplyShaderFlags(ns.geom, false, 0);
		}
		out = ns;
		return true;
	}

	inline void Recycle(NodeSet& ns, void* parent)
	{
		if (!ns.root) return;
		if (parent) eng::DetachChild(parent, ns.root);
		auto& fl = g_free[ns.model];
		if (fl.size() < 128) {
			eng::SetHidden(ns.root, true);
			fl.push_back(ns);
		} else {
			eng::Release(ns.root);
		}
		ns = NodeSet{};
	}

	// Material alpha (+0x3C), with the revision counter (+0x44) bumped so the renderer notices.
	inline void SetAlpha(NodeSet& ns, float a)
	{
		if (!ns.mat) return;
		a = Clamp(a, 0.0f, 1.0f);
		if (eng::At<float>(ns.mat, 0x3C) != a) {
			eng::At<float>(ns.mat, 0x3C) = a;
			++eng::At<UInt32>(ns.mat, 0x44);
		}
	}
	// Material emissive colour (+0x28..), for glowing blood.
	inline void SetEmissive(NodeSet& ns, float r, float g, float b)
	{
		if (!ns.mat) return;
		eng::At<float>(ns.mat, 0x28) = r;
		eng::At<float>(ns.mat, 0x2C) = g;
		eng::At<float>(ns.mat, 0x30) = b;
		++eng::At<UInt32>(ns.mat, 0x44);
	}

	struct CellRoot
	{
		TESObjectCELL* cell = nullptr;
		void* dyn = nullptr;     // drops, ribbons, splashes (moved every frame)
		void* decals = nullptr;  // decals, pools, wall drips
		int dynCount = 0, decalCount = 0;
		bool decalsDirty = false, boundsDirty = false;
		float boundTimer = 0.0f;
	};
	inline std::vector<std::unique_ptr<CellRoot>> g_roots;

	inline CellRoot* FindRoot(TESObjectCELL* cell)
	{
		for (auto& r : g_roots)
			if (r->cell == cell) return r.get();
		return nullptr;
	}

	inline CellRoot* RootFor(TESObjectCELL* cell)
	{
		if (CellRoot* r = FindRoot(cell)) return r;
		void* parent = eng::CellObjectNode(cell);
		if (!parent) return nullptr;
		auto r = std::make_unique<CellRoot>();
		r->cell = cell;
		r->dyn = eng::LoadModelCopy((kDir + "Root.nif").c_str());
		r->decals = eng::LoadModelCopy((kDir + "Root.nif").c_str());
		if (!r->dyn || !r->decals) {
			if (!g_badModel.count("Root")) PE_ERROR("could not load Meshes\\%sRoot.nif - nothing can be drawn in this cell", kDir.c_str());
			g_badModel["Root"] = true;
			return nullptr;
		}
		eng::IncRef(r->dyn);
		eng::IncRef(r->decals);
		eng::AttachChild(parent, r->dyn);
		eng::AttachChild(parent, r->decals);
		eng::UpdateNode(r->dyn);
		eng::UpdateNode(r->decals);
		g_roots.push_back(std::move(r));
		PE_TRACE("render: containers attached to cell %08X", cell->refID);
		return g_roots.back().get();
	}

	// Attach / detach a node to a cell's moving or decal container.
	inline bool AttachDyn(TESObjectCELL* cell, NodeSet& ns)
	{
		CellRoot* r = RootFor(cell);
		if (!r || !ns.root) return false;
		eng::AttachChild(r->dyn, ns.root);
		++r->dynCount;
		return true;
	}
	inline void ReleaseDyn(TESObjectCELL* cell, NodeSet& ns)
	{
		if (CellRoot* r = FindRoot(cell)) {
			Recycle(ns, r->dyn);
			--r->dynCount;
			r->boundsDirty = true;
		} else {
			Recycle(ns, nullptr);
		}
	}
	inline bool AttachDecal(TESObjectCELL* cell, NodeSet& ns)
	{
		CellRoot* r = RootFor(cell);
		if (!r || !ns.root) return false;
		eng::AttachChild(r->decals, ns.root);
		++r->decalCount;
		r->decalsDirty = true;
		return true;
	}
	inline void ReleaseDecal(TESObjectCELL* cell, NodeSet& ns)
	{
		if (CellRoot* r = FindRoot(cell)) {
			Recycle(ns, r->decals);
			--r->decalCount;
			r->decalsDirty = true;
		} else {
			Recycle(ns, nullptr);
		}
	}
	inline void MarkDecalsDirty(TESObjectCELL* cell)
	{
		if (CellRoot* r = FindRoot(cell)) r->decalsDirty = true;
	}

	inline void UpdateRoots(float dt)
	{
		for (auto& r : g_roots) {
			if (r->dynCount > 0) eng::UpdateDownward(r->dyn);
			if (r->decalsDirty) {
				eng::UpdateDownward(r->decals);
				r->decalsDirty = false;
				r->boundsDirty = true;
			}
			r->boundTimer -= dt;
			if ((r->dynCount > 0 || r->boundsDirty) && r->boundTimer <= 0.0f) {
				r->boundsDirty = false;
				r->boundTimer = 0.5f;
				if (void* parent = eng::Parent(r->dyn)) eng::UpdateUpward(parent);
			}
		}
	}

	// Detaches and frees a cell's containers. Whoever owns nodes in them recycles those first.
	inline void ReleaseRoot(CellRoot& r, bool nodeAlive)
	{
		for (void* c : { r.dyn, r.decals }) {
			if (!c) continue;
			if (nodeAlive)
				if (void* parent = eng::Parent(c)) eng::DetachChild(parent, c);
			eng::Release(c);
		}
		r.dyn = r.decals = nullptr;
	}
}
