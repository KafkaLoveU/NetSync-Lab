// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#include "AttackComponent.h"

#include "Net/UnrealNetwork.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Rewind/RewindSubsystem.h"
#include "HitTest.h"
#include "Rewind/RewindTypes.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogAttackComponent, Log, All);

// —— 攻击形状（方案 §3.5）——
// 与项目「常量不散落在函数体」的一致性；更实际的理由是标定期必须临时放大范围（§4.2b：
// 靶子振幅 ±600 时最远 632cm，超出默认 300），为改一个数重编译一次不值得。
static TAutoConsoleVariable<float> CVarAttackRange(TEXT("combat.AttackRange"), 300.0f,
	TEXT("攻击扫掠距离(cm)。标定期需放大到 700：靶子振幅 ±600 时最远距离可达 632cm。"), ECVF_Cheat);
static TAutoConsoleVariable<float> CVarAttackRadius(TEXT("combat.AttackRadius"), 40.0f,
	TEXT("攻击形状半径(cm)。与靶子胶囊半径 34 相加构成 74cm 容差。"), ECVF_Cheat);

namespace
{
	/** 日志用：取样结果的短名。grep 统计命中率时用 sample=ok 筛。 */
	const TCHAR* ToSampleText(ERewindSampleResult::Type Result)
	{
		switch (Result)
		{
		case ERewindSampleResult::Ok:        return TEXT("ok");
		case ERewindSampleResult::TooEarly: return TEXT("too_early");
		case ERewindSampleResult::TooLate:  return TEXT("too_late");
		default:                            return TEXT("none");
		}
	}
}

UAttackComponent::UAttackComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	// 光 Actor 复制不够：组件自身不复制，Server RPC 会被静默丢弃。
	SetIsReplicated(true);
}

void UAttackComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	// Seq 队列不复制：ack 走 Client RPC，避免把整条队列同步给所有人。
}

void UAttackComponent::StartAttack(const FVector& InAim)
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	if (Owner->HasAuthority())
	{
		// 本地权威玩家（Listen Server 的 P0）看到的就是实时世界，view 延迟为 0 → 回退量应为 0。
		// 这里 LerpMilliseconds=0 是刻意的（不是"只剩 I"）：I 也没了才对。
		// 验收判据 V3 就盯这一条：P0 开火必须回退 0；若算出 ≈0.1s，说明有人给 LerpSeconds 塞了默认值。
		// 不发 RPC，所以也不走去重窗口——窗口只管网络上传来的指令。
		ServerResolveAttack(NextSeq++, 0.f, InAim);
		return;
	}

	// 攻击是离散事件：挂未确认队列，靠 ack 清理；Server RPC 走不可靠。
	const int32 Seq = NextSeq++;
	const float LerpMilliseconds = RewindConstants::InterpWindowDemo * 1000.0;

	FPendingAttack Pending;
	Pending.Seq = Seq;
	Pending.LerpMilliseconds = LerpMilliseconds;
	Pending.Aim = FVector_NetQuantizeNormal(InAim);
	Pending.ResendCount = 0;
	PendingSeqs.Add(Pending);

	ServerAttack(Seq, LerpMilliseconds, Pending.Aim);

	// 第一次有未确认指令时才启动定时器；队列空了由 ResendPending 自己关掉。
	// 不在构造函数里常开：没攻击时没必要每 0.25s 跑一次空循环。
	UWorld* World = GetWorld();
	if (World && !ResendTimerHandle.IsValid())
	{
		World->GetTimerManager().SetTimer(
			ResendTimerHandle, this, &UAttackComponent::ResendPending,
			ResendIntervalSeconds, true);
	}
}

bool UAttackComponent::ServerAttack_Validate(int32 Seq, float LerpMilliseconds, FVector_NetQuantizeNormal Aim)
{
	// 值域级校验：数值有限、Seq 为正、aim 长度在合理区间。
	// 不用 IsNormalized()：FVector_NetQuantizeNormal 量化后长度有偏差，会把合法 aim 误杀。
	const float AimLenSq = Aim.SizeSquared();
	return FMath::IsFinite(LerpMilliseconds)
		&& Seq > 0
		&& FMath::IsFinite(AimLenSq)
		&& AimLenSq > 0.5f && AimLenSq < 2.0f
		&& LerpMilliseconds >= 0.0;
}

