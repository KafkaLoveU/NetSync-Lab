// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#include "RewindSubsystem.h"

#include "Rewind/RewindCVars.h"
#include "Rewind/RewindPingProbe.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Stats/Stats.h"
#include "DrawDebugHelpers.h"
#include "HitTest.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogRewindSubsystem, Log, All);

// ————————————————————————————————————————————————————————————————
// CVar：延迟补偿口径 + demo 装置
//
// 为什么不用 UPROPERTY：见 RewindSubsystem.h 类注释末尾（子系统没有细节面板入口）。
// 与改造前的 UPROPERTY 相比，默认值刻意改了三处，别当成笔误：
//   DemoDriveRange   250 → 600（方案 §4.2：振幅要远大于命中半径才看得出「历史点 vs 当前点」分歧）
//   DemoFakeAttack   1   → 0  （真实攻击 IA_Attack 接通后，假攻击降级为手动开后路）
//   DemoDrive        1   → 0  （它会每帧 SetActorLocation 推「第一个发现的 Pawn」，那通常是 P0 本人；
//                              真人操控时等于抢控制权。标定需要靶子在动时手动开 1）
// 改动必须同步方案 §3.2 尾部那张对照表，否则「默认值不变 ⇒ 行为不变」的推理就失效。
// ————————————————————————————————————————————————————————————————

// —— 延迟补偿口径 ——
// 默认值直接取 RewindTypes.h 的定稿值 0.001；真源仍是那个常量，CVar 只是运行时视图，别在这里写第二个数。
// 定稿依据：阶段一探针判 ping=RTT，基准只能落 S_recv（禁客户端上报按键时刻），故回退整段 RTT；
// 阶段二命中率扫描判别力不足未证伪，经用户拍板按架构推导定稿。详见 RewindTypes.h 注释与方案 §1.4 / §6.1。
// ECVF_Cheat：Shipping（无 cheats）下不可改，只吃默认值。本项目不打包发行，可忽略。
static TAutoConsoleVariable<float> CVarLatencyScale(TEXT("rewind.LatencyScale"),
	static_cast<float>(RewindConstants::LatencyScaleUncalibrated),
	TEXT("ExactPing(ms)→秒 系数。定稿 0.001 = ping 当往返 + 基准 S_recv → 回退 RTT + I。")
	TEXT("依据：阶段一探针判 ping=RTT；禁客户端时间戳→基准只能 S_recv；阶段二判别力不足未证伪，用户拍板按推导定稿。")
	TEXT("控制台仍可在运行时覆盖本值用于对照实验；真相源是 RewindTypes.h 的 LatencyScaleUncalibrated。"),
	ECVF_Cheat);

// —— Demo 装置 ——
static TAutoConsoleVariable<int32> CVarDemoDrive(TEXT("rewind.DemoDrive"), 0,
	TEXT("1=自动登记 Pawn 并驱动靶子往返（会抢玩家控制权）；0=停装置（RecordSnapshots 与 BeginPlay 登记不受影响）。")
	TEXT("**默认 0**：它会把「第一个发现的 Pawn」当靶子每帧 SetActorLocation 推走，那通常是 P0 本人。")
	TEXT("标定要「靶子在动」时手动开 1。"), ECVF_Cheat);

static TAutoConsoleVariable<int32> CVarDemoFakeAttack(TEXT("rewind.DemoFakeAttack"), 0,
	TEXT("1=每 Interval 秒跑一次 demo 假攻击（落点恒在攻击线上，与补偿量无关）。")
	TEXT("**默认 0**：真实攻击（IA_Attack）已接通，假攻击只会往日志里灌噪点、还占着 DrawDebug 线。")
	TEXT("留这个开关的后路：①没人按键时也能产生回拨样本 ②不按任何键就能验哨兵早退（判据 V0）"), ECVF_Cheat);

static TAutoConsoleVariable<float> CVarDemoRttMs(TEXT("rewind.DemoRttMs"), 100.0f,
	TEXT("demo 固定往返延迟(ms)，1:1 计入回退量。**-1 = 不覆盖，走真实 ping×LatencyScale**"), ECVF_Cheat);

