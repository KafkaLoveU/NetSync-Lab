// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h" // FVector_NetQuantizeNormal：UFUNCTION 参数需要完整类型定义
#include "AttackDebugTypes.h"        // FAttackDebugSummary：Client RPC 参数需要完整类型定义
#include "AttackComponent.generated.h"

class URewindSubsystem;

/**
 * 攻击指令组件：客户端发起 → 服务器权威回拨判定。
 *
 * 关键约束（PLAN §3.8 / §4）：
 *  - 组件自身必须 SetIsReplicated(true)，否则 Server RPC 静默丢弃（UE 新手第一坑）。
 *  - 攻击是离散事件，不能照搬 Gambetta 的固定 N 条冗余；用未 ack 全保留重发 + Seq 去重。
 *  - 客户端不报绝对时间戳、不报命中结果；lerp_msec 分级钳制，aim 有界校验；origin 服务器眼位构造。
 *
 * RPC 与 ack 通路已通；判定体已接通（真实 ping + CollectAffectedTargets/SampleHistory/DoHitTest，
 * 见方案 §3.4 / §3.5）。伤害施加仍留 TODO(Phase 4)——本项目还没有伤害系统，Phase 3 先看日志的 hit=0/1。
 */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class NETSYNCLAB_API UAttackComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UAttackComponent();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/**
	 * 客户端入口：发起一次攻击。服务器本地调用则直接走权威判定，不发 RPC。
	 * @param InAim 客户端瞄准方向（服务器会做有界校验）
	 */
	UFUNCTION(BlueprintCallable, Category="Rewind|Attack")
	void StartAttack(const FVector& InAim);

	/**
	 * 服务器权威判定入口：算 rewind_time → 历史取样 → 命中查询 → 施加结果 → 回 ack。
	 * @param AimDeviationDeg aim 与服务器眼位朝向的夹角（度），由 ServerAttack_Implementation 校验时算出，
	 *                        只用来填调试摘要；P0 本地权威路径不经过校验，传 0。
	 */
	void ServerResolveAttack(int32 Seq, float LerpMilliseconds, const FVector& ValidatedAim, float AimDeviationDeg = 0.f);

	/** 收到服务器 ack 后清理未确认队列。 */
	void HandleAck(int32 AckedSeq);

	/**
	 * 最近一次判定的调试摘要。
	 *  - 客户端（攻击方）：由 ClientReportAttackResult 写入；
	 *  - 服务器：由 ServerResolveAttack 直接写入（P0 自己开火时 HUD 也能读）。
	 * bValid == false 表示还没打过任何一发。
	 */
	const FAttackDebugSummary& GetLastDebugSummary() const { return LastDebugSummary; }

private:
	/** 客户端：发起攻击（Server, Unreliable，带 _Validate）。Seq 单调增。 */
	UFUNCTION(Server, Unreliable, WithValidation)
	void ServerAttack(int32 Seq, float LerpMilliseconds, FVector_NetQuantizeNormal Aim);
	void ServerAttack_Implementation(int32 Seq, float LerpMilliseconds, FVector_NetQuantizeNormal Aim);
	bool ServerAttack_Validate(int32 Seq, float LerpMilliseconds, FVector_NetQuantizeNormal Aim);

	/** 服务器 → 拥有者客户端：确认已处理到 Seq（可靠小包）。 */
	UFUNCTION(Client, Reliable)
	void ClientAckAttack(int32 AckedSeq);
	void ClientAckAttack_Implementation(int32 AckedSeq);

	/**
	 * 服务器 → 拥有者客户端：本次判定的调试摘要（HUD 用）。
	 *
	 * 为什么不塞进 ClientAckAttack：ack 在重发路径上会被反复调用（同一 Seq 可能回多次），
	 * 而判定摘要只想在真正结算后发一次；混在一起会让 HUD 上的数字随重发抖动。
	 *
	 * 为什么是 Reliable 而不是 Unreliable：攻击是低频离散事件（几发/秒），
	 * 可靠通道的 head-of-line 代价可忽略；反过来丢一条摘要会让 HUD 停在上一发的数字上，
	 * 演示时看起来像「打了没反应」。Client RPC 不能带 WithValidation（服务器不校验自己发出的包）。
	 */
	UFUNCTION(Client, Reliable)
	void ClientReportAttackResult(const FAttackDebugSummary& Summary);
	void ClientReportAttackResult_Implementation(const FAttackDebugSummary& Summary);

	/**
	 * 服务器：Seq 去重 + 窗口维护（PLAN §3.8「在途 Seq 的窗口」方案的落地）。
	 *
	 * 不用「单调值 + 一到就丢」：那是 PLAN §3.8 明令禁止的组合——net.PktOrder=1 下
	 * Seq=3 晚于 Seq=5 到达时，3 会被当成「已处理的重发」误丢，而它从未被处理过。
	 * 这里只丢两类：已处理过的（ProcessedSeqs 里有）和已过期的（早于 SeqWindowBase）。
	 * 乱序到达的新 Seq 照常处理。
	 *
	 * @return true = 这条指令应该处理；false = 重复 / 过期，已丢弃并打日志。
	 */
	bool ReserveSeqForProcessing(int32 Seq);

	/** 服务器：在途窗口里已处理的 Seq。窗口 = [SeqWindowBase, SeqWindowBase + MaxSeqWindow)。 */
	UPROPERTY(Transient)
	TSet<int32> ProcessedSeqs;

	/** 服务器：窗口基线。≤ SeqWindowBase-1 的 Seq 都已处理或已作废；它减 1 就是回给客户端的 ack。 */
	UPROPERTY(Transient)
	int32 SeqWindowBase = 1;

	/** 窗口长度：前面压着这么多条未到，就视为丢失，窗口前移（PLAN §3.8 的「设上限与超时丢弃」）。 */
	static constexpr int32 MaxSeqWindow = 96;

	/** 客户端：已确认的最大 Seq。 */
	UPROPERTY(Transient)
	int32 LastAckedSeq = 0;

	/** 客户端：一条未确认的攻击指令。重发要复用按下时的原始参数，不能只存 Seq。 */
	struct FPendingAttack
	{
		int32 Seq = 0;
		float LerpMilliseconds = 0.f;
		FVector_NetQuantizeNormal Aim;
		int32 ResendCount = 0;   // 已重发次数，用于超时丢弃
	};

	/** 客户端：未确认的攻击指令（未 ack 全保留重发，带上限与超时）。 */
	TArray<FPendingAttack> PendingSeqs;

	/** 重发间隔与最大重发次数：超时丢弃，防队列无限膨胀。 */
	static constexpr float ResendIntervalSeconds = 0.25f;
	static constexpr int32 MaxResendCount = 12;   // 12 × 0.25s = 3s 超时


	/** 客户端：下一次攻击使用的 Seq。 */
	UPROPERTY(Transient)
	int32 NextSeq = 1;

	/** 最近一次判定摘要（HUD 数据源，不参与判定）。 */
	UPROPERTY(Transient)
	FAttackDebugSummary LastDebugSummary;

	/** 空闲时重发未确认指令的计时器。 */
	FTimerHandle ResendTimerHandle;

	void ResendPending();
};
