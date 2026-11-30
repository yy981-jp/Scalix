#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <unordered_set>
#include <vector>

#include <bx/math.h>


#include <loader/data.h>
#include <physics/physics.h>
#include <physics/springBone.h>
#include <physics/collider.h>
#include <core/avatar.h>
#include <core/nodeRegistry.h>
#include <def/mtx.h>
#include <util/math.h>


namespace {


constexpr float pi = std::numbers::pi_v<float>;


vec3f transformVector(const vec3f& value, const Mtx& matrix) {
	return bx::mulXyz0(value, matrix.data());
}


vec3f toEvaluationPoint(
	const vec3f& worldPoint,
	bool useCenter,
	const Mtx& inverseCenter
) {
	return useCenter ? worldPoint * inverseCenter : worldPoint;
}


vec3f toEvaluationVector(
	const vec3f& worldVector,
	bool useCenter,
	const Mtx& inverseCenter
) {
	return useCenter ? transformVector(worldVector, inverseCenter) : worldVector;
}


vec3f toWorldPoint(
	const vec3f& evaluationPoint,
	bool useCenter,
	const Mtx& centerMatrix
) {
	return useCenter ? evaluationPoint * centerMatrix : evaluationPoint;
}


void constrainLength(
	vec3f& tail,
	const vec3f& head,
	float boneLength,
	const vec3f& fallbackDirection
) {
	vec3f direction = tail - head;
	float currentLength = length(direction);

	if (currentLength <= def::epsilon) {
		direction = fallbackDirection;
		currentLength = length(direction);
	}

	if (currentLength <= def::epsilon || boneLength <= def::epsilon)
		return;

	tail = head + direction * (boneLength / currentLength);
}


vec3f fromArray(const std::array<float, 3>& value) {
	return {value[0], value[1], value[2]};
}


Quat fromArray(const std::array<float, 4>& value) {
	Quat result{value[0], value[1], value[2], value[3]};
	result.normalize();
	return result;
}


SpringBoneLimit convertLimit(const vrm10::SpringBoneLimit& source) {
	SpringBoneLimit result;
	result.shape = std::visit(
		[](const auto& limit) -> SpringBoneLimitShape {
			using T = std::decay_t<decltype(limit)>;

			if constexpr (std::is_same_v<T, vrm10::ConeLimit>) {
				return SpringBoneConeLimit{
					.angle = limit.angle,
					.rotation = fromArray(limit.rotation)
				};
			}
			else if constexpr (std::is_same_v<T, vrm10::HingeLimit>) {
				return SpringBoneHingeLimit{
					.angle = limit.angle,
					.rotation = fromArray(limit.rotation)
				};
			}
			else {
				return SpringBoneSphericalLimit{
					.pitch = limit.pitch,
					.yaw = limit.yaw,
					.rotation = fromArray(limit.rotation)
				};
			}
		},
		source.limit
	);
	return result;
}


Quat getLimitRotation(const SpringBoneLimit& limit) {
	return std::visit(
		[](const auto& shape) {
			return shape.rotation;
		},
		limit.shape
	);
}


Quat getAxisRotation(const vec3f& boneAxis) {
	// VRMC_springBone_limit aligns the limit's +Y axis with the rest
	// Head-to-Tail direction using the shortest rotation.
	const vec3f axis = boneAxis.normalized();
	if (axis.y <= -1.0f + 1e-6f)
		return {1.0f, 0.0f, 0.0f, 0.0f};

	Quat result{
		axis.z,
		0.0f,
		-axis.x,
		axis.y + 1.0f
	};
	result.normalize();
	return result;
}


void clampLimitDirection(vec3f& direction, const SpringBoneLimit& limit) {
	std::visit(
		[&](const auto& shape) {
			using T = std::decay_t<decltype(shape)>;

			if constexpr (std::is_same_v<T, SpringBoneConeLimit>) {
				const float angle = std::clamp(shape.angle, 0.0f, pi);
				const float cosAngle = std::cos(angle);

				if (direction.y < cosAngle) {
					const float horizontalLengthSquared =
						std::max(0.0f, 1.0f - direction.y * direction.y);

					if (horizontalLengthSquared <= 1e-8f) {
						// Singular negative-Y direction: choose +Z.
						direction.x = 0.0f;
						direction.z = std::sin(angle);
					}
					else {
						const float scale = std::sin(angle)
							/ std::sqrt(horizontalLengthSquared);
						direction.x *= scale;
						direction.z *= scale;
					}

					direction.y = cosAngle;
				}
			}
			else if constexpr (std::is_same_v<T, SpringBoneHingeLimit>) {
				const float angle = std::clamp(shape.angle, 0.0f, pi);
				const float projectedLengthSquared =
					direction.y * direction.y + direction.z * direction.z;

				if (projectedLengthSquared <= 1e-8f) {
					// Singular +/-X direction: choose +Y.
					direction = {0.0f, 1.0f, 0.0f};
				}
				else {
					const float inverseLength =
						1.0f / std::sqrt(projectedLengthSquared);
					direction = {
						0.0f,
						direction.y * inverseLength,
						direction.z * inverseLength
					};

					const float cosAngle = std::cos(angle);
					if (direction.y < cosAngle) {
						const float zSign = direction.z < 0.0f ? -1.0f : 1.0f;
						direction.y = cosAngle;
						direction.z = std::sin(angle) * zSign;
					}
				}
			}
			else {
				const float pitchLimit = std::clamp(shape.pitch, 0.0f, pi);
				const float yawLimit = std::clamp(shape.yaw, 0.0f, pi * 0.5f);

				float pitch;
				if (direction.y <= -1.0f + 1e-6f) {
					// Singular -Y direction: choose the +Z boundary.
					pitch = pi;
				}
				else if (std::abs(std::abs(direction.x) - 1.0f) <= 1e-6f) {
					pitch = 0.0f;
				}
				else {
					pitch = std::atan2(direction.z, direction.y);
				}

				float yaw = std::asin(std::clamp(direction.x, -1.0f, 1.0f));
				pitch = std::clamp(pitch, -pitchLimit, pitchLimit);
				yaw = std::clamp(yaw, -yawLimit, yawLimit);

				direction = {
					std::sin(yaw),
					std::cos(yaw) * std::cos(pitch),
					std::cos(yaw) * std::sin(pitch)
				};
			}
		},
		limit.shape
	);

	const float magnitude = length(direction);
	if (magnitude > def::epsilon)
		direction = direction / magnitude;
}


void solveAngularLimit(
	vec3f& tail,
	const vec3f& headEvaluation,
	const Mtx& headMatrix,
	const Mtx& parentMatrix,
	const Quat& initialLocalRotation,
	const Mtx& centerMatrix,
	bool useCenter,
	const Mtx& inverseCenter,
	const vec3f& boneAxis,
	float boneLength,
	const SpringBoneParams& params
) {
	if (!params.limit)
		return;

	const vec3f headWorld = headMatrix.pos();
	const vec3f tailWorld = toWorldPoint(tail, useCenter, centerMatrix);
	vec3f tailDirectionWorld = tailWorld - headWorld;
	const float directionLength = length(tailDirectionWorld);
	if (directionLength <= def::epsilon)
		return;

	tailDirectionWorld = tailDirectionWorld / directionLength;

	Quat limitFrame =
		parentMatrix.rot()
		* initialLocalRotation
		* getAxisRotation(boneAxis)
		* getLimitRotation(*params.limit);
	limitFrame.normalize();

	vec3f directionInLimitSpace =
		Quat::inverse(limitFrame) * tailDirectionWorld;
	clampLimitDirection(directionInLimitSpace, *params.limit);

	const vec3f constrainedWorldDirection =
		limitFrame * directionInLimitSpace;
	vec3f constrainedEvaluationDirection = toEvaluationVector(
		constrainedWorldDirection,
		useCenter,
		inverseCenter
	);

	const float evaluationLength = length(constrainedEvaluationDirection);
	if (evaluationLength <= def::epsilon)
		return;

	constrainedEvaluationDirection =
		constrainedEvaluationDirection / evaluationLength;
	tail = headEvaluation + constrainedEvaluationDirection * boneLength;
}


struct StandardColliderVisitor {
	ColliderData operator()(const vrm10::SphereCollider& shape) const {
		return CLSH::Sphere{
			.offset = fromArray(shape.offset),
			.radius = shape.radius,
			.inside = false
		};
	}

