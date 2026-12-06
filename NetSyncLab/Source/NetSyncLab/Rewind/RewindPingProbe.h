// NetSync-Lab 自写代码（非 Epic 模板文件）。规格真源：D:\UE\NetSync-Lab\PLAN.md

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "RewindPingProbe.generated.h"

/**
 * 标定用往返探针（方案 §3.8，使用在 §5 阶段一）：服务器用自身单一时钟测远程客户端的 RTT。
 *
 * 为什么必须自己写、不能复用 PlayerState::GetPingInMilliseconds()：
 * 它和 ExactPing 就是同一条链路，拿它去反解 LatencyScale 会退化成恒等式，永远算出 1/2000，
 * 「测了等于没测」（PLAN §5）。所以自建一对 RPC，且**两端时刻都用服务器时钟**，
 * 这样没有跨机器时钟同步问题，也绕开了 net.PktLag 的方向语义。
 *
 * 挂在 ANetSyncLabPlayerController 构造函数里（PC 天然持有 NetConnection，Client RPC 最稳）。
 * 只在标定期启用（rewind.PingProbe 1）；标定完成、LatencyScale 写回 RewindTypes.h 后整块可删。
 *
 * 精度说明：客户端「收到就回」，仍跨 ≥1 帧（16~33ms），结果**系统性偏大**——
 * 只用来判「ExactPing 是 RTT 还是 RTT/2」这个量级问题，不当精确延迟值。
 */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class NETSYNCLAB_API URewindPingProbe : public UActorComponent
{
	GENERATED_BODY()

public:
	URewindPingProbe();

	/** 服务器调用：向本组件的 owning client 发一次探针。非服务器 / 无连接时静默跳过。 */
	void SendProbe();

	/** 样本中位数（毫秒）。无样本返回 -1。 */
	double GetMedianRttMs() const;

	int32 GetSampleCount() const { return Samples.Num(); }

private:
	/** 服务器 → 拥有者客户端，把服务器时刻 T0 带过去。 */
	UFUNCTION(Client, Reliable)
	void ClientPingProbe(double T0);
	void ClientPingProbe_Implementation(double T0);

	/** 客户端 → 服务器，把 T0 原样带回（不要回客户端自己的时间，那就跨时钟了）。 */
	UFUNCTION(Server, Reliable)
	void ServerPongProbe(double T0);
	void ServerPongProbe_Implementation(double T0);

	/** 服务器侧样本（秒）。两端时刻都取自服务器时钟，同源可比。 */
	TArray<double> Samples;

	static constexpr int32 MaxSamples = 16;
};
