#include <algorithm>
#include <cmath>

#include <physics/colliderDef.h>
#include <util/math.h>
#include <debug/debugDraw.h>


namespace {

vec3f transformNormal(const vec3f& normal, const Mtx& matrix) {
	// A normal uses the inverse-transpose matrix so that it remains
	// perpendicular to transformed tangent vectors under non-uniform scale.
	const Mtx inverse = Mtx::inverse(matrix);
	const float* m = inverse.data();

	vec3f result{
		normal.x * m[0] + normal.y * m[1] + normal.z * m[2],
		normal.x * m[4] + normal.y * m[5] + normal.z * m[6],
		normal.x * m[8] + normal.y * m[9] + normal.z * m[10]
	};

	const float magnitude = length(result);
	if (magnitude <= 1e-6f)
		return {0.0f, 0.0f, 1.0f};

	return result / magnitude;
}


vec3f safeNormal(const vec3f& delta, float distance) {
	if (distance <= 1e-6f)
		return {0.0f, 1.0f, 0.0f};
	return delta / distance;
}


vec3f closestPointOnSegment(
	const vec3f& point,
	const vec3f& head,
	const vec3f& tail
) {
	const vec3f axis = tail - head;
	const float lengthSquared = dot(axis, axis);
	if (lengthSquared <= 1e-12f)
		return head;

	const float t = std::clamp(
		dot(point - head, axis) / lengthSquared,
		0.0f,
		1.0f
	);
	return head + axis * t;
}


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

	if (a <= 1e-12f && c <= 1e-12f) {
		// Both segments are points.
	}
	else if (a <= 1e-12f) {
		t = std::clamp(e / c, 0.0f, 1.0f);
	}
	else if (c <= 1e-12f) {
		s = std::clamp(-d / a, 0.0f, 1.0f);
	}
	else {
		const float denominator = a * c - b * b;

		if (denominator > 1e-6f * a * c) {
			s = std::clamp(
				(b * e - c * d) / denominator,
				0.0f,
				1.0f
			);
		}

		t = (b * s + e) / c;

		if (t < 0.0f) {
			t = 0.0f;
			s = std::clamp(-d / a, 0.0f, 1.0f);
		}
		else if (t > 1.0f) {
			t = 1.0f;
			s = std::clamp((b - d) / a, 0.0f, 1.0f);
		}
	}

	const vec3f pointA = p0 + u * s;
	const vec3f pointB = q0 + v * t;
	const vec3f delta = pointA - pointB;

	return {
		.pointA = pointA,
		.pointB = pointB,
		.delta = delta,
		.distanceSquared = dot(delta, delta)
	};
}


} // namespace


// ==============================
//			World shape update
// ==============================

#define func(Type) WorldCollider WSH::UpdateVisitor::operator()(const CLSH::Type& col) const

func(Sphere) {
	WorldCollider result;
	WSH::Sphere shape;

	shape.center = col.offset * mtx;
	shape.radius = col.radius * maxAbsComponent(mtx.scale());
	shape.inside = col.inside;

	dd.drawCross(shape.center,shape.radius, 0x000000ff);

	result.shape = shape;
	return result;
}

func(Capsule) {
	WorldCollider result;
	WSH::Capsule shape;

	shape.head = col.offset * mtx;
	shape.tail = col.tail * mtx;
	shape.radius = col.radius * maxAbsComponent(mtx.scale());
	shape.inside = col.inside;

	result.shape = shape;
	return result;
}

func(Plane) {
	WorldCollider result;
	WSH::Plane shape;

	shape.point = col.offset * mtx;
	shape.normal = transformNormal(col.normal, mtx);

	result.shape = shape;
	return result;
}

#undef func


// ==============================
//			Collision
// ==============================

