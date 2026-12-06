// Copyright Epic Games, Inc. All Rights Reserved.


#include "NetSyncLabPlayerController.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "InputMappingContext.h"
#include "Blueprint/UserWidget.h"
#include "NetSyncLab.h"
#include "Rewind/RewindPingProbe.h"
#include "Engine/World.h"
#include "Rewind/RewindSubsystem.h"
#include "Widgets/Input/SVirtualJoystick.h"

ANetSyncLabPlayerController::ANetSyncLabPlayerController(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// 标定用往返探针（方案 §3.8）。放 PC 而不是 Pawn：PC 天然持有 NetConnection，
	// Client RPC 最稳；而且 P1 的 Pawn 由 BP_ThirdPersonCharacter 决定，PC 这条链更短。
	PingProbe = CreateDefaultSubobject<URewindPingProbe>(TEXT("RewindPingProbe"));
}

void ANetSyncLabPlayerController::BeginPlay()
{
	Super::BeginPlay();

	// only spawn touch controls on local player controllers
	if (SVirtualJoystick::ShouldDisplayTouchInterface() && IsLocalPlayerController())
	{
		// spawn the mobile controls widget
		MobileControlsWidget = CreateWidget<UUserWidget>(this, MobileControlsWidgetClass);

		if (MobileControlsWidget)
		{
			// add the controls to the player screen
			MobileControlsWidget->AddToPlayerScreen(0);

		} else {

			UE_LOG(LogNetSyncLab, Error, TEXT("Could not spawn mobile controls widget."));

		}

	}
}

void ANetSyncLabPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();

	// only add IMCs for local player controllers
	if (IsLocalPlayerController())
	{
		// Add Input Mapping Contexts
		if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetLocalPlayer()))
		{
			for (UInputMappingContext* CurrentContext : DefaultMappingContexts)
			{
				Subsystem->AddMappingContext(CurrentContext, 0);
			}

			// only add these IMCs if we're not using mobile touch input
			if (!SVirtualJoystick::ShouldDisplayTouchInterface())
			{
				for (UInputMappingContext* CurrentContext : MobileExcludedMappingContexts)
				{
					Subsystem->AddMappingContext(CurrentContext, 0);
				}
			}
		}
	}
}

void ANetSyncLabPlayerController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);

	// 站位只在服务器、只对远程玩家做。OnPossess 是服务器侧函数（客户端不调），Role 检查只是兜底。
	// 不用 PostNetInit：它由 Actor 通道首次打开时在**客户端**触发，服务器侧根本不走。
	if (!InPawn || IsLocalController() || !HasAuthority())
	{
		return;
	}

	UWorld* World = GetWorld();
	URewindSubsystem* Rewind = World ? World->GetSubsystem<URewindSubsystem>() : nullptr;
	if (Rewind)
	{
		Rewind->PlaceAttackerAtStation(this);
	}
}