static TAutoConsoleVariable<float> CVarDemoAttackInterval(TEXT("rewind.DemoAttackInterval"), 2.0f,
	TEXT("demo 假攻击间隔(秒)"), ECVF_Cheat);

static TAutoConsoleVariable<float> CVarDemoDriveRange(TEXT("rewind.DemoDriveRange"), 600.0f,
	TEXT("靶子沿 Y 轴往返的半幅(cm)"), ECVF_Cheat);

static TAutoConsoleVariable<float> CVarDemoDriveSpeed(TEXT("rewind.DemoDriveSpeed"), 600.0f,
	TEXT("靶子移动速度(cm/s)"), ECVF_Cheat);

// —— 站位 ——
// 方案 §4.5 的站位前置原先靠人把 P1 走到 P0 侧向约 200cm。不站对，实验不成立：默认出生点 P1 在 (0,-70)，
// 与靶子行程线（x=0、y 往返 ±600）重合，靶子是径向运动，回拨量改不改变「点到线段距离」。
// 唯一要去掉 static 的一个：ANetSyncLabPlayerController::OnPossess 在别的 TU 里读它。
// 声明放 Rewind/RewindCVars.h（extern），定义留在这里、不加 static。
TAutoConsoleVariable<float> CVarDemoAttackerOffsetX(TEXT("rewind.DemoAttackerOffsetX"), -200.0f,
	TEXT("远程玩家(P1)登录时自动站到「本地玩家(P0)当前位置 + 本值(X 轴, cm)」。0=不挪。")
	TEXT("实测(2026-12-04)：P1 眼位 (-200,0,366)，靶子 y∈[-584,600]，距离 210~636cm，射程 700 覆盖全程。"), ECVF_Cheat);

// —— 标定用往返探针（方案 §3.8）——
// 默认 0 关闭：它只在 §5 阶段一「判 ExactPing 是 RTT 还是 RTT/2」时开，
// 常态开着只会往日志里灌噪点。
static TAutoConsoleVariable<int32> CVarPingProbe(TEXT("rewind.PingProbe"), 0,
	TEXT("1=周期性对所有远程客户端测往返 RTT（标定用，见 §5 阶段一）。默认 0 关闭。"), ECVF_Cheat);

static TAutoConsoleVariable<float> CVarPingProbeInterval(TEXT("rewind.PingProbeInterval"), 0.5f,
	TEXT("探针间隔(秒)"), ECVF_Cheat);

bool URewindSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// 必须先调 Super：它做 world type 校验，挡掉编辑器预览世界 / inactive world。
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}

	const UWorld* World = Cast<UWorld>(Outer);
	if (!World)
	{
		return false;
	}

	// 只在服务器创建。监听服务器与专用服务器都要；客户端不各跑一份快照缓冲。
	return World->GetNetMode() != NM_Client;
}

void URewindSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ServerTimeSeconds = 0.0;
	TickIndex = 0;
	SnapshotBuffers.Reset();
	DemoDiscoverTimer = 0.0f;
	DemoAttackTimer = 0.0f;
	DemoDriveDirection = 1.0f;
	DemoDriveOffset = 0.0f;
	DemoTarget.Reset();
	bDemoBaseCaptured = false;
	DemoBaseLocation = FVector::ZeroVector;
	PingProbeTimer = 0.0f;
	StationAttacker.Reset();
	StationReassertLeft = 0;
	StationReassertTimer = 0.0f;
	StationLocation = FVector::ZeroVector;
	bStationValid = false;

	// 自检日志：启动就要能一眼看出「现在是标定配置还是 demo 配置」，
	// 否则标定时忘了关覆盖，又白跑一轮（方案 §3.2(4) / 判据 V4）。
	const double Scale = static_cast<double>(CVarLatencyScale.GetValueOnGameThread());
	const TCHAR* ScaleMeaning =
		  FMath::IsNearlyEqual(Scale, 0.001, 1e-6) ? TEXT("定稿：ping当往返 + 基准S_recv → 回退 RTT+I")
		: FMath::IsNearlyEqual(Scale, 0.002, 1e-6) ? TEXT("对照臂：ping当单程 → Latency=RTT，回退 RTT+I")
		: FMath::IsNearlyEqual(Scale, 0.0005, 1e-6) ? TEXT("对照臂：基准T_c → Latency=RTT/2，回退 RTT/2+I")
		: (Scale > 0.0) ? TEXT("自定义（非常量定稿值，仅对照实验用）")
		: TEXT("非法负值（<=0）：真实链路会拒绝计算");
	const double DemoRtt = static_cast<double>(CVarDemoRttMs.GetValueOnGameThread());

	UE_LOG(LogRewindSubsystem, Log,
		TEXT("[REWIND] LatencyScale=%.5f (%s) | DemoDrive=%d DemoFakeAttack=%d DemoRttMs=%.0f(%s) | I=%.0fms | AttackerOffsetX=%.0f"),
		Scale, ScaleMeaning,
		CVarDemoDrive.GetValueOnGameThread(), CVarDemoFakeAttack.GetValueOnGameThread(),
		DemoRtt, DemoRtt < 0.0 ? TEXT("真实 ping") : TEXT("覆盖中"),
		RewindConstants::InterpWindowDemo * 1000.0, CVarDemoAttackerOffsetX.GetValueOnGameThread());
}

