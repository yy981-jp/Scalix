#pragma once

#include <bgfx/bgfx.h>
#include <def/vec3.h>
#include <def/quat.h>
#include <cstdint>
#include <vector>

struct DebugDraw {
	DebugDraw();

	void init();
	void drawLine(const vec3f& a, const vec3f& b, uint32_t abgr = 0xffffffffu);
	void drawCross(const vec3f& position, float size, uint32_t abgr = 0xffffffffu);
	void drawSphere(const vec3f& center, float radius, uint32_t abgr = 0xffffffffu, uint32_t segments = 24);
	void drawCapsule(const vec3f& head, const vec3f& tail, float radius, uint32_t abgr = 0xffffffffu);
	void drawQuat(const vec3f& position, const Quat& rotation, float size);
	void render(bgfx::ProgramHandle program);
	void reset();

	bool showColliders = false;
	bool showContactNormals = false;
	bool showSpringBoneTrajectories = false;
	bool showSpringBoneStats = false;

	bool isEmpty() const { return points.empty(); }

private:
	bgfx::VertexLayout layout;
	std::vector<vec3f> points;
	std::vector<uint32_t> colors;
};

extern DebugDraw dd;
