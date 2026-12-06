# NetSync-Lab

在 Unreal Engine 5.6 里从零实现的**服务器权威 + 历史快照回拨（lag compensation）**命中判定 demo。

不接入任何网络同步框架、不使用 GAS，只用 `UWorldSubsystem` + 快照缓冲 + `UAttackComponent`，把「玩家按下攻击键 → 服务器在几百毫秒后判定」这条链路完整跑通，并用真实链路数据量化证明延迟补偿有效。

---

## 1. 这个项目解决什么问题

网络延迟下，玩家明明瞄准了目标，服务器却在几百毫秒后才处理这次攻击——那时目标已经跑开了。

```
玩家按下（客户端 t=0）        服务器收到（t=RTT）        服务器判定
      │                            │                       │
      │◄────── 上行延迟 ──────────►│                       │
      │                            └── 此刻目标已经不在原处 ──┘
```

不补偿，命中率接近随机；补偿，服务器回到「玩家按下那一刻」的世界状态再判。

**实测对照**（唯一变量 `rewind.LatencyScale`，其余配置完全相同）：

| | 回拨开（`0.001`） | 回拨关（`1e-7`） |
|---|---|---|
| 发数 | 21 | 22 |
| **命中率** | **76.2%**（16/21） | **13.6%**（3/22） |
| 回拨窗口 `back` | 均值 622.9 ms | 恒 100.1 ms（只剩插值窗） |
| 靶子位移 | ≈ ±375 cm | ≈ ±60 cm |

差值 **62 个百分点**。位移 = 靶速 600cm/s × 各自回拨窗，逐发吻合，说明取样的确实是各自回拨时刻的历史位置。

---

## 2. 回拨公式

```cpp
rewind_time = clamp(
    ServerNow - ExactPing * LatencyScale - InterpWindow,
    ServerNow - MaxRewind,
    ServerNow - MinRewind
);
```

| 符号 | 含义 | 本工程取值 |
|---|---|---|
| `ServerNow` | 服务器自建 double 时间轴 | — |
| `ExactPing` | `APlayerState::GetPingInMilliseconds()`，**整段 RTT** | 真实链路取 |
| `LatencyScale` | 毫秒 → 秒，使 `ExactPing × Scale` 等于真实 RTT（秒） | `0.001` |
| `InterpWindow` | 客户端插值窗（它看到的世界比服务器还旧这么多） | `0.100` s |
| `MaxRewind` / `MinRewind` | 快照缓冲长度 / 防回拨到未来 | `1.000` s / `0` |

### 为什么是整段 RTT，不是 RTT/2

`RTT/2` 只在「能拿到命令生成时刻」时才成立（Source 系靠 `CUserCmd` 的 tick 映射）。本项目客户端不上报绝对时间戳（`PLAN.md` §3.4 明确禁止——那是作弊面）。

而服务器手里只有「**收到命令的时刻**」：

```
玩家按下 t=0  ──上行 RTT/2──►  服务器收到 t=RTT/2  ──判定所在此刻──►
```

要回到 t=0，得往回拨 `RTT/2`（上行）+ `RTT/2`（客户端看到的世界本来就旧了半个往返）= **整段 RTT**。

依据链条：`NetConnection.cpp` 的 RTT = `CurrentTime - OutLagTime`（发包到收 ack 的完整往返）→ `NewLag` → `PlayerController::UpdatePing` → `PlayerState::UpdatePing` → `ExactPing`（4 桶约 1 秒滑动平均，单位毫秒）。另有一个独立 ping 探针实测 234.5ms vs 234.0ms 复核一致。

### 算得准不准：定量自检

判据：`(ServerNow − rewind_time) − (ExactPing × Scale × 1000 + InterpWindow × 1000)` 应趋近 0。

43 发（开组 21 + 关组 22）全部 |差值| ≤ **0.05 ms**，远在 ±10ms 判据内。

---

## 3. 攻击指令的可靠性

攻击是**一次性离散事件**，丢包不会自愈——不像移动那样每秒几十个包、丢一个会被后续覆盖。所以：

| 机制 | 实现 |
|---|---|
| 未确认队列 | `TArray<FPendingAttack>` 按 `Seq` 全保留，收到 ack 才删 |
| 周期性重发 | 0.25s 间隔，最多 12 次（3 秒超时丢弃），复用按下时的原始 aim 参数 |
| 幂等 | 服务器窗口去重，同一 `Seq` 只结算一次 |
| 窗口推进 | `ack = SeqWindowBase − 1`（连续已处理的最大值），空洞不会被误 ack |

**实测**：`net PktLoss=20` 下连打 51 发，**51/51 送达**；客户端重发 122 条，服务器拦下 84 条重复包（走「已处理或已过期」分支），**无任何 Seq 被结算两次**。

---

## 4. 结构与职责