void URewindSubsystem::Deinitialize()
{
	SnapshotBuffers.Reset();
	Super::Deinitialize();
}

void URewindSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (!IsRunningAuthority())
	{
		return;
	}

	// 单一 double 时间轴：累加 DeltaSeconds；TickIndex 只自增、绝不参与时间累加。
	ServerTimeSeconds += static_cast<double>(DeltaTime);
	++TickIndex;

	// ── Demo 驱动必须排在 RecordSnapshots() 之前 ──
	// 原因：DemoDriveTarget() 用 SetActorLocation 直接改位置。若先记录再驱动，
	// 「时间戳 = 本帧」的那条快照存的是「本帧驱动之前」的位置（即上一帧留下的），
	// 位置比时间戳落后一个 tick；插值取样会把它还原到 rewind_time − dt，
	// 回退量系统性多算一个 tick。
	// 实测：靶速 600cm/s、back=100ms 时应回退 60cm，修前稳定 70.0~71.7cm，
	// 差值 10.4cm ≈ 17.4ms × 600cm/s，与 57.5FPS 的单帧时长完全吻合。
	const bool bDemoDrive = CVarDemoDrive.GetValueOnGameThread() != 0;
	if (bDemoDrive)
	{
		// 先发现 Pawn 并登记（每秒一次），再灌移动制造位置差。
		DemoDiscoverTimer += DeltaTime;
		if (DemoDiscoverTimer >= 1.0f)
		{
			DemoDiscoverTimer = 0.0f;
			DemoDiscoverAndRegister();
		}

		DemoDriveTarget(DeltaTime);
	}

	RecordSnapshots();

	// 站位补挪：OnPossess 那次放完，出生流程末尾客户端会带回一小段初速度，把刚放好的 Pawn
	// 带偏 30~50cm 才停住（2026-12-04 实测两次，方向还不一样）。停稳之后再按基准补放就停得住。
	// 只在服务器 tick 里做，不占 TimerManager（PIE 结束不用管清理）。
	if (StationReassertLeft > 0)
	{
		StationReassertTimer -= DeltaTime;
		if (StationReassertTimer <= 0.0f)
		{
			StationReassertTimer = 1.0f;
			--StationReassertLeft;
			APlayerController* Pending = StationAttacker.Get();
			if (Pending && bStationValid)
			{
				// 走内部实现，不走 PlaceAttackerAtStation：那个会把「还剩 2 次」重新置回去，变成每秒无限补放。
				ApplyAttackerStation(/*bReassert=*/true);
			}
			else
			{
				StationReassertLeft = 0;
			}
		}
	}

	// 往返探针：紧跟 RecordSnapshots 之后、在 demo 开关之前——它与 demo 装置无关，
	// 标定时「DemoDrive 0 + PingProbe 1」也要能测（方案 §3.8）。
	if (CVarPingProbe.GetValueOnGameThread() != 0)
	{
		PingProbeTimer += DeltaTime;
		if (PingProbeTimer >= FMath::Max(0.2f, CVarPingProbeInterval.GetValueOnGameThread()))
		{
			PingProbeTimer = 0.0f;
			DrivePingProbe();
		}
	}

	// 装置总开关（默认 0）已在函数前半段处理：驱动与登记都只在 bDemoDrive 为真时执行，
	// 且必须在 RecordSnapshots() 之前。这里只决定「还要不要跑假攻击」。
	// 注意：快照目标登记已不依赖这个开关（角色 BeginPlay 自己登记），关它只停驱动。
	if (!bDemoDrive)
	{
		return;
	}

	// 假攻击与「驱动」拆开：靶子该动还得动，但标定时要把会污染日志的假攻击单独关掉。
	if (CVarDemoFakeAttack.GetValueOnGameThread() != 0)
	{
		DemoAttackTimer += DeltaTime;
		const float Interval = FMath::Max(0.1f, CVarDemoAttackInterval.GetValueOnGameThread());
		if (DemoAttackTimer >= Interval)
		{
			DemoAttackTimer = 0.0f;
			DoDemoAttack();
		}
	}
}