bool UAttackComponent::ReserveSeqForProcessing(int32 Seq)
{
	// 已处理 / 已过期：早于窗口基线的一律不再受理。
	if (Seq < SeqWindowBase)
	{
		UE_LOG(LogAttackComponent, Log, TEXT("Seq=%d 已处理或已过期（窗口基线=%d），丢弃"), Seq, SeqWindowBase);
		return false;
	}

	// 已处理：ack 丢失后的重发会带着同一个 Seq 再来一次，这里就是幂等边界。
	if (ProcessedSeqs.Contains(Seq))
	{
		UE_LOG(LogAttackComponent, Log, TEXT("Seq=%d 重复到达（已处理），丢弃"), Seq);
		return false;
	}

	// 窗口外的超前指令：前面压着 ≥ MaxSeqWindow 条一直没到，按「超时丢弃」处理——
	// 窗口前移，没到的那段作废（它们不会再等），然后正常处理本条。
	const int32 Distance = Seq - SeqWindowBase;
	if (Distance >= MaxSeqWindow)
	{
		const int32 NewBase = Seq - MaxSeqWindow + 1;
		UE_LOG(LogAttackComponent, Warning,
			TEXT("Seq=%d 之前有 %d 条指令未到（Seq %d~%d）：窗口前移，这些序号作废"),
			Seq, NewBase - SeqWindowBase, SeqWindowBase, NewBase - 1);
		for (int32 Stale = SeqWindowBase; Stale < NewBase; ++Stale)
		{
			ProcessedSeqs.Remove(Stale);
		}
		SeqWindowBase = NewBase;
	}

	return true;
}

void UAttackComponent::ServerAttack_Implementation(int32 Seq, float LerpMilliseconds, FVector_NetQuantizeNormal Aim)
{
	if (!ReserveSeqForProcessing(Seq))
	{
		return;
	}

	// aim 有界校验（PLAN §3.4③）：客户端报的瞄准方向和服务器眼位朝向夹角超过
	// MaxAimDeviationDeg(90°) 就丢弃并记可疑。挡的是「瞬移式甩狙」——报一个打背后的方向，
	// 不是正常转身：300~400°/s 下 100ms 才转 30~40°，90° 有充足余量。
	const FVector ValidatedAim = Aim.GetSafeNormal();

	// 参考朝向取服务器自己的眼位（和下面 ServerResolveAttack 构造 origin 同源，
	// 避免校验基准与判定基准不一致）。
	FVector RefEyeLoc = FVector::ZeroVector;
	FRotator RefEyeRot = FRotator::ZeroRotator;
	if (const AActor* OwnerActor = GetOwner())
	{
		OwnerActor->GetActorEyesViewPoint(RefEyeLoc, RefEyeRot);
	}
	const FVector RefForward = RefEyeRot.Vector();

	// Dot 值域 [-1,1]，用 clamp 兜住浮点误差，否则反余弦会得到 NaN。
	const double CosAngle = FMath::Clamp(static_cast<double>(FVector::DotProduct(ValidatedAim, RefForward)), -1.0, 1.0);
	const double DeviationDeg = FMath::RadiansToDegrees(FMath::Acos(CosAngle));

	if (DeviationDeg > RewindConstants::MaxAimDeviationDeg)
	{
		UE_LOG(LogAttackComponent, Warning,
			TEXT("Seq=%d aim 夹角 %.1f° 超过上限 %.0f°（aim=%s ref=%s）→ 丢弃并记可疑"),
			Seq, DeviationDeg, RewindConstants::MaxAimDeviationDeg,
			*ValidatedAim.ToCompactString(), *RefForward.ToCompactString());
		// 不结算、不回 ack 之外的任何动作；下面照常推进窗口并 ack，
		// 否则客户端会以为这条没送到、一直重发。
	}
	else
	{
		ServerResolveAttack(Seq, LerpMilliseconds, ValidatedAim, static_cast<float>(DeviationDeg));
	}

	ProcessedSeqs.Add(Seq);

	// 推进窗口基线：基线所在的那条处理完就前进一格，直到撞到「还没到」的序号为止。
	// 所以 ack = 基线 - 1 永远是「连续已处理」的最大 Seq，中间的空洞不会被误 ack
	//（误 ack 会让客户端把还没送达的指令从待确认表里删掉）。
	while (ProcessedSeqs.Contains(SeqWindowBase))
	{
		ProcessedSeqs.Remove(SeqWindowBase);
		++SeqWindowBase;
	}
	ClientAckAttack(SeqWindowBase - 1);
}