```
NetSyncLab/Source/NetSyncLab/
├── Rewind/
│   ├── RewindTypes.h          常量与数据结构的唯一真源
│   ├── RewindCVars.h/.cpp     所有可调参数（不需要改代码重编译）
│   ├── SnapshotBuffer.h       环形快照缓冲（结构体，不是 UCLASS）
│   ├── RewindSubsystem.h/.cpp 快照记录 + 回拨时刻计算 + 历史插值取样
│   └── RewindPingProbe.h/.cpp 独立 ping 探针（标定用，默认关闭）
├── Combat/
│   ├── AttackComponent.h/.cpp 攻击入口 / 服务器校验 / 去重 / 重发 / 判定
│   ├── HitTest.h/.cpp         历史变换上的几何命中判定
│   └── AttackDebugTypes.h     判定摘要（跨 Client RPC 传给 HUD）
├── UI/
│   └── NetSyncDebugHUD.h/.cpp 纯 C++ AHUD 调试面板 + 调试球
├── GameMode/NetSyncGameMode   演示用 GameMode（未启用，仅登记入口）
├── NetSyncLabCharacter        角色：登记快照、触发攻击
└── NetSyncLabPlayerController 远程玩家自动站位
```

### 信任边界（三件事分三个级别）

| 数据 | 来源 | 为什么 |
|---|---|---|
| `aim` 方向 | **客户端上报**，服务器有界校验（与眼位朝向夹角 ≤ 90°） | 服务器没有客户端摄像机的真实朝向；有界校验挡住「报一个打背后」的瞬移甩狙 |
| `origin` | **服务器自己构造**（`GetActorEyesViewPoint()`） | 若信客户端，就能报「墙后起点」隔掩体打人，aim 校验做得再严也白搭 |
| 命中结果 | **只有服务器算**，客户端从不参与 | — |

`GetActorEyesViewPoint()` 在有人类玩家控制器时返回的是 **`ControlRotation`**（准星方向），不是 `ActorRotation`。这一点很关键：本工程角色是 `bUseControllerRotationYaw=false` + `bOrientRotationToMovement=true`（与 UE 官方第三人称模板一致），站着不动时 `ActorForwardVector` 恒为 `(1,0,0)`，用它会将 4.2° 的偏差算成 68°，玩家往侧面一转就误杀。

---

## 5. 调试 HUD

`ANetSyncDebugHUD`（纯 C++ `AHUD`，不走 UMG，不需要建 Widget Blueprint）：

- **文字面板**（两端都画）：`ping` / `back`（回拨了多少毫秒）/ `hit`（中·判定·剔除）/ `deltaY`（判定位置 vs 目标当前位置）/ `aim dev` / `seq`
- **调试球**（只在服务器世界画）：红球 = 服务器判定用的历史位置，绿球 = 目标实际位置，中间一条白线。`SDPG_Foreground` 穿透角色（否则绿球会被目标自己的胶囊包住），`LifeTime=0` 每帧重画所以只保留最新一对

这套可视化能直接呈现一个反直觉现象：**「已离开却判中」**。

开组 39 发命中中，有 **33 发（84.6%）** 的判定位置与实际位置相差超过命中容差 74cm（攻击半径 40 + 胶囊半径 34），最大一发判定在 `Y=430.8` 而目标实际在 `Y=51.9`——**已离开 378.9cm（5 倍容差）仍判命中**。

这不是 bug：服务器判的是 623ms 前的他，而权威坐标从未改变、也不触发和解。这正是所有延迟补偿方案都要付出的代价。

---

## 6. 如何运行

**环境**：Unreal Engine 5.6 + Visual Studio 2022（Windows）

```
1. 右键 NetSyncLab/NetSyncLab.uproject → Generate Visual Studio project files
2. 用 VS 编译 NetSyncLabEditor（或直接双击 .uproject 让编辑器提示编译）
3. 编辑器 → Play 按钮下拉 → Advanced Settings：
     Net Mode       = Play As Listen Server
     Number of Players = 2
4. 点 Play，出现两个窗口：P0 = 主机本地玩家（靶子），P1 = 远程客户端（攻击者）
5. 在 P1 窗口用鼠标瞄准 P0，左键攻击
```

**关键 CVar**（全部可在控制台热调，无需重编译）：

