// Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
//
// Blood types. Fallout 4 reads them from each race's blood impact set; New Vegas keeps one on the
// creature record instead (TESCreature +0x148 impact material: 6 organic, 10 organic bug, 11
// organic glow) and gives every NPC organic flesh. Robots (creature type 6) do not bleed.
#pragma once

#include "pe_engine.h"

namespace pe::blood
{
	enum class Type
	{
		kNone,
		kRed,
		kInsect,  // creamy yellow green mucus: radscorpions, cazadores, ants, bloatflies, mantises
		kGlow,    // radioactive green: glowing ones
	};

	inline const char* Name(Type t)
	{
		switch (t) {
		case Type::kRed: return "red";
		case Type::kInsect: return "insect";
		case Type::kGlow: return "glow";
		default: return "none";
		}
	}

	// The creature record behind a reference (leveled creatures resolved), or null for NPCs.
	inline TESForm* CreatureBase(TESObjectREFR* ref)
	{
		if (!ref || ref->typeID != kFormType_Creature) return nullptr;
		TESForm* candidates[3] = { nullptr, nullptr, ref->baseForm };
		if (auto* xl = static_cast<ExtraLeveledCreature*>(ref->extraDataList.GetByType(kExtraData_LeveledCreature))) {
			candidates[0] = xl->form;
			candidates[1] = xl->baseForm;
		}
		for (TESForm* f : candidates)
			if (f && f->typeID == kFormType_TESCreature) return f;
		return nullptr;
	}

	inline Type Of(TESObjectREFR* ref)
	{
		if (!ref) return Type::kNone;
		if (ref->typeID == kFormType_Character) return Type::kRed;
		if (ref->typeID != kFormType_Creature) return Type::kNone;
		TESForm* creature = CreatureBase(ref);
		if (!creature) return Type::kRed;
		const UInt8 type = eng::At<UInt8>(creature, 0x12C);
		if (type == 6) return Type::kNone;  // robot
		switch (eng::At<UInt32>(creature, 0x148)) {
		case 6: return Type::kRed;
		case 10: return Type::kInsect;
		case 11: return Type::kGlow;
		default: return Type::kNone;  // stone, metal and the like
		}
	}

	// People and the creatures built like them, whose bodies are watched until they settle before
	// they pool: NPCs (humans, ghouls, super mutants), feral ghouls (5) and super mutant creatures (4).
	inline bool IsHuman(TESObjectREFR* ref)
	{
		if (!ref) return false;
		if (ref->typeID == kFormType_Character) return true;
		TESForm* creature = CreatureBase(ref);
		const UInt8 type = creature ? eng::At<UInt8>(creature, 0x12C) : 0xFF;
		return type == 4 || type == 5;
	}

	// Whose weapons and fists drip: NPCs and the player. Creatures' claws only when the INI allows.
	inline bool IsPerson(TESObjectREFR* ref) { return ref && ref->typeID == kFormType_Character; }

	// Insect and glowing blood from red. Must match INSECT_TINT / GLOW_TINT in tools/make_assets.py.
	inline constexpr float kInsectTint[3][3]{
		{ 1.52f, 0.30f, 0.30f },
		{ 1.50f, 0.30f, 0.30f },
		{ 0.65f, 0.40f, 0.40f },
	};
	inline constexpr float kGlowTint[3][3]{
		{ 0.90f, 0.20f, 0.20f },
		{ 1.80f, 0.30f, 0.30f },
		{ 0.35f, 0.20f, 0.20f },
	};

	// Lookup tables for tinting BGRA pixels quickly (Pulse Engine's TintTables).
	struct TintTables
	{
		std::uint16_t table[3][3][256];
	};
	inline const TintTables* TablesFor(Type t)
	{
		static const auto make = [](const float (&tint)[3][3]) {
			auto tables = std::make_unique<TintTables>();
			for (int out = 0; out < 3; ++out)
				for (int in = 0; in < 3; ++in)
					for (int v = 0; v < 256; ++v)
						tables->table[out][in][v] = static_cast<std::uint16_t>(Clamp(tint[out][in] * static_cast<float>(v) + 0.5f, 0.0f, 1024.0f));
			return tables;
		};
		static const auto insect = make(kInsectTint);
		static const auto glow = make(kGlowTint);
		return t == Type::kGlow ? glow.get() : (t == Type::kInsect ? insect.get() : nullptr);
	}

	// Model file suffix for a blood: "", "Insect", "Glow".
	inline const char* Suffix(Type t) { return t == Type::kInsect ? "Insect" : (t == Type::kGlow ? "Glow" : ""); }
}