	ColliderData operator()(const vrm10::CapsuleCollider& shape) const {
		return CLSH::Capsule{
			.offset = fromArray(shape.offset),
			.tail = fromArray(shape.tail),
			.radius = shape.radius,
			.inside = false
		};
	}
};


struct ExtendedColliderVisitor {
	ColliderData operator()(const vrm10::SphereExtendedCollider& shape) const {
		return CLSH::Sphere{
			.offset = fromArray(shape.offset),
			.radius = shape.radius,
			.inside = shape.inside
		};
	}

	ColliderData operator()(const vrm10::CapsuleExtendedCollider& shape) const {
		return CLSH::Capsule{
			.offset = fromArray(shape.offset),
			.tail = fromArray(shape.tail),
			.radius = shape.radius,
			.inside = shape.inside
		};
	}

	ColliderData operator()(const vrm10::PlaneExtendedCollider& shape) const {
		return CLSH::Plane{
			.offset = fromArray(shape.offset),
			.normal = fromArray(shape.normal)
		};
	}
};


ColliderData createColliderData(const vrm10::SpringCollider& source) {
	// The extended shape replaces the fallback sphere/capsule when present.
	// If the extension object has no shape, retain the standard collider.
	if (source.extended && source.extended->shape) {
		return std::visit(ExtendedColliderVisitor{}, *source.extended->shape);
	}
	return std::visit(StandardColliderVisitor{}, source.shape);
}


} // namespace


