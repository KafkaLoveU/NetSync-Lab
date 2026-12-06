// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SnapshotBuffer.h"
#include "Combat/AttackDebugTypes.h"  // FAttackDebugSummary：给 HUD 读的判定摘要
#include "RewindSubsystem.generated.h"

class AActor;
class APlayerController;

/**
 * 服务器权威的 rewind 子系统。
 *
 * 只依赖 AActor / FTransform / 碰撞体尺寸 / 时间戳，不依赖 GAS、角色子类、游戏逻辑。
 *
 * 关键落地约束（PLAN v6.1 §2）：
 *  - 必须是 UTickableWorldSubsystem：普通 UWorldSubsystem 默认不 Tick，快照不会记录。
 *  - ShouldCreateSubsystem(UObject* Outer) const：UE 5.6 真签名；先调 Super 做 world type 校验，
 *    再叠加 NetMode != NM_Client，只在服务器创建。
 *  - GetStatId() 是 PURE_VIRTUAL，必须实现，否则链接失败。
 *  - Initialize / Deinitialize 必须转发 Super（否则 tick 不会正确启停）。
 *  - 时间轴：ServerTimeSeconds += (double)DeltaSeconds；++TickIndex 仅用于对齐/校验、不参与累加。
 *    UE 5.6 的 UWorld::GetTimeSeconds() / AGameStateBase::GetServerWorldTimeSeconds() 本来就返回 double，
 *    精度不是自建轴的理由；自建是为了「全链路只有一条轴、由谁累加一眼可见」，绝不混用两条轴。
 *
 * Demo 模式（v13 落地后**默认全关**，参数全部走 CVar，见 RewindSubsystem.cpp 文件头）：
 *  - rewind.DemoDrive=1：自动发现并登记 Pawn，并让靶子沿 Y 轴（垂直攻击线）往返，
 *    制造「历史在线上命中 / 当前离线未命中」。**默认 0**——它每帧 SetActorLocation 推
 *    「第一个发现的 Pawn」，那个人通常是 P0，等于抢玩家的控制权。
 *  - rewind.DemoFakeAttack=1：定时做一次回拨判定并把对照打进日志。**默认 0**，
 *    真实攻击（IA_Attack）接通后它只会往日志里灌噪点。
 *  - 延迟来源由 rewind.DemoRttMs 决定：默认 100 表示固定覆盖往返延迟（1:1 计入回退量）；
 *    设 -1 才走真实 ping × rewind.LatencyScale
 *  - rewind.DemoAttackerOffsetX（默认 -200）：远程玩家(P1)登录时自动站到 P0 侧向 200cm（方案 §4.5 的站位前置）。
 *
 * 注意：目标登记**不依赖**上面任何开关——角色在 BeginPlay 里自己登记（见 NetSyncLabCharacter.cpp）。
 *
 * 为什么这些参数不用 UPROPERTY(EditAnywhere)：UTickableWorldSubsystem 不在关卡里、
 * 没有细节面板入口，EditAnywhere 根本拿不到手；而且旧字段带 ClampMax=10，连面板都设不进更大值。
 */
UCLASS()
class NETSYNCLAB_API URewindSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	// ~begin UTickableWorldSubsystem / FTickableGameObject
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	// ~end

	/** 登记一个需要记录历史的服务器权威目标。客户端调用无效。 */
	void RegisterTarget(const AActor* Target);
	void UnregisterTarget(const AActor* Target);

	/** 返回服务器自建 double 时间轴当前值（秒）。 */
	double GetServerTimeSeconds() const { return ServerTimeSeconds; }
	int64 GetTickIndex() const { return TickIndex; }

	/**
	 * 回拨时刻（服务器算）：
	 *   clamp(ServerNow - LatencySeconds - InterpWindow, ServerNow - MaxRewind, ServerNow - MinRewind)
	 *   其中 LatencySeconds = ExactPing * LatencyScale，**目标是整段 RTT、不是 RTT/2**：
	 *   服务器手里是「收到命令的时刻」，比玩家按下晚了一个上行延迟，上行那段也得补。
	 *   RTT/2 只在能拿到命令生成时刻时才成立（Source 系靠 CUserCmd 的 tick 映射，本项目无客户端时间戳）——见 PLAN §5。
	 *
	 * 延迟来源有两路，由 rewind.DemoRttMs 决定：
	 *   >= 0：demo 覆盖，用它当往返延迟 1:1 计入，**完全不看 AttackerPingMs**；
	 *   <  0：真实链路，走 AttackerPingMs × rewind.LatencyScale（定稿 0.001；系数非法<=0 时打 Error 并返回 ServerNow，即回退量 0）。
	 *
	 * @param AttackerPingMs 攻击方 P1 的 ExactPing 读数（毫秒）。绝不传靶子 P0 的 0。
	 * @param LerpMilliseconds 客户端上报的插值窗口（毫秒），按分级钳到 [0, MaxInterpWindow]。
	 */
	double ComputeRewindTime(double AttackerPingMs, double LerpMilliseconds) const;

	/**
	 * 在指定目标的历史缓冲里按 RewindTime 插值取样。
	 * @return false = 没有历史（OutResult = NoHistory）；true = 取到样本，OutResult 指示正常 / 退化帧。
	 * 只有 OutResult == Ok 的样本才应该算进命中率，其余由调用方记「未判定 / 剔除」。
	 */
	bool SampleHistory(const AActor* Target, double RewindTime, FNetSnapshot& OutSample, ERewindSampleResult::Type& OutResult) const;

	/**
	 * 站位（服务器侧）：把远程攻击方的 Pawn 挪到「本地玩家 Pawn 当前位置 + X 轴偏移」，站位点记下来。
	 * 由 ANetSyncLabPlayerController::OnPossess 在服务器拿到远程玩家的 Pawn 时调用一次；偏移取 rewind.DemoAttackerOffsetX，
	 * 为 0 时不动。不做碰撞扫掠，放的位置卡进墙里会直接穿过去——本 demo 的出生点周围是空地。
	 * 放完之后 Tick 里隔 1 秒按**记下的站位点**补放两次（见 ApplyAttackerStation）：补放不重新取基准，
	 * 否则靶子被 DemoDrive 驱动后，攻击方会被拽着跟靶子跑。
	 */
	void PlaceAttackerAtStation(APlayerController* Attacker);

	/**
	 * 列出当前登记在册的目标（只暴露 key，不暴露 FSnapshotBuffer 内部结构）。
	 *
	 * 判定方（AttackComponent）要对「所有目标」做判定，但 SnapshotBuffers 是 private；
	 * 直接把 map 暴露出去会把裁剪/插值的不变量泄漏给调用方。只给 key 列表，取数仍走 SampleHistory，边界干净。
	 *
	 * 注意：DemoDiscoverAndRegister 用 TActorIterator 遍历**全部** Pawn 并逐个登记，
	 * 所以返回的列表里同时有攻击方和靶子——调用方必须自己跳过攻击方。
	 */
	void CollectAffectedTargets(TArray<const AActor*>& OutTargets) const;