TStatId URewindSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(URewindSubsystem, STATGROUP_Tickables);
}

bool URewindSubsystem::IsRunningAuthority() const
{
	const UWorld* World = GetWorld();
	return World && World->GetNetMode() != NM_Client;
}

void URewindSubsystem::RegisterTarget(const AActor* Target)
{
	if (!Target || !IsRunningAuthority())
	{
		return;
	}

	// 幂等登记：已登记就什么都不做。
	//
	// 这里**不能**写成 FindOrAdd(...).Reset()：那会让「重复登记」变成「清空历史」。
	// 角色重生 / BeginPlay 重入 / demo 扫描与正式登记撞车，都会把已经攒满一窗口的快照抹掉，
	// 表现是「回拨总取到最老一帧、fallback 一直为 1」，极难查——属于 §9 那类
	// 「不崩不报错、只是偶尔不生效」的故障。
	// 新建条目本身就是默认构造的空缓冲，不需要额外 Reset。
	SnapshotBuffers.FindOrAdd(TWeakObjectPtr<const AActor>(Target));
}

void URewindSubsystem::UnregisterTarget(const AActor* Target)
{
	if (!Target)
	{
		return;
	}
	SnapshotBuffers.Remove(TWeakObjectPtr<const AActor>(Target));
}

void URewindSubsystem::CollectAffectedTargets(TArray<const AActor*>& OutTargets) const
{
	OutTargets.Reset();
	for (const TPair<TWeakObjectPtr<const AActor>, FSnapshotBuffer>& Pair : SnapshotBuffers)
	{
		if (const AActor* Target = Pair.Key.Get())
		{
			OutTargets.Add(Target);
		}
	}
}

void URewindSubsystem::RecordSnapshots()
{
	for (auto It = SnapshotBuffers.CreateIterator(); It; ++It)
	{
		const AActor* Target = It.Key().Get();
		if (!Target)
		{
			It.RemoveCurrent(); // 目标已销毁，移除悬挂条目
			continue;
		}

		FNetSnapshot Snap;
		Snap.Tick = TickIndex;
		Snap.Timestamp = ServerTimeSeconds;
		Snap.Transform = Target->GetActorTransform();

		if (const UCapsuleComponent* Capsule = Target->FindComponentByClass<UCapsuleComponent>())
		{
			Snap.CapsuleRadius = Capsule->GetScaledCapsuleRadius();
			Snap.CapsuleHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
			Snap.bCrouched = false; // TODO(Phase 2): 从角色蹲伏态读取
		}

		It.Value().Record(Snap, ServerTimeSeconds);
	}
}