SpringBoneChain::SpringBoneChain(
	Avatar* avatar,
	const std::vector<NodeHandle>& nodes,
	const std::vector<SpringBoneParams>& params,
	NodeHandle center,
	const std::vector<ColliderHandle>& probes
):
	center(center),
	hasCenter(center.isValid()),
	avatar(avatar) {

	if (nodes.size() < 2)
		throw std::runtime_error("joint.size() < 2");

	const size_t pairCount = nodes.size() - 1;
	if (params.size() < pairCount || probes.size() != pairCount)
		throw std::runtime_error("Invalid SpringBone pair data");

	Mtx inverseCenter;
	if (hasCenter)
		inverseCenter = Mtx::inverse(nodeReg.getGlobalMtx(center));

	for (size_t i = 0; i < pairCount; ++i) {
		const NodeHandle& headNHdl = nodes[i];
		const NodeHandle& tailNHdl = nodes[i + 1];

		const Mtx& headMatrix = nodeReg.getGlobalMtx(headNHdl);
		const vec3f tailPosition = nodeReg.getGlobalMtx(tailNHdl).pos();

		const Mtx inverseHead = Mtx::inverse(headMatrix);
		vec3f boneAxis = tailPosition * inverseHead;

		const float axisLength = length(boneAxis);
		if (axisLength <= def::epsilon)
			throw std::invalid_argument("SpringBone joint pair has zero length");

		boneAxis = boneAxis / axisLength;

		const vec3f headEvaluation = toEvaluationPoint(
			headMatrix.pos(), hasCenter, inverseCenter
		);
		const vec3f tailEvaluation = toEvaluationPoint(
			tailPosition, hasCenter, inverseCenter
		);

		const float boneLength = length(tailEvaluation - headEvaluation);
		if (boneLength <= def::epsilon)
			throw std::invalid_argument(
				"SpringBone joint pair has zero length in evaluation space"
			);

		JointState state;
		state.head = headNHdl;
		state.tail = tailNHdl;
		state.initialLocalRotation = nodeReg.get(headNHdl).baseMtx.rot();
		state.prevTail = tailEvaluation;
		state.currTail = tailEvaluation;
		state.boneAxis = boneAxis;
		state.boneLength = boneLength;
		state.params = params[i];
		state.colHdl = probes[i];
		joints.push_back(state);
	}

	// A smaller depth means a joint closer to the model root. Ancestors
	// are evaluated before descendant chains.
	std::unordered_set<NodeHandle> ancestors;
	for (NodeHandle current = nodes.front(); nodeReg.isAlive(current); ) {
		if (!ancestors.insert(current).second) break;
		++rootDepth;
		const NodeHandle parent = nodeReg.get(current).parent;
		if (!parent.isValid()) break;
		current = parent;
	}
}


