// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Engine layer (FalloutNV.exe 1.4.0.525). The first part is the engine layer of the Dynamic
// Bloodpool Framework New Vegas port (atomicfire555, GPL-3.0): model copies, scene graph nodes,
// private geometry / materials, Havok rays, sounds, actor values. Addresses come from JIP LN NVSE
// (GPL-3.0) and xNVSE. The Pulse Engine additions follow it.
//
// Engine addresses used by the first part:
//   0x11C3B3C  ModelLoader* singleton                     (xNVSE GameTasks.cpp)
//   0x4493D0   model cache lookup  (map, path, Model**)   (JIP hooks.h LoadModelCopy)
//   0x43C6E0 / 0x43CCF0 / 0x43D180 / 0x43C830  file model load path (JIP LoadModelCopy)
//   0x4AD0C0 / 0x4AD1D0  NiCloningProcess ctor(bucketCount) / dtor (JIP NiObjectCopyInfo)
//   vtbl+0x48 CreateClone, +0x68 ProcessClone           (JIP NiAVObject::CreateCopy)
//   vtbl+0xA4 UpdateDownwardPass, NiNode +0xDC AddObject, +0xE8 RemoveObject, +0xFC UpdateUpwardPass
//   0x458440   TES ray pick (RayCastData*, 1)           (JIP _GetRayCastObject)
//   0x11DEA10  TES*;  0x11F6394 TimeGlobal;  0x11D8A80 InterfaceManager*
//   NiAVObject: +0x08 name, +0x18 parent, +0x20 world bound, +0x30 flags, +0x34 local transform,
//     +0x68 world transform; NiNode: +0xA0 children data, +0xA6 child slots used
//   NiGeometry: +0x24 property list, +0x9C alpha, +0xA4 material, +0xA8 shader, +0xB8 geometry data
//   NiGeometryData: +0x08 count, +0x0C data flags, +0x0E dirty, +0x10 bound, +0x20 verts,
//     +0x24 normals, +0x28 colours, +0x2C uvs;  NiTriShapeData: +0x40 triangle count, +0x48 triangles
//   0xAA13E0 NiAlloc;  0xAA3E40 / 0x11F6238 game heap alloc;  0xA7B630 NiTriShapeData ctor
//   0xA756D0 NiMaterialProperty::Create;  0xA5A040 + 0xB57BD0 assign geometry properties
//   Actor +0x68 BaseProcess (vtbl+0x770 GetHitData, +0x454 IsWeaponOut), +0x108 life state
//   TESObjectCELL +0xC4 render data (+0 master node, child 3 = objects node)
#pragma once

#include "pe_base.h"

namespace pe
{
	// Which Havok layer the plugin's rays use (static geometry and everything solid; RayCastWorld
	// then skips bodies and the player).
	inline int g_collisionLayer = 1;

	namespace eng
	{
		constexpr UInt32 kAddr_ModelLoader = 0x11C3B3C;
		constexpr UInt32 kAddr_ModelCacheLookup = 0x4493D0;
		constexpr UInt32 kAddr_FileModel_Ctor = 0x43C6E0;
		constexpr UInt32 kAddr_FileModel_Load = 0x43CCF0;
		constexpr UInt32 kAddr_FileModel_Finish = 0x43D180;
		constexpr UInt32 kAddr_FileModel_Dtor = 0x43C830;
		constexpr UInt32 kAddr_CloningProcess_Ctor = 0x4AD0C0;
		constexpr UInt32 kAddr_CloningProcess_Dtor = 0x4AD1D0;
		constexpr UInt32 kAddr_TES = 0x11DEA10;
		constexpr UInt32 kAddr_TES_PickObject = 0x458440;
		constexpr UInt32 kAddr_TimeGlobal = 0x11F6394;
		constexpr UInt32 kAddr_InterfaceManager = 0x11D8A80;
		constexpr UInt32 kAddr_NiAlloc = 0xAA13E0;
		constexpr UInt32 kAddr_GameHeap = 0x11F6238;
		constexpr UInt32 kAddr_GameHeapAlloc = 0xAA3E40;
		constexpr UInt32 kAddr_NiTriShapeData_Ctor = 0xA7B630;
		constexpr UInt32 kAddr_NiMaterialProperty_Create = 0xA756D0;
		constexpr UInt32 kAddr_ReturnThis = 0x6815C0;   // NiNode vtbl+0x0C
		constexpr UInt32 kAddr_ReturnThis2 = 0xE68810;  // NiGeometry vtbl+0x18

		constexpr float kHavokUnit = 0.142875f;         // game units -> Havok (JIP kUnitConv)

		template <typename T>
		inline T& At(const void* base, UInt32 off) { return *reinterpret_cast<T*>(reinterpret_cast<UInt8*>(const_cast<void*>(base)) + off); }
		inline UInt32 VFunc(const void* obj, UInt32 off) { return (*reinterpret_cast<UInt32* const*>(obj))[off / 4]; }

		inline bool IsNode(const void* obj) { return obj && VFunc(obj, 0x0C) == kAddr_ReturnThis; }
		inline bool IsGeometry(const void* obj) { return obj && VFunc(obj, 0x18) == kAddr_ReturnThis2; }
		inline const char* Name(const void* obj) { const char* n = At<const char*>(obj, 0x08); return n ? n : ""; }

