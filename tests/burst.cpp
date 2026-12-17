// Pulse Engine, New Vegas port. GPL-3.0-or-later, see LICENSE.
#include "../src/pe_burst.h"
#include <cassert>
#include <cstdio>

using namespace pe::burst;

static Hit Shot(unsigned id, unsigned tick)
{
	Hit hit;
	hit.victim = 12;
	hit.attacker = 20;
	hit.weapon = 407;
	hit.pos = { 10, 20, 30 };
	hit.damage = 9.25f;
	hit.location = 0;
	hit.ranged = true;
	hit.projectile = id;
	hit.tick = tick;
	return hit;
}

int main()
{
	for (unsigned interval : { 0u, 1u, 15u, 50u, 83u, 99u, 100u, 130u }) {
		Filter f;
		for (unsigned i = 0; i < 40; ++i) {
			Hit shot = Shot(i + 1, i * interval);
			assert(!f.Duplicate(shot));
			assert(shot.rescued == (i && interval < 100));
			Hit copy = shot;
			assert(f.Duplicate(copy));
		}
	}
	Filter f;
	Hit a = Shot(42, 3), b = Shot(43, 5), late = Shot(42, 15);
	assert(!f.Duplicate(a) && !f.Duplicate(b) && f.Duplicate(late));
	Hit another = Shot(43, 20);
	another.victim++;
	assert(!f.Duplicate(another));
	f = {};
	Hit missing = Shot(0, 100), repeat = Shot(0, 116), next = Shot(0, 150);
	assert(!f.Duplicate(missing) && f.Duplicate(repeat) && !f.Duplicate(next) && next.rescued);
	Hit part = Shot(0, 151);
	part.location = 2;
	assert(!f.Duplicate(part));
	Hit moved = part;
	moved.pos.z += 2.0f;
	assert(!f.Duplicate(moved));
	f = {};
	Hit melee = Shot(0, 20), again = Shot(0, 98);
	melee.ranged = again.ranged = false;
	assert(!f.Duplicate(melee) && f.Duplicate(again));
	f = {};
	Hit wrap = Shot(10, 0xfffffff8), after = Shot(10, 5);
	assert(!f.Duplicate(wrap) && f.Duplicate(after));
	f = {};
	assert(!f.Duplicate(after));
	for (unsigned lag : {31u, 47u, 109u, 150u, 151u}) {
		f = {};
		Hit first = Shot(8, 10), copy = Shot(0, 10 + lag);
		copy.location = -1;
		assert(!f.Duplicate(first));
		assert(f.Duplicate(copy) == (lag <= 150));
		Hit bullet = Shot(9, 11 + lag);
		assert(!f.Duplicate(bullet));
	}
	f = {};
	Hit original = Shot(42, 0), otherPart = Shot(0, 35);
	otherPart.location = -1;
	otherPart.pos.x += 0.1f;
	assert(!f.Duplicate(original) && !f.Duplicate(otherPart));
	Batch batch;
	assert(batch.Begin(120, 5));
	assert(!batch.Begin(120, 6) && batch.slot == 5);
	assert(batch.Begin(121, 6) && batch.slot == 6);
	batch = {};
	assert(batch.Begin(121, 7));
	std::puts("Burst filter and slot batching passed");
}
