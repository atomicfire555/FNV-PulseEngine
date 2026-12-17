// Pulse Engine, New Vegas port. GPL-3.0-or-later, see LICENSE.
#pragma once

#include "pe_base.h"

namespace pe::burst
{
	struct Hit
	{
		std::uint32_t victim = 0, attacker = 0, weapon = 0;
		Vec3 pos, angle;
		float damage = 0.0f;
		std::uint32_t flags = 0, projectile = 0, tick = 0;
		int location = -1;
		bool ranged = false;
		bool rescued = false;  // the 1.0.1 proximity test would have filtered this one
	};

	inline bool Similar(const Hit& a, const Hit& b)
	{
		return a.victim == b.victim && a.attacker == b.attacker && a.weapon == b.weapon &&
			a.flags == b.flags && a.damage == b.damage && Dist2(a.pos, b.pos) < 1.0f;
	}

	// Called under the event lock. Only keep copied values. Repeated callbacks can
	// straddle another shot, so check a short history when both have projectile IDs.
	struct Filter
	{
		std::array<Hit, 8> recent{};
		unsigned head = 0, count = 0;

		bool Duplicate(Hit& hit)
		{
			hit.rescued = false;
			for (unsigned n = 0; n < count; ++n) {
				const Hit& old = recent[(head + recent.size() - n - 1) % recent.size()];
				const std::uint32_t elapsed = hit.tick - old.tick;  // DWORD clock wraps
				// A delayed callback can lose both the projectile and part but
				// retain the exact hit coordinates. Never merge two identified rounds.
				if (elapsed <= 150 && hit.ranged && old.ranged && !hit.projectile &&
					old.projectile && hit.location < 0 && old.location >= 0 &&
					Similar(hit, old) && Dist2(hit.pos, old.pos) == 0.0f) {
					hit.rescued = false;
					return true;
				}
				if (elapsed >= 100 || !Similar(hit, old)) continue;
				if (hit.projectile && old.projectile) {
					if (hit.projectile == old.projectile) {
						hit.rescued = false;
						return true;
					}
				} else if (n == 0) {
					// No reliable ID. Retain the old rule for non-gun hits. For guns
					// only collapse near-simultaneous reports on the same body part.
					if (!hit.ranged || !old.ranged || (elapsed <= 16 && hit.location == old.location)) return true;
				}
				if (n == 0) hit.rescued = true;
			}
			recent[head] = hit;
			head = (head + 1) % recent.size();
			if (count < recent.size()) ++count;
			return false;
		}
	};

	// All bullet impacts already queued for this update saw the same impact records.
	// Remember the slot before advancing them, so only one animation is started.
	struct Batch
	{
		std::uint64_t frame = 0;
		int slot = -1;
		bool Begin(std::uint64_t now, int current)
		{
			if (slot >= 0 && frame == now) return false;
			frame = now;
			slot = current;
			return true;
		}
	};
}