| CVar | 默认 | 说明 |
|---|---|---|
| `rewind.LatencyScale` | `0.001` | 回拨系数（`ExactPing` 毫秒 → 秒）。设为 `0` 即关闭回拨 |
| `rewind.DemoRttMs` | **`100`** | **默认 `100` = 用固定 100ms 覆盖真实 ping**（demo 模式）。要看真实链路必须设 `-1`；`>=0` 时完全不读 `ExactPing` |
| `rewind.DemoDrive` | `0` | `1` = 让靶子以固定速度沿 Y 往返（自动化对照实验用，会抢玩家控制权） |
| `rewind.DemoDriveSpeed` / `DemoDriveRange` | `600` / `600` | 靶速（cm/s）/ 往返半幅（cm） |
| `rewind.DemoFakeAttack` / `DemoAttackInterval` | `0` / `2.0` | 自动攻击装置：`1` 开启，每 `2.0` 秒打一发（标定用，不需要人手点） |
| `combat.AttackRange` / `AttackRadius` | `300` / `40` | 攻击射程 / 形状半径（cm）。靶子振幅 ±600 时最远 632cm，标定期要放大到 700 |
| `rewind.DebugHUD` | `1` | `0` 关闭调试面板与调试球 |
| `net PktLag` / `PktLoss` / `PktOrder` / `PktDup` / `PktLagVariance` | — | 在 **P1 窗口**设置，P0 是本地玩家不受网络模拟影响 |

> ⚠️ **默认配置下 `rewind.DemoRttMs = 100`，是模拟延迟而不是真实链路。** 上面第 1 节那组 76.2% / 13.6% 对照是 `DemoRttMs = -1` + `net PktLag=500`（≈522ms RTT）跑出来的。想看真实网络表现，记得两条都改。

---

## 7. 已知简化

以下是**刻意不做**的部分，不是遗漏。真实工程落地时需要逐条替换。

1. **命中判定是纯几何距离，不查物理场景。** 目标中心到「眼位 + aim × 射程」线段的最短距离 ≤ 攻击半径 + 胶囊半径即判命中。因此**掩体挡不住攻击**。真实工程要对历史位置做 shape query 或射线检测——但历史变换不在物理场景里，需要维护「历史碰撞代理」，成本远高于本 demo 的定位。
2. **没有攻击动画、没有武器、没有伤害系统。** `hit=1` 目前只是一行日志和一个面板数字。真实工程要接动画通知、Animation Montage、Gameplay Ability 与血量结算。
3. **TPS 视差未处理。** `origin` 用角色眼位、`aim` 用摄像机朝向，两者不在同一点（第三人称摄像机在弹簧臂末端，距角色约 400cm），近距离目标会出现「准星对的和射线走的不是一条线」。本 demo 把靶子放远（视差随距离迅速减小）绕开这一层。真实工程要从摄像机打一条准星射线，再重定向到枪口/眼位。
4. **攻击方向跟准星，角色本体不出招转向。** 这是「射击式朝向分离」：准星决定攻击方向，身体朝向跟移动方向（与 UE 官方模板同款）。近战动作游戏通常会在出招瞬间把角色转向攻击方向，或做锁定目标；本 demo 无攻击动画，视觉上不存在「身体朝前、刀往侧后挥」的问题，故不做。
5. **整段 active 窗口共用一个 `rewind_time`。** 技能开始时服务器算一次，整段窗口共用。连续技 / 多段攻击需要每段各算一次。
6. **`ExactPing` 是约 1 秒的 4 桶滑动平均，不是瞬时 RTT。** 延迟突变时会滞后。本 demo 只做固定延迟演示，不建模这个滞后；标定时必须 `PktLagVariance=0`。
7. **碰撞体固定站立胶囊。** 蹲伏、变形时半径与半高会变化，快照需要记录当帧尺寸并参与两帧插值。本 demo 不做蹲伏，简化为固定尺寸。
8. **只支持 2 个玩家，P0 是主机本地玩家。** P0 攻击时回拨量恒为 0——这不是 bug，本地玩家看到的就是实时世界（`back` 只剩插值窗）。因此演示固定「P1 攻击 / P0 当靶子」；若要 P0 也参与补偿验证，需要改用专用服务器（DS）模式。

补充两条实现层面的简化：

- **目标复制频率带来的额外陈旧不建模。** 目标 Pawn 保持引擎默认的高复制频率（`NetUpdateFrequency` 默认 100、自适应降频默认关闭），这一层的系统性偏差不计入公式。
- **独立 ping 探针的 RTT 含 ≤1 帧应用开销。** 探针「收到 Probe 当帧回 Pong」实际跨 ≥1 帧（16~33ms），`T1−T0` 系统性偏大，只用来判 ping 语义的量级，不做精确值。

---

## 8. 文档

| 文件 | 内容 |
|---|---|
| `PLAN.md` | 技术规格真源：公式、全部常量与阈值、分阶段验收判据、风险清单 |
| `CHANGES.md` | 改动台账：每次改动的原因、验证结果、踩过的坑 |
| `方案-Phase3延迟补偿落地.md` | 逐步落地记录：代码骨架、标定过程、Phase 4 对照实测 |

---

## 9. 已知限制说明

- `Content/` 包含 Unreal Engine 第三人称模板资源，遵循 Unreal Engine EULA。
- 本项目为学习与技术验证用途，不含商业资产。