void SpringBoneChain::update(float dt) {
	Mtx centerMatrix, inverseCenter;
	if (hasCenter) {
		centerMatrix = nodeReg.getGlobalMtx(center);
		const float centerScale = maxAbsComponent(centerMatrix.scale());
		if (centerScale <= def::epsilon) return;
		inverseCenter = Mtx::inverse(centerMatrix);
	}

	auto& colSys = phSys.colliderSys;

	for (JointState& state: joints) {
		const Mtx headMatrix = nodeReg.getGlobalMtx(state.head);
		Node& headNode = nodeReg.get(state.head);
		const Mtx parentMatrix = nodeReg.isAlive(headNode.parent)
			? nodeReg.getGlobalMtx(headNode.parent)
			: avatar->avatarMtx;
		const vec3f headPosition = toEvaluationPoint(
			headMatrix.pos(), hasCenter, inverseCenter
		);

		vec3f restDirection = transformVector(state.boneAxis, headMatrix);
		restDirection = toEvaluationVector(
			restDirection, hasCenter, inverseCenter
		);
		if (length(restDirection) <= def::epsilon)
			restDirection = {0.0f, -1.0f, 0.0f};
		else
			restDirection.normalize();

		const float drag = std::clamp(state.params.dragForce, 0.0f, 1.0f);
		const float damping = std::pow(1.0f - drag, dt * 60.0f);
		const vec3f inertia = (state.currTail - state.prevTail) * damping;

		const vec3f gravityWorld =
			state.params.gravityDir * state.params.gravityPower;
		const vec3f gravity = toEvaluationVector(
			gravityWorld, hasCenter, inverseCenter
		);

		state.prevTail = state.currTail;

		vec3f nextTail = state.currTail
			+ inertia
			+ restDirection * (std::max(0.0f, state.params.stiffness) * dt)
			+ gravity * dt;

		// VRMC_springBone_limit is applied immediately after inertia.
		solveAngularLimit(
			nextTail,
			headPosition,
			headMatrix,
			parentMatrix,
			state.initialLocalRotation,
			centerMatrix,
			hasCenter,
			inverseCenter,
			state.boneAxis,
			state.boneLength,
			state.params
		);

		auto& probe = colSys.getData<CLSH::Sphere>(state.colHdl);

		// Alternate the fixed bone-length constraint and collision constraints.
		// Contacts are queried from the current probe position on every iteration.
		static constexpr uint32_t constraintIterations = 12;
		for (uint32_t iteration = 0;
			iteration < constraintIterations;
			++iteration) {

			constrainLength(
				nextTail,
				headPosition,
				state.boneLength,
				restDirection
			);

			probe.offset = nextTail;
			const auto& contacts = colSys.queryContacts(state.colHdl);

			float maxPenetration = 0.0f;
			for (const Contact& contact: contacts) {
				maxPenetration = std::max(
					maxPenetration,
					contact.penetration
				);

				const vec3f correctionWorld =
					contact.normal * contact.penetration;
				nextTail += toEvaluationVector(
					correctionWorld,
					hasCenter,
					inverseCenter
				);

				// The angular limit is applied after every collider response.
				solveAngularLimit(
					nextTail,
					headPosition,
					headMatrix,
					parentMatrix,
					state.initialLocalRotation,
					centerMatrix,
					hasCenter,
					inverseCenter,
					state.boneAxis,
					state.boneLength,
					state.params
				);
			}

			if (maxPenetration <= def::epsilon)
				break;
		}

		constrainLength(
			nextTail,
			headPosition,
			state.boneLength,
			restDirection
		);
		solveAngularLimit(
			nextTail,
			headPosition,
			headMatrix,
			parentMatrix,
			state.initialLocalRotation,
			centerMatrix,
			hasCenter,
			inverseCenter,
			state.boneAxis,
			state.boneLength,
			state.params
		);

		probe.offset = nextTail;
		state.currTail = nextTail;

		const vec3f nextTailWorld = toWorldPoint(
			nextTail, hasCenter, centerMatrix
		);
		const Mtx inverseHead = Mtx::inverse(headMatrix);
		vec3f targetDirection = nextTailWorld * inverseHead;
		if (length(targetDirection) <= def::epsilon) continue;
		targetDirection.normalize();

		headNode.mtx.rotate(Quat::fromTo(state.boneAxis, targetDirection));

		avatar->refreshSubtree(state.head);
	}
}


