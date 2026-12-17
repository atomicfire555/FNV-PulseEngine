// Pulse Engine, New Vegas port. GPL-3.0-or-later, see LICENSE.
#include "../src/pe_surface_fit.h"
#include <cassert>
#include <cstdio>
using namespace pe;
using namespace pe::surface;

int main()
{
	const Vec3 up{0,0,1};
	const Vec3 points[] = { {-12,-12,2}, {12,-12,2}, {12,12,2}, {-12,12,2} };
	Contact hit;
	const Face a{0,1,2}, b{0,2,3};
	Consider(hit, a, points[2], points[1], points[0], up);
	assert(!hit.Valid());
	Consider(hit, a, points[0], points[0], points[0], up);
	assert(!hit.Valid());
	Consider(hit, a, {20,0,1}, {21,0,1}, {20,1,1}, up);
	assert(!hit.Valid());
	Consider(hit, a, points[0], points[1], points[2], up);
	assert(hit.Valid() && Dist2(hit.at,{0,0,2}) < 1.e-6f);
	Grid grid;
	grid.Start(hit, 16);
	grid.Add(a, points[0], points[1], points[2]);
	grid.Add(b, points[0], points[2], points[3]);
	for (int i=0; i<kCount; ++i) {
		const auto& sample = grid.map[i];
		const auto t = sample.tri;
		const Vec3 w = sample.weights;
		Vec3 p = Mix(points[t.a], points[t.b], points[t.c], w);
		assert(Dist2(p, hit.at + grid.x * (float(i%9-4)*2) + grid.y * (float(i/9-4)*2)) < 1.e-5f);
		const auto pose = [](Vec3 v) { return Vec3{ 100-v.y, v.x+8, v.z+v.x*0.2f }; };
		assert(Dist2(Mix(pose(points[t.a]),pose(points[t.b]),pose(points[t.c]),w), pose(p)) < 1.e-5f);
	}
	Rand r;
	for (unsigned i=0; i<50000; ++i) {
		const auto v = [&] { return Vec3{r.R(-15,15),r.R(-12,12),r.R(-10,10)}; };
		Vec3 p=v(), q=v(), s=v();
		if (i%5==0) s=p;
		Vec3 w = Closest(p,q,s);
		assert(Finite(w) && w.x >= -1.e-5f && w.y >= -1.e-5f && w.z >= -1.e-5f);
		assert(std::fabs(w.x+w.y+w.z-1) < 1.e-5f);
		Vec3 near = Mix(p,q,s,w);
		for (Vec3 point : {p,q,s}) assert(Dot(point-near,near)>-0.02f);
	}
	std::puts("Surface projection, orientation, animation and 50000 closest-point trials passed");
}
