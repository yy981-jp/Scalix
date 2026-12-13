#include <debug/debugDraw.h>
#include <bgfx/bgfx.h>

#include <cmath>
#include <util/math.h>

#include <def/view.h>

DebugDraw dd;

DebugDraw::DebugDraw() {
}

void DebugDraw::init() {
	layout.begin()
		.add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
		.add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
		.end();

	points.reserve(8192);
	colors.reserve(8192);
}

void DebugDraw::drawLine(const vec3f& a, const vec3f& b, uint32_t abgr) {
	points.push_back(a);
	colors.push_back(abgr);
	points.push_back(b);
	colors.push_back(abgr);
}

void DebugDraw::drawCross(const vec3f& position, float size, uint32_t abgr) {
	const vec3f x{size, 0.0f, 0.0f};
	const vec3f y{0.0f, size, 0.0f};
	const vec3f z{0.0f, 0.0f, size};

	drawLine(position - x, position + x, abgr);
	drawLine(position - y, position + y, abgr);
	drawLine(position - z, position + z, abgr);
}

void DebugDraw::drawSphere(
	const vec3f& center,
	float radius,
	uint32_t abgr,
	uint32_t segments
) {
	if (radius <= 0.0f || segments < 3)
		return;

	constexpr float tau = 6.28318530718f;
	for (uint32_t plane = 0; plane < 3; ++plane) {
		auto pointAt = [&](float angle) {
			const float c = std::cos(angle) * radius;
			const float s = std::sin(angle) * radius;

			switch (plane) {
				case 0: return center + vec3f{c, s, 0.0f};
				case 1: return center + vec3f{0.0f, c, s};
				default: return center + vec3f{c, 0.0f, s};
			}
		};

		vec3f previous = pointAt(0.0f);
		for (uint32_t i = 1; i <= segments; ++i) {
			const float angle = tau * static_cast<float>(i)
				/ static_cast<float>(segments);
			const vec3f current = pointAt(angle);
			drawLine(previous, current, abgr);
			previous = current;
		}
	}
}


void DebugDraw::drawCapsule(
	const vec3f& head,
	const vec3f& tail,
	float radius,
	uint32_t abgr
) {
	if (radius <= 0.0f)
		return;

	const vec3f axisDelta = tail - head;
	const float axisLength = length(axisDelta);
	if (axisLength <= 1e-6f) {
		drawSphere(head, radius, abgr, 16);
		return;
	}

	const vec3f axis = axisDelta / axisLength;
	const vec3f reference = std::abs(axis.x) < 0.8f
		? vec3f{1.0f, 0.0f, 0.0f}
		: vec3f{0.0f, 1.0f, 0.0f};

	vec3f side = vec3f::cross(axis, reference);
	side = side / length(side) * radius;
	vec3f up = vec3f::cross(axis, side);
	up = up / length(up) * radius;

	drawLine(head + side, tail + side, abgr);
	drawLine(head - side, tail - side, abgr);
	drawLine(head + up, tail + up, abgr);
	drawLine(head - up, tail - up, abgr);

	drawSphere(head, radius, abgr, 12);
	drawSphere(tail, radius, abgr, 12);
}


void DebugDraw::drawQuat(const vec3f& position, const Quat& rotation, float size) {
	auto rotate = [&rotation](const vec3f& v) -> vec3f {
		// v' = v + 2 * cross(qv, cross(qv, v) + w*v)
		const vec3f qv{rotation.x, rotation.y, rotation.z};
		const vec3f t = vec3f::cross(qv, v) * 2.0f;
		return v + t * rotation.w + vec3f::cross(qv, t);
	};

	const vec3f x = rotate(vec3f{size, 0.0f, 0.0f});
	const vec3f y = rotate(vec3f{0.0f, size, 0.0f});
	const vec3f z = rotate(vec3f{0.0f, 0.0f, size});

	drawLine(position, position + x, 0xff0000ff); // X: 赤
	drawLine(position, position + y, 0xff00ff00); // Y: 緑
	drawLine(position, position + z, 0xffff0000); // Z: 青
}

void DebugDraw::render(bgfx::ProgramHandle program) {
	if (points.empty()) {
		return;
	}

	uint32_t numVertices = static_cast<uint32_t>(points.size());
	const uint32_t availableVertices =
		bgfx::getAvailTransientVertexBuffer(numVertices, layout);
	if (availableVertices < numVertices) {
		// Keep complete line segments when the transient buffer is full.
		numVertices = availableVertices & ~uint32_t{1};
		points.resize(numVertices);
		colors.resize(numVertices);
	}
	if (numVertices < 2) {
		reset();
		return;
	}

	bgfx::TransientVertexBuffer tvb;
	bgfx::allocTransientVertexBuffer(&tvb, numVertices, layout);

	struct PosColorVertex {
		float x, y, z;
		uint32_t abgr;
	};

	PosColorVertex* dst = reinterpret_cast<PosColorVertex*>(tvb.data);

	for (uint32_t i = 0; i < numVertices; ++i) {
		dst[i].x = points[i].x;
		dst[i].y = points[i].y;
		dst[i].z = points[i].z;
		dst[i].abgr = colors[i];
	}

	bgfx::setVertexBuffer(0, &tvb);
	bgfx::setState(BGFX_STATE_DEFAULT | BGFX_STATE_PT_LINES | BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_DEPTH_TEST_LESS);
	bgfx::submit((int)ViewId::game, program);

	reset();
}

void DebugDraw::reset() {
	points.clear();
	colors.clear();
}
