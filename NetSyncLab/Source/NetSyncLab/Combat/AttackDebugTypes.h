// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"
#include "AttackDebugTypes.generated.h"

/**
 * 一次攻击判定的调试摘要（**纯调试用途，不参与任何判定逻辑**）。
 *
 * 为什么需要它：判定在服务器做（hit / histLoc / curLoc / back 全在服务器），
 * 而 HUD 画在客户端。客户端本地没有这些值，必须由服务器结算后回传一份。
 *
 * 与 AttackComponent.h 里 FPendingAttack 的区别：
 *   FPendingAttack 是客户端私有的重发队列，**刻意不做 USTRUCT**（不复制、不进反射）；
 *   本结构要跨 Client RPC 传，**必须是 USTRUCT**。
 *
 * 字段口径与日志一一对应（见 ServerResolveAttack 的 `Seq=%d target=%s ... histLoc=%s curLoc=%s deltaY=%.2f` 行），
 * 对着日志能核，不要在这里另造语义。
 */
USTRUCT(BlueprintType)
struct FAttackDebugSummary
{
	GENERATED_BODY()

	/** 这次攻击的序号（由攻击方客户端自己数）。 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	int32 Seq = 0;

	/** 本发是否有命中：有效判定的目标里至少一个 bHit。 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	bool bHit = false;

	/** 本发命中数 / 有效判定数 / 剔除数（与日志「判定完成」行同口径）。 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	int32 HitCount = 0;

	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	int32 JudgedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	int32 ExcludedCount = 0;

	/**
	 * 攻击方的 ping（毫秒）。语义 = PlayerState::GetPingInMilliseconds，**整段 RTT**，
	 * 是 4 桶约 1 秒的滑动平均，不是瞬时值。
	 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	float PingMs = 0.f;

	/** 服务器回拨了多少毫秒：ServerNow − rewind_time。等于「判定回看了多久以前的世界」。 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	float BackMs = 0.f;

	/** aim 与服务器眼位朝向的夹角（度）。P0 本地权威路径不经过校验，记 0。 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	float AimDeviationDeg = 0.f;

	/** 判定用的历史位置（从快照按 rewind_time 插值出来的那个点）。 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	FVector HistLoc = FVector::ZeroVector;

	/** 目标此刻的权威位置（玩家眼睛看到的位置）。 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	FVector CurLoc = FVector::ZeroVector;

	/**
	 * 两者沿 Y 的差（cm）。demo 靶子沿世界 Y 往返，这个标量最能说明「已离开却判中」：
	 * 实测最大值 378.9cm，而命中容差只有 74cm（攻击半径 40 + 胶囊 34）。
	 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	float DeltaYCm = 0.f;

	/** 服务器结算时的世界时间（秒），HUD 用它判断这条摘要有多新。 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	float ServerTime = 0.f;

	/** 是否真的填过数据。RPC 反序列化出来是默认构造，HUD 靠它判断「还没打过」。 */
	UPROPERTY(BlueprintReadOnly, Category="NetSync|Debug")
	bool bValid = false;

	/** 一行摘要，调试日志用。 */
	FString ToOneLine() const
	{
		return FString::Printf(
			TEXT("Seq=%d hit=%d judged=%d/%d ping=%.1fms back=%.1fms aimDev=%.1f° dY=%.1fcm"),
			Seq, bHit ? 1 : 0, HitCount, JudgedCount, PingMs, BackMs, AimDeviationDeg, DeltaYCm);
	}
};
