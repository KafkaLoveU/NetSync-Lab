// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "HitTest.generated.h"

struct FNetSnapshot;

/**
 * 服务器主动命中判定。纯几何：目标中心到「攻击线段」的距离 ≤ 攻击半径 + 胶囊半径。
 *
 * 关键约束（PLAN §3.4）：
 *  - 不是被动监听 OnComponentBeginOverlap —— 那是本地组件事件、无权威、没法回拨。
 *  - 输入是历史快照的 FTransform + 碰撞体尺寸，不查物理场景——历史变换不在物理场景里，
 *    查物理场景查到的是当前权威位置。实体从未移动、无需 restore、不触发 UpdateOverlaps、不污染 CMC。
 *  - 攻击方由 AttackComponent 显式跳过（对应 PLAN 说的 AddIgnoredActor(攻击方)）。
 *  - 命中几何只是测试形状；换 hitscan 射线不改回拨范式。
 *
 * 这已经是 PLAN §3.4 要的「服务器主动、以历史变换为输入、不动实体」，不需要再「升级」成物理 Sweep。
 * 物理查询只在 Phase 4 判「掩体遮挡」时才用（掩体不回拨，对当前场景打射线）。
 */
UCLASS()
class NETSYNCLAB_API UHitTest : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * 判定攻击是否在历史时刻命中目标。
	 * @param TargetSnapshot 目标在 rewind_time 的历史快照（Transform + 胶囊尺寸）
	 * @param AttackOrigin   攻击方武器/眼位起点（服务器构造，不采信客户端上报的 origin）
	 * @param AimDirection   客户端 aim（已过长度 / 有限性校验；§3.4③ 的夹角校验尚未实现）
	 * @param AttackRange    攻击窗口的扫掠距离（cm）
	 * @param AttackRadius   攻击形状半径（cm）
	 * @return true = 命中
	 */
	static bool DoHitTest(
		const FNetSnapshot& TargetSnapshot,
		const FVector& AttackOrigin,
		const FVector& AimDirection,
		float AttackRange,
		float AttackRadius);
};