void UAttackComponent::ServerResolveAttack(int32 Seq, float LerpMilliseconds, const FVector& ValidatedAim, float AimDeviationDeg)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	URewindSubsystem* Rewind = World->GetSubsystem<URewindSubsystem>();
	if (!Rewind)
	{
		UE_LOG(LogAttackComponent, Warning, TEXT("ServerResolveAttack: URewindSubsystem 不存在（客户端世界或配置异常）"));
		return;
	}

	// ——— 取「攻击方自己」的 ping ———
	// 绝不能取靶子的：靶子固定是 P0（主机本地玩家），它的 ping 恒为 0，
	// 会让回退量只剩 InterpWindow，症状与「延迟补偿没生效」一模一样（PLAN §9 四种同症状故障之二）。
	double AttackerPingMs = 0.0;
	const APawn* PingOwner = Cast<APawn>(GetOwner());
	if (PingOwner)
	{
		if (const APlayerState* PS = PingOwner->GetPlayerState())
		{
			// GetPingInMilliseconds() 直接返回 ExactPing，单位毫秒；语义 = 整段 RTT（非单程）。
			// 依据（UE 5.6 源码，非预设）：NetConnection.cpp 的 RTT = CurrentTime - OutLagTime
			//  （发包到收 ack 的完整往返）→ NewLag → PlayerController::UpdatePing(NewLag)
			//  → PlayerState::UpdatePing 的 InPingInMs = InPing*1000 → ExactPing = 4 桶 Sum/Count（毫秒）。
			//  旁边 NetPing 也记 EPingType::RoundTrip。官方 API 文档只写「毫秒」不写语义，
			//  故以源码为准；本机探针实测 234.5ms vs 234.0ms 复核一致（见 PLAN §3.4 / §5）。
			// 注意它是 4 桶约 1 秒的滑动平均，不是瞬时 RTT：标定时必须 PktLagVariance=0。
			// 注意 net.PingExcludeFrameTime 若为 1，还会再扣掉服务器帧时间（默认 0，别动）。
			AttackerPingMs = static_cast<double>(PS->GetPingInMilliseconds());
		}
		else
		{
			UE_LOG(LogAttackComponent, Warning,
				TEXT("Seq=%d owner=%s 没有 PlayerState（未 Possess 或已销毁）→ ping 按 0 处理，回退量会偏小"),
				Seq, *GetNameSafe(GetOwner()));
		}
	}

	// 攻击方是不是主机本地玩家：它没有网络连接。这条决定「回退量 0」算正常还是算故障。
	const AActor* MyOwner = GetOwner();
	const bool bLocalPlayer = MyOwner && !MyOwner->GetNetConnection();

	if (AttackerPingMs <= 0.0)
	{
		// 两种情况都会到这里，别混：
		//   P0 开火 → 本地权威，回退量本来就该是 0（判据 V3，正常）；
		//   P1 开火 → 一定是故障（取错对象 / 还没攒到 ping 采样），查 §9 第二条。
		UE_LOG(LogAttackComponent, Log,
			TEXT("Seq=%d owner=%s ping=0：本地权威则正常（回退应为 0），若是 P1 的攻击则说明取错了 ping 来源"),
			Seq, *GetNameSafe(GetOwner()));
	}

	const double RewindTime = Rewind->ComputeRewindTime(AttackerPingMs, static_cast<double>(LerpMilliseconds));
	const double BackMs = (Rewind->GetServerTimeSeconds() - RewindTime) * 1000.0;

	UE_LOG(LogAttackComponent, Log,
		TEXT("Seq=%d owner=%s local=%d ping=%.1fms lerp=%.1fms rewind=%.6f serverNow=%.6f back=%.1fms aim=%s"),
		Seq, *GetNameSafe(GetOwner()), bLocalPlayer ? 1 : 0, AttackerPingMs, LerpMilliseconds,
		RewindTime, Rewind->GetServerTimeSeconds(), BackMs, *ValidatedAim.ToString());

	// ——— 判定体 ———
	// origin 用 GetActorEyesViewPoint()：与 P1 客户端算 EyePos 同源（都是角色眼位），
	// 自动攻击不用相机，视差为 0，不需要改 TargetArmLength。
	// 用 AActor 而不是 APawn 取眼位：APawn 只是重写，基类接口对非 Pawn owner 同样成立。
	FVector EyeLoc = FVector::ZeroVector;
	FRotator EyeRot = FRotator::ZeroRotator;
	if (const AActor* OwnerActor = GetOwner())
	{
		OwnerActor->GetActorEyesViewPoint(EyeLoc, EyeRot);
	}

	// CVar 没有 ClampMin，自己兜住负值（负半径会让扫掠形状反向，结果不可解释）。
	const float RangeCm = FMath::Max(0.0f, CVarAttackRange.GetValueOnGameThread());
	const float RadiusCm = FMath::Max(0.0f, CVarAttackRadius.GetValueOnGameThread());

	TArray<const AActor*> Targets;
	Rewind->CollectAffectedTargets(Targets);

	// 记账口径：「有效判定」= 取到了正常插值样本，只有这部分算进命中率；
	// 「剔除」= 没判成（没有历史）或用了退化帧。剔除的样本 hit 仍然打出来供参考，但不进统计——
	// 否则「回拨后判 miss」和「根本没判」会被混成同一个 hit=0。
	int32 JudgedCount = 0;
	int32 ExcludedCount = 0;
	int32 HitCount = 0;

	// 调试摘要：取「第一个有效判定的目标」当样本。demo 只有一个靶子；
	// 多目标时取首个即可，HUD 只需要一个能说明问题的例子，不做多目标聚合。
	FAttackDebugSummary Summary;
	bool bSummaryCaptured = false;

	for (const AActor* Target : Targets)
	{
		// 列表里同时有攻击方自己和靶子——必须跳过自己，否则「打中自己」会污染命中统计。
		if (!Target || Target == GetOwner())
		{
			continue;
		}

		FNetSnapshot Snap;
		ERewindSampleResult::Type SampleResult = ERewindSampleResult::NoHistory;
		Rewind->SampleHistory(Target, RewindTime, Snap, SampleResult);

		bool bCountAsJudged = false;
		switch (SampleResult)
		{
		case ERewindSampleResult::Ok:
			bCountAsJudged = true;
			break;

		case ERewindSampleResult::NoHistory:
			// 以前这里是静默 continue：这一发既不命中也没日志，统计时被当成「没打中」。
			++ExcludedCount;
			UE_LOG(LogAttackComponent, Warning,
				TEXT("Seq=%d 目标 %s 未判定：没有历史快照（目标未登记或缓冲为空），本发不计入命中率"),
				Seq, *GetNameSafe(Target));
			break;

		case ERewindSampleResult::TooEarly:
			// PLAN §3.3.1：落在缓冲外是配置/网络异常，记 warning、不算作弊，用最旧快照不外推。
			++ExcludedCount;
			UE_LOG(LogAttackComponent, Warning,
				TEXT("Seq=%d 目标 %s 剔除：rewind_time 早于最老一帧，取了最旧帧未插值（缓冲没攒够，或回拨超过 MaxRewind），本发不计入命中率"),
				Seq, *GetNameSafe(Target));
			break;

		case ERewindSampleResult::TooLate:
			++ExcludedCount;
			if (bLocalPlayer)
			{
				// 主机本地玩家看到的就是实时世界，回退量 0 是设计如此（判据 V3）。
				UE_LOG(LogAttackComponent, Log,
					TEXT("Seq=%d 目标 %s 本地权威玩家回退量为 0，取最新帧，正常；不计入命中率"),
					Seq, *GetNameSafe(Target));
			}
			else
			{
				UE_LOG(LogAttackComponent, Warning,
					TEXT("Seq=%d 目标 %s 剔除：回退量≈0，取了最新帧。远程玩家出现这条 = 回拨量异常偏小的故障之一（PLAN §9），本发不计入命中率"),
					Seq, *GetNameSafe(Target));
			}
			break;

		default:
			break;
		}

		const bool bHit = SampleResult != ERewindSampleResult::NoHistory
			&& UHitTest::DoHitTest(Snap, EyeLoc, ValidatedAim, RangeCm, RadiusCm);
		if (bCountAsJudged)
		{
			++JudgedCount;
			HitCount += bHit ? 1 : 0;
		}

		// 阶段二 ratio 过滤（方案 §4.3）：ratio = delta / (v × back)，delta = 历史位置 − 当前位置（沿 Y 标量）。
		// 之前只打 histLoc，算不出 delta，跨折返样本无法剔除——这次把 curLoc / deltaY 一起打出来。
		const FVector CurLoc = Target->GetActorLocation();
		const double DeltaY = static_cast<double>(Snap.Transform.GetLocation().Y) - static_cast<double>(CurLoc.Y);
		UE_LOG(LogAttackComponent, Log,
			TEXT("Seq=%d target=%s sample=%s judged=%d hit=%d histLoc=%s curLoc=%s deltaY=%.2f"),
			Seq, *GetNameSafe(Target), ToSampleText(SampleResult), bCountAsJudged ? 1 : 0, bHit ? 1 : 0,
			*Snap.Transform.GetLocation().ToCompactString(), *CurLoc.ToCompactString(), DeltaY);

		if (bCountAsJudged && !bSummaryCaptured)
		{
			bSummaryCaptured = true;
			Summary.HistLoc = Snap.Transform.GetLocation();
			Summary.CurLoc = CurLoc;
			Summary.DeltaYCm = static_cast<float>(DeltaY);
		}
	}

	UE_LOG(LogAttackComponent, Log, TEXT("Seq=%d 判定完成：目标数=%d 有效判定=%d 剔除=%d 命中数=%d"),
		Seq, Targets.Num(), JudgedCount, ExcludedCount, HitCount);

	// ——— 调试摘要（HUD 数据源，不影响判定） ———
	// 先写本地一份：P0（主机本地玩家）开火时没有回环 RPC，靠它给 P0 窗口的 HUD 供数。
	// 再发一份给远程攻击者客户端：判定全在服务器算，客户端本地拿不到 hit / histLoc / back。
	Summary.bValid = true;
	Summary.Seq = Seq;
	Summary.bHit = HitCount > 0;
	Summary.HitCount = HitCount;
	Summary.JudgedCount = JudgedCount;
	Summary.ExcludedCount = ExcludedCount;
	Summary.PingMs = static_cast<float>(AttackerPingMs);
	Summary.BackMs = static_cast<float>(BackMs);
	Summary.AimDeviationDeg = AimDeviationDeg;
	Summary.ServerTime = static_cast<float>(Rewind->GetServerTimeSeconds());
	LastDebugSummary = Summary;

	// 再往全局单例存一份：P0 窗口的 HUD 读不到 P1 角色的组件，只能从 Subsystem 拿。
	Rewind->SetLastAttackSummary(Summary);

	// Client RPC 必须有 owning PlayerController，否则引擎会刷「no owning connection」警告。
	if (const APawn* OwnerPawn = Cast<APawn>(GetOwner()))
	{
		if (OwnerPawn->GetController())
		{
			ClientReportAttackResult(Summary);
		}
	}

	// TODO(Phase 3): 对 bHit 的目标施加伤害 / 触发 GA；本项目还没有伤害系统，
	// 先用日志的 hit=0/1 作为 Phase 3 判据（历史位置命中 vs 当前未命中）。
}