double URewindSubsystem::ComputeRewindTime(double AttackerPingMs, double LerpMilliseconds) const
{
	using namespace RewindConstants;

	// 延迟来源判定：不是「demo 装置开没开」，而是「demo 有没有覆盖延迟」。
	// 这样就能同时做到「靶子照常动」+「走真实 ping × scale」：rewind.DemoDrive 1 + rewind.DemoRttMs -1。
	double LatencySeconds = 0.0;
	const double DemoRttMs = static_cast<double>(CVarDemoRttMs.GetValueOnGameThread());

	if (DemoRttMs >= 0.0)
	{
		// demo 覆盖：固定往返延迟，1:1 计入（不乘 LatencyScale，AttackerPingMs 完全不读）
		LatencySeconds = DemoRttMs / 1000.0;
	}
	else
	{
		// 真实链路：ping(ms) × LatencyScale
		const double Scale = static_cast<double>(CVarLatencyScale.GetValueOnGameThread());

		// 非法系数（<=0，含被手动设回的旧哨兵 -1）：拒绝计算，回退量按 0 处理。
		// 定稿后本分支不再正常触发，但保留作为防御：控制台仍能把 CVar 设成负值（ECVF_Cheat），
		// 那时必须显式拦死，不能静默按 0 算、更不能被 clamp 成负回退。
		// 用 Error + 早退而不是 checkf：PLAN §3.3.1 明确「checkf 在 Shipping 构建会被移除」，
		// 早退在任何构建配置下都生效；Development（PIE）下也不会直接断言中断。
		if (!(Scale > 0.0))
		{
			UE_LOG(LogRewindSubsystem, Error,
				TEXT("[REWIND] LatencyScale 非法（%f，<=0）：拒绝计算，回退量按 0 处理。")
				TEXT("定稿值应为 0.001；若被控制台改成负值，请复位 rewind.LatencyScale 0.001。"),
				Scale);
			return ServerTimeSeconds; // 回退量 0；与 clamp 上界 ServerNow − MinRewind 一致
		}

		LatencySeconds = FMath::Max(0.0, AttackerPingMs * Scale);
	}

	// 客户端上报的 lerp_msec 分级钳制：只钳上界，不因合法高延迟刷屏（告警分级见 PLAN §3.3.1）
	const double LerpSeconds = FMath::Clamp(LerpMilliseconds / 1000.0, 0.0, MaxInterpWindow);

	const double Raw = ServerTimeSeconds - LatencySeconds - LerpSeconds;
	const double Lower = ServerTimeSeconds - MaxRewind;
	const double Upper = ServerTimeSeconds - MinRewind;
	return FMath::Clamp(Raw, Lower, Upper);
}

bool URewindSubsystem::SampleHistory(const AActor* Target, double RewindTime, FNetSnapshot& OutSample, ERewindSampleResult::Type& OutResult) const
{
	if (!Target)
	{
		OutResult = ERewindSampleResult::NoHistory;
		return false;
	}

	const FSnapshotBuffer* Buffer = SnapshotBuffers.Find(TWeakObjectPtr<const AActor>(Target));
	if (!Buffer)
	{
		OutResult = ERewindSampleResult::NoHistory;
		return false;
	}

	return Buffer->Sample(RewindTime, OutSample, OutResult);
}

void URewindSubsystem::DemoDiscoverAndRegister()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	int32 Found = 0;
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		APawn* Pawn = *It;
		if (!Pawn)
		{
			continue;
		}
		if (!SnapshotBuffers.Contains(TWeakObjectPtr<const AActor>(Pawn)))
		{
			RegisterTarget(Pawn);
			UE_LOG(LogRewindSubsystem, Log, TEXT("[REWIND-DEMO] registered target %s (class=%s)"),
				*Pawn->GetName(), *Pawn->GetClass()->GetName());
		}

		// 固定选第一个发现的可控 Pawn 当靶子，之后驱动/判定都用同一个，避免 TMap 顺序抖动。
		const APawn* CurrentTarget = Cast<APawn>(DemoTarget.Get());
		if (!CurrentTarget)
		{
			DemoTarget = Pawn;
			bDemoBaseCaptured = false;
		}
		++Found;
	}

	if (Found > 0)
	{
		UE_LOG(LogRewindSubsystem, Log, TEXT("[REWIND-DEMO] pawns found=%d buffers=%d"), Found, SnapshotBuffers.Num());
	}
}