private:
	/** 仅服务器实例做快照记录；客户端实例（若被创建）直接返回。 */
	bool IsRunningAuthority() const;

	void RecordSnapshots();

	// ~begin Demo 模式（Phase 0/2 可观测性，Phase 3 标定后可整体关掉）
	/** 自动发现 Pawn + 灌移动 + 定时回拨判定并打日志。 */
	void DemoDiscoverAndRegister();
	void DemoDriveTarget(float DeltaTime);
	void DoDemoAttack();
	// ~end

	/**
	 * 站位补挪的内部实现：把 StationAttacker 的 Pawn 放到 StationLocation。
	 * 出生流程末尾客户端会带回一小段初速度，把刚放好的 Pawn 带偏 30~50cm 才停住，所以停稳后要再放两次。
	 * 不改 StationReassertLeft / StationReassertTimer（由调用方管），否则补放会无限循环。
	 * bReassert=true 时打「站位补放」日志（首次放置由调用方打「站位」行，这里不重复打）。
	 */
	bool ApplyAttackerStation(bool bReassert);

	/**
	 * 标定用往返探针驱动（方案 §3.8 / §5 阶段一）：遍历所有 PC，向带探针的远程客户端发一次探测。
	 * 由 Tick 统一驱动——子系统本来就在服务器上 tick，不必给 PC 另开定时器。
	 */
	void DrivePingProbe();

	/** 每服务器 tick 累加的连续 double 轴（秒）。 */
	double ServerTimeSeconds = 0.0;
	/** 只做对齐/校验，绝不参与时间累加。 */
	int64 TickIndex = 0;

	/** 每个目标一条缓冲。TWeakObjectPtr 防止目标销毁后悬挂。 */
	TMap<TWeakObjectPtr<const AActor>, FSnapshotBuffer> SnapshotBuffers;

	// 下面这些是运行时状态（不是配置），配置项已全部改成 CVar（见 .cpp 文件头）。

	float DemoDiscoverTimer = 0.0f;
	float DemoAttackTimer = 0.0f;
	float DemoDriveDirection = 1.0f;
	float DemoDriveOffset = 0.0f;

	/** Demo：驱动与判定固定用同一个靶子，避免 TMap 遍历顺序不定导致抖动。 */
	TWeakObjectPtr<const AActor> DemoTarget;
	/** Demo：靶子初始位置，攻击线固定按它构造（沿 X，Y/Z 等于基准）。 */
	FVector DemoBaseLocation = FVector::ZeroVector;
	bool bDemoBaseCaptured = false;

	/** 探针发送节流计时（秒）。与 demo 开关无关，只受 rewind.PingProbe 控制。 */
	float PingProbeTimer = 0.0f;

	/** 站位补挪：记着刚放过谁的 Pawn、还剩几次。 */
	TWeakObjectPtr<APlayerController> StationAttacker;
	int32 StationReassertLeft = 0;
	float StationReassertTimer = 0.0f;
	/** 记下的站位点（第一次放时按 P0 当时位置算出来），补放一律用它。bStationValid=false 表示还没放过。 */
	FVector StationLocation = FVector::ZeroVector;
	bool bStationValid = false;

	// ——— 攻击判定调试摘要（HUD 数据源，不参与任何判定） ———
public:
	/**
	 * 服务器：最近一次攻击判定的摘要。
	 *
	 * 为什么要在 Subsystem 里存一份、而不是只留在 AttackComponent 上：
	 * P1 攻击时，写的是 **P1 那个角色** 的 AttackComponent；P0 窗口的 HUD 读不到别人的组件。
	 * 存成全局单例后，P0 窗口（服务器视角）也能显示「刚才 P1 那一发判了什么」。
	 */
	FAttackDebugSummary LastAttackSummary;

	void SetLastAttackSummary(const FAttackDebugSummary& InSummary) { LastAttackSummary = InSummary; }
	const FAttackDebugSummary& GetLastAttackSummary() const { return LastAttackSummary; }
};
