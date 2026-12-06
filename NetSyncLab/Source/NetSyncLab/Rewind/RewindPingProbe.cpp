// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#include "Rewind/RewindPingProbe.h"

#include "Net/UnrealNetwork.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

URewindPingProbe::URewindPingProbe()
{
	PrimaryComponentTick.bCanEverTick = false;

	// 与 UAttackComponent 同理：组件自身不复制，Server/Client RPC 会被静默丢弃。
	SetIsReplicated(true);
}

void URewindPingProbe::SendProbe()
{
	const AActor* Owner = GetOwner();
	if (!Owner || !Owner->HasAuthority())
	{
		return;
	}

	// 主机本地玩家（P0）没有 NetConnection，RTT 恒 0，测了只会污染中位数。
	if (!Owner->GetNetConnection())
	{
		return;
	}

	// 用 FPlatformTime::Seconds()（单调真实时钟，double）而不是 World->GetTimeSeconds()：后者跟的是游戏世界时间轴，
	// 暂停 / 时间膨胀时会走样；探针量的是真实的网络往返，不该跟着游戏时间伸缩。（UE 5.6 的 GetTimeSeconds()
	// 本身也是 double，精度不是理由。）
	// 关键是「单一时钟」——两端都用服务器这个 T0 基准，没有跨机器同步问题，
	// 这正是这条路能绕开 net.PktLag 方向语义的原因（PLAN §5）。
	const double T0 = FPlatformTime::Seconds();
	ClientPingProbe(T0);
}

void URewindPingProbe::ClientPingProbe_Implementation(double T0)
{
	// 「收到就回」，不做任何处理、不加条件（PLAN §5）。
	// 注意仍跨 ≥1 帧（16~33ms），结果系统性偏大 —— 只用它判量级，不当精确延迟值。
	ServerPongProbe(T0);
}

void URewindPingProbe::ServerPongProbe_Implementation(double T0)
{
	const double Rtt = FPlatformTime::Seconds() - T0;

	// 丢异常样本：负数 = 时钟异常；> 2s = 丢包重传或客户端卡死。
	if (Rtt <= 0.0 || Rtt > 2.0)
	{
		return;
	}

	Samples.Add(Rtt);
	if (Samples.Num() > MaxSamples)
	{
		Samples.RemoveAt(0);
	}
}

double URewindPingProbe::GetMedianRttMs() const
{
	if (Samples.Num() == 0)
	{
		return -1.0;
	}

	TArray<double> Sorted = Samples;
	Sorted.Sort();
	return Sorted[Sorted.Num() / 2] * 1000.0;
}
