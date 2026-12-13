#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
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
#include <debug/debugDraw.h>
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


float solveDistanceConstraint(
	vec3f& tail,
	const vec3f& head,
	float boneLength,
	const vec3f& fallbackDirection
) {
	const vec3f originalTail = tail;
	vec3f direction = tail - head;
	float currentLength = length(direction);

	if (currentLength <= def::epsilon) {
		direction = fallbackDirection;
		currentLength = length(direction);
	}

	if (currentLength <= def::epsilon || boneLength <= def::epsilon)
		return 0.0f;

	tail = head + direction * (boneLength / currentLength);
	return length(tail - originalTail);
}


SpringBoneLimit convertLimit(const vrm10::SpringBoneLimit& source) {
	SpringBoneLimit result;
	result.shape = std::visit(
		[](const auto& limit) -> SpringBoneLimitShape {
			using T = std::decay_t<decltype(limit)>;

			if constexpr (std::is_same_v<T, vrm10::ConeLimit>) {
				return SpringBoneConeLimit{
					.angle = limit.angle,
					.rotation = limit.rotation
				};
			} else if constexpr (std::is_same_v<T, vrm10::HingeLimit>) {
				return SpringBoneHingeLimit{
					.angle = limit.angle,
					.rotation = limit.rotation
				};
			} else {
				return SpringBoneSphericalLimit{
					.pitch = limit.pitch,
					.yaw = limit.yaw,
					.rotation = limit.rotation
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
	if (axis.y <= -1.0f + def::epsilon)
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


float solveAngularLimit(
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
		return 0.0f;

	const vec3f originalTail = tail;
	const vec3f headWorld = headMatrix.pos();
	const vec3f tailWorld = toWorldPoint(tail, useCenter, centerMatrix);
	vec3f tailDirectionWorld = tailWorld - headWorld;
	const float directionLength = length(tailDirectionWorld);
	if (directionLength <= def::epsilon)
		return 0.0f;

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
		return 0.0f;

	constrainedEvaluationDirection =
		constrainedEvaluationDirection / evaluationLength;
	tail = headEvaluation + constrainedEvaluationDirection * boneLength;
	return length(tail - originalTail);
}


struct StandardColliderVisitor {
	ColliderData operator()(const vrm10::SphereCollider& shape) const {
		return CLSH::Sphere{
			.offset = shape.offset,
			.radius = shape.radius,
			.inside = false
		};
	}

	ColliderData operator()(const vrm10::CapsuleCollider& shape) const {
		return CLSH::Capsule{
			.offset = shape.offset,
			.tail = shape.tail,
			.radius = shape.radius,
			.inside = false
		};
	}
};


struct ExtendedColliderVisitor {
	ColliderData operator()(const vrm10::SphereExtendedCollider& shape) const {
		return CLSH::Sphere{
			.offset = shape.offset,
			.radius = shape.radius,
			.inside = shape.inside
		};
	}

	ColliderData operator()(const vrm10::CapsuleExtendedCollider& shape) const {
		return CLSH::Capsule{
			.offset = shape.offset,
			.tail = shape.tail,
			.radius = shape.radius,
			.inside = shape.inside
		};
	}

	ColliderData operator()(const vrm10::PlaneExtendedCollider& shape) const {
		return CLSH::Plane{
			.offset = shape.offset,
			.normal = shape.normal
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
		state.currHead = headEvaluation;
		state.boneAxis = boneAxis;
		state.contactNormals.reserve(4);
		state.iterationContactNormals.reserve(4);
		state.limitNormals.reserve(4);
		state.iterationLimitNormals.reserve(4);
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
	if (!std::isfinite(dt) || dt <= def::epsilon)
		return;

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

		// Hybrid solver:
		// 1. Predict motion with the VRMC_springBone Verlet model.
		// 2. Project the position onto bone-length, angular, and collision constraints.
		// 3. Project the predicted displacement onto the active constraint tangents.
		const float drag = std::clamp(state.params.dragForce, 0.0f, 1.0f);
		const float damping = std::pow(1.0f - drag, dt * 60.0f);
		const vec3f headDisplacement = headPosition - state.currHead;

		const float inertiaStepScale =
			state.previousDt > def::epsilon
				? dt / state.previousDt
				: 0.0f;
		const vec3f inertia =
			(state.currTail - state.prevTail)
			* (damping * inertiaStepScale);
		const vec3f gravityWorld =
			state.params.gravityDir * state.params.gravityPower;
		const vec3f gravity = toEvaluationVector(
			gravityWorld, hasCenter, inverseCenter
		);
		const vec3f springDisplacement =
			restDirection * (std::max(0.0f, state.params.stiffness) * dt);
		const vec3f forceDisplacement =
			inertia + springDisplacement + gravity * dt;

		vec3f nextTail = state.currTail + forceDisplacement;

		auto& probe = colSys.getData<CLSH::Sphere>(state.colHdl);
		state.contactNormals.clear();
		state.iterationContactNormals.clear();
		state.limitNormals.clear();
		state.iterationLimitNormals.clear();

		// Repeatedly project the force-predicted position. Collision
		// corrections are deliberately not converted into inertial velocity.
		static constexpr uint32_t constraintIterations = 16;
		static constexpr float constraintTolerance = 1.0e-5f;
		uint32_t iterationsUsed = 0;
		uint32_t maxContactCount = 0;
		float maxPenetration = 0.0f;
		float collisionCorrectionSum = 0.0f;
		for (uint32_t iteration = 0;
			iteration < constraintIterations;
			++iteration) {
			iterationsUsed = iteration + 1;

			const auto drawTrajectory = [&](const vec3f& from, const vec3f& to, uint32_t color) {
				if (!dd.showSpringBoneTrajectories || length(to - from) <= 1e-6f)
					return;

				dd.drawLine(
					toWorldPoint(from, hasCenter, centerMatrix),
					toWorldPoint(to, hasCenter, centerMatrix),
					color
				);
			};

			const vec3f beforeDistance = nextTail;
			float maxCorrection = solveDistanceConstraint(
				nextTail,
				headPosition,
				state.boneLength,
				restDirection
			);
			drawTrajectory(beforeDistance, nextTail, 0xffff0000u);

			const vec3f beforeLimit = nextTail;
			const float limitCorrection = solveAngularLimit(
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
			maxCorrection = std::max(maxCorrection, limitCorrection);
			drawTrajectory(beforeLimit, nextTail, 0xff00ffffu);

			state.iterationLimitNormals.clear();
			state.iterationContactNormals.clear();
			if (limitCorrection > constraintTolerance) {
				vec3f limitNormal = nextTail - beforeLimit;
				const float normalLength = length(limitNormal);
				if (normalLength > def::epsilon) {
					limitNormal = limitNormal / normalLength;
					const bool alreadyTracked = std::any_of(
						state.iterationLimitNormals.begin(),
						state.iterationLimitNormals.end(),
						[&](const vec3f& normal) {
							return dot(normal, limitNormal) > 0.9995f;
						}
					);
					if (!alreadyTracked)
						state.iterationLimitNormals.push_back(limitNormal);
				}
			}

			// Resolve one deepest contact at a time. Every correction is followed
			// by a fresh query, so later contacts never reuse penetration values
			// measured before an earlier correction changed the probe position.
			static constexpr uint32_t contactIterations = 4;
			for (uint32_t contactIteration = 0;
				contactIteration < contactIterations;
				++contactIteration) {

				probe.offset = nextTail;
				const auto& contacts = colSys.queryContacts(state.colHdl);
				maxContactCount = std::max(
					maxContactCount,
					static_cast<uint32_t>(contacts.size())
				);
				if (contacts.empty())
					break;

				const auto deepest = std::max_element(
					contacts.begin(),
					contacts.end(),
					[](const Contact& a, const Contact& b) {
						return a.penetration < b.penetration;
					}
				);
				if (deepest == contacts.end()
					|| deepest->penetration <= constraintTolerance) {
					break;
				}

				// queryContacts() mutates its contact cache on the next call,
				// so keep a value copy before applying the correction.
				const Contact contact = *deepest;
				const bool contactAlreadyTracked = std::any_of(
					state.iterationContactNormals.begin(),
					state.iterationContactNormals.end(),
					[&](const vec3f& normal) {
						return dot(normal, contact.normal) > 0.9995f;
					}
				);
				if (!contactAlreadyTracked)
					state.iterationContactNormals.push_back(contact.normal);

				maxPenetration = std::max(
					maxPenetration,
					contact.penetration
				);
				const vec3f beforeCollision = nextTail;
				const vec3f correctionWorld =
					contact.normal * contact.penetration;
				const vec3f correctionEvaluation = toEvaluationVector(
					correctionWorld,
					hasCenter,
					inverseCenter
				);
				nextTail += correctionEvaluation;
				collisionCorrectionSum += length(correctionEvaluation);
				maxCorrection = std::max(
					maxCorrection,
					length(correctionEvaluation)
				);
				drawTrajectory(beforeCollision, nextTail, 0xff0000ffu);

				if (dd.showContactNormals) {
					const vec3f contactOrigin = toWorldPoint(
						beforeCollision,
						hasCenter,
						centerMatrix
					);
					const float normalLength =
						std::max(contact.penetration, 0.025f);
					dd.drawLine(
						contactOrigin,
						contactOrigin + contact.normal * normalLength,
						0xff0000ffu
					);
				}

			}

			// Keep the latest non-empty angular-limit boundary directions.
			// A limit exactly on its boundary may produce no positional
			// correction, but its outward velocity must still be constrained.
			if (!state.iterationLimitNormals.empty())
				state.limitNormals.swap(state.iterationLimitNormals);

			if (!state.iterationContactNormals.empty())
				state.contactNormals.swap(state.iterationContactNormals);

			if (maxCorrection <= constraintTolerance)
				break;
		}

		// Mark the final projected position once per joint; the lines above
		// retain the per-iteration path without flooding the debug buffer.
		if (dd.showSpringBoneTrajectories) {
			dd.drawCross(
				toWorldPoint(nextTail, hasCenter, centerMatrix),
				0.005f,
				0xffffffffu
			);
		}

		// Query once more at the final projected position. Only contacts that
		// are still active may constrain the predicted inertial displacement.
		probe.offset = nextTail;
		const auto& finalContacts = colSys.queryContacts(state.colHdl);
		maxContactCount = std::max(
			maxContactCount,
			static_cast<uint32_t>(finalContacts.size())
		);
		for (const Contact& contact: finalContacts) {
			if (contact.penetration <= constraintTolerance)
				continue;

			maxPenetration = std::max(
				maxPenetration,
				contact.penetration
			);
			const bool alreadyTracked = std::any_of(
				state.contactNormals.begin(),
				state.contactNormals.end(),
				[&](const vec3f& normal) {
					return dot(normal, contact.normal) > 0.9995f;
				}
			);
			if (!alreadyTracked)
				state.contactNormals.push_back(contact.normal);
		}

		// The positional projections must not become extra inertial energy.
		// Start from the force-predicted displacement and remove only components
		// that would move outward through an active hard constraint.
		vec3f correctedDisplacement = forceDisplacement;
		vec3f relativeDisplacement = correctedDisplacement - headDisplacement;

		const vec3f finalBoneDelta = nextTail - headPosition;
		const float finalBoneLength = length(finalBoneDelta);
		if (finalBoneLength > def::epsilon) {
			const vec3f boneDirection = finalBoneDelta / finalBoneLength;
			relativeDisplacement -=
				boneDirection * dot(relativeDisplacement, boneDirection);
		}

		for (const vec3f& normal: state.limitNormals) {
			const float outwardDisplacement =
				dot(relativeDisplacement, normal);
			if (outwardDisplacement < 0.0f)
				relativeDisplacement -= normal * outwardDisplacement;
		}

		correctedDisplacement = relativeDisplacement + headDisplacement;

		// Contact normals are world-space. Project in world space so non-uniform
		// center transforms do not distort the collision response.
		vec3f displacementWorld = hasCenter
			? transformVector(correctedDisplacement, centerMatrix)
			: correctedDisplacement;
		for (uint32_t pass = 0; pass < 2; ++pass) {
			for (const vec3f& normal: state.contactNormals) {
				const float inwardDisplacement =
					dot(displacementWorld, normal);
				if (inwardDisplacement < 0.0f)
					displacementWorld -= normal * inwardDisplacement;
			}
		}
		correctedDisplacement = toEvaluationVector(
			displacementWorld, hasCenter, inverseCenter
		);

		// Verlet stores the corrected physical displacement as history, not the
		// positional correction itself. This prevents hard projections from
		// injecting large velocity spikes into the following frame.
		state.prevTail = nextTail - correctedDisplacement;
		state.currTail = nextTail;
		state.currHead = headPosition;
		state.previousDt = dt;

		if (dd.showSpringBoneStats) {
			const float lengthError =
				std::abs(length(nextTail - headPosition) - state.boneLength);
			std::fprintf(
				stderr,
				"[SpringBone] node=%u contacts=%u maxPen=%.6f "
				"collisionCorrection=%.6f lengthError=%.6f "
				"speed=%.6f iterations=%u\n",
				static_cast<unsigned>(nodeReg.getId(state.head)),
				maxContactCount,
				maxPenetration,
				collisionCorrectionSum,
				lengthError,
				length(correctedDisplacement) / dt,
				iterationsUsed
			);
		}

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
			param.gravityDir = joint.gravityDir;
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