void URewindSubsystem::DemoDriveTarget(float DeltaTime)
{
	AActor* TargetActor = const_cast<AActor*>(DemoTarget.Get());
	APawn* Pawn = Cast<APawn>(TargetActor);
	if (!Pawn)
	{
		return;
	}

	if (!bDemoBaseCaptured)
	{
		DemoBaseLocation = Pawn->GetActorLocation();
		DemoDriveOffset = 0.0f;
		DemoDriveDirection = 1.0f;
		bDemoBaseCaptured = true;
		UE_LOG(LogRewindSubsystem, Log, TEXT("[REWIND-DEMO] demo target=%s base=%s"),
			*Pawn->GetName(), *DemoBaseLocation.ToString());
	}

	// 沿 Y 轴三角波往返：垂直于下面的 X 轴攻击线。
	// 用 SetActorLocation 而非 AddMovementInput —— 服务器世界直接定位，绕开 CMC 碰撞/地面检测把靶子卡死的问题。
	// CVar 没有 ClampMin，两个值都得自己兜：Range 下限 50cm（太小则「历史点 vs 当前点」看不出分歧），
	// Speed 不低于 0（负速度会让三角波反向，虽不致命但语义混乱）。
	const float Range = FMath::Max(50.0f, CVarDemoDriveRange.GetValueOnGameThread());
	const float Speed = FMath::Max(0.0f, CVarDemoDriveSpeed.GetValueOnGameThread());
	DemoDriveOffset += DemoDriveDirection * Speed * DeltaTime;
	if (DemoDriveOffset >= Range)
	{
		DemoDriveOffset = Range;
		DemoDriveDirection = -1.0f;
	}
	else if (DemoDriveOffset <= -Range)
	{
		DemoDriveOffset = -Range;
		DemoDriveDirection = 1.0f;
	}

	const FVector NewLoc(DemoBaseLocation.X, DemoBaseLocation.Y + DemoDriveOffset, DemoBaseLocation.Z);
	Pawn->SetActorLocation(NewLoc, /*bSweep=*/false, nullptr, ETeleportType::TeleportPhysics);
}

