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



	static bool canCollide(const Collider& a, const Collider& b) {
		const bool aConfigured =
			a.layer.configured() || a.mask.configured();
		const bool bConfigured =
			!b.layer.configured() || !b.mask.configured();

		// Layer / Mask を一切使わないCollider同士は従来どおり衝突させる。
		if (!aConfigured && !bConfigured) return true;

		// どちらか一方のMaskが、相手のLayerを対象にしていれば衝突する。
		return DynamicBitset::intersects(a.layer, b.mask)
				|| DynamicBitset::intersects(b.layer, a.mask);
	}


	bool collide(const ColliderId& a_id, const ColliderId& b_id) {
		// if (!canCollide(colliders[a_id], colliders[b_id]))
		// 	return false;

		const auto& a = wcls[a_id];
		const auto& b = wcls[b_id];
		WSH::CollideVisitor colVis;
		if (!std::visit(colVis, a.shape, b.shape))
			return false;

		ColliderHandle a_hdl = {a_id, records[a_id].gen};
		ColliderHandle b_hdl = {b_id, records[b_id].gen};

		// CollideVisitor::normal は B から A へ向かう法線。
		contacts[a_hdl.id].push_back({
			.other = b_hdl,
			.normal = colVis.normal,
			.penetration = colVis.penetration
		});
		contacts[b_hdl.id].push_back({
			.other = a_hdl,
			.normal = -colVis.normal,
			.penetration = colVis.penetration
		});

		return true;
	}

	void updateWorldShape_core(ColliderId colId, WorldCollider& wcl, WSH::UpdateVisitor& vis) {
		const Collider& collider = colliders[colId];
		// WorldCollider::shape を構築
		if (nodeReg.isAlive(collider.node)) {
			vis.mtx = nodeReg.getGlobalMtx(collider.node);
		} else {
			vis.mtx = {};
		}
		wcl = std::visit(
			vis,
			collider.data
		);

		wcls[colId] = wcl;
	}


public:
	ColliderHandle add(const Collider& collider) {
		ColliderId id;
		if (freeHead != ColliderId::invalid()) {
			// 再利用
			id = freeHead;
			freeHead = records[id].nextFree;
		} else {
			// 新規確保
			id = records.size();
			records.emplace_back();
			colliders.emplace_back();
			contacts.emplace_back();
			aliveIndex.emplace_back();
			wcls.emplace_back();
			aabb.emplace_back();
		}
		aliveIndex[id] = alive.size();
		alive.push_back(id);

		colliders[id] = collider;

		ColliderGen gen = records[id].gen;
		return {
			.id = id,
			.gen = gen
		};
	};


	void destroy(ColliderHandle hdl) {
		if (!isAlive(hdl)) return;

		const ColliderId& idx = aliveIndex[hdl.id];
		const ColliderId& last = alive.back();

		// 効率的に削除
		alive[idx] = last;
		aliveIndex[last] = idx;
		alive.pop_back();

		// 再利用できるようにするための処理
		records[hdl.id].gen++;
		records[hdl.id].nextFree = freeHead;
		freeHead = hdl.id;

		contacts[hdl.id].clear();
	}


	bool isAlive(ColliderHandle hdl) const {
		return hdl.id < records.size()
			&& records[hdl.id].gen == hdl.gen;
	}


	const std::vector<Contact>& getContact(ColliderHandle hdl) const {
		if (!isAlive(hdl))
			throw std::runtime_error("ColliderSystem: Handle is invalid");
		return contacts[hdl.id];
	}

	void updateWorldShapes() {
		WorldCollider wcl;
		WSH::UpdateVisitor vis;
		for (ColliderId id: alive) {
			updateWorldShape_core(id,wcl,vis);
		}
	}

	void updateWorldShape(ColliderHandle hdl) {
		WorldCollider wcl;
		WSH::UpdateVisitor vis;
		updateWorldShape_core(hdl.id,wcl,vis);
	}


	// 指定Colliderの現在位置からContactを再計算する。
	// SpringBoneのように、ColliderSystem::tick()より前に位置を更新する
	// Colliderから即時に衝突結果を得たい場合に使用する。
	const std::vector<Contact>& queryContacts(ColliderHandle hdl) {
		if (!isAlive(hdl))
			throw std::runtime_error("ColliderSystem: Handle is invalid");

		// 指定colliderに関する既存の衝突情報をすべて削除
		auto& result = contacts[hdl.id];
		for (auto& res: result) {
			auto& o_contacts = contacts[res.other.id];
			for (size_t i = 0; i < o_contacts.size(); i++) {
				if (o_contacts[i].other.id == hdl.id) {
					std::swap(o_contacts[i],o_contacts.back());
					o_contacts.pop_back();
				}
			}
		}
		result.clear();


		updateWorldShape(hdl);
		const Collider& self = colliders[hdl.id];
		const WorldCollider& selfWorld = wcls[hdl.id];

		for (ColliderId otherId: alive) {
			if (otherId == hdl.id) continue;

			collide(hdl.id, otherId);
		}

		return result;
	}

	void updateAABB(ColliderId id) {
		std::visit(aabb[id], wcls[id].shape);
	}


	void tick() {
		for (auto& ent: contacts) {
			ent.clear();
		}
		updateWorldShapes();
		
		const size_t aliveSize = alive.size();
		// update AABB
		for (size_t i = 0; i < aliveSize; i++) {
			updateAABB(i);
		}

		// ia < ib を保証する
		for (size_t ib = 0; ib < aliveSize; ib++) {
			const ColliderId& b = alive[ib];
			for (size_t ia = 0; ia < ib; ia++) {
				const ColliderId& a = alive[ia];

				collide(a, b);
			}
		}
	};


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