bool WSH::CollideVisitor::operator()(const Sphere& a, const Sphere& b) {
	const vec3f delta = a.center - b.center;
	const float distanceSquared = dot(delta, delta);
	const float distance = std::sqrt(distanceSquared);

	if (b.inside) {
		// Keep the complete particle sphere inside the collider sphere.
		const float allowedDistance = std::max(0.0f, b.radius - a.radius);
		if (distance <= allowedDistance)
			return false;

		normal = -safeNormal(delta, distance);
		penetration = distance - allowedDistance;
		return true;
	}

	const float minimumDistance = a.radius + b.radius;
	if (distance >= minimumDistance)
		return false;

	normal = safeNormal(delta, distance);
	penetration = minimumDistance - distance;
	return true;
}


bool WSH::CollideVisitor::operator()(const Sphere& a, const Capsule& b) {
	const vec3f closest = closestPointOnSegment(a.center, b.head, b.tail);
	const vec3f delta = a.center - closest;
	const float distance = length(delta);

	if (b.inside) {
		// Keep the complete particle sphere inside the capsule volume.
		const float allowedDistance = std::max(0.0f, b.radius - a.radius);
		if (distance <= allowedDistance)
			return false;

		normal = -safeNormal(delta, distance);
		penetration = distance - allowedDistance;
		return true;
	}

	const float minimumDistance = a.radius + b.radius;
	if (distance >= minimumDistance)
		return false;

	normal = safeNormal(delta, distance);
	penetration = minimumDistance - distance;
	return true;
}


bool WSH::CollideVisitor::operator()(const Capsule& a, const Sphere& b) {
	// Here the sphere is B, so the correction normal for A is opposite
	// to the correction direction returned by Sphere-vs-Capsule.
	const vec3f closest = closestPointOnSegment(b.center, a.head, a.tail);
	const vec3f delta = closest - b.center;
	const float distance = length(delta);

	if (b.inside) {
		const float allowedDistance = std::max(0.0f, b.radius - a.radius);
		if (distance <= allowedDistance)
			return false;

		normal = -safeNormal(delta, distance);
		penetration = distance - allowedDistance;
		return true;
	}

	const float minimumDistance = a.radius + b.radius;
	if (distance >= minimumDistance)
		return false;

	normal = safeNormal(delta, distance);
	penetration = minimumDistance - distance;
	return true;
}


bool WSH::CollideVisitor::operator()(const Capsule& a, const Capsule& b) {
	const SegmentClosestResult result = closestPoints(
		a.head, a.tail, b.head, b.tail
	);
	const float distance = std::sqrt(result.distanceSquared);

	if (b.inside) {
		const float allowedDistance = std::max(0.0f, b.radius - a.radius);
		if (distance <= allowedDistance)
			return false;

		normal = -safeNormal(result.delta, distance);
		penetration = distance - allowedDistance;
		return true;
	}

	const float minimumDistance = a.radius + b.radius;
	if (distance >= minimumDistance)
		return false;

	normal = safeNormal(result.delta, distance);
	penetration = minimumDistance - distance;
	return true;
}


bool WSH::CollideVisitor::operator()(const Sphere& a, const Plane& b) {
	// The plane is one-sided: its normal points toward the permitted half-space.
	const float signedDistance =
		dot(a.center - b.point, b.normal) - a.radius;

	if (signedDistance >= 0.0f)
		return false;

	normal = b.normal;
	penetration = -signedDistance;
	return true;
}


bool WSH::CollideVisitor::operator()(const Plane& a, const Sphere& b) {
	if (!operator()(b, a))
		return false;

	normal = -normal;
	return true;
}


bool WSH::CollideVisitor::operator()(const Capsule& a, const Plane& b) {
	const float headDistance = dot(a.head - b.point, b.normal);
	const float tailDistance = dot(a.tail - b.point, b.normal);
	const float signedDistance = std::min(headDistance, tailDistance) - a.radius;

	if (signedDistance >= 0.0f)
		return false;

	normal = b.normal;
	penetration = -signedDistance;
	return true;
}


bool WSH::CollideVisitor::operator()(const Plane& a, const Capsule& b) {
	if (!operator()(b, a))
		return false;

	normal = -normal;
	return true;
}


bool WSH::CollideVisitor::operator()(const Plane&, const Plane&) {
	return false;
}
