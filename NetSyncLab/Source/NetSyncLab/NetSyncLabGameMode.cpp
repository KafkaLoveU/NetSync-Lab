// Copyright Epic Games, Inc. All Rights Reserved.

#include "NetSyncLabGameMode.h"

#include "UI/NetSyncDebugHUD.h"

ANetSyncLabGameMode::ANetSyncLabGameMode()
{
	// NetSync-Lab 添加（Phase 5）：挂调试 HUD。
	// 默认 GameMode 是蓝图 BP_ThirdPersonGameMode，父类是本类；蓝图没显式改过 HUDClass，
	// 所以会继承这里的值。若发现 HUD 不出现，先查蓝图是否把 HUDClass 覆盖成了 None。
	HUDClass = ANetSyncDebugHUD::StaticClass();
}
