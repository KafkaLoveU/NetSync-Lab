// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"

/**
 * 命中延迟补偿（rewind）的常量与数据结构。
 * 数值真源 = D:\UE\NetSync-Lab\PLAN.md §3.3.1；改数值只改那里，这里同步。
 * 本文件与桌面学习路线图 docx 不带任何数值。
 */

/** 全部时间量统一为 double 秒；角度为「度」。 */
namespace RewindConstants
{
	// ⚠ 没有任何代码引用这个常量，只留作参考。本工程的快照按「服务器帧」记录，不是固定 30Hz：
	// Listen Server PIE 实测约 50 帧/秒、单帧 17~20ms、间隔不固定（出处见 PLAN §3.3.1）。
	constexpr double TickInterval        = 1.0 / 30.0;  // 引擎 BaseEngine.ini 默认 NetServerMaxTickRate=30；本项目不跑固定 tick
	constexpr double InterpWindowDemo    = 0.100;       // demo 客户端实际插值窗口
	constexpr double WarnInterpWindow    = 0.150;       // 超过只记 verbose
	constexpr double MaxInterpWindow     = 0.200;       // 客户端上报 lerp_msec 的唯一上界
	constexpr double MaxRewind           = 1.000;       // 快照缓冲长度
	constexpr double MinRewind           = 0.000;       // 防回拨到未来
	constexpr double MaxAimDeviationDeg  = 90.0;        // aim 与服务器眼位朝向夹角上限；防瞬移甩狙，不防正常转身
	                                                     // 实现：AttackComponent.cpp 的 ServerAttack_Implementation()，
	                                                     // 用 GetActorEyesViewPoint() 的朝向做基准，Dot→acos 求夹角（2026-12-06 已接通）

	// —— 延迟补偿系数 ——
	// 口径：LatencySeconds = ExactPing(ms) × LatencyScale，目标恒为「LatencySeconds = 真实 RTT(秒)」。
	//
	// 命名：旧名 PingScale，原语义是「单程 = RTT/2」；PLAN v6.1 §3.3.1 已更名 LatencyScaleUncalibrated，
	//       语义改为「整段 RTT」，候选由 §5 两阶段标定决定。
	//       同一个名字底下换语义，读代码的人必然误判，所以必须改名。
	//
	// 定稿值 0.001：ping 当往返 + 基准 S_recv → 回退 RTT + I。判定依据见方案 §1.4 二维表与 PLAN §3.4②：
	//   ① 阶段一往返探针（2026-11-29）判 ExactPing 就是 RTT（探针中位数 234.5ms vs ExactPing 234.0ms，差 0.5ms）→ 取上排；
	//   ② 上排 S_recv 列的值是 0.001（0.0005 是 T_c 基准的对照臂）。基准只能落 S_recv：
	//      服务器在收到命令时刻 S_recv 才算，且禁止客户端上报按键时刻（防作弊），拿不到 T_c，
	//      必须把上行 D_up 也补掉 → 回退整段 RTT，不是 RTT/2。
	//   ③ 阶段二三轮命中率扫描因真人瞄准散布（靶子 600cm/s、100ms 误差=60cm，水平侧向容差仅 37cm）
	//      判别力不足，未能证伪本结论；经用户 2026-12-05 拍板按架构推导定稿，非实测强判据。
	//
	// CVar 的默认值直接取本常量（保持单一真源），不要在第 37 行附近写第二个数。
	constexpr double LatencyScaleUncalibrated = 0.001;

	static_assert(WarnInterpWindow > InterpWindowDemo && MaxInterpWindow > WarnInterpWindow,
		"插值窗口阈值顺序被破坏：告警分级会静默失效");
}

/**
 * 历史取样结果。调用方必须按它分开记账：只有 Ok 是「回拨后判命中 / 判 miss」，
 * 其余三种都不是 miss，不能混进命中率。
 */
namespace ERewindSampleResult
{
	enum Type : uint8
	{
		/** 正常：在相邻两帧之间插值得到。只有这种样本算进命中率。 */
		Ok = 0,
		/** 没有历史可判：缓冲为空（目标未登记，或一帧都还没记）。本发对该目标「未判定」。 */
		NoHistory = 1,
		/** rewind_time 不晚于最老一帧：取了最旧帧、没有插值（缓冲没攒够，或回拨超过 MaxRewind）。 */
		TooEarly = 2,
		/** rewind_time 不早于最新一帧：取了最新帧（回退量约等于 0）。 */
		TooLate = 3,
	};
}

/**
 * 单个目标在某一服务器帧的快照。
 * 不移动实体：判定时用本结构里的 Transform + 碰撞体尺寸直接构造 query。
 */
struct FNetSnapshot
{
	int64 Tick = 0;
	FTransform Transform = FTransform::Identity;
	float CapsuleRadius = 0.f;
	float CapsuleHalfHeight = 0.f;
	bool bCrouched = false;
	double Timestamp = 0.0;  // 服务器自建 double 轴（秒），与 URewindSubsystem::ServerTimeSeconds 同域
};
