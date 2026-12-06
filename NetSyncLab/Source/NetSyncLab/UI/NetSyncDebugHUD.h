// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "NetSyncDebugHUD.generated.h"

struct FAttackDebugSummary;

/**
 * 纯 C++ 调试 HUD（Phase 5 方案二：不走 UMG，不需要建 Widget Blueprint、不需要拖控件）。
 *
 * 为什么用 AHUD 而不是 UMG：
 *   调试面板只需要几行字 + 两个球，没有交互、没有动效、不需要排版工具。
 *   用 UMG 要建资产、拖控件、绑事件；用 AHUD 写几行 DrawText 就完事，改内容只改一行字符串。
 *   代价是字体固定、没有圆角背景——调试面板不需要这些。
 *
 * 分工：
 *   - 文字面板：服务器与客户端都画（数据源不同，见 PickSummary）。
 *   - 调试球（历史位置红 / 当前位置绿）：**只在服务器世界画**。这两个点表达的是
 *     「服务器判的位置 vs 世界真实位置」，客户端看到的是插值后的画面，画上去会二次混淆。
 *     所以演示时球出现在 P0 窗口（服务器视角），P1 窗口只看文字。
 *
 * 开关：控制台 `rewind.DebugHUD 0` 关闭（默认 1）。
 */
UCLASS()
class NETSYNCLAB_API ANetSyncDebugHUD : public AHUD
{
	GENERATED_BODY()

public:
	ANetSyncDebugHUD();

	virtual void DrawHUD() override;

private:
	/** 取当前该显示的摘要：服务器读 Subsystem（可能是别的玩家打的），客户端读自己 Pawn 的组件。 */
	const FAttackDebugSummary* PickSummary();

	/** 左上角文字面板。 */
	void DrawPanel(const FAttackDebugSummary& Summary);

	/** 3D 世界里的两个球 + 连线 + 浮字（仅服务器）。 */
	void DrawMarkers(const FAttackDebugSummary& Summary);
};