void UAttackComponent::ClientReportAttackResult_Implementation(const FAttackDebugSummary& Summary)
{
	// 客户端只做一件事：存下来给 HUD 读。绝不在这里改判定结果或重发状态。
	LastDebugSummary = Summary;
}

void UAttackComponent::ClientAckAttack_Implementation(int32 AckedSeq)
{
	HandleAck(AckedSeq);
}

void UAttackComponent::HandleAck(int32 AckedSeq)
{
	AckedSeq = FMath::Max(AckedSeq, LastAckedSeq);
	LastAckedSeq = AckedSeq;
	PendingSeqs.RemoveAll([AckedSeq](const FPendingAttack& P) { return P.Seq <= AckedSeq; });
}

void UAttackComponent::ResendPending()
{
	if (PendingSeqs.Num() == 0)
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(ResendTimerHandle);
		}
		return;
	}

	// 倒序遍历：删除元素不会让后面的索引失效。
	for (int32 i = PendingSeqs.Num() - 1; i >= 0; --i)
	{
		FPendingAttack& Pending = PendingSeqs[i];

		if (Pending.ResendCount >= MaxResendCount)
		{
			UE_LOG(LogAttackComponent, Warning,
				TEXT("Seq=%d 重发 %d 次仍未收到 ack，超时丢弃"), Pending.Seq, Pending.ResendCount);
			PendingSeqs.RemoveAt(i);
			continue;
		}

		++Pending.ResendCount;
		ServerAttack(Pending.Seq, Pending.LerpMilliseconds, Pending.Aim);
		UE_LOG(LogAttackComponent, Log,
			TEXT("Seq=%d 第 %d 次重发"), Pending.Seq, Pending.ResendCount);
	}
}