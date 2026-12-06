// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "NetSyncGameMode.generated.h"

/**
 * rewind 演示专用 GameMode（PIE Listen Server + 2 玩家；P1 攻击 / P0 当靶子）。
 *
 * 刻意不叫 ANetSyncLabCharacter 的近亲名，避免与模板 abstract 类混淆。
 * 本类只做演示关卡的入口约定，不接管 CMC 移动（移动由 CMC 全权负责）。
 *
 * **当前未启用**（2026-12-04 用 MCP get-class-hierarchy 实测）：BP_ThirdPersonGameMode 的父类是模板的
 * ANetSyncLabGameMode，不是本类。所以这里的 BeginPlay / PostLogin 都不会执行——下面的登记只是备用入口，
 * 实际的快照登记在 ANetSyncLabCharacter::BeginPlay 里（角色自己登记，不依赖 GameMode）。
 * 要启用本类，把 BP_ThirdPersonGameMode 的父类改成它即可（未做）。
 */
UCLASS()
class NETSYNCLAB_API ANetSyncGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ANetSyncGameMode();

	virtual void BeginPlay() override;

	/** PlayerController 登录时把 Pawn 登记进快照缓冲。 */
	virtual void PostLogin(APlayerController* NewPlayer) override;
};
