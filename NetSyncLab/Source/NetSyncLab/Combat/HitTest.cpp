// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#include "HitTest.h"

#include "Rewind/RewindTypes.h"

/**
 * 纯几何判定，无副作用、可单测。
 * 判的是：目标（历史快照里的位置 + 胶囊半径）到「攻击起点沿 aim 的线段」的最短距离，
 * 是否不超过「攻击半径 + 胶囊半径」。实体从未移动，天然满足 PLAN §3.4「不动实体、无需 restore」。
 *
 * 这里**不调用物理场景查询**，而且不能：历史变换不在物理场景里（实体从未被挪到历史位置），
 * 对物理场景做 Sweep / Overlap 查到的是目标的**当前权威位置**，等于没回拨。
 * 服务器「主动、以历史变换为输入」这三条已经满足，攻击方由 AttackComponent 显式跳过
 *（对应 PLAN 说的 AddIgnoredActor(攻击方)）。
 *
 * 什么时候才需要物理查询：Phase 4 要判「掩体遮挡」时——掩体不回拨，可以对**当前**物理场景
 * 沿「眼位 → 历史目标点」打一条射线。那是新增功能，不是把本函数「升级」成 Sweep。
 */
bool UHitTest::DoHitTest(
	const FNetSnapshot& TargetSnapshot,
	const FVector& AttackOrigin,
	const FVector& AimDirection,
	float AttackRange,
	float AttackRadius)
{
	const FVector Aim = AimDirection.GetSafeNormal();
	if (Aim.IsNearlyZero())
	{
		return false;
	}

	const FVector TargetCenter = TargetSnapshot.Transform.GetLocation();
	const FVector SegmentEnd = AttackOrigin + Aim * FMath::Max(0.f, AttackRange);

	// 目标中心到攻击线段的最短距离，用 FVector 的静态工具；需包含数学头
	const FVector ClosestPoint = FMath::ClosestPointOnSegment(TargetCenter, AttackOrigin, SegmentEnd);
	const float Reach = FMath::Max(0.f, AttackRadius) + FMath::Max(0.f, TargetSnapshot.CapsuleRadius);

	return FVector::DistSquared(ClosestPoint, TargetCenter) <= FMath::Square(Reach);
}
