// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#include "NetSyncGameMode.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Rewind/RewindSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogNetSyncGameMode, Log, All);

ANetSyncGameMode::ANetSyncGameMode()
{
	// 不设 DefaultPawnClass：沿用模板 BP_ThirdPersonGameMode 的 BP_ThirdPersonCharacter，
	// 它的 bReplicates / bReplicateMovement 实测均为 True（§9 A1）。
}

void ANetSyncGameMode::BeginPlay()
{
	Super::BeginPlay();

	UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_Client)
	{
		return;
	}

	URewindSubsystem* Rewind = World->GetSubsystem<URewindSubsystem>();
	if (!Rewind)
	{
		UE_LOG(LogNetSyncGameMode, Warning, TEXT("BeginPlay: URewindSubsystem 不存在，快照不会记录"));
		return;
	}

	// 把当前已存在的 Pawn 全部登记（兼顾先于 PostLogin 生成的 Pawn）。
	// UE5.6 没有 World->GetPawnIterator()，用 TActorIterator<APawn>（需 EngineUtils.h）。
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		Rewind->RegisterTarget(*It);
	}
}

void ANetSyncGameMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);

	UWorld* World = GetWorld();
	if (!World || !NewPlayer || World->GetNetMode() == NM_Client)
	{
		return;
	}

	URewindSubsystem* Rewind = World->GetSubsystem<URewindSubsystem>();
	APawn* Pawn = NewPlayer->GetPawn();
	if (Rewind && Pawn)
	{
		Rewind->RegisterTarget(Pawn);
	}
}