		inline void IncRef(void* obj) { InterlockedIncrement(reinterpret_cast<volatile LONG*>(reinterpret_cast<UInt8*>(obj) + 4)); }
		inline void Release(void* obj)
		{
			if (!obj) return;
			if (InterlockedDecrement(reinterpret_cast<volatile LONG*>(reinterpret_cast<UInt8*>(obj) + 4)) <= 0)
				ThisStdCall<void>(VFunc(obj, 0x04), obj);  // DeleteThis (JIP NiReleaseObject)
		}

		struct NiUpdateDataRaw { UInt8 bytes[0x0C]; };

		inline void UpdateNode(void* obj)
		{
			NiUpdateDataRaw upd{};
			ThisStdCall<void>(VFunc(obj, 0xA4), obj, &upd, 0u);  // UpdateDownwardPass
			if (void* parent = At<void*>(obj, 0x18))
				ThisStdCall<void>(VFunc(parent, 0xFC), parent);     // UpdateUpwardPass (bounds)
		}

		inline UInt16 ChildSlots(const void* node) { return At<UInt16>(node, 0xA6); }
		inline void* Child(const void* node, UInt16 i) { return At<void**>(node, 0xA0)[i]; }

		void* FindByName(void* obj, const char* name, int depth = 0)
		{
			if (!obj || depth > 64) return nullptr;
			if (_stricmp(Name(obj), name) == 0) return obj;
			if (!IsNode(obj)) return nullptr;
			const UInt16 n = ChildSlots(obj);
			for (UInt16 i = 0; i < n; ++i)
				if (void* hit = FindByName(Child(obj, i), name, depth + 1)) return hit;
			return nullptr;
		}

		int CountNodesWithPrefix(void* obj, const char* prefix, std::size_t len, int depth = 0)
		{
			if (!obj || depth > 64 || !IsNode(obj)) return 0;
			int n = _strnicmp(Name(obj), prefix, len) == 0 ? 1 : 0;
			const UInt16 slots = ChildSlots(obj);
			for (UInt16 i = 0; i < slots; ++i) n += CountNodesWithPrefix(Child(obj, i), prefix, len, depth + 1);
			return n;
		}

		void CollectGeometry(void* obj, const std::string& wanted, std::vector<void*>& out, int depth = 0)
		{
			if (!obj || depth > 64) return;
			if (IsGeometry(obj)) {
				if (wanted.empty() || _stricmp(Name(obj), wanted.c_str()) == 0) out.push_back(obj);
				return;
			}
			if (!IsNode(obj)) return;
			const UInt16 n = ChildSlots(obj);
			for (UInt16 i = 0; i < n; ++i) CollectGeometry(Child(obj, i), wanted, out, depth + 1);
		}

		inline Vec3 WorldPos(const void* obj) { return { At<float>(obj, 0x8C), At<float>(obj, 0x90), At<float>(obj, 0x94) }; }
		inline const float* WorldRot(const void* obj) { return &At<float>(obj, 0x68); }

