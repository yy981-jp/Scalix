#include <algorithm>
#include <cmath>

#include <physics/colliderDef.h>
#include <util/math.h>


// update
#define func(Type) WorldCollider WSH::UpdateVisitor::operator()(const CLSH::Type& col) const
func(Sphere) {
	WorldCollider wcl;
	WSH::Sphere wsh;

	wsh.center = col.offset * mtx;
	wsh.radius = col.radius * maxAbsComponent(mtx.scale());

	wcl.shape = wsh;
	return wcl;
}
func(Capsule) {
	WorldCollider wcl;
	WSH::Capsule wsh;

	wsh.head = col.offset * mtx;
	wsh.tail = col.tail * mtx;
	wsh.radius = col.radius * maxAbsComponent(mtx.scale());

	wcl.shape = wsh;
	return wcl;
}
#undef func



struct SegmentClosestResult {
	vec3f pointA;
	vec3f pointB;
	vec3f delta;
	float distanceSquared;
};

SegmentClosestResult closestPoints(
	const vec3f& p0,
	const vec3f& p1,
	const vec3f& q0,
	const vec3f& q1
) {
	const vec3f u = p1 - p0;
	const vec3f v = q1 - q0;
	const vec3f w = p0 - q0;

	const float a = dot(u, u);
	const float b = dot(u, v);
	const float c = dot(v, v);
	const float d = dot(u, w);
	const float e = dot(v, w);

	float s = 0.0f;
	float t = 0.0f;

	if (a == 0.0f && c == 0.0f) {
		// 両方とも長さ0
	}
	else if (a == 0.0f) {
		// 線分1が点
		t = std::clamp(e / c, 0.0f, 1.0f);
	}
	else if (c == 0.0f) {
		// 線分2が点
		s = std::clamp(-d / a, 0.0f, 1.0f);
	}
	else {
		const float denom = a * c - b * b;

		// 平行でなければ、直線同士の最近接点を求める
		if (denom > 1e-6f * a * c) {
			s = std::clamp(
				(b * e - c * d) / denom,
				0.0f, 1.0f
			);
		}

		t = (b * s + e) / c;

		// 線分2の範囲外なら、境界に固定して線分1を再計算
		if (t < 0.0f) {
			t = 0.0f;
			s = std::clamp(-d / a, 0.0f, 1.0f);
		}
		else if (t > 1.0f) {
			t = 1.0f;
			s = std::clamp((b - d) / a, 0.0f, 1.0f);
		}
	}

	const vec3f pa = p0 + u * s;
	const vec3f pb = q0 + v * t;
	const vec3f delta = pa - pb;

	return {
		.pointA = pa,
		.pointB = pb,
		.delta = delta,
		.distanceSquared = dot(delta, delta)
	};
}


namespace {

vec3f safeNormal(const vec3f& delta, float distance) {
	if (distance <= 1e-6f)
		return {0.0f, 1.0f, 0.0f};
	return delta / distance;
}

} // namespace


// collide
#define func(AType,BType) bool WSH::CollideVisitor::operator()(const AType& a, const BType& b)
#define func_m(AType,BType) \
func(BType,AType) { \
	if (!this->operator()(b, a)) return false; \
	normal = -normal; \
	return true; \
} \
func(AType,BType)

func(Sphere,Sphere) {
	const float rr = a.radius + b.radius;
	const vec3f delta = a.center - b.center;
	const float distSq = dot(delta, delta);

	if (!(distSq < rr * rr))
		return false;

	const float dist = std::sqrt(distSq);
	normal = safeNormal(delta, dist);
	penetration = rr - dist;
	return true;
}

func_m(Sphere,Capsule) {
	const float rr = a.radius + b.radius;
	const vec3f& p = a.center;
	const vec3f& seg_a = b.head;
	const vec3f& seg_b = b.tail;

	const vec3f ab = seg_b - seg_a;
	const vec3f ap = p - seg_a;
	const float denom = dot(ab, ab);

	float distSq;
	vec3f delta;
	if (denom <= 0.0f) {
		distSq = dot(ap, ap);
		delta = ap;
	} else {
		float t = dot(ap, ab) / denom;
		t = std::clamp(t, 0.0f, 1.0f);

		const vec3f q = seg_a + ab * t;
		delta = p - q;
		distSq = dot(delta, delta);
	}

	if (!(distSq < rr * rr))
		return false;

	const float dist = std::sqrt(distSq);
	normal = safeNormal(delta, dist);
	penetration = rr - dist;
	return true;
}

func(Capsule,Capsule) {
	const auto result = closestPoints(a.head, a.tail, b.head, b.tail);
	const float rr = a.radius + b.radius;

	if (!(result.distanceSquared < rr * rr))
		return false;

	const float dist = std::sqrt(result.distanceSquared);
	normal = safeNormal(result.delta, dist);
	penetration = rr - dist;
	return true;
}
#undef func
#undef func_m
