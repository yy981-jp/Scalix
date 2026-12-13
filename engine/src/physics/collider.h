#pragma once

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>
#include <variant>

#include <physics/colliderDef.h>
#include <core/nodeRegistry.h>


// 回転無し
// 精度ではなく大雑把でいいから、とにかく高速に
struct AABB {
	vec3f min, max;
	bool inside = false;

	// plane colliderのための暫定処置
	bool valid = false;

	#define func(Shape) void operator()(const WSH::Shape& wcl)
	func(Capsule) {
		min = vec3f::min(wcl.head,wcl.tail) - wcl.radius;
		max = vec3f::max(wcl.head,wcl.tail) + wcl.radius;
		inside = wcl.inside;
		valid = true;
	}
	func(Sphere) {
		min = wcl.center - wcl.radius;
		max = wcl.center + wcl.radius;
		inside = wcl.inside;
		valid = true;
	}
	func(Plane) {
		// TODO:
	}
	#undef func
};


class ColliderSystem {
	struct Entry {
		ColliderId nextFree;
		uint32_t gen;
	};

	using ContactIdx = size_t;
	// 衝突データ
	std::vector<std::vector<Contact>> contacts;

	// 有効なColliderのId
	std::vector<ColliderId> alive;
	// aliveの順序をColiderIdから追跡するため
	std::vector<ColliderId> aliveIndex;
	// 各スロットの世代を保持し、空きの連結リストにも使う
	std::vector<Entry> records;
	// 空きスロットの連結リストの終端
	ColliderId freeHead = ColliderId::invalid();

	// 再利用可能なデータ領域
	std::vector<Collider> colliders;

	// Global cache
	std::vector<WorldCollider> wcls;

	// AABB data
	std::vector<AABB> aabb;


	bool collide(const ColliderId& a_id, const ColliderId& b_id);

	void updateWorldShape_core(ColliderId colId, WorldCollider& wcl, WSH::UpdateVisitor& vis);


public:
	ColliderHandle add(const Collider& collider);
	void destroy(ColliderHandle hdl);

	bool isAlive(ColliderHandle hdl) const;
	const std::vector<Contact>& getContact(ColliderHandle hdl) const;
	void updateWorldShapes();
	void updateWorldShape(ColliderHandle hdl);

	// 指定Colliderの現在位置からContactを再計算する。
	// SpringBoneのように、ColliderSystem::tick()より前に位置を更新する
	// Colliderから即時に衝突結果を得たい場合に使用する。
	const std::vector<Contact>& queryContacts(ColliderHandle hdl);

	void updateAABB(ColliderId id) {
		std::visit(aabb[id], wcls[id].shape);
	}

	void tick();
	void drawDebug();


	template<typename T>
	T& getData(ColliderHandle handle) {
		if (!isAlive(handle))
			throw std::runtime_error("ColliderSystem: Handle is invalid");

		auto& data = colliders[handle.id].data;
		if (std::holds_alternative<T>(data)) {
			return std::get<T>(data);
		}
		throw std::runtime_error("ColliderSystem::getData(): bad variant access");
	}

};
