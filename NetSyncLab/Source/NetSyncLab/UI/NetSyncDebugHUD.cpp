// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#include "NetSyncDebugHUD.h"

#include "Combat/AttackComponent.h"
#include "Combat/AttackDebugTypes.h"
#include "DrawDebugHelpers.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/EngineTypes.h"   // SDPG_Foreground
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Rewind/RewindSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogNetSyncDebugHUD, Log, All);

/** 总开关。演示前想清屏就 `rewind.DebugHUD 0`，不用改代码重编译。 */
static TAutoConsoleVariable<int32> CVarDebugHUD(
	TEXT("rewind.DebugHUD"),
	1,
	TEXT("1 = 显示 NetSync-Lab 调试 HUD（默认开），0 = 关闭"),
	ECVF_Cheat);

ANetSyncDebugHUD::ANetSyncDebugHUD()
{
	// HUD 只在 DrawHUD 里画东西，不需要 Tick。
	PrimaryActorTick.bCanEverTick = false;
}

void ANetSyncDebugHUD::DrawHUD()
{
	Super::DrawHUD();

	if (!Canvas || CVarDebugHUD.GetValueOnGameThread() == 0)
	{
		return;
	}

	const FAttackDebugSummary* Summary = PickSummary();
	if (!Summary || !Summary->bValid)
	{
		// 还没打过：不画空白板，给一句提示，免得以为 HUD 坏了。
		DrawText(TEXT("NetSync Debug — 等待攻击（P1 窗口按左键）"),
			FLinearColor(0.65f, 0.88f, 1.0f, 0.9f), 28.f, 28.f, nullptr, 1.1f);
		return;
	}

	DrawPanel(*Summary);
	DrawMarkers(*Summary);
}

const FAttackDebugSummary* ANetSyncDebugHUD::PickSummary()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	// 服务器（含 Listen Server 的 P0 窗口）：读全局摘要。
	// 这样 P1 打的那一发，P0 窗口也能看到——因为写进 AttackComponent 的是 P1 那个角色的组件，
	// P0 的 HUD 根本访问不到。
	if (World->GetNetMode() != NM_Client)
	{
		if (URewindSubsystem* Rewind = World->GetSubsystem<URewindSubsystem>())
		{
			const FAttackDebugSummary& Global = Rewind->GetLastAttackSummary();
			if (Global.bValid)
			{
				return &Global;
			}
		}
	}

	// 客户端：只能读自己 Pawn 上的组件，数据由 ClientReportAttackResult 写入。
	if (APlayerController* PC = GetOwningPlayerController())
	{
		if (APawn* Pawn = PC->GetPawn())
		{
			if (UAttackComponent* Attack = Pawn->FindComponentByClass<UAttackComponent>())
			{
				const FAttackDebugSummary& Local = Attack->GetLastDebugSummary();
				if (Local.bValid)
				{
					return &Local;
				}
			}
		}
	}

	return nullptr;
}

void ANetSyncDebugHUD::DrawPanel(const FAttackDebugSummary& Summary)
{
	const float PanelX = 28.f;
	const float PanelY = 28.f;
	const float LineHeight = 19.f;

	// 用等宽思维排的列（AHUD 默认字体不是等宽，对不齐就算了，调试面板不追这个）。
	TArray<FString> Lines;
	Lines.Reserve(8);
	Lines.Add(TEXT("NetSync Debug  ·  服务器权威判定 + 回拨"));
	Lines.Add(FString::Printf(TEXT("ping      %7.1f ms   整段 RTT，4 桶平滑"), Summary.PingMs));
	Lines.Add(FString::Printf(TEXT("back      %7.1f ms   回拨到多久以前的世界"), Summary.BackMs));
	Lines.Add(FString::Printf(TEXT("hit       %-4s        %d 中 / %d 判定 / %d 剔除"),
		Summary.bHit ? TEXT("YES") : TEXT("no"),
		Summary.HitCount, Summary.JudgedCount, Summary.ExcludedCount));
	Lines.Add(FString::Printf(TEXT("deltaY    %7.1f cm   判定位置 vs 目标当前位置"), Summary.DeltaYCm));
	Lines.Add(FString::Printf(TEXT("aim dev   %7.2f deg  aim 与眼位朝向夹角，上限 90"), Summary.AimDeviationDeg));
	Lines.Add(FString::Printf(TEXT("seq       %d"), Summary.Seq));

	// 半透明底板：游戏画面可能是亮色（雪地、白墙），纯白字会糊。
	const float PanelWidth = 460.f;
	const float PanelHeight = LineHeight * Lines.Num() + 18.f;
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), PanelX - 12.f, PanelY - 10.f, PanelWidth, PanelHeight);

	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FLinearColor Color = (Index == 0)
			? FLinearColor(0.55f, 0.85f, 1.0f, 1.0f)
			: FLinearColor::White;
		DrawText(Lines[Index], Color, PanelX, PanelY + Index * LineHeight, nullptr, 1.0f);
	}
}

