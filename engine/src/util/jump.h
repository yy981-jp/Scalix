#pragma once

#include <physics/def.h>

class Jump {
	float velocity = 0.0f, height = 0.0f, groundHeight = 0.0f;
	static constexpr const float& gravity = def::gravity;
	bool grounded = true;

public:
	void jump(float initialVelocity) {
		if (!grounded) {
			return;
		}

		velocity = initialVelocity;
		grounded = false;
	}

	void tick(float dt) {
		velocity -= gravity * dt;
		height += velocity * dt;

		if (height <= groundHeight) {
			height = groundHeight;
			velocity = 0.0f;
			grounded = true;
		}
	}

	void setGroundHeight(float i_groundHeight) {
		groundHeight = i_groundHeight;
	}

	float getHeight() const {
		return height;
	}

	bool isGrounded() const {
		return grounded;
	}
};
