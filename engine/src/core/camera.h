#pragma once


#include <def/vec3.h>


enum class CameraId {
	_1, _2, _3,
	DEBUG, // 固定位置

	Count
};


class Camera {
	int WIDTH, HEIGHT;
	float SceneAspect;
	float proj[16];

public:
	void init(int width, int height, float near_);
	void update(const vec3f& pos, const vec3f& lookAt);
};

class CameraSystem {
	CameraId cur = CameraId::DEBUG;
	std::array<Camera,(size_t)CameraId::Count> cameras;

	int width = 0, height = 0;
	float near_ = 0.03;

public:
	// 全体の既定の設定
	void init(int i_width, int i_height, float i_near_) {
		width = i_width;
		height = i_height;
		near_ = i_near_;

		for (auto& camera: cameras) {
			camera.init(width, height, near_);
		}
	}
	// 個別の設定 省略可能
	void init(CameraId id, int width, int height, float near_) {
		cameras[(size_t)id].init(width, height, near_);
	}
	void update(CameraId id, const vec3f& pos, const vec3f& lookAt) {
		if (id != cur) return;
		cameras[(size_t)id].update(pos, lookAt);
	}

	void set(CameraId id) { cur = id; }
	CameraId getCur() { return cur; }
};
