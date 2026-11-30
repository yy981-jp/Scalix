#pragma once

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>
#include <variant>

#include <physics/colliderDef.h>
#include <core/nodeRegistry.h>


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


	static bool intersects(
		const DynamicBitset& lhs,
		const DynamicBitset& rhs
	) {
		const size_t count = std::min(lhs.words.size(), rhs.words.size());
		for (size_t i = 0; i < count; ++i) {
			if ((lhs.words[i] & rhs.words[i]) != 0) return true;
		}
		return false;
	}


	static bool canCollide(const Collider& a, const Collider& b) {
		const bool aConfigured =
			!a.layer.words.empty() || !a.mask.words.empty();
		const bool bConfigured =
			!b.layer.words.empty() || !b.mask.words.empty();

		// Layer / Mask を一切使わないCollider同士は従来どおり衝突させる。
		if (!aConfigured && !bConfigured) return true;

		// どちらか一方のMaskが、相手のLayerを対象にしていれば衝突する。
		return intersects(a.mask, b.layer)
			|| intersects(b.mask, a.layer);
	}


	bool collide(const ColliderId& a_id, const ColliderId& b_id) {
		if (!canCollide(colliders[a_id], colliders[b_id]))
			return false;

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
			aliveIndex.resize(records.size());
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
		wcls.resize(records.size());

		for (ColliderId id: alive) {
			const Collider& collider = colliders[id];

			WorldCollider wcl;
			// WorldCollider::shape を構築
			if (nodeReg.isAlive(collider.node)) {
				wcl = std::visit(
					WSH::UpdateVisitor{nodeReg.getGlobalMtx(collider.node)},
					collider.data
				);
			} else {
				wcl = std::visit(
					WSH::UpdateVisitor{.mtx = {}},
					collider.data
				);
			}

			wcls[id] = std::move(wcl);
		}
	}


	// 指定Colliderの現在位置からContactを再計算する。
	// SpringBoneのように、ColliderSystem::tick()より前に位置を更新する
	// Colliderから即時に衝突結果を得たい場合に使用する。
	const std::vector<Contact>& queryContacts(ColliderHandle hdl) {
		if (!isAlive(hdl))
			throw std::runtime_error("ColliderSystem: Handle is invalid");

		auto& result = contacts[hdl.id];
		result.clear();

		updateWorldShapes();

		const Collider& self = colliders[hdl.id];
		const WorldCollider& selfWorld = wcls[hdl.id];

		for (ColliderId otherId: alive) {
			if (otherId == hdl.id) continue;

			const Collider& other = colliders[otherId];
			if (!canCollide(self, other)) continue;

			WSH::CollideVisitor colVis;
			if (!std::visit(colVis, selfWorld.shape, wcls[otherId].shape))
				continue;

			result.push_back({
				.other = {otherId, records[otherId].gen},
				.normal = colVis.normal,
				.penetration = colVis.penetration
			});
		}

		return result;
	}


	std::vector<bool> broadPhase() {
		std::vector<bool> enable;
		enable.resize(alive.size(), true);
		// TODO
		return enable;
	}


	void tick() {
		for (auto& ent: contacts) {
			ent.clear();
		}
		updateWorldShapes();
		std::vector<bool> enable = broadPhase();

		const size_t aliveSize = alive.size();
		// ia < ib を保証する
		for (size_t ib = 0; ib < aliveSize; ib++) {
			if (!enable[ib]) continue;
			const ColliderId& b = alive[ib];
			for (size_t ia = 0; ia < ib; ia++) {
				if (!enable[ia]) continue;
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
