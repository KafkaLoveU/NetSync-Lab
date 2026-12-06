// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

/**
 * 跨翻译单元共享的 CVar 声明。
 *
 * 目前只有 rewind.DemoAttackerOffsetX 需要跨 TU：站位逻辑在
 * ANetSyncLabPlayerController::OnPossess 里执行（服务器侧、远程玩家专用钩子），
 * 而 CVar 的定义与默认值集中在 RewindSubsystem.cpp 文件头（demo 装置的参数都放一处）。
 * 写在 .cpp 文件内的 static CVar 在别的 TU 里看不到，直接引用会链接失败。
 * 其余 9 个 demo / 口径 CVar 只在 RewindSubsystem.cpp 内使用，保持 static。
 *
 * 定义（**不带 static**）在 RewindSubsystem.cpp 文件头，默认值与含义也在那里。
 *
 * 也可以改成「通过 URewindSubsystem 的接口取」，但 CVar 只有这里一个定义更直接：
 * 子系统只在服务器创建（ShouldCreateSubsystem 限定了 NetMode != NM_Client），而站位恰好只在服务器跑。
 */
extern TAutoConsoleVariable<float> CVarDemoAttackerOffsetX;