void URewindSubsystem::DoDemoAttack()
{
	const AActor* Target = DemoTarget.Get();
	if (!Target || !bDemoBaseCaptured)
	{
		UE_LOG(LogRewindSubsystem, Warning, TEXT("[REWIND-DEMO] attack skipped: no registered target"));
		return;
	}

	// AttackerPingMs 传 0：demo 覆盖期（rewind.DemoRttMs >= 0）这条路径根本不读它；
	// 一旦把 DemoRttMs 设成 -1，这个 0 就会让回退量只剩 InterpWindow ——
	// 那正是 §9 四种同症状故障之一（取错 P0 的 ping = 0），也正是判据 V0 要验的东西。
	const double LerpMs = static_cast<double>(RewindConstants::InterpWindowDemo) * 1000.0;
	const double RewindTime = ComputeRewindTime(0.0, LerpMs);
	const double BackMs = (ServerTimeSeconds - RewindTime) * 1000.0;

	FNetSnapshot Hist;
	ERewindSampleResult::Type HistResult = ERewindSampleResult::NoHistory;
	if (!SampleHistory(Target, RewindTime, Hist, HistResult))
	{
		UE_LOG(LogRewindSubsystem, Warning, TEXT("[REWIND-DEMO] attack skipped: no snapshot for %s"), *Target->GetName());
		return;
	}

	const FVector HistLoc = Hist.Transform.GetLocation();
	const FVector CurLoc = Target->GetActorLocation();
	const float DeltaCm = FVector::Dist(HistLoc, CurLoc);

	// 攻击线瞄准「玩家过去看到的历史位置」：以历史点为线段末端，Aim 沿 X。
	// 靶子沿 Y 移动 → 历史点在线上必命中，当前点已垂直偏离线 → 打不中。这就是 rewind 要救的情形。
	// 注意这里 300/40 是 demo 自建的假攻击，起手点由 HistLoc 反推（恒在 200cm 内），
	// 所以不吃 combat.AttackRange 那个 CVar——那个只影响 AttackComponent 的真实判定（方案 §4.2b 的 632cm 问题只属于真实链路）。
	const FVector Aim = FVector::XAxisVector;
	const FVector Origin = HistLoc - Aim * 200.0f;
	const float AttackRange = 300.0f;
	const float AttackRadius = 40.0f;

	const bool bHitHistorical = UHitTest::DoHitTest(Hist, Origin, Aim, AttackRange, AttackRadius);

	FNetSnapshot Current;
	Current.Tick = TickIndex;
	Current.Timestamp = ServerTimeSeconds;
	Current.Transform = Target->GetActorTransform();
	Current.CapsuleRadius = Hist.CapsuleRadius;
	Current.CapsuleHalfHeight = Hist.CapsuleHalfHeight;
	const bool bHitCurrent = UHitTest::DoHitTest(Current, Origin, Aim, AttackRange, AttackRadius);

	// div=1 表示「历史命中、当前未命中」——这正是 rewind 要救的情形；div=0 表示本次两边一致。
	const int32 Divergence = (bHitHistorical && !bHitCurrent) ? 1 : 0;

	// Demo 可观测性：把判定线和两个判定点画出来，让「历史命中 vs 当前未命中」眼睛能看见。
	// 只在服务器世界画（Listen Server 下 P0 窗口=服务器可见；P1 客户端窗口看不到，符合服务器权威）。
	const UWorld* World = GetWorld();
	if (World)
	{
		const float DrawLife = FMath::Max(0.1f, CVarDemoAttackInterval.GetValueOnGameThread());
		const FVector LineEnd = Origin + Aim * AttackRange;
		// 分歧时整条线变红做强调，无分歧时青色；厚度加粗方便在 PIE 窗口看清。
		const FColor LineColor = (Divergence == 1) ? FColor::Red : FColor::Cyan;
		DrawDebugLine(World, Origin, LineEnd, LineColor, false, DrawLife, 0, 2.0f);
		// 命中判定形状：以历史点为轴心的胶囊近似（画球），绿=命中、红=未命中。
		const float PointRadius = FMath::Max(12.0f, Hist.CapsuleRadius);
		DrawDebugSphere(World, HistLoc, PointRadius, 12, bHitHistorical ? FColor::Green : FColor::Red, false, DrawLife, 0, 2.0f);
		DrawDebugSphere(World, CurLoc, PointRadius, 12, bHitCurrent ? FColor::Green : FColor::Red, false, DrawLife, 0, 2.0f);
		// 文字标注：历史/当前各贴一个，直观看哪个被打中。
		DrawDebugString(World, HistLoc + FVector(0.0f, 0.0f, 30.0f),
			bHitHistorical ? TEXT("HIST: HIT") : TEXT("HIST: MISS"), nullptr,
			bHitHistorical ? FColor::Green : FColor::Red, DrawLife, true);
		DrawDebugString(World, CurLoc + FVector(0.0f, 0.0f, 30.0f),
			bHitCurrent ? TEXT("CUR: HIT") : TEXT("CUR: MISS"), nullptr,
			bHitCurrent ? FColor::Green : FColor::Red, DrawLife, true);
	}

	UE_LOG(LogRewindSubsystem, Warning,
		TEXT("[REWIND-DEMO] now=%.3f rewind=%.3f back=%.1fms | hist=%s cur=%s delta=%.1fcm | hit@history=%d hit@current=%d div=%d fallback=%d"),
		ServerTimeSeconds, RewindTime, BackMs,
		*HistLoc.ToString(), *CurLoc.ToString(), DeltaCm,
		bHitHistorical ? 1 : 0, bHitCurrent ? 1 : 0, Divergence, (HistResult != ERewindSampleResult::Ok) ? 1 : 0);
}

void URewindSubsystem::DrivePingProbe()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (!PC)
		{
			continue;
		}

		// 用 FindComponentByClass 而不是访问器：探针是「可选的标定装置」，
		// PC 子类若没挂（或以后挪走）也只会静默跳过，不会崩。
		URewindPingProbe* Probe = PC->FindComponentByClass<URewindPingProbe>();
		if (!Probe)
		{
			continue;
		}

		Probe->SendProbe();

		// 攒到 8 个打一次、到 16 个（环形缓冲封顶 = URewindPingProbe::MaxSamples）再打一次。
		// 两次读数一致才说明已进稳态；只看 8 那个点，判断不出读数是否还在漂。
		const int32 N = Probe->GetSampleCount();
		if (N == 8 || N == 16)
		{
			UE_LOG(LogRewindSubsystem, Log,
				TEXT("[REWIND-PROBE] %s RTT(median)=%.1f ms（%d samples）→ 与 P1 的 ExactPing 对照，判 §5 阶段一"),
				*GetNameSafe(PC), Probe->GetMedianRttMs(), N);
		}
	}
}

