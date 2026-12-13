#pragma once

#include <cstdint>
#include <vector>
#include <variant>

#include <def/vec3.h>
#include <def/mtx.h>


class Collidertag {};
using ColliderId = Id<Collidertag>;
using ColliderGen = uint32_t;
struct ColliderHandle {
	ColliderId id;
	ColliderGen gen;
};

namespace std {
	template<>
	struct hash<ColliderHandle> {
		size_t operator()(const ColliderHandle& hdl) const noexcept {
			return static_cast<size_t>(hdl.id ^ hdl.gen);
		}
	};
}


struct Contact {
	ColliderHandle other;

	vec3f normal;
	float penetration;
};


class DynamicBitset {
	std::vector<uint64_t> words;


public:

	void set(size_t index) {
		const size_t word = index / 64;
		const size_t bit = index % 64;

		if (words.size() <= word) {
			words.resize(word + 1);
		}

		words[word] |= uint64_t{1} << bit;
	}

	bool configured() const {
		return !words.empty();
	};

	static bool intersects(
		const DynamicBitset& lhs,
		const DynamicBitset& rhs
	) {
		const size_t count = std::min(lhs.words.size(), rhs.words.size());
		for (size_t i = 0; i < count; ++i) {
			if (lhs.words[i] & rhs.words[i]) return true;
		}
		return false;
	}

};


// ==============================
//			Local
// ==============================

namespace CLSH {

	struct Sphere {
		vec3f offset;
		float radius;
		bool inside = false;
	};

	struct Capsule {
		vec3f offset;
		vec3f tail;
		float radius;
		bool inside = false;
	};

	// The positive side of the plane normal is the permitted side.
	struct Plane {
		vec3f offset;
		vec3f normal{0.0f, 0.0f, 1.0f};
	};

};

using ColliderData = std::variant<
	CLSH::Sphere,
	CLSH::Capsule,
	CLSH::Plane
>;

using ColliderLayer = DynamicBitset;

struct Collider {
	NodeHandle node;
	ColliderData data;
	ColliderLayer layer;
	ColliderLayer mask;
};


// ==============================
//			Global
// ==============================

struct WorldCollider;

namespace WSH {

	struct Sphere {
		vec3f center{};
		float radius = 0.0f;
		bool inside = false;
	};

	struct Capsule {
		vec3f head{};
		vec3f tail{};
		float radius = 0.0f;
		bool inside = false;
	};

	struct Plane {
		vec3f point{};
		vec3f normal{0.0f, 0.0f, 1.0f};
	};


	#define func(Type) WorldCollider operator()(const CLSH::Type& col) const;
	struct UpdateVisitor {
		Mtx mtx;

		func(Sphere)
		func(Capsule)
		func(Plane)
	};
	#undef func

	struct CollideVisitor {
		// The normal points from B toward A. It is the correction direction
		// for A, and the opposite correction direction for B.
		vec3f normal;
		float penetration = 0.0f;

		bool operator()(const Sphere& a, const Sphere& b);
		bool operator()(const Sphere& a, const Capsule& b);
		bool operator()(const Capsule& a, const Sphere& b);
		bool operator()(const Capsule& a, const Capsule& b);
		bool operator()(const Sphere& a, const Plane& b);
		bool operator()(const Plane& a, const Sphere& b);
		bool operator()(const Capsule& a, const Plane& b);
		bool operator()(const Plane& a, const Capsule& b);
		bool operator()(const Plane& a, const Plane& b);
	};

}

using WorldShape = std::variant<
	WSH::Sphere,
	WSH::Capsule,
	WSH::Plane
>;

struct WorldCollider {
	WorldShape shape;
};


// ==============================
//			End Shapes
// ==============================
