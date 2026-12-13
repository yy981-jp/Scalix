#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <def/node.h>
#include <def/quat.h>
#include <def/vec3.h>
#include <physics/def.h>
#include <physics/collider.h>
#include <loader/def.h>
#include <model/model.h>


struct Avatar;


// VRMC_springBone_limit values are copied into engine-owned types so the
// simulation layer does not depend on the VRM parser's data representation.
struct SpringBoneConeLimit {
	float angle = 0.0f;
	Quat rotation{};
};

struct SpringBoneHingeLimit {
	float angle = 0.0f;
	Quat rotation{};
};

struct SpringBoneSphericalLimit {
	float pitch = 0.0f;
	float yaw = 0.0f;
	Quat rotation{};
};

using SpringBoneLimitShape = std::variant<
	SpringBoneConeLimit,
	SpringBoneHingeLimit,
	SpringBoneSphericalLimit
>;

struct SpringBoneLimit {
	SpringBoneLimitShape shape;
};


struct SpringBoneParams {
	float stiffness = 1.0f;
	float dragForce = 0.5f;
	float gravityPower = 0.0f;
	vec3f gravityDir{0.0f, -1.0f, 0.0f};
	float hitRadius = 0.0f;
	std::optional<SpringBoneLimit> limit;
};


class SpringBoneChain {
	struct JointState {
		NodeHandle head;
		NodeHandle tail;
		ColliderHandle colHdl;

		// Verlet history in the joint's evaluation space.
		vec3f prevTail{};
		vec3f currTail{};
		vec3f currHead{};
		float previousDt = 0.0f;
		vec3f boneAxis{};
		float boneLength = 0.0f;
		Quat initialLocalRotation{};

		// Active constraint directions used to remove outward displacement.
		std::vector<vec3f> contactNormals;
		std::vector<vec3f> iterationContactNormals;
		std::vector<vec3f> limitNormals;
		std::vector<vec3f> iterationLimitNormals;

		SpringBoneParams params;
	};

	Avatar* avatar = nullptr;
	NodeHandle center;
	bool hasCenter = false;
	uint32_t rootDepth = 0;

	std::vector<JointState> joints;

	void update(float dt);

	friend class SpringBoneSystem;

public:
	SpringBoneChain(
		Avatar* avatar,
		const std::vector<NodeHandle>& nodes,
		const std::vector<SpringBoneParams>& params,
		NodeHandle center,
		const std::vector<ColliderHandle>& probes
	);
};


class SpringBoneSystem {
	std::vector<SpringBoneChain> chains;
	// Also owns the VRM colliders and the temporary SpringBone probe colliders.
	std::vector<ColliderHandle> colHandles;

public:
	void add(SpringBoneChain&& chain);
	void init(Avatar& avatar, const LoadData& ld);
	void tick(float dt);

	~SpringBoneSystem();
};
