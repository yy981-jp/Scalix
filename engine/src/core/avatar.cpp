#include <core/avatar.h>
#include <model/humanoid.h>

#include <anim/loader.h>
#include <loader/gltf.h>
#include <loader/vrm.h>
#include <loader/data.h>
#include <util/cache.h>
#include <util/math.h>
#include <util/path.h>
#include <core/key.h>
#include <core/gctx.h>
#include <physics/springBone.h>
#include <core/nodeRegistry.h>


void Avatar::refreshTransforms() {
	globalMtx.resize(model.nodes.size());
	avatarSpaceMtx.resize(model.nodes.size());

	Mtx trackingEntityMtx;
	trackingEntityMtx.setScale(avatarMtx.scale());

	refreshSubtreeFor(avatarSpaceMtx,trackingEntityMtx);

	Mtx trackingToGlobal =
		avatarMtx * Mtx::inverse(trackingEntityMtx);

	for (size_t i = 0; i < model.nodes.size(); i++) {
		globalMtx[i] = trackingToGlobal * avatarSpaceMtx[i];
	}
}


void Avatar::update(GlobalContext& ctx, float dt) {
	// --- 移動 ---
	float fx = -lutsv.getSin(yaw);
	float fz =  lutsv.getCos(yaw);

	float rx = -fz;   // -cos(yaw)
	float rz = -fx;   // = sin(yaw)

	bool walking = false;

	float rlMove = 0.7; // 前後移動から見た横移動の速度の倍率
	float aplSpeed = speed * dt;

	if (has(ctx.keyStat,KCode::Shift)) {
		aplSpeed *= 1.5;
	}

	if (has(ctx.keyStat, KCode::W)) {
		walking = true;
		pos.x -= fx * aplSpeed;
		pos.z += fz * aplSpeed;
	}
	if (has(ctx.keyStat, KCode::S)) {
		walking = true;
		pos.x += fx * aplSpeed;
		pos.z -= fz * aplSpeed;
	}
	if (has(ctx.keyStat, KCode::A)) {
		walking = true;
		pos.x -= rx * aplSpeed * rlMove;
		pos.z -= rz * aplSpeed * rlMove;
	}
	if (has(ctx.keyStat, KCode::D)) {
		walking = true;
		pos.x += rx * aplSpeed * rlMove;
		pos.z += rz * aplSpeed * rlMove;
	}

	if ( has(ctx.keyStat, KCode::Space) ) {
		jump.jump(4);
	}
	jump.tick(dt);
	pos.y = jump.getHeight();

	status = (walking? Status::walk : Status::stay);

	// --- アニメーション ---
	// anim.tick(*this,dt);


	// --- 視点 ---
	if (has(ctx.keyStat, KCode::n0)) ctx.cam_type = CameraId::DEBUG;
	else if (has(ctx.keyStat, KCode::n1)) ctx.cam_type = CameraId::_1;

	const float yawDelta = ctx.mStat.relPos.x * sensitivity;
	head.yaw   -= yawDelta;
	head.pitch += ctx.mStat.relPos.y * sensitivity;

	// 制限
	if (head.pitch >  headPitchLimit) head.pitch =  headPitchLimit;
	if (head.pitch < -headPitchLimit) head.pitch = -headPitchLimit;

	float clampedHeadYaw = head.yaw;
	if (clampedHeadYaw > headYawLimit) {
		clampedHeadYaw = headYawLimit;
	}
	if (clampedHeadYaw < -headYawLimit) {
		clampedHeadYaw = -headYawLimit;
	}
	if (head.yaw != clampedHeadYaw) {
		yaw += head.yaw - clampedHeadYaw;
		head.yaw = clampedHeadYaw;
	}

	// --- neck (pitch) ---
	const NodeHandle& neckHandle = model.humanoid.bones[(size_t)HBT::neck];
	auto& neckNode = nodeReg.get(neckHandle);
	neckNode.baseMtx.setRot( Quat::fromAxisAngle({1,0,0}, head.pitch) );

	// --- head (yaw) ---
	const NodeHandle& headHandle = model.humanoid.bones[(size_t)HBT::head];
	auto& headNode = nodeReg.get(headHandle);
	headNode.baseMtx.setRot( Quat::fromAxisAngle({0,1,0}, head.yaw) );

	// update avatar mtx
	avatarMtx.setPos(pos);
	avatarMtx.setRot(Quat::fromAxisAngle({0,1,0}, yaw));
	avatarMtx.setScale(scale);


	// 基本姿勢を最終姿勢の初期値にする
	for (auto& node: model.nodes) {
		node.mtx = node.baseMtx;
	}
	// 基本姿勢からglobalMtxを構築
	refreshTransforms();


	// Modifier
	springBoneSys.tick(dt);


}


void Avatar::draw(Camera& cam) {

	NodeHandle headHandle = model.humanoid.bones[(size_t)HBT::head];

	int headIdx = nodeReg.getId(headHandle);
	if (headIdx < 0) return;

	const auto& headMtx = globalMtx[headIdx];
	vec3f lookDir = bx::mulXyz0({0.0f, 0.0f, 1.0f}, headMtx.data());
	lookDir.normalize();


	vec3f camPos = headMtx.pos()
		+ lookDir * 0.1f
		+ vec3f{0, 0.05f, 0};

	cam.update(camPos, camPos + lookDir);
}

Avatar::Avatar(const AvatarId& id, LoadData& ld): id(id), speed(3) {
	// ===== load処理 =====
	const fs::path base = syspath.userdata / "avatars" / id.hex();
	GltfType type = GltfType::binary;
	std::string path = (base / "model.vrm").string();

	GltfLoader loader(path, type);
	loader.load();
	VRMLoader(ld,loader);
	loader.procHdl(this);
	model = loader.get();
	model.init(ld);

	visited.resize(model.nodes.size(), 0);
	for (auto& node: model.nodes) {
		node.mtx = node.baseMtx;
	}

	refreshTransforms();

	auto& offset = ld.vrm.vrm.lookAt->offsetFromHeadBone;
	if (offset) {
		viewPortOffset = offset.value();
	} else {
		viewPortOffset = {0, 0.05, 0};
	}


	// ===== 初期化処理 =====

	springBoneSys.init(*this,ld);


	// anim.init("test.sxa",*this);
}

Avatar::~Avatar() {
	for (const NodeHandle& hdl: model.nodeHandles) {
		nodeReg.destroy(hdl);
	}
}


void Avatar::refreshSubtreeImpl(const NodeHandle& handle, std::vector<Mtx>& tMtx, const Mtx& tMtxRt) {
	if (!nodeReg.isAlive(handle)) return;

	const Node& node = nodeReg.get(handle);
	const auto& index = node.id;

	auto& vis_ent = visited[index];
	if (vis_ent == refreshSubtreeLoop) return;
	vis_ent = refreshSubtreeLoop;


	if (nodeReg.isAlive(node.parent)) {
		const auto& parentIndex = nodeReg.getId(node.parent);
		tMtx[index] = tMtx[parentIndex] * node.mtx;
	} else {
		tMtx[index] = node.mtx * tMtxRt;
	}

	for (NodeHandle child: node.children) {
		refreshSubtreeImpl(child,tMtx,tMtxRt);
	}
}