void ANetSyncDebugHUD::DrawMarkers(const FAttackDebugSummary& Summary)
{
	UWorld* World = GetWorld();

	// 只在服务器世界画。客户端画面里角色位置是插值后的，把服务器的判定点画上去
	// 会和「他明明在这」叠加成双重影像，反而更难解释。
	if (!World || World->GetNetMode() == NM_Client)
	{
		return;
	}

	// 半径直接用判定形状的半径（combat.AttackRadius，默认 40），
	// 这样「球有多大」= 「判定容差有多大」，不用额外解释。
	static IConsoleVariable* RadiusCVar =
		IConsoleManager::Get().FindConsoleVariable(TEXT("combat.AttackRadius"));
	const float Radius = RadiusCVar ? FMath::Max(5.f, RadiusCVar->GetFloat()) : 40.f;

	// LifeTime = 0 → 只画这一帧。DrawHUD 每帧都调，所以屏幕上永远只有「最新那一对」，
	// 连打 50 发也不会堆成一团。
	//
	// SDPG_Foreground 不能省：histLoc / curLoc 就是**靶子自己**的位置，
	// 而 P0 窗口的摄像机就在靶子背后——默认 SDPG_World 下绿球会被角色网格整个包住、完全看不见
	//（2026-12-06 实测踩到）。调试可视化优先于遮挡关系。
	const uint8 DepthPriority = static_cast<uint8>(SDPG_Foreground);

	DrawDebugSphere(World, Summary.HistLoc, Radius, 16, FColor::Red, false, 0.f, DepthPriority, 2.f);
	DrawDebugSphere(World, Summary.CurLoc, Radius, 16, FColor::Green, false, 0.f, DepthPriority, 2.f);
	DrawDebugLine(World, Summary.HistLoc, Summary.CurLoc, FColor::White, false, 0.f, DepthPriority, 1.5f);

	// 垂到地面的引导线：球浮在半空，没有参照物分不清远近（视角一转就找不到它在哪一层）。
	// 地面高度取 Z=0：角色胶囊半高 92，脚正好落在这里，实测吻合。
	DrawDebugLine(World, Summary.HistLoc, FVector(Summary.HistLoc.X, Summary.HistLoc.Y, 0.0),
		FColor::Red, false, 0.f, DepthPriority, 1.f);
	DrawDebugLine(World, Summary.CurLoc, FVector(Summary.CurLoc.X, Summary.CurLoc.Y, 0.0),
		FColor::Green, false, 0.f, DepthPriority, 1.f);

	const float LabelZ = Radius + 40.f;
	DrawDebugString(World, Summary.HistLoc + FVector(0.0, 0.0, LabelZ),
		TEXT("判定用位置（历史快照）"), nullptr, FColor::Red, 0.f, true);
	DrawDebugString(World, Summary.CurLoc + FVector(0.0, 0.0, LabelZ),
		FString::Printf(TEXT("实际位置  dY = %.0f cm"), Summary.DeltaYCm),
		nullptr, FColor::Green, 0.f, true);
}
