// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "NetSyncLabPlayerController.generated.h"

class UInputMappingContext;
class UUserWidget;
class URewindPingProbe;
class URewindSubsystem;

/**
 *  Basic PlayerController class for a third person game
 *  Manages input mappings
 */
UCLASS(abstract)
class ANetSyncLabPlayerController : public APlayerController
{
	GENERATED_BODY()

public:

	ANetSyncLabPlayerController(const FObjectInitializer& ObjectInitializer);

	/** 标定用往返探针（方案 §3.8）。默认子对象，在构造函数里建，BP 子类自动继承。 */
	URewindPingProbe* GetRewindPingProbe() const { return PingProbe; }

protected:

	/** Input Mapping Contexts */
	UPROPERTY(EditAnywhere, Category ="Input|Input Mappings")
	TArray<UInputMappingContext*> DefaultMappingContexts;

	/** Input Mapping Contexts */
	UPROPERTY(EditAnywhere, Category="Input|Input Mappings")
	TArray<UInputMappingContext*> MobileExcludedMappingContexts;

	/** Mobile controls widget to spawn */
	UPROPERTY(EditAnywhere, Category="Input|Touch Controls")
	TSubclassOf<UUserWidget> MobileControlsWidgetClass;

	/** Pointer to the mobile controls widget */
	TObjectPtr<UUserWidget> MobileControlsWidget;

	/**
	 * 往返探针组件。必须带 UPROPERTY：默认子对象由 UPROPERTY 引用保活，
	 * 否则会被 GC 掉、RPC 变成对着野指针发。
	 */
	UPROPERTY(VisibleAnywhere, Category = "Rewind")
	TObjectPtr<URewindPingProbe> PingProbe;

	/** Gameplay initialization */
	virtual void BeginPlay() override;

	/** 服务器侧、拿到 Pawn 时触发：远程玩家的 Pawn 放到演示站位。本地玩家（P0，靶子）不挪。 */
	virtual void OnPossess(APawn* InPawn) override;

	/** Input mapping context setup */
	virtual void SetupInputComponent() override;

};