// ========== System ==========


void SpringBoneSystem::add(SpringBoneChain&& chain) {
	chains.emplace_back(std::move(chain));
	std::stable_sort(
		chains.begin(),
		chains.end(),
		[](const SpringBoneChain& a, const SpringBoneChain& b) {
			return a.rootDepth < b.rootDepth;
		}
	);
}


void SpringBoneSystem::init(Avatar& avatar, const LoadData& ld) {
	const auto& springBone = ld.vrm.springBone;
	auto& colSys = phSys.colliderSys;

	// ==========================================
	// 1. Build VRM Collider layers
	// ==========================================

	std::vector<DynamicBitset> layers(springBone.colliders.size());
	for (size_t groupIdx = 0;
		groupIdx < springBone.colliderGroups.size();
		++groupIdx) {

		const auto& group = springBone.colliderGroups[groupIdx];
		for (const auto& colIdx : group.colliders) {
			layers[colIdx.value].set(groupIdx);
		}
	}

	// ==========================================
	// 2. Register VRM Colliders
	// ==========================================

	for (size_t i = 0; i < springBone.colliders.size(); ++i) {
		const auto& source = springBone.colliders[i];

		Collider col;
		col.data = createColliderData(source);
		col.node = avatar.model.nodeHandles[source.node.value];
		col.layer = std::move(layers[i]);

		const ColliderHandle handle = colSys.add(col);
		colHandles.push_back(handle);
	}

	// ==========================================
	// 3. Register SpringBone chains and probes
	// ==========================================

	std::vector<NodeHandle> nodes;
	std::vector<SpringBoneParams> params;
	std::vector<ColliderHandle> probes;

	for (const auto& spring: springBone.springs) {
		const size_t jointSize = spring.joints.size();
		if (jointSize < 2) continue;

		nodes.clear();
		params.clear();
		probes.clear();

		nodes.reserve(jointSize);
		params.reserve(jointSize);
		probes.reserve(jointSize - 1);

		DynamicBitset mask;
		for (const auto& groupIndex: spring.colliderGroups)
			mask.set(groupIndex.value);

		const NodeHandle center = spring.center.has_value()
			? avatar.model.nodeHandles[spring.center->value]
			: NodeHandle::invalid();

		for (const auto& joint: spring.joints) {
			nodes.push_back(
				avatar.model.nodeHandles[joint.node.value]
			);

			SpringBoneParams param;
			param.stiffness = joint.stiffness;
			param.dragForce = joint.dragForce;
			param.gravityPower = joint.gravityPower;
			param.gravityDir = fromArray(joint.gravityDir);
			param.hitRadius = joint.hitRadius;

			// The final joint is only a tail and is not a simulated head.
			// Its limit is therefore intentionally not consumed by the chain.
			if (joint.limit)
				param.limit = convertLimit(*joint.limit);

			params.push_back(std::move(param));
		}

		for (size_t i = 0; i + 1 < jointSize; ++i) {
			Collider probe;
			probe.data = CLSH::Sphere{
				.offset = {},
				.radius = spring.joints[i].hitRadius,
				.inside = false
			};
			probe.node = center;
			probe.mask = mask;

			const ColliderHandle handle = colSys.add(probe);
			colHandles.push_back(handle);
			probes.push_back(handle);
		}

		add(SpringBoneChain(
			&avatar,
			nodes,
			params,
			center,
			probes
		));
	}
}


void SpringBoneSystem::tick(float dt) {
	if (chains.empty()) return;

	for (SpringBoneChain& chain: chains)
		chain.update(dt);
}


SpringBoneSystem::~SpringBoneSystem() {
	for (const auto handle: colHandles)
		phSys.colliderSys.destroy(handle);
}