void URewindSubsystem::PlaceAttackerAtStation(APlayerController* Attacker)
{
	if (!Attacker || !IsRunningAuthority())
	{
		return;
	}

	const float OffsetX = CVarDemoAttackerOffsetX.GetValueOnGameThread();
	if (FMath::IsNearlyZero(OffsetX))
	{
		UE_LOG(LogRewindSubsystem, Log, TEXT("[REWIND-DEMO] 站位关闭（rewind.DemoAttackerOffsetX=0），%s 留在出生点"), *GetNameSafe(Attacker));
		return;
	}

	APawn* AttackerPawn = Attacker->GetPawn();
	if (!AttackerPawn)
	{
		UE_LOG(LogRewindSubsystem, Warning, TEXT("[REWIND-DEMO] 站位跳过：%s 还没有 Pawn"), *GetNameSafe(Attacker));
		return;
	}

	// 基准 = 本地玩家（P0，靶子）的 Pawn。GetPlayerPawn(this, 0) 取的是 0 号本地玩家控制器手里的 Pawn。
	APawn* Target = UGameplayStatics::GetPlayerPawn(this, 0);
	if (!Target || Target == AttackerPawn)
	{
		UE_LOG(LogRewindSubsystem, Warning, TEXT("[REWIND-DEMO] 站位跳过：找不到本地玩家的 Pawn 当基准"));
		return;
	}

	// 沿世界 X 轴偏移：与 DemoDriveTarget 的「沿世界 Y 往返」垂直，所以靶子是横向运动。
	const FVector Station = Target->GetActorLocation() + FVector(static_cast<double>(OffsetX), 0.0, 0.0);

	// 记下这次放的是谁、放在哪：之后隔 1 秒按这个点再补放两次（见 Tick 里的站位补挪）。
	StationAttacker = Attacker;
	StationLocation = Station;
	bStationValid = true;

	// 先放，放完再记「还剩 2 次」：补放走 Tick，不会再进这里。
	const FVector Before = AttackerPawn->GetActorLocation();
	const FVector BeforeVel = AttackerPawn->GetVelocity();
	const bool bMoved = ApplyAttackerStation(/*bReassert=*/false);
	StationReassertLeft = 2;
	StationReassertTimer = 1.0f;

	UE_LOG(LogRewindSubsystem, Log,
		TEXT("[REWIND-DEMO] 站位：%s %s v=%s → %s（基准 %s %s + X 偏移 %.0f），结果=%d，之后还补放 %d 次"),
		*GetNameSafe(AttackerPawn), *Before.ToCompactString(), *BeforeVel.ToCompactString(), *Station.ToCompactString(),
		*GetNameSafe(Target), *Target->GetActorLocation().ToCompactString(), OffsetX, bMoved ? 1 : 0, StationReassertLeft);
}

bool URewindSubsystem::ApplyAttackerStation(bool bReassert)
{
	APlayerController* Attacker = StationAttacker.Get();
	APawn* AttackerPawn = Attacker ? Attacker->GetPawn() : nullptr;
	if (!AttackerPawn || !bStationValid)
	{
		return false;
	}

	const FVector Before = AttackerPawn->GetActorLocation();
	const bool bMoved = AttackerPawn->SetActorLocation(StationLocation, /*bSweep=*/false, nullptr, ETeleportType::TeleportPhysics);
	if (bReassert)
	{
		UE_LOG(LogRewindSubsystem, Log,
			TEXT("[REWIND-DEMO] 站位补放：%s %s → %s，结果=%d，之后还补放 %d 次"),
			*GetNameSafe(AttackerPawn), *Before.ToCompactString(), *StationLocation.ToCompactString(), bMoved ? 1 : 0, StationReassertLeft);
	}
	return bMoved;
}