		void SetLocalTransform(void* obj, const Vec3& pos)
		{
			float* rot = &At<float>(obj, 0x34);
			const float ident[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
			std::copy(ident, ident + 9, rot);
			At<float>(obj, 0x58) = pos.x;
			At<float>(obj, 0x5C) = pos.y;
			At<float>(obj, 0x60) = pos.z;
			At<float>(obj, 0x64) = 1.0f;
		}
		inline void SetHidden(void* obj, bool hidden)
		{
			UInt32& f = At<UInt32>(obj, 0x30);
			f = hidden ? (f | 1u) : (f & ~1u);
		}

		// NiCloningProcess (JIP: NiObjectCopyInfo)
		struct CloningProcess
		{
			UInt8 raw[0x1C];
			CloningProcess()
			{
				std::memset(raw, 0, sizeof(raw));
				ThisStdCall<void>(kAddr_CloningProcess_Ctor, raw, 0x97u);
				float* scale = reinterpret_cast<float*>(raw + 0x10);
				scale[0] = scale[1] = scale[2] = 1.0f;
			}
			~CloningProcess() { ThisStdCall<void>(kAddr_CloningProcess_Dtor, raw); }
			CloningProcess(const CloningProcess&) = delete;
			CloningProcess& operator=(const CloningProcess&) = delete;
		};

		void* CloneObject(void* obj)
		{
			CloningProcess cp;
			void* copy = ThisStdCall<void*>(VFunc(obj, 0x48), obj, cp.raw);  // CreateClone
			ThisStdCall<void>(VFunc(obj, 0x68), obj, cp.raw);                // ProcessClone
			return copy;
		}

		// JIP LN's LoadModelCopy: cached model -> independent copy of its scene graph.
		void* LoadModelCopy(const char* path)
		{
			void* loader = *reinterpret_cast<void**>(kAddr_ModelLoader);
			if (!loader) return nullptr;
			void* map = *reinterpret_cast<void**>(loader);
			void* model = nullptr;
			if (!ThisStdCall<bool>(kAddr_ModelCacheLookup, map, path, &model) || !model) {
				alignas(16) UInt8 fileModel[0x44] = {};
				void* res = ThisStdCall<void*>(kAddr_FileModel_Ctor, fileModel, path, 0u, 0u, 1u, 0u);
				if (res) {
					At<UInt8>(res, 0x3C) |= 0x10;
					ThisStdCall<void>(kAddr_FileModel_Load, res);
				}
				ThisStdCall<void>(kAddr_FileModel_Finish, fileModel);
				ThisStdCall<void>(kAddr_FileModel_Dtor, fileModel);
				model = *reinterpret_cast<void**>(fileModel + 0x30);
				if (!model) return nullptr;
			}
			if (At<UInt32>(model, 0x08) == 0) InterlockedIncrement(reinterpret_cast<volatile LONG*>(reinterpret_cast<UInt8*>(model) + 0x08));
			void* node = At<void*>(model, 0x0C);
			if (!node) return nullptr;
			void* copy = CloneObject(node);
			if (!copy) return nullptr;
			SetHidden(copy, false);
			SetLocalTransform(copy, { 0, 0, 0 });
			return copy;
		}

		inline void* HeapAlloc(UInt32 size) { return ThisStdCall<void*>(kAddr_GameHeapAlloc, reinterpret_cast<void*>(kAddr_GameHeap), size); }

		template <typename T>
		T* HeapCopy(const T* src, UInt32 count, const T& fill)
		{
			T* dst = static_cast<T*>(HeapAlloc(count * sizeof(T)));
			if (!dst) return nullptr;
			for (UInt32 i = 0; i < count; ++i) dst[i] = src ? src[i] : fill;
			return dst;
		}

		struct F2 { float v[2]; };
		struct F3 { float v[3]; };
		struct F4 { float v[4]; };
		struct Tri { UInt16 v[3]; };

		// Gives a geometry its own NiTriShapeData. The engine's clone of geometry data shares the vertex
		// arrays (seen in testing), so a fresh object is built with the engine's constructor from copies of
		// the arrays on the game heap: the engine owns and frees them like any other mesh.
		bool MakeDataUnique(void* geom)
		{
			void*& data = At<void*>(geom, 0xB8);
			if (!data) return false;
			if (!ThisStdCall<void*>(VFunc(data, 0x98), data)) {  // GetShapeData: NiTriShapeData only
				_ERROR("pool geometry \"%s\" is not an NiTriShape", Name(geom));
				return false;
			}
			const UInt32 n = At<UInt16>(data, 0x08);
			const UInt32 nt = At<UInt16>(data, 0x40);
			const Tri* srcTris = At<Tri*>(data, 0x48);
			if (n < 3 || !nt || !srcTris || !At<F3*>(data, 0x20)) return false;

			F3* verts = HeapCopy(At<F3*>(data, 0x20), n, F3{ { 0, 0, 0 } });
			F3* normals = HeapCopy(At<F3*>(data, 0x24), n, F3{ { 0, 0, 1 } });
			F4* colors = HeapCopy(At<F4*>(data, 0x28), n, F4{ { 1, 1, 1, 1 } });
			F2* uvs = HeapCopy(At<F2*>(data, 0x2C), n, F2{ { 0, 0 } });
			Tri* tris = HeapCopy(srcTris, nt, Tri{ { 0, 0, 0 } });
			void* mem = CdeclCall<void*>(kAddr_NiAlloc, 0x58u);
			if (!verts || !normals || !colors || !uvs || !tris || !mem) {
				_ERROR("out of memory building pool geometry");
				return false;
			}
			void* copy = ThisStdCall<void*>(kAddr_NiTriShapeData_Ctor, mem, n, verts, normals, colors, uvs, 1u, 0u, nt, tris);
			if (!copy || At<void*>(copy, 0x20) != verts || At<void*>(copy, 0x28) != colors) {
				_ERROR("NiTriShapeData constructor did not take the arrays (got %p)", copy);
				return false;
			}
			// Same data / consistency flags as the model (the pool NIFs are CT_VOLATILE).
			At<UInt16>(copy, 0x0C) = At<UInt16>(data, 0x0C);
			At<UInt16>(copy, 0x0E) = static_cast<UInt16>((At<UInt16>(copy, 0x0E) & 0x0FFF) | (At<UInt16>(data, 0x0E) & 0xF000));
			At<UInt8>(copy, 0x38) = At<UInt8>(data, 0x38);
			At<UInt8>(copy, 0x39) = At<UInt8>(data, 0x39);
			IncRef(copy);
			void* old = data;
			data = copy;
			Release(old);
			return true;
		}

		// Exact copy of JIP's NiAVObject::AssignGeometryProps: 0xA5A040 reads the object from ECX *and* from
		// the stack, caller cleans. A plain cdecl call left ECX as garbage and crashed (CrashLogger
		// 2026-11-18: EIP 0x00A5A110, ECX 0x00000A39).
		__declspec(naked) void __cdecl AssignGeometryPropsAsm(void* /*geom*/)
		{
			__asm
			{
				mov		ecx, [esp + 4]
				push	0
				push	0
				push	0
				push	ecx
				mov		eax, 0xA5A040
				call	eax
				mov		eax, 0xB57BD0
				call	eax
				add		esp, 0x10
				ret
			}
		}

		inline void AssignGeometryProps(void* geom) { AssignGeometryPropsAsm(geom); }

		// Swaps a shared NiMaterialProperty for a private copy so each pool can fade on its own.
		void* MakeMaterialUnique(void* geom)
		{
			void* shared = At<void*>(geom, 0xA4);
			if (!shared) { AssignGeometryProps(geom); shared = At<void*>(geom, 0xA4); }
			if (!shared) return nullptr;
			void* mat = CdeclCall<void*>(kAddr_NiMaterialProperty_Create);
			if (!mat) return nullptr;
			std::memcpy(reinterpret_cast<UInt8*>(mat) + 0x1C, reinterpret_cast<UInt8*>(shared) + 0x1C, 0x44 - 0x1C);  // colours, gloss, alpha, emit
			for (void* node = At<void*>(geom, 0x24); node; node = At<void*>(node, 0x00)) {
				if (At<void*>(node, 0x08) != shared) continue;
				IncRef(mat);
				At<void*>(node, 0x08) = mat;
				Release(shared);
				AssignGeometryProps(geom);
				if (At<void*>(geom, 0xA4) != mat) {
					_ERROR("material swap did not take on \"%s\"; fades fall back to vertex alpha", Name(geom));
					return nullptr;
				}
				return mat;
			}
			Release(mat);
			return nullptr;
		}

		// Blending vs cutout (NiGeometry +0x9C NiAlphaProperty: +0x18 flags, +0x1A threshold; +0xA8 BSShaderProperty:
		// +0x24 flags2, bit 0 z-write). Vegas Shaders lights alpha-blended PPLighting outdoors through its own
		// transparent path, where sunlit blood came out white (shaded blood was red); as an alpha-tested cutout the
		// blood is drawn like any other solid surface. Fades then erode the shape from its thin edges inwards.
		// The properties are shared by every copy of a model, so this is set once per model.
		// Shader property flags (JIP BSShaderProperty: +0x20 flags1, +0x24 flags2). `clearBits` (iShaderTest):
		// 1 specular, 2 vertex colours, 4 decal flags, 8 dynamic alpha, 16 shadow map, 32 vertex alpha, 64 external emittance;
		// 128 is the opposite: it SETS the single-pass flag.
		void ApplyShaderFlags(void* geom, bool specular, int clearBits)
		{
			if (!geom) return;
			if (!At<void*>(geom, 0xA8)) AssignGeometryProps(geom);
			void* shader = At<void*>(geom, 0xA8);
			if (!shader) return;
			UInt32& f1 = At<UInt32>(shader, 0x20);
			UInt32& f2 = At<UInt32>(shader, 0x24);
			auto set1 = [&](UInt32 bit, bool on) { f1 = on ? (f1 | bit) : (f1 & ~bit); };
			set1(0x1u, specular && !(clearBits & 1));
			if (clearBits & 2) f2 &= ~0x20u;
			if (clearBits & 4) f1 &= ~(0x4000000u | 0x8000000u);
			if (clearBits & 8) f1 &= ~0x80000u;
			if (clearBits & 16) f1 &= ~0x40000000u;
			if (clearBits & 32) f1 &= ~0x8u;
			if (clearBits & 64) f1 &= ~0x20000000u;
			if (clearBits & 128) f1 |= 0x20u;  // SET single pass (light the blended surface in one pass)
		}

		void ApplyRenderMode(void* geom, bool cutout, UInt8 threshold)
		{
			if (!geom) return;
			if (!At<void*>(geom, 0x9C)) AssignGeometryProps(geom);
			void* alpha = At<void*>(geom, 0x9C);
			if (!alpha) return;
			UInt16& flags = At<UInt16>(alpha, 0x18);
			if (cutout) {
				flags = static_cast<UInt16>((flags & ~0x0001u & ~0x1C00u) | 0x0200u | 0x1000u);  // no blend; test GREATER
				At<UInt8>(alpha, 0x1A) = threshold;
			} else {
				flags = static_cast<UInt16>(flags | 0x0001u);
			}
			if (void* shader = At<void*>(geom, 0xA8)) {
				UInt32& f2 = At<UInt32>(shader, 0x24);
				f2 = cutout ? (f2 | 1u) : (f2 & ~1u);  // z-write for the solid cutout only
			}
		}

		bool RendererWantsCutout()
		{
			static int s_answer = -1;
			if (s_answer < 0) {
				s_answer = (GetModuleHandleA("VegasShaders.dll") || GetModuleHandleA("NewVegasReloaded.dll")) ? 1 : 0;
				_MESSAGE("renderer: %s", s_answer ? "Vegas Shaders / New Vegas Reloaded found" : "no shader extender found");
			}
			return s_answer == 1;
		}

		// Havok ray (JIP _GetRayCastObject layout).
		struct alignas(16) RayCastData
		{
			float pos0[4];       // 00
			float pos1[4];       // 10
			UInt8 byte20;        // 20
			UInt8 pad21[3];
			UInt32 filter;       // 24 layer (low 7 bits) | group << 16
			UInt32 unk28[6];     // 28
			float hitFraction;   // 40
			UInt32 unk44[15];    // 44
			void* cdBody;        // 80
			UInt32 unk84[3];     // 84
			float vec90[4];      // 90
			UInt32 unkA0[3];     // A0
			UInt8 byteAC;        // AC
			UInt8 padAD[3];
		};
		static_assert(sizeof(RayCastData) == 0xB0, "RayCastData size");

		// Havok collision layers (JIP havok.h). A ray uses one layer's filter; hits are then classified by the
		// layer of the object that was hit.
		enum Layer
		{
			kL_Static = 1, kL_AnimStatic = 2, kL_Transparent = 3, kL_Clutter = 4, kL_Weapon = 5, kL_Projectile = 6,
			kL_Biped = 8, kL_Trees = 9, kL_Props = 10, kL_Water = 11, kL_Terrain = 13, kL_Ground = 17,
			kL_DebrisSmall = 19, kL_DebrisLarge = 20, kL_TransparentSmall = 26, kL_TransparentSmallAnim = 28,
			kL_DeadBip = 29, kL_CharController = 30
		};
		inline bool IsSurfaceLayer(int l)
		{
			switch (l) {
			case kL_Static: case kL_AnimStatic: case kL_Transparent: case kL_Clutter: case kL_Trees: case kL_Props:
			case kL_Terrain: case kL_Ground: case kL_DebrisLarge: case kL_TransparentSmall: case kL_TransparentSmallAnim:
				return true;
			default:
				return false;
			}
		}

		// The player's collision group (JIP _GetRayCastObject): a ray carrying it passes through the player.
		UInt32 PlayerFilterGroup()
		{
			__try {
				void* pc = g_thePlayer ? *reinterpret_cast<void**>(g_thePlayer) : nullptr;
				void* p = pc ? At<void*>(pc, 0x68) : nullptr;
				p = p ? At<void*>(p, 0x138) : nullptr;
				p = p ? At<void*>(p, 0x594) : nullptr;
				p = p ? At<void*>(p, 0x08) : nullptr;
				return p ? (At<UInt32>(p, 0x2C) & 0xFFFF0000u) : 0u;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0u;
			}
		}

		// Layer of the root collidable that was hit (hkpCollidable sits at hkpWorldObject+0x10, whose
		// filter info is at +0x2C -> collidable+0x1C).
		int HitLayer(void* cdBody)
		{
			__try {
				for (int i = 0; cdBody && i < 16; ++i) {
					void* parent = At<void*>(cdBody, 0x0C);
					if (!parent) break;
					cdBody = parent;
				}
				return cdBody ? (At<UInt8>(cdBody, 0x1C) & 0x7F) : -1;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return -1;
			}
		}

		struct RayHit
		{
			float frac = 1.0f;
			Vec3 pos;
			Vec3 normal{ 0, 0, 1 };
			bool hasNormal = false;
			int layer = -1;
		};

		// One engine ray (hkpWorldRayCastInput at +0x00, hkpWorldRayCastOutput at +0x30: normal +0x30,
		// hit fraction +0x40, root collidable +0x80).
		std::optional<RayHit> RayCastOnce(const Vec3& from, const Vec3& to, int layer, bool ignorePlayer)
		{
			void* tes = *reinterpret_cast<void**>(kAddr_TES);
			if (!tes) return std::nullopt;
			RayCastData rc;
			std::memset(&rc, 0, sizeof(rc));
			rc.pos0[0] = from.x * kHavokUnit; rc.pos0[1] = from.y * kHavokUnit; rc.pos0[2] = from.z * kHavokUnit;
			rc.pos1[0] = to.x * kHavokUnit; rc.pos1[1] = to.y * kHavokUnit; rc.pos1[2] = to.z * kHavokUnit;
			static UInt32 s_group = 0;
			static UInt32 s_groupCheck = 0;
			if (ignorePlayer && (s_groupCheck++ & 63) == 0) s_group = PlayerFilterGroup();
			rc.filter = static_cast<UInt32>(layer & 0x7F) | (ignorePlayer ? s_group : 0u);
			rc.hitFraction = 1.0f;
			rc.unk44[0] = 0xFFFFFFFF;  // +0x44
			rc.unk44[3] = 0xFFFFFFFF;  // +0x50
			ThisStdCall<void*>(kAddr_TES_PickObject, tes, &rc, 1u);
			if (!(rc.hitFraction < 1.0f) || rc.hitFraction < 0.0f) return std::nullopt;
			RayHit h;
			h.frac = rc.hitFraction;
			h.pos = { from.x + (to.x - from.x) * h.frac, from.y + (to.y - from.y) * h.frac, from.z + (to.z - from.z) * h.frac };
			const float* n = reinterpret_cast<const float*>(reinterpret_cast<const UInt8*>(&rc) + 0x30);
			const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			if (nl > 0.9f && nl < 1.1f) { h.normal = { n[0] / nl, n[1] / nl, n[2] / nl }; h.hasNormal = true; }
			h.layer = HitLayer(rc.cdBody);
			return h;
		}

		// Ray that only stops on world surfaces (and water): bodies, the player, triggers and the like are
		// passed through by restarting just beyond them.
		std::optional<RayHit> RayCastWorld(const Vec3& from, const Vec3& to, int layer)
		{
			const Vec3 d{ to.x - from.x, to.y - from.y, to.z - from.z };
			const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
			if (len < 1e-3f) return std::nullopt;
			const Vec3 u{ d.x / len, d.y / len, d.z / len };
			Vec3 start = from;
			float travelled = 0.0f;
			for (int pass = 0; pass < 6; ++pass) {
				auto h = RayCastOnce(start, to, layer, true);
				if (!h) return std::nullopt;
				const float seg = std::sqrt((h->pos.x - start.x) * (h->pos.x - start.x) + (h->pos.y - start.y) * (h->pos.y - start.y) + (h->pos.z - start.z) * (h->pos.z - start.z));
				travelled += seg;
				if (h->layer < 0 || IsSurfaceLayer(h->layer) || h->layer == kL_Water) {
					h->frac = travelled / len;
					// Normals must face the ray.
					if (h->hasNormal && (h->normal.x * u.x + h->normal.y * u.y + h->normal.z * u.z) > 0.0f)
						h->normal = { -h->normal.x, -h->normal.y, -h->normal.z };
					return h;
				}
				travelled += 0.75f;
				if (travelled >= len) return std::nullopt;
				start = { h->pos.x + u.x * 0.75f, h->pos.y + u.y * 0.75f, h->pos.z + u.z * 0.75f };
			}
			return std::nullopt;
		}

		std::optional<float> RayDownZ(float x, float y, float zTop, float zBottom, int layer)
		{
			auto h = RayCastWorld({ x, y, zTop }, { x, y, zBottom }, layer);
			if (!h || h->layer == kL_Water) return std::nullopt;  // no pools on water
			return h->pos.z;
		}

		// Downward ray that looks *through* things standing on the floor (crates, furniture tops when the
		// body lies beside them): a hit above acceptAtOrBelow is skipped and the ray continues below it.
		// Bodies and the player are already skipped by RayCastWorld.
		std::optional<float> RayDownFloor(float x, float y, float zTop, float zBottom, int layer, float acceptAtOrBelow)
		{
			float start = zTop;
			for (int pass = 0; pass < 6 && start > zBottom; ++pass) {
				auto z = RayDownZ(x, y, start, zBottom, layer);
				if (!z) return std::nullopt;
				if (*z <= acceptAtOrBelow) return z;
				start = *z - 0.5f;
			}
			return std::nullopt;
		}

		// Local transform: rotation (row-major NiMatrix3), translation, uniform scale.
		void SetLocalTransform(void* obj, const Vec3& pos, const float rot[9], float scale)
		{
			std::copy(rot, rot + 9, &At<float>(obj, 0x34));
			At<float>(obj, 0x58) = pos.x;
			At<float>(obj, 0x5C) = pos.y;
			At<float>(obj, 0x60) = pos.z;
			At<float>(obj, 0x64) = scale;
		}

		inline void UpdateDownward(void* obj)
		{
			NiUpdateDataRaw upd{};
			ThisStdCall<void>(VFunc(obj, 0xA4), obj, &upd, 0u);
		}
		inline void UpdateUpward(void* obj) { ThisStdCall<void>(VFunc(obj, 0xFC), obj); }
		inline void AttachChild(void* parent, void* child) { ThisStdCall<void>(VFunc(parent, 0xDC), parent, child, 1u); }
		inline void DetachChild(void* parent, void* child) { ThisStdCall<void>(VFunc(parent, 0xE8), parent, child); }

		// Sounds (JIP GameSound.h): BSAudioManager 0x11F6EF0; InitSoundPath 0xAE5A50; Sound::SetPos 0xAD8B60;
		// Sound::Play 0xAD8830.
		struct SoundHandle { UInt32 key = 0xFFFFFFFF; UInt8 b4 = 0; UInt8 pad[3] = {}; UInt32 unk8 = 0; };
		enum SoundFlags : UInt32 { kSnd_2D = 1, kSnd_3D = 2, kSnd_RandomFreq = 0x40 };
		bool PlaySoundPath(const char* path, UInt32 flags, const Vec3* pos)
		{
			SoundHandle snd;
			ThisStdCall<void>(0xAE5A50, reinterpret_cast<void*>(0x11F6EF0), &snd, path, flags, nullptr);
			if (snd.key == 0xFFFFFFFF) return false;
			if (pos) ThisStdCall<void>(0xAD8B60, &snd, pos->x, pos->y, pos->z);
			ThisStdCall<void>(0xAD8830, &snd, 0u);
			return true;
		}

		// Global time multiplier (sgtm): TimeGlobal::Set 0xAA4DB0 (yUI), current value at 0x11AC3A0 (xNVSE).
		inline float GlobalTimeMult() { return *reinterpret_cast<float*>(0x11AC3A0); }
		inline void SetGlobalTimeMult(float v) { ThisStdCall<void>(0xAA4DB0, reinterpret_cast<void*>(kAddr_TimeGlobal), v, static_cast<char>(1)); }

		// ImageSpace modifier (JIP ApplyIMOD).
		inline void ApplyImageSpace(TESForm* imod) { if (imod) CdeclCall<void*>(0x5299A0, imod, 1.0f, nullptr); }

		// Actor values through Actor+0xA4 ActorValueOwner (vtbl +0x0C GetActorValue, +0x20 GetPermanentActorValue).
		inline float ActorValue(TESObjectREFR* actor, UInt32 code)
		{
			void* avo = reinterpret_cast<UInt8*>(actor) + 0xA4;
			return ThisStdCall<float>(VFunc(avo, 0x0C), avo, code);
		}
		inline float PermanentActorValue(TESObjectREFR* actor, UInt32 code)
		{
			void* avo = reinterpret_cast<UInt8*>(actor) + 0xA4;
			return ThisStdCall<float>(VFunc(avo, 0x20), avo, code);
		}
		inline UInt32 LifeState(TESObjectREFR* actor) { return At<UInt32>(actor, 0x108); }  // 1 dying, 2 dead
		inline void* HitData(TESObjectREFR* actor)
		{
			void* process = At<void*>(actor, 0x68);
			return process ? ThisStdCall<void*>(VFunc(process, 0x770), process) : nullptr;
		}

		inline float FrameSeconds() { return At<float>(reinterpret_cast<void*>(kAddr_TimeGlobal), 0x0C); }
		inline bool MenuMode()
		{
			void* im = *reinterpret_cast<void**>(kAddr_InterfaceManager);
			return im && At<UInt32>(im, 0x0C) > 1;
		}

		inline void* CellRenderData(TESObjectCELL* cell) { return cell ? At<void*>(cell, 0xC4) : nullptr; }
		void* CellObjectNode(TESObjectCELL* cell)
		{
			void* rd = CellRenderData(cell);
			if (!rd) return nullptr;
			void* master = At<void*>(rd, 0x00);
			if (!master || ChildSlots(master) <= 3) return nullptr;
			return Child(master, 3);
		}

		inline void* RefNiNode(TESObjectREFR* ref) { return ThisStdCall<void*>(VFunc(ref, 0x1D0), ref); }

		// A reference that is safe to touch: still a reference of the expected kind, not deleted or disabled
		// (gore mods such as EXPLODIFY delete a body right after it dies and spawn temporary gibs; a refID we
		// queued can then point at a deleted form whose 3D and physics are being torn down).
		TESObjectREFR* LiveRef(UInt32 refID, bool actorOnly)
		{
			if (!refID) return nullptr;
			TESForm* f = LookupFormByID(refID);
			if (!f) return nullptr;
			const UInt8 t = f->typeID;
			const bool isActor = t == kFormType_Character || t == kFormType_Creature;
			if (actorOnly ? !isActor : !(isActor || t == kFormType_TESObjectREFR)) return nullptr;
			if (f->flags & (0x20u | 0x800u)) return nullptr;  // deleted / disabled
			return static_cast<TESObjectREFR*>(f);
		}
		inline PlayerCharacter* Player() { return g_thePlayer ? *g_thePlayer : nullptr; }

		// =========================================================================================
		// Pulse Engine additions (FalloutNV.exe 1.4.0.525; layouts from JIP LN NVSE, GPL-3.0)
		// =========================================================================================

		// Forms. TESBoundObject +0x18 list head, +0x20 next (all bound objects in one chain from
		// DataHandler +0x04). DataHandler +0x100 impact data set list.
		inline void* DataHandlerPtr() { return DataHandler::Get(); }

		template <typename Fn>
		void ForEachBoundObject(Fn&& fn)
		{
			void* dh = DataHandlerPtr();
			if (!dh) return;
			void* head = At<void*>(dh, 0x04);
			if (!head) return;
			int guard = 0;
			for (void* obj = At<void*>(head, 0x04); obj && guard < 2000000; obj = At<void*>(obj, 0x20), ++guard) fn(static_cast<TESForm*>(obj));
		}

		template <typename Fn>
		void ForEachImpactDataSet(Fn&& fn)
		{
			void* dh = DataHandlerPtr();
			if (!dh) return;
			struct Node { void* data; Node* next; };
			const Node* node = reinterpret_cast<const Node*>(reinterpret_cast<UInt8*>(dh) + 0x100);
			for (int guard = 0; node && guard < 100000; node = node->next, ++guard)
				if (node->data) fn(node->data);
		}

		// BGSImpactDataSet +0x1C impact data per material (12). Materials: 0 stone, 1 dirt, 2 grass,
		// 3 glass, 4 metal, 5 wood, 6 organic, 7 cloth, 8 water, 9 hollow metal, 10 organic bug,
		// 11 organic glow.
		inline void* ImpactOf(void* set, int material) { return set && material >= 0 && material < 12 ? At<void*>(set, 0x1C + material * 4) : nullptr; }
		// BGSImpactData: +0x18 TESModel (+0x1C path String), +0x44 no decal data, +0x48 decal texture
		// set, +0x54 DecalInfo (min/max width, min/max height, depth, shininess, ...).
		inline void*& ImpactTextureSet(void* impact) { return At<void*>(impact, 0x48); }
		inline float* ImpactDecalSize(void* impact) { return &At<float>(impact, 0x54); }

		// TESObjectWEAP +0xF4 weapon type (0 hand to hand, 1 one-hand melee, 2 two-hand melee),
		// +0x24C impact data set. TESCreature +0x14C impact data set (its attacks).
		inline UInt8 WeaponType(const TESForm* weap) { return At<UInt8>(weap, 0xF4); }
		inline void* WeaponImpactSet(const TESForm* weap) { return At<void*>(weap, 0x24C); }
		inline void* CreatureImpactSet(const TESForm* creature) { return At<void*>(creature, 0x14C); }
		inline bool IsMeleeWeaponType(int type) { return type >= 0 && type <= 2; }

		// BaseProcess vtbl +0x454 IsWeaponOut.
		inline bool IsWeaponOut(TESObjectREFR* actor)
		{
			void* process = At<void*>(actor, 0x68);
			return process && ThisStdCall<bool>(VFunc(process, 0x454), process);
		}

		// BGSTextureSet (0xA0): +0x30 BSTextureSet, +0x38 TESTexture[6] (vtbl, String path {char*,
		// UInt16 len, UInt16 size}), +0x80 DecalInfo*, +0x84 flags. Textures are relative to Textures\.
		//
		// A copy of a vanilla texture set on the game heap with its own diffuse (and normal) path and
		// its own decal data. The copy is never registered as a form: only the impacts that paint the
		// plugin's live wounds point at it. Bytes are copied, so it keeps the original's form ID, flags
		// and vtables, and the engine treats it as that texture set with other files.
		char* HeapString(const char* s)
		{
			const UInt32 n = static_cast<UInt32>(std::strlen(s));
			char* buf = static_cast<char*>(HeapAlloc(n + 1));
			if (buf) std::memcpy(buf, s, n + 1);
			return buf;
		}
		void SetTexturePath(void* txst, int slot, const char* path)
		{
			UInt8* tex = reinterpret_cast<UInt8*>(txst) + 0x38 + slot * 0x0C;
			char* buf = HeapString(path);
			if (!buf) return;
			*reinterpret_cast<char**>(tex + 0x04) = buf;
			*reinterpret_cast<UInt16*>(tex + 0x08) = static_cast<UInt16>(std::strlen(path));
			*reinterpret_cast<UInt16*>(tex + 0x0A) = static_cast<UInt16>(std::strlen(path) + 1);
		}
		void* CloneTextureSet(void* original, const char* diffuse, const char* normal, float width, float height)
		{
			if (!original) return nullptr;
			void* copy = HeapAlloc(0xA0);
			if (!copy) return nullptr;
			std::memcpy(copy, original, 0xA0);
			SetTexturePath(copy, 0, diffuse);
			if (normal) SetTexturePath(copy, 1, normal);
			// Its own decal data (0x24 bytes: sizes, depth, shininess, parallax, flags, colour).
			if (void* info = HeapAlloc(0x24)) {
				if (void* src = At<void*>(original, 0x80)) std::memcpy(info, src, 0x24);
				else std::memset(info, 0, 0x24);
				float* f = static_cast<float*>(info);
				f[0] = f[1] = width;
				f[2] = f[3] = height;
				if (f[4] < 4.0f) f[4] = 8.0f;  // depth
				At<void*>(copy, 0x80) = info;
			}
			return copy;
		}

		// Game INI settings at fixed addresses (JIP settings_enum.h). Setting: +0x04 value, +0x08 name.
		struct GameSetting
		{
			UInt32 address;
			char kind;  // 'u', 'i', 'f', 'b' from the name's prefix
		};
		inline UInt32& SettingBits(UInt32 address) { return *reinterpret_cast<UInt32*>(address + 4); }
		inline const char* SettingName(UInt32 address) { return *reinterpret_cast<const char**>(address + 8); }

		// Textures. Every NiTexture is in one global list: head 0x11F4500, guarded by the critical
		// section at 0x11F4580 (JIP jip_fn_minimap.h). NiTexture +0x24 NiDX9TextureData*, +0x2C next;
		// NiSourceTexture (vtbl 0x109B9EC) +0x30 file name. NiDX9TextureData +0x0C width, +0x10
		// height, +0x64 IDirect3DBaseTexture9*.
		constexpr UInt32 kAddr_TextureListHead = 0x11F4500;
		constexpr UInt32 kAddr_TextureListLock = 0x11F4580;
		constexpr UInt32 kVtbl_NiSourceTexture = 0x109B9EC;

		inline void LockTextureList() { EnterCriticalSection(reinterpret_cast<LPCRITICAL_SECTION>(kAddr_TextureListLock)); }
		inline void UnlockTextureList() { LeaveCriticalSection(reinterpret_cast<LPCRITICAL_SECTION>(kAddr_TextureListLock)); }

		// Calls fn(texture, path) for every source texture. The caller holds the list's lock (taken
		// outside any __try, so a fault can never leave it held).
		template <typename Fn>
		void ForEachSourceTextureUnlocked(Fn&& fn)
		{
			int guard = 0;
			for (void* tex = *reinterpret_cast<void**>(kAddr_TextureListHead); tex && guard < 200000; tex = At<void*>(tex, 0x2C), ++guard) {
				if (At<UInt32>(tex, 0) != kVtbl_NiSourceTexture) continue;
				// NiSourceTexture +0x30 and +0x34: two path strings (JIP's ddsPath1/ddsPath2); either may hold it.
				const char* path = At<const char*>(tex, 0x30);
				const char* path2 = At<const char*>(tex, 0x34);
				if (path) fn(tex, path, 0x30);
				if (path2 && path2 != path) fn(tex, path2, 0x34);
			}
		}

		// The main camera: SceneGraph (*0x11DEB7C) +0xAC NiCamera, world translate +0x8C (JIP hooks.h).
		inline Vec3 CameraPos()
		{
			__try {
				void* sg = *reinterpret_cast<void**>(0x11DEB7C);
				void* cam = sg ? At<void*>(sg, 0xAC) : nullptr;
				if (cam) return WorldPos(cam);
			} __except (EXCEPTION_EXECUTE_HANDLER) {}
			PlayerCharacter* pc = Player();
			return pc ? Vec3{ pc->posX, pc->posY, pc->posZ + 120.0f } : Vec3{};
		}

		inline Vec3 RefPos(TESObjectREFR* ref) { return { ref->posX, ref->posY, ref->posZ }; }

		// World transform of a node: rotation (row-major) +0x68, translation +0x8C, scale +0x98.
		inline float WorldScale(const void* obj) { const float s = At<float>(obj, 0x98); return s > 1e-4f ? s : 1.0f; }

		// World bound: NiAVObject +0x20 NiBound* (centre x, y, z, radius).
		inline const float* WorldBound(const void* obj) { return At<const float*>(obj, 0x20); }
		inline void* Parent(const void* obj) { return At<void*>(obj, 0x18); }
	}
}
