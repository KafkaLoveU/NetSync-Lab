// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"
#include "RewindTypes.h"

/**
 * 单个可命中目标的快照环形缓冲。
 * 纯 C++ 值类型（非 UObject）：由 URewindSubsystem 持有，不进反射。
 *
 * 记录：每服务器 tick 定步长写一份。
 * 查询：按 double 的 rewind_time 在相邻两帧之间插值，不对齐 tick。
 *       取样结果用 ERewindSampleResult 分级：Ok = 正常插值；NoHistory = 缓冲为空；
 *       TooEarly = rewind_time 不晚于最旧一帧（取最旧帧、不插值）；TooLate = 不早于最新一帧（取最新帧）。
 */
class FSnapshotBuffer
{
public:
	/** 写一条快照。裁剪掉早于 ServerNow - MaxRewind 的旧帧。 */
	void Record(const FNetSnapshot& Snapshot, double ServerNow)
	{
		Snapshots.Add(Snapshot);

		const double Cutoff = ServerNow - RewindConstants::MaxRewind;
		int32 DropCount = 0;
		while (DropCount < Snapshots.Num() && Snapshots[DropCount].Timestamp < Cutoff)
		{
			++DropCount;
		}
		if (DropCount > 0)
		{
			Snapshots.RemoveAt(0, DropCount, EAllowShrinking::No);
		}
	}

	/**
	 * 按 RewindTime 插值取样。
	 * @return false = 缓冲为空（OutResult = NoHistory），调用方记「未判定」；
	 *         true  = 取到样本，OutResult 指示是正常插值（Ok）还是退化帧（TooEarly / TooLate）。
	 */
	bool Sample(double RewindTime, FNetSnapshot& OutSample, ERewindSampleResult::Type& OutResult) const
	{
		OutResult = ERewindSampleResult::NoHistory;
		if (Snapshots.Num() == 0)
		{
			return false;
		}

		if (Snapshots.Num() == 1 || RewindTime <= Snapshots[0].Timestamp)
		{
			OutSample = Snapshots[0];
			OutResult = ERewindSampleResult::TooEarly; // 只有一帧时分不清早晚，按「缓冲没攒够」归 TooEarly
			return true;
		}

		const FNetSnapshot& Newest = Snapshots.Last();
		if (RewindTime >= Newest.Timestamp)
		{
			// 请求时刻晚于最新快照：取最新一帧（外推禁用，PLAN §3.4）。
			OutSample = Newest;
			OutResult = ERewindSampleResult::TooLate;
			return true;
		}

		for (int32 Index = 1; Index < Snapshots.Num(); ++Index)
		{
			const FNetSnapshot& Newer = Snapshots[Index];
			if (RewindTime <= Newer.Timestamp)
			{
				const FNetSnapshot& Older = Snapshots[Index - 1];
				const double Span = Newer.Timestamp - Older.Timestamp;
				const double Alpha = Span > KINDA_SMALL_NUMBER ? (RewindTime - Older.Timestamp) / Span : 0.0;
				OutSample = Lerp(Older, Newer, Alpha, static_cast<int64>(Older.Tick));
				OutResult = ERewindSampleResult::Ok;
				return true;
			}
		}

		// 理论不可达：进 for 的前提是 t < Newest.Timestamp，而循环末次的 Newer 就是 Newest，必然命中。
		// 真走到就报失败（让调用方打日志暴露逻辑漏洞），不静默伪装成退化帧。
		return false;
	}

	void Reset()
	{
		Snapshots.Reset();
	}

	int32 Num() const { return Snapshots.Num(); }
	double OldestTimestamp() const { return Snapshots.Num() > 0 ? Snapshots[0].Timestamp : 0.0; }
	double NewestTimestamp() const { return Snapshots.Num() > 0 ? Snapshots.Last().Timestamp : 0.0; }

private:
	static FNetSnapshot Lerp(const FNetSnapshot& A, const FNetSnapshot& B, double Alpha, int64 Tick)
	{
		FNetSnapshot Out;
		Out.Tick = Tick;  // 取相邻两帧的旧帧 tick，仅用于对齐/校验，不参与时间累加
		Out.Timestamp = A.Timestamp + (B.Timestamp - A.Timestamp) * Alpha;

		const FQuat AQ = A.Transform.GetRotation();
		const FQuat BQ = B.Transform.GetRotation();
		Out.Transform = FTransform(
			FQuat::Slerp(AQ, BQ, static_cast<float>(Alpha)),
			FMath::Lerp(A.Transform.GetLocation(), B.Transform.GetLocation(), static_cast<float>(Alpha)),
			FMath::Lerp(A.Transform.GetScale3D(), B.Transform.GetScale3D(), static_cast<float>(Alpha)));

		Out.CapsuleRadius = FMath::Lerp(A.CapsuleRadius, B.CapsuleRadius, static_cast<float>(Alpha));
		Out.CapsuleHalfHeight = FMath::Lerp(A.CapsuleHalfHeight, B.CapsuleHalfHeight, static_cast<float>(Alpha));
		Out.bCrouched = Alpha < 0.5 ? A.bCrouched : B.bCrouched;
		return Out;
	}

	TArray<FNetSnapshot> Snapshots;
};
