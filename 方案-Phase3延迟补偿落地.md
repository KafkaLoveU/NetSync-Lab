# Phase 3 延迟补偿落地完整方案

- 版本：**v16.3**（2026-12-06，补 §5.6 aim 夹角校验的「不误杀」实机验证：13 发 0 超限 PASS，并实测印证基准朝向必须取眼位而非 `GetActorForwardVector`）。上一版 v16.2（2026-12-05，补记 Phase 4 开/关回拨对照实测：开 76.2% vs 关 13.6%，证明延迟补偿生效；结论与数值不变）
- 状态：**Step 0、Step 1 已落地并编译通过（2026-11-29）**；Step 2 的 `DebugAttackDriver` 已作废（真实攻击 `IA_Attack` + 左键接通，站位改自动）；**Step 3 已跑完（阶段一探针定行 = `ExactPing ≈ RTT`；阶段二三轮命中率判别力不足未证伪）；Step 4 系数已定稿 `0.001` 并编译通过（2026-12-05 用户拍板按架构推导定，非命中率实测强判据）；**Phase 4 开/关回拨对照已实测通过（开 76.2% vs 关 13.6%，见 §5.5）**
- 配套阅读：`待评审-延迟补偿口径争议.md`（已于 2026-12-04 删除——争议已全部落地，备份见 CHANGES）、`PLAN.md v6.5`（**标定路线以 §5 为准，本方案的 §5 是对它的补强不是替代**）
- v15 → v16、v14 → v15、v13 → v14、v12 → v13 的修订明细见 §11（"修订记录"）

---

## 0. 一句话结论

回退量口径 = **`RTT + I`**（不是 `RTT/2 + I`）。落地方式 = **把系数从「单程系数」改成「整段 RTT 系数」，并更名 `PingScale` → `LatencyScaleUncalibrated`**。

**取值不在这句里预定**——行由 `ExactPing` 的语义定、列由回拨基准点定（§5 阶段一探针 / 阶段二扫描是当时的取证流程）。**事后补充的证据层级（2026-12-05）**：行其实 UE 5.6 源码就能定——`NetConnection.cpp` 的 `RTT = CurrentTime − OutLagTime`（完整往返）→ `UpdatePing` → `ExactPing`，官方 API 文档只给「毫秒」不给定向语义；探针实测 234.5 vs 234.0ms 只是复核、非必需。列靠 §3.4② 架构推导（禁客户端时间戳 → 基准只能 `S_recv`）。二维表四格（`0.0005` / `0.001` / `0.002`，`0.001` 占两格、物理结论相反）与判据保留作记录，不因源码发现而删除。
另：代码侧**不是「结构不改」**——v13 拆了 3 个 CVar、新增往返探针 3 个文件、`checkf` 改 Error + 早退，改动面见 §9「**9 个文件（6 改 + 3 新增）**」。

但这个改动今天改上去**看不到任何效果**：取 ping 的地方硬编码 `0.0`（`0 × 任何 scale = 0`），判定体是空的。所以必须按 Step 0→1→2→3→4 顺序走，**Step 1 之前不要碰口径数值**。

### v3 的两条核心修正

**① 致命：单旗标双职责，Step 2 与 Step 3 互斥（v1/v2 的设计根本不成立）**

`bDemoAutoAttack` 同时控制两件毫不相干的事：

| 位置 | 职责 |
|---|---|
| `RewindSubsystem.cpp:71` | 登记 Pawn + 驱动靶子往返 + 定时假攻击（**物理装置**） |
| `URewindSubsystem::ComputeRewindTime()` 的 demo 分支 | 走 demo 固定延迟，绕过 `AttackerPingMs × Scale`（**计算路径**） |

Step 2 要求靶子移动（标志须为真），Step 3 要求走真实 `ping × scale`（标志须为假）→ **互斥**。

后果很硬：为了靶子动而保持标志为真，`ComputeRewindTime` 永远用 `DemoOneWayLatencyMs`（一个手填常数），`rewind.LatencyScale` 的三个值**全都不参与计算** → 三组命中率完全相同 → 落进「三组都偏高」分支 → 白跑一轮。

**v2 曾把「拆这个开关」列进 scope 边界（不做），理由是「用 `DemoAttackIntervalSeconds = 999` 规避」——那个规避只能关掉假攻击，关不掉「绕过真实 ping」。v2 的判断是错的，v3 已撤回并改为拆分。**

**② 硬：`UAttackComponent` 在 C++ 里没有任何挂载点**

全工程 grep `AttackComponent`，除自身 `.h/.cpp` 外 **0 命中**。它要么在蓝图里手工挂的，要么根本没挂。若没挂，Step 1 的「接通判定体」永远没有调用者，整套方案从上到下都是空转。

同理 `ANetSyncLabPlayerController` 是 `UCLASS(abstract)`，是否被 `BP_ThirdPersonGameMode.PlayerControllerClass` 使用也未核实。

**v3 因此新增 Step 0（挂载核查），并把这套「完美玩家模型」的落点从 PlayerController 改到角色身上**（`BP_ThirdPersonCharacter` 确认是 `ANetSyncLabCharacter` 子类且确认在用）。

### v4 的核心修正（1 条硬）

**③ 硬：`aim` 取 `GetActorLocation()` 会引入 `v × I` 的系统性偏差，吃掉 B 组的命中余量**

v3 为避免「Mesh 原点在脚底、低约 88cm」，把自动攻击的 aim 从 `GetMesh()->GetComponentLocation()` 改成 `Target->GetActorLocation()`。前半句（Mesh 在脚底）成立，**结论错**。

引擎源码 `CharacterMovementComponent.cpp:8366/8397`（`SmoothClientPosition`）显示：网络平滑只作用在 **Mesh 的相对位置**（`BaseTranslationOffset + MeshTranslationOffset`），而 **Capsule（= `GetActorLocation()`）是直接跳到最新复制值的**。所以：

| 取法 | 拿到的是 | 玩家屏幕上看到的 |
|---|---|---|
| `GetActorLocation()` | 最新复制值（**未平滑**） | 屏幕上是 Mesh（平滑后，滞后 `SmoothLocationTime` ≈ 0.1s） |
| `GetMesh()->GetComponentLocation()` | 平滑后位置 + 脚底偏移（≈ -88cm） | ✅ 就是屏幕上那个 |

用 `GetActorLocation()` 瞄准，等于瞄「比玩家实际看到的**更新** `I`」的位置；服务器回退 `RTT + I` 后，判定点比 aim 旧 `v × I = 600 × 0.1 = 60cm`，74cm 容差只剩 14cm 余量。**严重程度按实际算，别夸大——见下段。**

自洽佐证：公式里的 `I`（`InterpWindowDemo = 0.1s`）正好等于 CMC 的 `NetworkSimulatedSmoothLocationTime` 默认值（0.1s，`CharacterMovementComponent.cpp:704`）——**aim 必须取含平滑的位置，`I` 才对应得上**。（`ListenServerNetworkSimulatedSmoothLocationTime = 0.04s` 只在组件 NetMode 为 `NM_ListenServer` 时生效，见 `:12088`；本项目 P1 客户端是 `NM_Client`，走 0.1s。）

**严重程度按实际算，别夸大**：`ping = 500ms` 时，用胶囊位置瞄准会让 B 组残差 60cm（容差 74cm，余量 14cm）但**仍然命中**；A 组残差 90cm，**仍然脱靶**——所以不会「判反」。判反的阈值是 `v × |D_down − I| < 74cm`，即 `RTT < 447ms`。真正的危害是 **B 组余量从 74cm 掉到 14cm**：平滑偏移本身有锯齿（每包 +20cm 再指数衰减，稳态在 50~70cm 之间摆、±10cm），叠上 aim 量化 5.5cm 就吃掉这点余量 → B 组命中率掉到 90% 以下，看起来像「判别力不足」。

v4 修法：**Mesh 位置 + 胶囊半高**，既含平滑、又回到胶囊中心（详见 §4.0）。

### v13 的核心修正（2 条，都是「把 PLAN 的设计改回来了」）

**④ 硬：曾把「标定哨兵」删掉、默认值改成 `0.001`，等于预设结论**

v1~v12 的理由是「已有默认值 + Step 3 会实测，哨兵历史使命结束」。这是**时序颠倒**：PLAN 的路线是「先标定 → 再定死」，哨兵保护的正是「标定还没做」这段。先填 `0.001` 等于把要保护的状态提前消掉，哨兵当然显得多余。

后果不是理念问题：`PLAN §3.3.1 / §9` 现在明确列的是**四种**同症状故障（①二次减半、②取错 P0 的 ping、③延迟补偿本身没生效、④哨兵漏检），删掉哨兵就等于把 ④ 永久打开——不崩、不报警，只是命中率偏低；直接填默认值绕过检查表现一模一样。而现有代码 `URewindSubsystem::ComputeRewindTime()` 的 `checkf(PingScale > 0.0, ...)` 本来就是活的，删掉等于拆门禁。

v13 修法：**哨兵保留**（更名 `LatencyScaleUncalibrated`），首次使用处从 `checkf` 改成 **Error + 早退**（`PLAN §3.3.1` 明确要求，因为 `checkf` 在 Shipping 会被移除）。详见 §3.1 / §3.2。

**⑤ 硬：漏掉了 PLAN §5 的「服务器自测往返 RTT」探针，导致 Step 3 变成单层扫描**

`PLAN §5` 要求用独立 RPC（`ClientPingProbe` → `ServerPongProbe`）以服务器单一时钟测 RTT，且**严禁复用 `GetPingInMilliseconds()`**（同源会退化成恒等式）。v1~v12 一个字都没提，把标定整个换成了「命中率三点扫描」，且没写这是替换。

后果：`0.001` 在 §1.4 的二维表里落在**两格**（「往返 + `S_recv`」与「单程 + `T_c`」），命中率分不出是哪一格，而 `PLAN §3.4` 要不要推翻全看这个。也就是说——**最可能出现的正确答案，恰好是单层扫描无法判读的那个**。

v13 修法：新增 §3.8 探针组件，§5 改成两阶段（探针定「行」→ 扫描定「列」）。两层互补、不互相替代。

---

## 1. 已收敛的技术前提

### 1.1 公式与基准点

符号（服务器侧视角）：

| 符号 | 含义 |
|---|---|
| `T_c` | P1 玩家按下开火键的本地时刻 |
| `D_up` | P1 → 服务器 单程延迟 |
| `S_recv` | 服务器收到 `ServerAttack` 的时刻 = 代码里的 `ServerTimeSeconds` |
| `D_down` | 服务器 → P1 单程延迟 |
| `I` | 客户端**视觉滞后**（= CMC 网络平滑时间）。本项目 P1 客户端用 `UCharacterMovementComponent::NetworkSimulatedSmoothLocationTime`（默认 0.1s，`CharacterMovementComponent.cpp:704`）；`ListenServerNetworkSimulatedSmoothLocationTime`（0.04s，`:706`）只在组件 NetMode 为 `NM_ListenServer` 时生效（`:12088`），客户端组件是 `NM_Client`，所以走 0.1s，与 `InterpWindowDemo` 一致 |
| `RTT` | `D_up + D_down` |

P1 屏幕上画的是 `T_c − D_down − I` 时刻的世界：

```
S_view = T_c − D_down − I
       = (S_recv − D_up) − D_down − I        // 因为 T_c = S_recv − D_up
       = S_recv − RTT − I

回退量 = S_recv − S_view = RTT + I
```

**关键不在加法，在基准**：`S_recv` 是「收到命令」的时刻，它比玩家按下的 `T_c` 又晚了 `D_up`。以收到时刻为基准，就得把上行也补回来。

反过来验证：若基准换成 `T_c`（服务器知道命令生成时刻），则 `回退量 = T_c − S_view = D_down + I`，对称假设下 `= RTT/2 + I` —— 正是 `PLAN §3.4` 的写法。**同一个物理量的两种写法，差的就是基准点。**

### 1.2 为什么 PLAN 写的是 RTT/2

`PLAN §3.4` 的 `clamp(ServerNow − RTT/2 − I, ...)` 成立的前提是：服务器能拿到「命令**生成**时刻」`T_c`。

本项目拿不到：`ServerAttack(int32 Seq, float LerpMilliseconds, FVector_NetQuantizeNormal Aim)` 没有时间戳参数，且 `PLAN §3.4` 明令禁止客户端上报时间戳（客户端可控的量不能作为回拨依据）。基准只能退到 `S_recv`，公式随之变成 `RTT + I`。

两式恒等可验证：

```
(S_recv − RTT/2) − RTT/2 − I = S_recv − RTT − I
```

### 1.3 A / B 方案，选 A

|  | A：改语义为全程 | B：客户端上报 `ClientViewAgeMs` |
|---|---|---|
| 改动量 | `PingScale 1/2000 → 1/1000` + 改名 | RPC 加参数、客户端算 age、规格改一章 |
| 与 PLAN 冲突 | `PLAN §3.4` 数值要改 | **`PLAN §3.4` 禁客户端报时间戳，直接违规** |
| 精度 | 取决于 `ExactPing` 是否等于真实 RTT（含 4 桶平滑滞后），**与上下行如何分配无关** | 精确 |
| 净收益 | — | 仅 10~20ms 级别（`PktLag` 对称时几乎为零） |

选 A。

**为什么 A 不需要上下行对称假设**：A 的目标是让 `LatencySeconds = D_up + D_down`（一个和），而对称假设只在「把和拆成 `RTT/2`」时才需要 —— 那是旧公式的事，A 恰好绕开了。

**A 的精度真正的威胁是两处**：

1. `ExactPing` 是 4 桶约 1 秒的滑动平均，与瞬时 RTT 有滞后 → 标定时必须 `net.PktLagVariance = 0` 并等 ≥ 2 秒
2. **`net.PingExcludeFrameTime` 若为 1**，`ExactPing` 会从 RTT 里扣掉服务器帧时间（`NetConnection.cpp:2912`），系统性低估 → 必须确认为 `0`（引擎默认值就是 0）

**A 的两个遮蔽事实（必须记住）**：

1. `AttackerPingMs` 硬编码 `0.0`，`0 × 任何 Scale = 0`，所以现在只改 `PingScale` 在真实链路里**完全无效果**。A 必须绑 P1（取 ping）+ P2（接通判定）才有可观测结果。
2. `PLAN §5` 把「绕过 `PingScale`」列为「备选路线（本次不走）」，A 是**改规格**，必须用 Step 3 的数据支撑。

### 1.4 Scale 数值 ≠ ping 语义（v1 的硬错）

代码是 `LatencySeconds = ExactPing_ms × Scale`，目标恒为 `LatencySeconds = 真实 RTT（秒）`。

**两个独立事实**：

- **事实甲**：`ExactPing` 是什么语义（RTT？单程？）
- **事实乙**：回退公式取哪一版（`RTT + I` 还是 `RTT/2 + I`）

把甲代入「需要多少 Scale」：

| `ExactPing` 语义 | 目标 `LatencySeconds` | 需要的 Scale |
|---|---|---|
| RTT（ms） | `ping / 1000` | **`0.001`** |
| 单程（ms，= RTT/2） | `2 × ping / 1000` | **`0.002`** |

反过来看三个候选值各自的含义：

| Scale | `LatencySeconds` | 若 ping = RTT | 若 ping = 单程 |
|---|---|---|---|
| `0.0005` | `ping/2000` | `RTT/2` ← **旧公式** | `RTT/4` ← 无意义 |
| `0.001` | `ping/1000` | `RTT` ← **正确** | `RTT/2` ← 旧公式 |
| `0.002` | `ping/500` | `2RTT` ← 过补偿 | `RTT` ← **正确** |

**两条结论**：

1. `0.0005` 的正确标签是「**ping 当 RTT 但用旧公式**（回退只有真实往返的一半）」，**不是**「ping 当单程」。
2. 三点扫描是**一条单调扫描**，不是三个独立假设：`0.0005 → 0.001 → 0.002` 让 `LatencySeconds` 单调递增，命中率必在某一端出现峰值。**若只求「拿到能打中的数值」，不需要先判定 ping 语义**——取命中率最高的那个就是答案。

   **但这只解决「能打中」，不解决「说得清为什么能打中」**（v13 补充）：`0.001` 同时对应两个组合——「ping 是 RTT + 全程口径」与「ping 是单程 + 旧公式口径」。前者意味着 `PLAN §3.4` 要推翻、后者意味着要保留，**结论完全相反**，而命中率分不出是哪一个。所以 §5 加了阶段一：先用探针把 ping 语义定死，候选从 3 个缩到 2 个，再扫。

**Step 3 的候选池仍然是这三个值**（`0.0005` / `0.001` / `0.002`），但按 §5 的两阶段流程，阶段二只扫其中两个——被排除哪个由阶段一的结论决定。

### 1.5 判别基数

两次扫描之间的位移差 = `v × Δ(LatencySeconds)`：

| 对比 | `Δ LatencySeconds` | `v = 600` 时位移差 | `ping = 500ms` 时 |
|---|---|---|---|
| `0.0005` vs `0.001` | `ping/2000` | `0.3 × ping_ms` cm | **150cm** |
| `0.001` vs `0.002` | `ping/1000` | `0.6 × ping_ms` cm | 300cm |

最紧的一对是 `0.0005` vs `0.001`，需要 `0.3 × ping_ms > 74cm` → **`ping > 246ms`**。取 `ping ≥ 500ms` 留 2 倍余量。

### 1.6 `I` 的偏差对结论的影响（降风险，别为它返工）

`I` 有两类**常数**偏差源：

| 偏差源 | 量级（`ping = 500ms`） | 折成 `ΔScale = ΔI / ping` |
|---|---|---|
| 代码里的 `I` 与真实平滑时间不一致（如实际 0.1 却用了 0.05） | `ΔI = 0.05s` | `0.0001` |
| 最新复制值比服务器当前时刻还晚 `Δs/2`（30Hz ≈ 16ms） | `ΔI = 0.016s` | `0.00003` |

候选 Scale 之间的间距是 `0.0005`，上面两项分别是它的 **1/5** 和 **1/16**（小 5~16 倍）→ **偏差会被 Scale 拟合吸收**：

- **不影响「哪个 Scale 命中率最高」**，只影响对 Scale 的语义解释；
- 所以自检日志里 `MaxHoriz` 略小于 `v × I`（如 50cm vs 60cm）**属正常**，不必回头查；
- **适用范围**：该结论要求 `|ΔI| ≲ 120ms`。因为胜出组要命中需要 `v × |ΔI| < 74cm`，`v = 600` 时即 `|ΔI| < 123ms`。超出这个量胜出组也会脱靶，落进「整体偏低」分支去查别的原因；
- **真正需要排查的只有两端**：`MaxHoriz` 探底（平滑没开 / `I` 传成 0，对应 §4.0 判据里的 `r < 0.1`），或明显超过 `v × I`（另有增益）。

---

## 2. Step 0 — 挂载核查（**2026-11-28 引擎实测完成，C0-1 已修复**）

**目的**：确认 Step 1 的代码有调用者。全工程 grep `AttackComponent` 除自身文件外 0 命中，这件事必须先落地。

**核查手段**：编辑器已启动（PID 57448），`yes-ue-mcp` 1.19.2 在 `http://127.0.0.1:8767/mcp` 存活，走 MCP JSON-RPC 调引擎工具（`query-blueprint` / `query-level` / `query-asset` / `get-class-hierarchy` / `query-blueprint-graph` / `run-python-script`）。原始输出曾存于 `_step0_result*.txt`（**2026-11-28 核查完已清理**，结论已固化在下面的结果表；取数方法见 `CHANGES.md` 的 MCP 调用记录）。

### 2.1 结果表

| # | 查什么 | 实测结果 | 判定 |
|---|---|---|---|
| **C0-1** | `BP_ThirdPersonCharacter` 上有没有 `AttackComponent` | BP 自己的组件数 = **0**；父类 `ANetSyncLabCharacter` 构造函数只建 `CameraBoom` + `FollowCamera`；`query-asset *Attack*` = **0 个资产**；事件图只有 `EventGraph`（4 个 `K2Node_Event` + 4 个 `K2Node_CallFunction`，全是触屏接口）+ 空的 `UserConstructionScript`，**无 `AddComponent` 节点** | ❌ 不通过（硬闸）→ ✅ **2026-11-28 已修复**：`ANetSyncLabCharacter` 构造函数加 `CreateDefaultSubobject<UAttackComponent>`，编译 `Result: Succeeded`，引擎实测 CDO 组件数 6→7、`replicates=True` |
| **C0-2** | `BP_ThirdPersonGameMode.PlayerControllerClass` 指向谁 | `PlayerControllerClass` = `/Game/ThirdPerson/Blueprints/BP_ThirdPersonPlayerController.BP_ThirdPersonPlayerController_C`；该 BP 父类 = `ANetSyncLabPlayerController`（C++，`is_abstract=true`）；BP 自身默认值覆盖数 = 0 | ✅ `ANetSyncLabPlayerController` 的 BP 子类**确实在用** → §4.0 的 PlayerController 落点**技术上可行**，但**仍选角色落点**（理由见 2.3） |
| **C0-3** | 当前 GameMode | WorldSettings 的 `DefaultGameMode` = `/Game/ThirdPerson/Blueprints/BP_ThirdPersonGameMode.BP_ThirdPersonGameMode_C`；项目设置 `game_default_map` = `/Game/ThirdPerson/Lvl_ThirdPerson`（与编辑器启动图一致） | ✅ 就是 `BP_ThirdPersonGameMode`，它的父类是 `ANetSyncLabGameMode` |
| **C0-4** | `PostLogin` 是否登记 Pawn | `ANetSyncGameMode::PostLogin()` 调 `RegisterTarget(Pawn)`，`ANetSyncGameMode::BeginPlay()` 把**已存在**的 Pawn 全登记一遍 | ❌ **这两个入口当前不会执行**：C0-3 已确认当前 GameMode 的父类是 `ANetSyncLabGameMode`（抽象空壳），**不是** `ANetSyncGameMode`。2026-11-29 用 `isinstance(CDO, unreal.NetSyncGameMode)` 实测 `False`、`isinstance(CDO, unreal.NetSyncLabGameMode)` 实测 `True`。所以 v3 的原判断「`DemoDrive` 是唯一登记来源」**是对的**——本条曾一度改成相反结论（「实测父类正是 `ANetSyncGameMode`」），与 C0-3 自相矛盾，已按实测改回。**2026-11-29 起角色在 `BeginPlay` 里自己 `RegisterTarget(this)`**，不再依赖任何 GameMode 或 demo 装置 |
| **C0-5** | 靶子 CMC 的 `NetworkSmoothingMode` | 项目内**没有** `UCharacterMovementComponent` 子类（grep 0 命中）；BP 的 `component_overrides` = 0（一个组件属性都没覆盖）；引擎 `CharacterMovementComponent.cpp:710` 构造函数默认 `NetworkSmoothingMode = ENetworkSmoothingMode::Exponential`；`:704` `NetworkSimulatedSmoothLocationTime = 0.100f`；`:708-709` `MaxSmoothUpdateDistance=256` / `NoSmoothUpdateDistance=384` | ✅ 就是 `Exponential` + `0.1s`，`I` 的前提成立 |

### 2.2 C0-1 的后果与修法（**已执行**）

**硬闸未过**：`UAttackComponent` 在全工程没有任何实例化点，`StartAttack` 更是一个调用者都没有（`grep -rn StartAttack` 只命中声明和定义）。

修法（**只改 1 处，C++ 挂载，不动 BP**）：

```cpp
// NetSyncLabCharacter.h —— 头部加前置声明 + 成员
class UAttackComponent;
...
	/** 攻击组件：Rewind 延迟补偿的唯一入口 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	UAttackComponent* AttackComponent;
...
	FORCEINLINE UAttackComponent* GetAttackComponent() const { return AttackComponent; }

// NetSyncLabCharacter.cpp —— 构造函数末尾
#include "Combat/AttackComponent.h"
...
	AttackComponent = CreateDefaultSubobject<UAttackComponent>(TEXT("AttackComponent"));
```

理由：
- `ANetSyncLabCharacter` 是 `BP_ThirdPersonCharacter` 的 C++ 父类，挂这里等价于挂在 BP 上，且**改了代码就有，BP 不用手点**。三套 Variant 角色各有自己的基类（`ACombatCharacter` / `APlatformingCharacter` / `ASideScrollingCharacter`，均**直接继承 `ACharacter`**，已 grep 核实），不经过 `ANetSyncLabCharacter`，**不受影响、也不会被塞进无关组件**。
- 用 `CreateDefaultSubobject` 而不是在 BP 里拖组件，是为了让「组件存在」成为**代码级不变量**，避免以后换 BP 又静默失效——这正是本次核查暴露的问题模式。

**`StartAttack` 的调用者不用额外接**：Step 2 的 `UDebugAttackDriver`（§4.0）会在 P1 客户端定时调 `StartAttack`，覆盖 Step 3 的全部数据采集。真人输入绑定属 scope 外（§7）。

**执行记录（2026-11-28，已落地）**：

| 项 | 结果 |
|---|---|
| 改动文件 | `NetSyncLabCharacter.h` 96 → 111 行；`NetSyncLabCharacter.cpp` 133 → 138 行 |
| 备份 | 同目录 `*.bak-20261128-134351` |
| 编译 | `Build.bat NetSyncLabEditor Win64 Development` → `Result: Succeeded`，8.52 秒；DLL `928256` bytes / 13:46:53（原 926720） |
| 组件数 | BP CDO `Default__BP_ThirdPersonCharacter_C` 组件 **6 → 7**，新增 `AttackComponent`（class `AttackComponent`） |
| 复制标志 | `replicates = True`（`SetIsReplicated(true)` 来自 `UAttackComponent` 构造函数，这判据关键——否则 Server RPC 静默丢弃） |
| 访问器 | `GetAttackComponent()` 可取到；`get_editor_property("attack_component")` 解析到 `Default__BP_ThirdPersonCharacter_C:AttackComponent` |
| 未动 | `AttackComponent.*` / `HitTest.cpp` / `RewindSubsystem.*` / `NetSyncGameMode.cpp` / 全部蓝图资产 |

**编译期踩的两个坑**（细节见 `CHANGES.md` 事实区）：① UBT 会把 cl.exe 报错吞成「0.11 秒、零正文、exit 1」，得自己写 `.bat` 跑 `call VsDevCmd.bat` + `cl.exe @obj.rsp` 取正文（实测 `EXITCODE=0`，代码本来没问题）；② `lib.rsp` 的孤立 `/DEF` 会**每次重建 makefile 都复发**，标准流程是「跑一次造 makefile → 删 `/DEF` → 再跑一次」。

### 2.3 C0-2 的裁决：仍用角色落点

`ANetSyncLabPlayerController` 的 BP 子类确实在用，落点可行。但**不改落点**，理由：
1. `ANetSyncLabPlayerController` 是 `UCLASS(abstract)`，`DefaultMappingContexts` 等逻辑在它身上；把 `UDebugAttackDriver` 挂上去要额外处理「PC 先于 Pawn 生成」的时序。
2. Step 3 需要读**攻击方自己的 CMC** 拿 `LerpMs`（§4.0 v9 的 `LerpMs` 从 CMC 读 + 自检对拍）。挂在角色上是 `GetOwner()->FindComponentByClass<UCharacterMovementComponent>()` 一步到位；挂在 PC 上要绕 `GetPawn()`，多一层空指针面。
3. 角色落点还能天然拿到 `GetMesh()->GetComponentLocation()`（aim 计算要用），PC 落点拿不到。

### 2.4 待补的小项（不阻塞）

- 若日后要真人输入：项目里 `IA_*` 只有 `IA_Jump/Look/MouseLook/Move`（`/Game/Input/Actions/`）+ Variant 私有的 `IA_ComboAttack/IA_ChargedAttack/IA_Dash/IA_Drop/IA_Interact/IA_Mover`。**主流程没有攻击输入动作**，要新建 `IA_Attack` 并加进 `IMC_Default`。本次不做。

---

## 3. Step 1 — 接通可信链路（P1 + P2 + P6）

**目的**：让「改口径」这件事第一次变得可观测。
**改动面**：**9 个文件**（6 改 + 3 新增），全在 `Source/NetSyncLab/` 下。v13 之前写「4 个文件」是漏算了 §3.8 的探针与 PC 挂载。

| # | 文件 | 类型 | 改什么 |
|---|---|---|---|
| 1 | `Rewind/RewindTypes.h` | 改 | 哨兵更名 `LatencyScaleUncalibrated`（§3.1） |
| 2 | `Rewind/RewindSubsystem.h` | 改 | 删 5 个 UPROPERTY；加 `CollectAffectedTargets` / `DrivePingProbe` / `PingProbeTimer` |
| 3 | `Rewind/RewindSubsystem.cpp` | 改 | CVar 化 6 个（§3.2）；延迟来源判定；自检日志；探针驱动（§3.8） |
| 4 | `Combat/AttackComponent.cpp` | 改 | 取真实 ping（§3.4）；接通判定体（§3.5）；`combat.*` 改 CVar |
| 5 | `NetSyncLabPlayerController.h` | 改 | 前置声明 + `URewindPingProbe* PingProbe` 成员 + 访问器 |
| 6 | `NetSyncLabPlayerController.cpp` | 改 | include + 构造函数 `CreateDefaultSubobject<URewindPingProbe>` |
| 7 | `Rewind/RewindCVars.h` | **新增** | `CVarDemoDriveSpeed` 的 `extern` 声明（跨 TU，§3.2） |
| 8 | `Rewind/RewindPingProbe.h` | **新增** | 探针组件声明（§3.8） |
| 9 | `Rewind/RewindPingProbe.cpp` | **新增** | 探针实现（§3.8） |

**新增 3 个文件 ⇒ 编译前必须跑一次 GenerateProjectFiles**（同步 `.sln/.vcxproj`；UBT 本身不依赖它，但 VS 的 IntelliSense 需要）。命令见 `CHANGES.md` 事实区。

### 3.1 `Rewind/RewindTypes.h` —— 哨兵保留，只换语义与命名

**v13 修正**：v1~v12 写的「删掉哨兵、默认 `0.001`」是错的，已回退。错因是**时序颠倒**——PLAN 的路线是「先标定 → 再定死」，哨兵保护的正是「标定还没做」这个阶段；先把默认值填成 `0.001`，等于把要保护的状态提前消掉了，于是哨兵看起来「历史使命结束」。

`-1.0` 不是临时占位，是 PLAN 刻意设计的三层门禁（`PLAN §3.3.1`）：

1. 显式的「未标定」状态；
2. 首次使用处**炸掉**，防「静默用错值」；
3. 「定死」是人的动作——改源码、留 diff。

**为什么必须保留**：`PLAN §3.3.1 / §9` 现列的是**四种**同症状故障——①二次减半（伪装成「公式没生效」）、②取错 P0 的 ping（=0）、③延迟补偿本身没生效、④哨兵漏检（含直接填默认值绕过检查）。给默认值 `0.001` **不是「多出第五种」，而是把 ④ 伪装成正常**：系数没标定、计算照跑，症状与前三者完全一样，却连「没标定」这条唯一线索都没有了，正是 §1.4 判定为最危险的那类。

现状佐证：`URewindSubsystem::ComputeRewindTime()` 现在就是 `checkf(PingScale > 0.0, TEXT("PingScale 未标定…"))`，`bDemoAutoAttack` 为真时走 demo 分支绕开它。这道门禁是活的，不是摆设。

```cpp
namespace RewindConstants
{
	// …… 其余常量不动 ……

	// —— 延迟补偿系数 ——
	// 口径：LatencySeconds = ExactPing(ms) × LatencyScale，目标恒为「LatencySeconds = 真实 RTT(秒)」。
	//
	// 命名：旧名 PingScale，原语义是「单程 = RTT/2」；PLAN v6.1 §3.3.1 已更名 LatencyScaleUncalibrated，
	//       语义改为「整段 RTT」，候选由 §5 两阶段标定决定。
	//       同一个名字底下换语义，读代码的人必然误判，所以必须改名。
	//
	// 三个候选值对应两个独立事实（见 §1.4 的二维表），别混：
	//   0.0005 = ping 当往返 + 基准 T_c    → 回退 RTT/2 + I（旧公式对照臂）
	//   0.001  = ping 当往返 + 基准 S_recv → 回退 RTT + I  （§1 推导认为正确的）
	//   0.002  = ping 当单程 + 基准 S_recv → 回退 RTT + I  （仅当 ping 语义未定时才需要）
	//
	// ⚠ 0.001 同时出现在「往返 + S_recv」与「单程 + T_c」两个组合里，数值相同、物理结论相反。
	//   所以单看命中率分不清是哪一种 → 必须先用 §3.8 的探针把 ping 语义定下来。
	//
	// 定稿（2026-12-05）：0.001 = ping 当往返 + 基准 S_recv → 回退 RTT + I。
	//       依据：阶段一探针 ping=RTT + §1.4 上排 S_recv 格 + 架构推导（禁客户端时间戳→基准只能 S_recv）。
	//       CVar 的默认值同步取它（保持单一真源）；系数 <=0 的 Error 早退保留作防御。
	constexpr double LatencyScaleUncalibrated = 0.001;

	static_assert(WarnInterpWindow > InterpWindowDemo && MaxInterpWindow > WarnInterpWindow,
		"插值窗口阈值顺序被破坏：告警分级会静默失效");
}
```

**关于 `constexpr` 还是 CVar（v13 定案）**：两者不是二选一，是**分阶段分工**，且只保留**一处真源**。

| 阶段 | 用什么 | 理由 |
|---|---|---|
| Step 3 扫描 | CVar `rewind.LatencyScale`，默认取 `LatencyScaleUncalibrated` | 候选要在一局内秒切（§5.2）；改常量重编一次约 1 分钟（关编辑器 + 编译 + 撞 `/DEF` 跑两轮 + 重开） |
| Step 4 定稿 | 把实测值写回 `LatencyScaleUncalibrated` | 默认值仍在源码、仍在 diff 里，「定死」仍是人的动作 |

**不要 `constexpr` + CVar 并存**：那就是两处真源，迟早不一致，正是 v9 栽过的「`static` CVar 跨 TU 看不到」那类坑的温床。这里 `constexpr` 只承担「CVar 初始化默认值的来源」，实际计算一律读 CVar。

### 3.2 `Rewind/RewindSubsystem.cpp` — CVar 化（v3 重点）

**（1）全部 demo 参数改 CVar（v2 的自相矛盾）**

v2 一边论证「`UTickableWorldSubsystem` 没有细节面板入口，`EditAnywhere` 拿不到手」，一边要求运行时去改 `DemoDriveRangeCm` / `DemoAttackIntervalSeconds` —— 同一类字段，同样够不着。而且 `DemoAttackIntervalSeconds` 带 `ClampMax = 10.0`，连面板都设不进 999。

v3 统一改 CVar，并顺手把 demo 开关按职责拆开（见 §0 ①）：

```cpp
// —— 延迟补偿口径 ——
// 默认值直接取 RewindTypes.h 的哨兵 -1.0：不标定就跑不起来，这是刻意的（§3.1）。
// 真源仍是 RewindTypes.h 的 LatencyScaleUncalibrated，CVar 只是运行时视图，别在这里写第二个数。
// ECVF_Cheat：Shipping（无 cheats）下不可改，只吃默认值。本项目不打包发行，可忽略。
static TAutoConsoleVariable<float> CVarLatencyScale(TEXT("rewind.LatencyScale"),
    static_cast<float>(RewindConstants::LatencyScaleUncalibrated),
    TEXT("ExactPing(ms)→秒 系数。默认 -1 = 未标定，ComputeRewindTime 拒绝计算并打 Error。"
         "标定后：控制台设值 → 跑完 §5 → 把 RewindTypes.h 的 LatencyScaleUncalibrated 改成该值。"
         "候选 0.0005 / 0.001 / 0.002，含义见 RewindTypes.h 注释。"),
    ECVF_Cheat);

// —— Demo 装置（默认值与改造前行为逐项等价）——
static TAutoConsoleVariable<int32> CVarDemoDrive(TEXT("rewind.DemoDrive"), 0,
    TEXT("1=自动登记 Pawn 并驱动靶子往返（会抢玩家控制权）；0=停装置（RecordSnapshots 与 BeginPlay 登记不受影响）。")
    TEXT("**默认 0**：它会把「第一个发现的 Pawn」当靶子每帧 SetActorLocation 推走，那通常是 P0 本人。")
    TEXT("标定要「靶子在动」时手动开 1。"), ECVF_Cheat);

static TAutoConsoleVariable<int32> CVarDemoFakeAttack(TEXT("rewind.DemoFakeAttack"), 0,
    TEXT("1=每 Interval 秒跑一次 demo 假攻击（落点恒在攻击线上，与补偿量无关）。")
    TEXT("**默认 0**：真实攻击（IA_Attack）已接通，假攻击只会往日志里灌噪点、还占着 DrawDebug 线。")
    TEXT("留这个开关的后路：①没人按键时也能产生回拨样本 ②不按任何键就能验哨兵早退（判据 V0）"), ECVF_Cheat);

static TAutoConsoleVariable<float> CVarDemoRttMs(TEXT("rewind.DemoRttMs"), 100.0f,
    TEXT("demo 固定往返延迟(ms)，1:1 计入回退量。**-1 = 不覆盖，走真实 ping×LatencyScale**"), ECVF_Cheat);

static TAutoConsoleVariable<float> CVarDemoAttackInterval(TEXT("rewind.DemoAttackInterval"), 2.0f,
    TEXT("demo 假攻击间隔(秒)"), ECVF_Cheat);

static TAutoConsoleVariable<float> CVarDemoDriveRange(TEXT("rewind.DemoDriveRange"), 600.0f,
    TEXT("靶子沿 Y 轴往返的半幅(cm)"), ECVF_Cheat);

// 唯一要去掉 static 的一个：DebugAttackDriver 在 P1 客户端读它算「期望偏移」。
// 声明放 Rewind/RewindCVars.h（extern），定义留在这里、不加 static。
TAutoConsoleVariable<float> CVarDemoDriveSpeed(TEXT("rewind.DemoDriveSpeed"), 600.0f,
    TEXT("靶子移动速度(cm/s)"), ECVF_Cheat);
```

**唯一跨 TU 的那个 CVar（v9 修）**：其余 5 个只在 `RewindSubsystem.cpp` 内使用，保持 `static` 没问题；但 `CVarDemoDriveSpeed` 要被 `Combat/DebugAttackDriver.cpp` 读（算 `v_eff × I_eff`），而**文件内 `static` 在别的 TU 里看不到**，直接引用会编译失败。所以去掉 `static`，加一个头文件：

```cpp
// Rewind/RewindCVars.h
#pragma once
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"   // ← 必须显式加：CoreMinimal.h 不含 IConsoleManager.h（V13-18 实测）

extern TAutoConsoleVariable<float> CVarDemoDriveSpeed;
```

**`#include "HAL/IConsoleManager.h"` 不能省**：`TAutoConsoleVariable` 定义在 `HAL/IConsoleManager.h`，而 `CoreMinimal.h` **不含**它（对 `Engine/Source/Runtime/Core/Public/CoreMinimal.h` 做过 grep，`IConsoleManager` 零匹配）。照抄只有 `CoreMinimal.h` 的版本会直接报「未声明的标识符」，见 V13-18。

`DebugAttackDriver.cpp` 里 `#include "Rewind/RewindCVars.h"`（`NetSyncLab.Build.cs` 的 `PublicIncludePaths` 已含 `NetSyncLab` 与 `NetSyncLab/Rewind`，`"Rewind/RewindCVars.h"` 与 `"RewindCVars.h"` 都能解析）。

**不要试图通过子系统取值**：`URewindSubsystem::ShouldCreateSubsystem` 限定 `NetMode != NM_Client`，**P1 客户端上 `World->GetSubsystem<URewindSubsystem>()` 返回 nullptr**，而 Driver 恰好只跑客户端——这条路走不通。

**备选（不想动 CVar 声明时）**：`IConsoleManager::Get().FindConsoleVariable(TEXT("rewind.DemoDriveSpeed"))->GetFloat()`，需 `#include "HAL/IConsoleManager.h"`。

新增 `.h` 后按项目规则跑一次 GenerateProjectFiles（同步 `.sln/.vcxproj`，UBT 编译本身不依赖这步）。

**逐项对照（默认值有三处刻意改动：`DemoDriveRange`、`DemoFakeAttack`、`DemoDrive`）**：

| 原 UPROPERTY | 原默认 | 新 CVar | 新默认 |
|---|---|---|---|
| `bDemoAutoAttack`（装置部分） | `true` | `rewind.DemoDrive` | **`0`** ← 改了 |
| `bDemoAutoAttack`（假攻击部分） | `true` | `rewind.DemoFakeAttack` | **`0`** ← 改了 |
| `DemoOneWayLatencyMs` | `100.0` | `rewind.DemoRttMs` | `100.0`（`-1` = 真实 ping） |
| `DemoAttackIntervalSeconds` | `2.0`（ClampMax 10） | `rewind.DemoAttackInterval` | `2.0`（无 clamp） |
| `DemoDriveRangeCm` | `250.0` | `rewind.DemoDriveRange` | **`600.0`** ← 改了 |
| `DemoDriveSpeedCmPerSec` | `600.0` | `rewind.DemoDriveSpeed` | `600.0` |

`DemoDriveRange` 默认从 250 提到 600，因为它是标定装置的一部分（理由见 §4.2），demo 本来就只为标定服务。

`DemoFakeAttack` 默认从 1 降到 0（v13 落地后期改）：原来它是「真实攻击接通前唯一能触发 `ComputeRewindTime` 的东西」，所以必须默认开；`IA_Attack` 接上之后这个理由消失了——留着默认开只会每 2 秒刷一条 `[REWIND-DEMO]`、还占着 `DrawDebugLine/Sphere` 的可视化，把真人攻击的日志埋掉。**保留开关而不是删代码**，是因为它还有两个用处：①没人按键时也能持续产生回拨样本 ②不按任何键就能验判据 V0（哨兵早退）。

`DemoDrive` 默认从 1 降到 0（V13-21）：`DemoDriveTarget()` 是每帧 `SetActorLocation` 硬推位置，「靶子」= `DemoDiscoverAndRegister()` 里第一个被 `TActorIterator<APawn>` 发现的 Pawn，服务器上那基本就是 **P0 本人**。真人操控时表现成「我的角色自己往旁边飘」，必须默认关。**关掉它不影响判定**：目标登记已改由角色 `BeginPlay` 调 `RegisterTarget(this)`（V13-20 之后的改动），不再依赖这个开关。需要「靶子在动」的标定场景手动 `rewind.DemoDrive 1`。

**（2）`URewindSubsystem::Tick()` 拆开关 + 防护**：

```cpp
RecordSnapshots();

if (CVarDemoDrive.GetValueOnGameThread() == 0)
{
    return;
}

DemoDiscoverTimer += DeltaTime;
if (DemoDiscoverTimer >= 1.0f)
{
    DemoDiscoverTimer = 0.0f;
    DemoDiscoverAndRegister();
}

DemoDriveTarget(DeltaTime);

if (CVarDemoFakeAttack.GetValueOnGameThread() != 0)
{
    DemoAttackTimer += DeltaTime;
    const float Interval = FMath::Max(0.1f, CVarDemoAttackInterval.GetValueOnGameThread());
    if (DemoAttackTimer >= Interval)
    {
        DemoAttackTimer = 0.0f;
        DoDemoAttack();
    }
}
```

`DemoDriveTarget` 里两处取值加防护：`Range = FMath::Max(50.f, CVarDemoDriveRange...)`、`Speed = FMath::Max(0.f, CVarDemoDriveSpeed...)`（CVar 没有 ClampMin，必须自己兜）。

**（3）`URewindSubsystem::ComputeRewindTime()` 改延迟来源判定**：

```cpp
double LatencySeconds = 0.0;
const double DemoRttMs = static_cast<double>(CVarDemoRttMs.GetValueOnGameThread());

if (DemoRttMs >= 0.0)
{
    // demo 覆盖：固定往返延迟，1:1 计入（不乘 LatencyScale）
    LatencySeconds = DemoRttMs / 1000.0;
}
else
{
    // 真实链路：ping(ms) × LatencyScale
    const double Scale = static_cast<double>(CVarLatencyScale.GetValueOnGameThread());

    // 未标定哨兵：拒绝计算，回退量按 0 处理。
    // 用 Error + 早退而不是 checkf：PLAN §3.3.1 明确「checkf 在 Shipping 构建会被移除，
    // 若要打包发布，改成显式早退，别只靠断言」。本项目虽不发行，但标定期间 PIE 是 Development，
    // 早退能保证「任何构建配置下都不会静默用错系数」。
    if (!(Scale > 0.0))
    {
        UE_LOG(LogRewindSubsystem, Error,
            TEXT("[REWIND] LatencyScale 未标定（%f）：拒绝计算，回退量按 0 处理。")
            TEXT("先按 §5 阶段一做往返探针定 ping 语义，再定系数；标定前所有命中数据都不可信。"),
            Scale);
        return ServerTimeSeconds;   // 回退量 0；与 clamp 上界 ServerNow − MinRewind 一致
    }

    LatencySeconds = FMath::Max(0.0, AttackerPingMs * Scale);
}
```

**这是 v3 最关键的三行**：判据从「demo 装置开没开」换成「demo 有没有覆盖延迟」。于是可以同时做到「靶子动」+「走真实 ping × scale」——`rewind.DemoDrive 1` + `rewind.DemoRttMs -1`。

**为什么从 `checkf` 改成早退（v13）**：这不是「放弃断言」，恰恰是执行 `PLAN §3.3.1` 的后半句——「`checkf` 在 Shipping 构建会被移除；若要打包发布，改成显式 `if` 早退，别只靠断言」。早退在任何构建配置下都生效，强度不降：一样不静默、一样拦死。

`PLAN §9` 列的四类同症状故障里，「延迟补偿其实没生效」是最难查的一种——不崩、不报错、只是偶尔打不中。**v13 之前把默认值设成 `0.001` 不是多出一种故障，而是把「哨兵漏检」这条故障的最后一个线索抹掉了**：系数没标定、但计算照跑，症状与其余三种完全一样，日志里连「未标定」的 Error 都没有。这是回退哨兵的根本理由。

**（4）`Initialize` 自检日志**：

```cpp
const double Scale = static_cast<double>(CVarLatencyScale.GetValueOnGameThread());
const TCHAR* ScaleMeaning =
      FMath::IsNearlyEqual(Scale, 0.001,  1e-6) ? TEXT("ping当往返 → Latency=RTT，回退 RTT+I")
    : FMath::IsNearlyEqual(Scale, 0.002,  1e-6) ? TEXT("ping当单程 → Latency=RTT，回退 RTT+I")
    : FMath::IsNearlyEqual(Scale, 0.0005, 1e-6) ? TEXT("旧公式对照臂 → Latency=RTT/2，回退 RTT/2+I")
    :                                             TEXT("自定义（非三个候选值之一）");
const double DemoRtt = static_cast<double>(CVarDemoRttMs.GetValueOnGameThread());

UE_LOG(LogRewindSubsystem, Log,
    TEXT("[REWIND] LatencyScale=%.5f (%s) | DemoDrive=%d DemoFakeAttack=%d DemoRttMs=%.0f(%s) | I=%.0fms"),
    Scale, ScaleMeaning,
    CVarDemoDrive.GetValueOnGameThread(), CVarDemoFakeAttack.GetValueOnGameThread(),
    DemoRtt, DemoRtt < 0.0 ? TEXT("真实 ping") : TEXT("覆盖中"),
    RewindConstants::InterpWindowDemo * 1000.0);
```

**启动就要能一眼看出「现在是标定配置还是 demo 配置」**，否则标定时忘了关覆盖，又白跑一轮。

**（5）删掉 5 个 UPROPERTY 成员**

`URewindSubsystem` private 区那 5 个 `UPROPERTY(EditAnywhere)` 全部删除（`bDemoAutoAttack` / `DemoOneWayLatencyMs` / `DemoAttackIntervalSeconds` / `DemoDriveRangeCm` / `DemoDriveSpeedCmPerSec`），换成 CVar（CVar 侧共 6 个：上述 5 个成员一一对应 + `rewind.DemoFakeAttack` 由拆分 `bDemoAutoAttack` 而来）。`DemoDiscoverTimer` 等运行时状态字段保留。

**顺带解决 P8**：`bDemoAutoAttack` 成员消失，「切 false 撞 `checkf`」的隐患自动消解。**注意**：v13 把哨兵改成了「早退 + Error」而不是 `checkf`，所以切到真实链路（`rewind.DemoRttMs -1`）却没设 `rewind.LatencyScale` 时，会看到一条 Error 日志、回退量为 0——这是**设计如此**，不是故障。

### 3.3 `Rewind/RewindSubsystem.h` + `.cpp` 新增只读枚举

```cpp
/** 列出当前登记在册的目标（只暴露 key，不暴露 FSnapshotBuffer 内部结构）。 */
void CollectAffectedTargets(TArray<const AActor*>& OutTargets) const;
```

实现：遍历 `SnapshotBuffers`，`IsValid()` 的 key 塞进 `OutTargets`。

**为什么需要这个函数**：`SnapshotBuffers` 是 private，`AttackComponent` 想「对所有目标做判定」当前无路可走；直接把 map 暴露出去会把裁剪/插值的不变量泄漏给调用方。只给 key 列表，取数仍走 `SampleHistory`，边界干净。

**当前实际会有两个目标**：`DemoDiscoverAndRegister`（`URewindSubsystem::DemoDiscoverAndRegister()`）用 `TActorIterator` 遍历**全部** Pawn 并逐个 `RegisterTarget`，所以 `SnapshotBuffers` 里同时有 P0 和 P1。判定时必须跳过攻击方自身（见 3.5）。

### 3.4 `Combat/AttackComponent.cpp:93-96` 取真实 ping

```cpp
double AttackerPingMs = 0.0;
if (const APawn* PingOwner = Cast<APawn>(GetOwner()))
{
    if (const APlayerState* PS = PingOwner->GetPlayerState())
    {
        // GetPingInMilliseconds() 直接返回 ExactPing，单位毫秒；**语义未定**——是 RTT 还是单程
        // 由 §5 阶段一的往返探针判定，别在这里先当 RTT 用（注释也不许预设）。
        // 链：NetConnection.cpp:2912 的 RTT = CurrentTime - OutLagTime → NewLag
        //  → PlayerState.cpp:50 InPingInMs = InPing*1000 → :85 ExactPing = Sum/Count（毫秒）
        //  → :438-443 GetPingInMilliseconds() return ExactPing。
        // 注意它是 4 桶约 1 秒的滑动平均，不是瞬时 RTT：标定时必须 PktLagVariance=0。
        // 注意 net.PingExcludeFrameTime 若为 1，还会再扣掉服务器帧时间（默认 0，别动）。
        AttackerPingMs = static_cast<double>(PS->GetPingInMilliseconds());
    }
}
UE_LOG(LogAttackComponent, Log, TEXT("Seq=%d attacker=%s ping=%.1fms"),
    Seq, *GetNameSafe(GetOwner()), AttackerPingMs);
```

### 3.5 `Combat/AttackComponent.cpp` 的 `ServerResolveAttack()` 接通判定体

```cpp
const APawn* AttackOwner = Cast<APawn>(GetOwner());
FVector EyeLoc = FVector::ZeroVector;
FRotator EyeRot = FRotator::ZeroRotator;
if (AttackOwner) { AttackOwner->GetActorEyesViewPoint(EyeLoc, EyeRot); }

const float RangeCm  = CVarAttackRange.GetValueOnGameThread();
const float RadiusCm = CVarAttackRadius.GetValueOnGameThread();

TArray<const AActor*> Targets;
Rewind->CollectAffectedTargets(Targets);
for (const AActor* Target : Targets)
{
    if (!Target || Target == GetOwner()) { continue; }

    FNetSnapshot Snap;
    bool bFallback = false;
    if (!Rewind->SampleHistory(Target, RewindTime, Snap, bFallback)) { continue; }
    if (bFallback)
    {
        UE_LOG(LogAttackComponent, Warning, TEXT("Seq=%d 目标 %s 取了边界退化帧"), Seq, *GetNameSafe(Target));
    }

    const bool bHit = UHitTest::DoHitTest(Snap, EyeLoc, ValidatedAim, RangeCm, RadiusCm);
    UE_LOG(LogAttackComponent, Log, TEXT("Seq=%d target=%s hit=%d histLoc=%s"),
        Seq, *GetNameSafe(Target), bHit ? 1 : 0, *Snap.Transform.GetLocation().ToCompactString());
}
```

**origin 用 `GetActorEyesViewPoint()`**：与 P1 客户端的 `EyePos` 同源（都是角色眼位），自动攻击不用相机，视差为 0，不需要改 `TargetArmLength`。

**攻击范围/半径改 CVar**（`AttackComponent.cpp` 文件头）：

```cpp
static TAutoConsoleVariable<float> CVarAttackRange(TEXT("combat.AttackRange"), 300.0f,
    TEXT("攻击扫掠距离(cm)。标定期需放大到 700：靶子振幅 ±600 时最远距离可达 632cm。"), ECVF_Cheat);
static TAutoConsoleVariable<float> CVarAttackRadius(TEXT("combat.AttackRadius"), 40.0f,
    TEXT("攻击形状半径(cm)。与靶子胶囊半径 34 相加构成 74cm 容差。"), ECVF_Cheat);
```

理由两个：① 与项目「常量不散落在函数体」的一致性；② **标定必须临时放大范围**（§4.2b），重编译一次不值得。

### 3.6 `Combat/AttackComponent.cpp:37` 补注释

```cpp
// 本地权威玩家（Listen Server 的 P0）看到的就是实时世界，view 延迟为 0 → 回退量应为 0。
// 这里 LerpMilliseconds=0 是刻意的（不是"只剩 I"）：I 也没了才对。
ServerResolveAttack(NextSeq++, 0.f, InAim);
```

### 3.7 Step 1 验收判据

| # | 操作 | 期望 |
|---|---|---|
| V0 | PIE 2 人，`rewind.DemoRttMs -1`，**不动** `rewind.LatencyScale`（保持默认 `-1`），P1 攻击一次 | 日志出现 `LatencyScale 未标定（-1.000000）：拒绝计算`，回退量 **= 0**。**这条专门验哨兵还活着**——v13 回退的核心就是它，别跳 |
| V1 | 接上，控制台 `rewind.LatencyScale 0.001`（临时工作值，不是定稿），P1 攻击一次 | 日志 `ping ≠ 0`，且与 `stat net` 的 RTT 同量级；回退量 ≈ `ping × 0.001 + 0.1` |
| V2 | 同一次攻击，把 `rewind.LatencyScale` 从 `0.001` 改 `0.0005` | 回退量**减少 `ping/2000` 秒**（`ping = 500ms` 时 `0.6 → 0.35`，减 0.25s；**不是减半**，因为 `I` 不参与缩放） |
| V3 | P0（主机）攻击一次 | 回退量 **= 0**，不是 0.1（`HasAuthority()` 分支传 `LerpMilliseconds = 0`，见下方说明）。**与 V0 同值但路径不同** |
| V4 | 启动日志 | 能看出 `DemoRttMs` 是「覆盖中」还是「真实 ping」，以及 `LatencyScale` 是哨兵还是已有值 |

V3 最容易被忽略：P0 的 `StartAttack` 走 `Owner->HasAuthority()` 分支（`AttackComponent.cpp:34-38`）直接 `ServerResolveAttack(NextSeq++, **0.f**, InAim)`——`LerpMilliseconds` 传的是 **0**，不是攻击方 CMC 的值，所以 `rewind_time` 直接等于 `ServerNow`、回退量必须是 **0**。如果算出 0.1，说明有人在 `ComputeRewindTime` 里给 `LerpSeconds` 塞了默认值。

**注意 V0 与 V3 都是 0，但路径不同，坏掉时的原因也不同**：V0 是哨兵早退、整个 `ComputeRewindTime` 短路返回 `ServerTimeSeconds`；V3 是函数正常算完、只是 `LatencySeconds` 项和 `LerpSeconds` 项都为 0。所以排查时 V0 失败要查「早退分支还在不在」，V3 失败要查「谁给 lerp 塞了默认值」——别混成一条。

**注意 V1/V2 里的 `0.001` / `0.0005` 只是为了证明「Scale 确实在参与计算」，不是标定结论。** 标定结论要等 §5 两阶段走完，再写回 `RewindTypes.h`。

**include 补齐**（`AttackComponent.cpp`）：`GameFramework/Pawn.h`、`GameFramework/PlayerState.h`。

---

### 3.8 配套标定工具：往返探针（代码在 Step 1 落地，使用在 §5 阶段一）

**为什么必须单独写、不能复用 `GetPingInMilliseconds()`**：`PlayerState::ExactPing` 与它就是同一条链路，拿它去反解 `LatencyScale` 会**退化成恒等式**，永远算出 `1/2000`，「测了等于没测」（`PLAN §5`）。所以必须自建一对 RPC，且**只用服务器一个时钟**。

**落点**：新建 `Rewind/RewindPingProbe.h/.cpp`（`UActorComponent`），挂在 **`ANetSyncLabPlayerController` 构造函数**。C0-2 已实测这条链在用（`BP_ThirdPersonPlayerController_C` 就是它的 BP 子类），且 PC 天然持有 `NetConnection`，`Client` RPC 最稳。

```cpp
// Rewind/RewindPingProbe.h
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "RewindPingProbe.generated.h"

/**
 * 标定用往返探针（§5 阶段一）：服务器用自身单一时钟测远程客户端的 RTT。
 *
 * 只在标定期启用（rewind.PingProbe 1）。标定完成、LatencyScale 写回 RewindTypes.h 后，整块可删。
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
```

```cpp
// Rewind/RewindPingProbe.cpp
#include "Rewind/RewindPingProbe.h"

#include "Net/UnrealNetwork.h"

URewindPingProbe::URewindPingProbe()
{
	PrimaryComponentTick.bCanEverTick = false;
	// 同 UAttackComponent：组件自身不复制，Server RPC 会被静默丢弃。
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

	// 用单调时钟而不是 World->GetTimeSeconds()：后者跟游戏时间轴走，暂停 / 时间膨胀会影响它，而且这里要的是单一时钟（它本身是 double，不是精度问题）。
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
```

**`ANetSyncLabPlayerController` 里只加一行**（构造函数内，保留其余不动）：

```cpp
PingProbe = CreateDefaultSubobject<URewindPingProbe>(TEXT("RewindPingProbe"));
```

**驱动**：由 `URewindSubsystem::Tick` 统一驱动（它本来就在服务器上 tick，不必给 PC 另开定时器）。

`RewindSubsystem.h` 要同步加三样（很容易漏，漏了就是「未声明的标识符」）：

```cpp
// private 区
void DrivePingProbe();
float PingProbeTimer = 0.0f;
```

```cpp
// RewindSubsystem.cpp 文件头
#include "Rewind/RewindPingProbe.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"          // FConstPlayerControllerIterator
```

```cpp
// RewindSubsystem.cpp 文件头（CVar）
static TAutoConsoleVariable<int32> CVarPingProbe(TEXT("rewind.PingProbe"), 0,
    TEXT("1=周期性对所有远程客户端测往返 RTT（标定用，见 §5 阶段一）。默认 0 关闭。"), ECVF_Cheat);
static TAutoConsoleVariable<float> CVarPingProbeInterval(TEXT("rewind.PingProbeInterval"), 0.5f,
    TEXT("探针间隔(秒)"), ECVF_Cheat);

// Tick 内，紧跟 RecordSnapshots() 之后（与 demo 开关无关）
if (CVarPingProbe.GetValueOnGameThread() != 0)
{
    PingProbeTimer += DeltaTime;
    if (PingProbeTimer >= FMath::Max(0.2f, CVarPingProbeInterval.GetValueOnGameThread()))
    {
        PingProbeTimer = 0.0f;
        DrivePingProbe();
    }
}

// URewindSubsystem::DrivePingProbe()
void URewindSubsystem::DrivePingProbe()
{
    UWorld* World = GetWorld();
    if (!World) { return; }

    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
    {
        APlayerController* PC = It->Get();
        if (!PC) { continue; }

        URewindPingProbe* Probe = PC->FindComponentByClass<URewindPingProbe>();
        if (!Probe) { continue; }

        Probe->SendProbe();

        // 攒到 8 个打一次、到 16 个（环形缓冲封顶 = URewindPingProbe::MaxSamples）再打一次。
        // 两次读数一致才说明已进稳态；只看 8 那个点，判断不出读数是否还在漂。
        const int32 N = Probe->GetSampleCount();
        if (N == 8 || N == 16)
        {
            UE_LOG(LogRewindSubsystem, Log,
                TEXT("[REWIND-PROBE] %s RTT(median)=%.1f ms（%d samples）→ 与 P1 的 ExactPing 对照，判 §5 阶段一"),
                *GetNameSafe(PC), Probe->GetMedianRttMs(), N);
        }
    }
}
```

**怎么判「行」**（`ExactPing` 是 RTT 还是单程）：

| 探针中位数 vs P1 的 `ExactPing` 读数 | 结论 | 落在二维表哪一排 |
|---|---|---|
| 两者接近（差 < 30%） | `ExactPing` 就是 RTT | **上排** → 候选只剩 `0.0005`（`T_c`）/ `0.001`（`S_recv`） |
| `ExactPing` ≈ 探针的**一半** | `ExactPing` 是单程 | **下排** → 候选只剩 `0.001`（`T_c`）/ `0.002`（`S_recv`） |
| 差 3 倍以上、或读数乱跳 | **别继续**，先排查：`net.PingExcludeFrameTime` 是否为 0、是否在 P1 窗口读的、稳态前提是否满足 | — |
| 落在 30%~200% 的灰色带 | **判不了，别硬判**：探针系统性偏大 16~33ms，小 `net.PktLag` 下占比过高 | 把 `net.PktLag` 加大到 200ms 以上重测 |

**稳态前提（`PLAN §5`，一条都不能省）**：P1 控制台先 `net.PktLagVariance=0`、`net.PktLoss=0`、`net.PingExcludeFrameTime=0`；设完固定 `net.PktLag` 后**等 ≥2 秒**（`ExactPing` 是 4 桶约 1 秒的平滑值，立刻采会读到爬坡段）；连采 3 次一致再读数。探针侧每 0.5 秒发一对、环形缓冲封顶 16 个样本；**攒到 8 个（约 4 秒）打一次中位数、到 16 个（约 8 秒）再打一次，两次读数一致才算进稳态**。

**这个探针测出的 RTT 系统性偏大 16~33ms**（客户端「收到就回」仍跨 ≥1 帧），所以它只用来判**量级**（`PLAN §5`），不要拿它当精确延迟值填进任何公式。

---

## 4. Step 2 — 标定装置

**目的**：让 Step 3 产生**可用**的命中率数据。这一步不改判定逻辑，只修「测量仪器」。

### 4.0 新增 `Combat/DebugAttackDriver`（v2 缺的落点，Step 3 的唯一数据源）

> **v14：本节已作废，不落地。** `UDebugAttackDriver` 已取消（CHANGES 2026-11-29（八））：真实攻击入口改为 `IA_Attack` + 左键，由人操控 P1 开火，Step 3 的数据来自真人开火。下文保留作设计记录；其中「aim 取 Mesh 位置 + 胶囊半高、不用相机」的结论仍然对，只是改由真人瞄准代替。站位前置已在 v14 改成自动（§4.5）。

v2 通篇讲「完美玩家模型」，但没有一处说这段代码写在哪 —— 结果就是 Step 3 无从产生数据。

| 项 | 内容 |
|---|---|
| **落点** | 新建 `Combat/DebugAttackDriver.h/.cpp`（`UActorComponent`），在 **`ANetSyncLabCharacter` 构造函数**里 `CreateDefaultSubobject` |
| **为什么不挂 PlayerController** | `PlayerControllerClass` 实测指向 `BP_ThirdPersonPlayerController_C`（父类 `ANetSyncLabPlayerController`），落点**技术上可行**，但不用：① PC 拿不到 `GetMesh()->GetComponentLocation()`（aim 要用）；② 读攻击方 CMC 要绕 `GetPawn()`，多一层空指针面；③ 要额外处理「PC 先于 Pawn 生成」的时序。详见 §2.3 |
| **生效条件** | `GetOwner()->IsLocallyControlled() && !GetOwner()->HasAuthority()`。P1 客户端满足（自主代理）；P0 虽是 listen server 本地玩家但 `HasAuthority()` 为真 → 排除 |
| **依赖检查** | `FindComponentByClass<UAttackComponent>()`，为空就 `UE_LOG(Error)` 并 `SetComponentTickEnabled(false)`。**把「组件没挂」暴露成显式错误**，而不是静默不动（对 Step 0 的 C0-1 兜底） |
| **靶子** | `TActorIterator<APawn>` 筛 `!Pawn->IsLocallyControlled()` → P0 |
| **aim** | `AimPoint = Target->GetMesh()->GetComponentLocation() + FVector(0,0,CapsuleHalfHeight)`，再 `(AimPoint − EyeLoc).GetSafeNormal()`；`EyeLoc` 由 `GetActorEyesViewPoint()` 取。**不能用 `Target->GetActorLocation()`**，理由见下 |
| **触发** | `combat.DebugAttackInterval`（默认 `0.5` s）调 `UAttackComponent::StartAttack(Aim)` |
| **日志** | 客户端只能算本地的：`ping`（自己的 `PlayerState`，本机 PS 的 `ExactPing` 可用）、`scale`、`back ≈ ping × scale + I`（估算值，非服务器真值） |

**为什么 aim 取「Mesh 位置 + 胶囊半高」，而不是 `GetActorLocation()`**

两件事必须同时满足：

1. **垂直要对齐胶囊中心**：`HitTest.cpp:30` 的 `TargetCenter = TargetSnapshot.Transform.GetLocation()`，快照存的是 `Target->GetActorTransform()`（`URewindSubsystem::RecordSnapshots()`），原点 = 胶囊中心。而 SkeletalMesh 组件原点在**脚底**、比胶囊中心低约 88cm（> 74cm 容差）→ 直接拿 Mesh 位置会系统性 miss。
2. **水平要含网络平滑**：`CharacterMovementComponent.cpp:8366/8397`（`SmoothClientPosition`）把 `MeshTranslationOffset` 加到 **Mesh 的相对位置**上，而 Capsule（`GetActorLocation()`）是**直接跳到最新复制值**的。玩家屏幕上看到的是 Mesh，不是 Capsule。用 `GetActorLocation()` 瞄准，等于瞄「比玩家看到的更新 `I`」的位置 → 判定点比 aim 旧 `v × I ≈ 60cm`，**B 组余量从 74cm 掉到 14cm**（`ping = 500ms` 时仍命中、不会判反；判反阈值是 `RTT < 447ms`，见 §0 ③）。

所以取两者之并：

```cpp
const ACharacter* TargetChar = Cast<ACharacter>(Target);
if (!TargetChar || !TargetChar->GetMesh() || !TargetChar->GetCapsuleComponent())
{
    UE_LOG(LogTemp, Error, TEXT("[DebugAttackDriver] 目标不是 Character 或缺组件，跳过"));
    continue;   // 非 Character 目标不能让 GetMesh() 解引用崩掉
}
const FVector MeshLoc  = TargetChar->GetMesh()->GetComponentLocation();   // 含平滑，原点在脚底
const float   HalfH    = TargetChar->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
const FVector AimPoint = MeshLoc + FVector(0.f, 0.f, HalfH);              // 回到胶囊中心
const FVector Aim      = (AimPoint - EyeLoc).GetSafeNormal();
```

**自洽佐证**：公式里的 `I`（`InterpWindowDemo = 0.1s`）正好等于 CMC 的 `NetworkSimulatedSmoothLocationTime` 默认值（0.1s，`CharacterMovementComponent.cpp:704`）——aim 必须取含平滑的位置，`I` 才对应得上。（`ListenServerNetworkSimulatedSmoothLocationTime = 0.04s` 仅在组件 NetMode 为 `NM_ListenServer` 时生效，`:12088`；客户端是 `NM_Client`，走 0.1s。**但仍需实测验证**，见下面的自检日志。）

**include**（`DebugAttackDriver.cpp`）：`Combat/AttackComponent.h`、`GameFramework/Character.h`、`GameFramework/CharacterMovementComponent.h`、`Components/CapsuleComponent.h`、`Components/SkeletalMeshComponent.h`、`EngineUtils.h`（`TActorIterator`）。

**启动自检日志（前 6 次攻击各打一条，取 `HorizDiff` 最大值再判）**：重建点假设成立的前提是「Mesh 原点正好在胶囊底」。BP 里若给 Mesh 加过 Z 偏移就不成立；平滑没开则 `I` 其实等于 0。

**为什么要取多次最大值**：三角波在折返点速度反向，平滑偏移会趋近 0；单次采样若撞上折返点，`HorizDiff ≈ 0` 会被误判成「平滑没开」。`combat.DebugAttackInterval = 0.5s` 打 6 次约 3 秒，覆盖三角波大半个周期（`DemoDriveRange 600` / `DemoDriveSpeed 600` → 单程 2s、整周期 4s），必然采到匀速段。

```cpp
// SelfCheckCount 是 Driver 的 int32 成员，初始 0
const FVector ActorLoc = TargetChar->GetActorLocation();
const float VertErr = FMath::Abs(AimPoint.Z - ActorLoc.Z);                 // 应 ≈ 0（重建点对）
const FVector HorizDiff = FVector(AimPoint.X - ActorLoc.X, AimPoint.Y - ActorLoc.Y, 0.f);
SelfCheckMaxHoriz = FMath::Max(SelfCheckMaxHoriz, HorizDiff.Size());       // float 成员，记录至今最大
// 两边的 CMC 平滑时间都打出来：靶子那份决定视觉滞后（算 I_eff），自机那份才是实际发给服务器的
const ACharacter* OwnerChar = Cast<ACharacter>(GetOwner());
const UCharacterMovementComponent* TargetCMC = TargetChar->GetCharacterMovement();
const UCharacterMovementComponent* SelfCMC   = OwnerChar ? OwnerChar->GetCharacterMovement() : nullptr;

const float SmoothLoc     = TargetCMC ? TargetCMC->NetworkSimulatedSmoothLocationTime * 1000.f : -1.f;
const float SmoothLocLS   = TargetCMC ? TargetCMC->ListenServerNetworkSimulatedSmoothLocationTime * 1000.f : -1.f;
const float SmoothLocSelf = SelfCMC   ? SelfCMC->NetworkSimulatedSmoothLocationTime * 1000.f : -1.f;
const float Speed    = CVarDemoDriveSpeed.GetValueOnGameThread();       // cm/s，跨 TU 见 RewindCVars.h
const float ExpectCm = Speed * FMath::Max(0.f, SmoothLoc) / 1000.f;     // v_eff × I_eff
const float Ratio    = (ExpectCm > 1.f) ? (SelfCheckMaxHoriz / ExpectCm) : -1.f;

UE_LOG(LogTemp, Log,
    TEXT("[DebugAttackDriver] 自检[%d/6]: VertErr=%.1fcm HorizDiff=%.1fcm MaxHoriz=%.1fcm | 靶子SmoothLoc=%.1f LS=%.1f | 自机SmoothLoc=%.1f | v=%.0f 期望=%.1fcm r=%.2f"),
    ++SelfCheckCount, VertErr, HorizDiff.Size(), SelfCheckMaxHoriz,
    SmoothLoc, SmoothLocLS, SmoothLocSelf, Speed, ExpectCm, Ratio);
```

- `VertErr ≈ 0` → 「Mesh + 半高」确实回到了胶囊中心（若偏几十 cm，说明 BP 给 Mesh 加过 Z 偏移，`HalfH` 不能直接用，需减去该偏移）；
- **横向不要用绝对厘米判，用比值**：`r = MaxHoriz / (v_eff × I_eff)`，`v_eff` 读 `rewind.DemoDriveSpeed`、`I_eff` 读靶子 CMC 的平滑时间（日志里都已打印）。绝对厘米会被靶速带偏——速度调成 400 时期望值只有 40cm，会落进「偏小」区间被误判：

| `r` | 判读 | 处理 |
|---|---|---|
| `0.7 ~ 1.3` | 平滑生效，与公式假设一致 | 正常，继续 |
| `≈ 0.4` | **走了 `ListenServerNetworkSimulatedSmoothLocationTime`**（0.04 / 0.1） | 查 `:12088` 的 NetMode 判据，确认实际生效字段；若确实走 0.04，就把 `I_eff` 换成 0.04 重跑 |
| `< 0.1` | **平滑没开**（`Disabled` 或 `NM_Standalone`，`:8012/:8175`），`I` 实际为 0 | 回头查 Step 0 的 C0-5 |
| `> 1.3` | 另有增益（如 BP 里给 Mesh 加了额外偏移） | 查 Mesh 的 Z 偏移 |
| `= -1` | **拿不到靶子的 CMC**（`GetCharacterMovement()` 为空） | 先查 Step 0 的 C0-1/C0-5，这个数是占位符不是测量结果 |

- **`靶子SmoothLoc` 与 `自机SmoothLoc` 必须相等**：实际发出去的 `LerpMs` 读的是**自机**（见下段），而视觉滞后由**靶子**决定。两者不等时 `r` 仍会显示正常，但服务器拿到的 `I` 是错的——这一条是给「同 CDO」那个前提配的探针。

**顺带把 `I` 改成取真实值，别再人工维持两个常数**：`AttackComponent.cpp:44` 现在发的是硬编码 `RewindConstants::InterpWindowDemo * 1000.0`。既然 `I` 就是 CMC 的平滑时间，改成：

```cpp
float LerpMs = RewindConstants::InterpWindowDemo * 1000.f;   // 兜底：拿不到 CMC 时
if (const APawn* P = Cast<APawn>(GetOwner()))
{
    if (const UCharacterMovementComponent* CMC = P->FindComponentByClass<UCharacterMovementComponent>())
    {
        // 客户端组件 NetMode 为 NM_Client → 生效的是 NetworkSimulatedSmoothLocationTime（0.1s），
        // 不是 ListenServerNetworkSimulatedSmoothLocationTime（0.04s，仅 NM_ListenServer 生效，见 CMC:12088）。
        // 平滑被关掉时视觉滞后为 0，必须上报 0 —— 否则凭空多补 I（600cm/s 下 60cm）。
        LerpMs = (CMC->NetworkSmoothingMode == ENetworkSmoothingMode::Disabled)
               ? 0.f
               : CMC->NetworkSimulatedSmoothLocationTime * 1000.f;
    }
}
ServerAttack(Seq, LerpMs, FVector_NetQuantizeNormal(InAim));
```

这不违反「禁客户端时间戳」——`PLAN §3.4` 禁的是**时间戳**，`lerp_msec` 本来就是允许上报的时长（且服务端仍会 clamp 到 `MaxInterpWindow`）。收益是彻底消掉「改了 CMC 忘了改常量」这个坑。

**`Disabled` 在代码里兜，不只靠 C0-5**：C0-5 是人工检查项，漏查的代价是凭空多补 60cm。上面那行三元把它变成代码级不变量——即便忘了查，最坏也只是少补而不是多补。这也是 §4.0 自检日志里 `r < 0.1` 那一档的兜底。

**读的是攻击方自己的 CMC（前提：同 CDO）**：`GetOwner()` 是攻击方，而决定视觉滞后的是**靶子的** CMC 在 P1 客户端上的实例。两者默认来自同一个 CDO（`NetworkSimulatedSmoothLocationTime = 0.1f`），数值相同；**若蓝图给某个角色单独改过该值，就会不一致**。`StartAttack` 拿不到靶子，所以这里只能取自己的——标定期两个角色都用默认 CMC 即可（Step 0 的 C0-5 顺带确认这一点）。

**这条「同 CDO」前提的探针已经在自检日志里了**（V9-3）：日志同时打印 `靶子SmoothLoc` 与 `自机SmoothLoc`，判据要求两者相等。**不要再单独写一遍交叉校验代码**——早期版本在这里放过一段 `MyCMC` vs `TargetCMC` 的比对块，与自检判据功能重复；且 `TargetCMC` 已在自检代码块里定义过，重复定义会 shadow。

### 4.1 靶子身份必须钉死

现状 `DemoDiscoverAndRegister`（`URewindSubsystem::DemoDiscoverAndRegister()` 里选 `DemoTarget` 那段）取「第一个遍历到的 Pawn」当靶子，顺序不保证 P0 在前。

选到 P1 的后果：`DemoDriveTarget` 每帧 `SetActorLocation` 强拽 P1 角色，P1 的 CMC 持续 `ClientAdjustPosition` 纠偏，**整条链路的延迟特性被污染**，Step 3 数据全废。

改法（服务器侧）：`APawn* P0 = UGameplayStatics::GetPlayerPawn(World, 0);`，失败再回落 `TActorIterator` 并打 warning。

**注意（已定稿）**：`GetPlayerPawn(World, 0)` 只在**服务器**上下文可靠。P1 客户端上调它返回的是 P1 自己（`PlayerIndex` 是本地语义），所以 §4.0 的 Driver 必须用 `!IsLocallyControlled()` 筛，两者不能混用同一套代码。

### 4.2 靶子行程放大

`rewind.DemoDriveRange` 默认 `600`。

理由：回退窗口内位移 = `v × back = 600 × 0.6 = 360cm`（`ping = 500ms`、`Scale = 0.001` 时）。振幅必须大于单次回退位移，否则采样点频繁跨折返、样本大量被判无效。600cm 半幅给 1.6 倍余量。

### 4.2b 攻击范围必须同步放大

靶子沿 Y 往返 ±600，P1 站在距基准 200cm 处（沿 X），则：

```
最远距离 = sqrt(200² + 600²) = 632cm > AttackRange(300)
```

**靶子大半时间在射程外，所有攻击必然 miss，实验直接废。**

处置：`combat.AttackRange` 标定期设 `700`，标定完设回 `300`。

代价：aim 量化误差随距离放大 —— `FVector_NetQuantizeNormal` ~0.5° 在 632cm 上 ≈ 5.5cm，占 74cm 容差的 7%，可接受（300cm 上是 2.6cm）。

### 4.3 事后过滤替代相位门控（定稿）

曾建议「只在三角波匀速段内采样」—— **做不了**：`DemoDriveOffset` 是 `URewindSubsystem` 私有成员、只在服务器存在，而 Driver 跑在 P1 客户端，客户端不知道相位。

替代方案（服务器侧算，同一份数据干两件事）：

```
ratio = delta ÷ (v × back)
  delta = 历史位置 − 当前位置（沿 Y 的标量差，cm）
  v     = rewind.DemoDriveSpeed（600）
  back  = 本次回退量（秒）
```

| `ratio` | 判读 | 处理 |
|---|---|---|
| `≈ 1.0` | 正常，回退量与位移匹配 | **计入命中率** |
| `< 0.8` | 采样点跨了折返，位移被吃掉 | **剔除，不计入** |
| `显著 > 1.0` | **回退过深**（过补偿） | 单独统计，是口径偏大的直接证据 |

**关键约束**：`delta` 和 `ratio` **只能由服务器计算** —— 历史位置是 `SampleHistory` 的结果，客户端拿不到。

### 4.4 标定配置清单（一次说完，避免漏项）

**公共部分**（阶段一、阶段二通用）：

```
rewind.DemoDrive             1     // 默认 0
rewind.DemoFakeAttack        0     // 关假攻击，避免污染日志（默认已是 0）
rewind.DemoRttMs            -1     // 关 demo 延迟覆盖，走真实 ping × scale ← 少了这条，Scale 不参与计算（默认 100）
rewind.DemoDriveRange      600     // 默认 600
rewind.DemoDriveSpeed      600     // 默认 600
rewind.DemoAttackInterval    2     // 假攻击已关，此项无关，留默认
rewind.DemoAttackerOffsetX -200    // 站位：P1 登录时自动站到 P0 侧向 200cm（默认就是 -200，不用设）
combat.AttackRange         700     // 覆盖 ±600 振幅带来的 632cm 最远距离（默认 300，标定完设回）
combat.AttackRadius         40     // 默认 40
net.PktLag           <P1 窗口设>    // 只用来造延迟；设完读实测 ExactPing、不预设换算，ExactPing < 250ms 就加大
net.PktLagVariance           0
net.PktLoss                  0
net.PingExcludeFrameTime     0
```

**阶段一专用**（探针，见 §5.1）：

```
rewind.PingProbe           1
rewind.PingProbeInterval 0.5
```

等样本攒够、判完「行」之后 **`rewind.PingProbe 0`** 关掉再进阶段二。

**阶段二专用**（见 §5.2）：

```
rewind.LatencyScale     <阶段一剩下的两个候选之一>
```

⚠️ **`rewind.LatencyScale` 的默认值是 `-1`（未标定哨兵），不显式设值会直接拒绝计算**、回退量按 0 处理，日志打 Error（见 §3.2(3)）。这是 v13 刻意保留的门禁，不是 bug。

然后**等 ≥ 2 秒**让 `ExactPing` 收敛，再确认实测 `ExactPing ≥ 500ms`（低于 250ms 判别力不足，见 §5.2）。

**开火间隔**：别取靶子往返周期（半幅 600 ÷ 速度 600 → 周期 4 秒）的整数分之一，否则 20 发会落在同一相位。

### 4.5 站位与操作前置

| # | 条件 | 不满足的后果 |
|---|---|---|
| 1 | P1 **自动**站到 P0 侧向 200cm（沿 X）：`rewind.DemoAttackerOffsetX` 默认 -200，登录时服务器放置并补放两次（PLAN v6.2 第 65 条）。人只需确认站位点无遮挡；实测眼位到靶子中心 210 ~ 636cm，`AttackRange 700` 够用 | 超出射程 → 全部 miss |
| 2 | **P1 站定不动** | 客户端预测眼位与服务器眼位差 `速度 × 延迟`，叠加进 aim 误差 |
| 3 | **P0 全程不得输入** | 靶子就是 P0 本尊，每 tick 被 `SetActorLocation` 拽着走，P0 一按方向键就和驱动打架。标定期 P0 只能当木桩 |
| 4 | 靶子必须移动 | 静止时 `v × Δback = 0`，两种口径**零差别** |
| 5 | 真人开火：`Attack()` 的 aim 取 `GetActorEyesViewPoint()` 的朝向，起点由服务器眼位构造 | 两端同源。但判定是「目标中心到线段的三维距离 ≤ 74cm」，线段从眼位出发、高出目标中心 64cm，所以**水平瞄准时侧向容差只剩 `sqrt(74² − 64²) ≈ 37cm`**——瞄靶子身体中线附近，别瞄脚边 |
| 6 | 靶子的 CMC `NetworkSmoothingMode = Exponential`（Step 0 C0-5） | 为 `Disabled` 时没有视觉滞后，`I` 实际为 0，公式退化成过补偿 |

### 4.6 判别力反算（用 `ExactPing` 表述，不预设 PktLag 方向语义）

容差 = 命中半径 40 + 胶囊半径 34 = **74cm**。两次扫描的位移差 `= v × ΔLatencySeconds = 600 × ping_ms/2000 = 0.3 × ping_ms`（cm）。

```
需要 0.3 × ping_ms > 74cm   →   ping_ms > 246ms
留 2 倍余量                 →   ping_ms ≥ 500ms
```

**门槛定在「实测 `ExactPing ≥ 500ms`」而不是「`PktLag = 250`」**：`PktLag` 是单程还是总和，`PLAN.md` 明令不预设（若 `PktLag=250` 被当作总和，则 `RTT = 250ms`，位移差只有 75cm，比容差多 1.3%，等于白跑）。`ExactPing` 是实测 RTT 毫秒值，用它做门槛不依赖任何语义假设。

参考：`ping = 500ms` 时，`0.0005` vs `0.001` 位移差 150cm（2 倍容差），`0.001` vs `0.002` 位移差 300cm（4 倍容差）。

### 4.7 日志 / HUD 字段（服务器与客户端分开）

**服务器日志（全字段）**：

| 字段 | 含义 |
|---|---|
| `ping` | P1 的 `ExactPing`（ms） |
| `scale` | 当前 `rewind.LatencyScale` + 三分支语义标签 |
| `I` | 客户端视觉滞后（ms）= CMC `NetworkSimulatedSmoothLocationTime`（本项目 0.1s = 100ms） |
| `back` | 回退量（秒） |
| `hit_hist` | 按历史位置判定结果 |
| `hit_now` | 按当前位置判定结果（对照） |
| `delta` | 历史位置与当前位置沿 Y 的差（cm） |
| `ratio` | `delta ÷ (v × back)` |

**客户端 HUD（只有三项）**：`ping` / `scale` / `back`（估算）。

`delta`、`ratio`、`hit` **全部是服务器产物**：`delta` 需要 `SampleHistory` 的历史位置，`hit` 需要 `DoHitTest` 的结果。客户端一个都算不出来（v2 把 `hit` 也列进「客户端能算的」是错的）。要看只能走 `Client RPC` 回传，本期不做。

### 4.8 demo 相关注释补正

`DoDemoAttack`（`URewindSubsystem::DoDemoAttack()`）中 `Origin = HistLoc − Aim × 200`、线段延到 `HistLoc + 100X`，**历史点恒在线上** → `bHitHistorical ≡ true`，`div` 只反映「当前点离攻击线多远」，**与回退量无关**。必须加注释：**demo 的 `div` 不能用于标定口径**，它只证明「回拨链路在动」。

`rewind.DemoDrive = 0` 的影响：`RecordSnapshots()` 在开关判断**之前**，所以关掉装置后快照记录照常执行。**2026-11-29 起 `SnapshotBuffers` 不会再为空**——角色在 `BeginPlay` 里自己 `RegisterTarget(this)`，与 demo 装置彻底解耦。在此之前它确实只靠 `DemoDiscoverAndRegister()` 扫掠（`ANetSyncGameMode` 那两个入口没跑，见 C0-4），关掉驱动就等于没有目标、判定体显示「目标数=0」。

**一个已核对的顺序细节**：`RecordSnapshots()` 在 `DemoDriveTarget()` 之前调用，所以快照记录的是**上一帧驱动后**的位置，比当帧显示位置晚一帧（600cm/s 下约 10cm）。因为客户端插值用的是同一批服务器位置，这个偏移在「服务器重建位置」与「客户端显示位置」两侧**同源等量**，不构成比较偏差。

---

## 5. Step 3 — 标定：先用探针定「行」，再用命中率定「列」

**为什么不能只做命中率扫描（v13 修正）**：见 §1.4 的二维表。扫描只能在那张表里选一格，而 `0.001` **同时出现在两格里**（「往返 + `S_recv`」与「单程 + `T_c`」），数值相同、物理结论相反。只做扫描的话，一旦扫出 `0.001`——而 §1 推导认为这正是正确答案——就**无法判读落在哪一格**，而「`PLAN §3.4` 要不要推翻」全看这个。

两层各管一件事，缺一层都不完整：

| | 能定什么 | 定不了什么 |
|---|---|---|
| §3.8 往返探针 | `ExactPing` 是 RTT 还是 RTT/2（**行**） | 回退基准该取 `S_recv` 还是 `T_c`（列） |
| 命中率扫描 | 基准点该取谁（**列**） | 单独定不了 Scale 绝对值——`0.001` 有歧义 |

v1~v12 只写了下面 5.2 这一层，等于用一个实验同时定两件事，出问题无法归因。v13 补回 5.1。

### 5.1 阶段一：探针定 ping 语义（定「行」）

**前提**（`PLAN §5`，一条不能省）：P1 控制台 `net.PktLagVariance=0`、`net.PktLoss=0`、**`net.PingExcludeFrameTime=0`**（最后一项若为 1，会从 RTT 里扣掉服务器帧时间，`ExactPing` 系统性偏低，探针却不会偏低——两者一高一低直接让判据失效）；再设一个固定 `net.PktLag`（**只造延迟，不用它推断延迟**）；**设完等 ≥2 秒**（`ExactPing` 是 4 桶约 1 秒的平滑值，立刻采会读到爬坡段）；连采 3 次读数一致。

**操作**：

1. PIE 2 人，服务器控制台 `rewind.PingProbe 1`
2. 等到日志出现**两行** `[REWIND-PROBE] ... RTT(median)=xxx ms`：第一行在 8 个样本（约 4 秒）、第二行在 16 个（约 8 秒，环形缓冲封顶）。**两行读数一致**才继续——只看到一行就往下走，可能正采在爬坡段
3. 在 **P1 窗口**读 `ExactPing`（`stat net` 的 ping 也行，但注意它是同一个平滑值）
4. 按 §3.8 末尾那张表判「行」

**判据**：

| 观测 | 结论 | 剩下的候选 |
|---|---|---|
| 探针 ≈ `ExactPing`（差 < 30%） | `ExactPing` 就是 RTT | `0.0005` / `0.001` |
| 探针 ≈ 2 × `ExactPing`（`ExactPing` 约为探针一半） | `ExactPing` 是 RTT/2（单程） | `0.001` / `0.002` |
| 差 3 倍以上 / 读数乱跳 | **别继续** | 先查 `net.PingExcludeFrameTime` 是否为 0、是否在 P1 窗口读的、稳态前提 |
| 落在 30%~200% 的灰色带 | **判不了，别硬判** | 探针系统性偏大 16~33ms（跨 ≥1 帧），小 `net.PktLag` 下这个误差占比过高 → 把 `net.PktLag` 加大到 200ms 以上重测 |

**产出**：候选从 3 个缩到 2 个，且这两个在**同一列上左右相邻**——一个对应 `T_c`、一个对应 `S_recv`，物理含义不再重复。

**判完立刻 `rewind.PingProbe 0`**：它每 0.5 秒发一对 RPC，留着会干扰后面的命中率统计。

### 5.2 阶段二：命中率扫描定基准点（定「列」）

**只在阶段一剩下的两个候选里扫**，各 20 次攻击（同一局内切 CVar，不必重启）。前提是 §4.4 那份标定配置已就位，尤其 **`rewind.DemoRttMs = -1`**（否则 `Scale` 根本不参与计算）。

以上排（阶段一判定 `ExactPing` = RTT）为例：

| 组 | `rewind.LatencyScale` | 含义 |
|---|---|---|
| A | `0.0005` | 基准 `T_c` → 回退 `RTT/2 + I` |
| B | `0.001` | 基准 `S_recv` → 回退 `RTT + I` |

若阶段一判成下排，两组换成 `0.001` / `0.002`，含义完全相同（一个是 `T_c`、一个是 `S_recv`）。

只统计 `ratio ≥ 0.8` 的样本（剔除跨折返）。

**判别力**：两组回退量之差 = `v × ExactPing × 0.0005`（上排）。`ExactPing = 500ms`、`v = 600cm/s` → 差 **150cm**，是 74cm 容差的 2 倍；下排差 300cm，更宽松。**若实测 `ExactPing < 250ms`，这个实验不成立**——先把 `net.PktLag` 加上去重来。

**判据**：

| 结果 | 结论 |
|---|---|
| B（`S_recv` 组）> 90%，A < 30% | 口径 = **`RTT + I`**，`LatencyScale` 取 B 的值。`PLAN §3.4` 要改成全程口径，§1 推导成立 |
| A（`T_c` 组）> 90%，B < 30% | 口径 = **`RTT/2 + I`**，`LatencyScale` 取 A 的值。**§1 推导被推翻**，`PLAN §3.4` 原样保留，回头重审 §1.1 |
| 两组都 > 70% | 判别力不足 → 加大 `net.PktLag` 或靶速，重跑 |
| 两组**完全相同** | **先查 `rewind.DemoRttMs` 是不是还是 100** —— 单旗标耦合的症状，不是数据问题 |
| 两组都 < 50% | 另有系统性误差 → 按 §4.5 逐条查（站位 / 遮挡 / 射程 / P0 输入 / `net.PingExcludeFrameTime`） |

命中率 100% 不可达：aim 量化（632cm 上 ~5.5cm）、mesh 平滑残差、折返点切角，合计十几 cm，占 74cm 容差的 20%。

**注意**：匀速直线段 + 线性插值时，插值误差 ≈ 0（这正是「记录定步长、查询连续时间」的意义）。不要把它算进误差清单。

### 5.3 过补偿指标

看 `ratio` 的均值：

- `≈ 1.0`：回退量与实际位移匹配
- `显著 > 1.0`：回退过深 → 说明 Scale 偏大，或 `ExactPing` 本身偏大（含额外处理时间）

### 5.4 检查点

**Step 3 数据必须先给用户看，确认后再进 Step 4。不自动往下走。**

阶段一与阶段二的结果**分开报**，别混成一句「扫完了」——阶段一的结论一旦错，阶段二扫得再准也白搭（两组的物理含义会整体错位一行）。

**实测收口（2026-12-05，Phase 3 Step 3 已执行完，未定稿）**：阶段一探针已判 `ExactPing ≈ RTT`（上排），阶段二在上排两候选 `0.0005`（`T_c`）/ `0.001`（`S_recv`）做了三轮命中率扫描（`net.PktLag` 250ms / 250ms / 500ms，真人 P1 点左键，逐发按 §4.3 用 `|delta|/(v×back)` 剔跨折返）。**三轮都没有落在 §5.2 的任何强判据区间**：250ms 两轮 B>A 但 52.6%/66.7% 与 59.1%/57.9% 互相矛盾，500ms 一轮 33.3%/39.1% 两组都 <50%。`back` 逐发与 `ping×Scale+100ms` 吻合、`ratio` 均值 0.986~0.994、超补偿 0 发 → 公式与取样正确，§4.5 的系统性误差项已排除；真正的混淆源是真人瞄准散布（靶子 600cm/s，100ms 瞄准误差 = 60cm，水平侧向容差仅 37cm），它压过了两组 86~165cm 的历史取样点之差。**结论：判别力不足，两个候选都未被数据支持也未被证伪。** 原始逐发日志与统计见 `CHANGES.md`（二十一）22:25 / 22:35 补记。

**后续定稿（2026-12-05，见 §6 / §11 v15→v16）**：用户裁定「按方案来 = 填方案里的数字」——`LatencyScaleUncalibrated` 定稿 **`0.001`**（上排 `S_recv` 格）。依据是架构推导而非命中率：阶段一探针定 `ping=RTT`（行已定），基准只能落 `S_recv`（禁客户端时间戳、拿不到 `T_c`，必须补上行段），故回退整段 RTT；`0.001` 同时是毫秒→秒的单位换算。阶段二只作"未证伪"的旁证，**没有把方向一致写成实测证明**。代码常量与 CVar 默认值已同步、UBT 编译 `Result: Succeeded`；`ComputeRewindTime` 对系数 <=0 的 Error 早退保留为防御分支（防控制台设回哨兵）。

### 5.5 Phase 4 开/关回拨对照实测（2026-12-05，定稿后的效果验证）

Step 4 定稿解决的是「回拨量算对了没有」（证据链 = 架构推导 + 源码定 ping 语义 + 阶段一探针复核）；本节解决另一个问题：**回拨这个机制到底有没有用**。做法是同条件下只切 `rewind.LatencyScale`，看命中率是否随开关而变。

**配置**：PIE `Play As Listen Server` + 2 玩家，P1 攻击 / P0 靶子 600cm/s 往返；`rewind.DemoRttMs -1`（真实 ping 进公式）、`rewind.DemoDrive 1`、`DemoDriveSpeed 600`、`DemoDriveRange 600`、`combat.AttackRange 700`、`net PktLag=500`，其余仿真参数为 0。唯一变量 `rewind.LatencyScale`。两组均由用户在 P1 窗口真人点左键，统计起点记在点击前。

| 项 | 开组（回拨开） | 关组（回拨关） |
|---|---|---|
| `rewind.LatencyScale` | `0.001`（定稿） | `1e-7`（回拨量≈0，只剩 100ms 插值窗） |
| 发数 | 21（Seq 1~21） | 22（Seq 22~43） |
| **命中率** | **16/21 = 76.2%** | **3/22 = 13.6%** |
| 严格 ratio 过滤后 | 11/15 = 73.3% | 3/21 = 14.3% |
| `back` 窗口 | 均值 622.9ms（ping 522 + 插值 100） | 恒 100.1ms（只剩插值窗） |
| 靶子位移 `deltaY` | 约 ±375cm | 约 ±60cm |

**判读**：靶速 600cm/s × 各自回拨窗口 —— 开组 600×0.623≈375cm、关组 600×0.1=60cm，与日志 `deltaY` 完全吻合，说明取样的确实是各自回拨时刻的历史位置。开组回到 623ms 前靶子所在处 → 命中率高；关组只看当前位置 + 100ms 插值 → 靶子已跑开 60cm → 基本空砍。差值 62 个百分点，**延迟补偿的价值坐实**。关组仍有 3 发命中，是瞄准误差碰巧抵消 60cm 偏移 + 命中体积容差，属正常散布，不影响对照结论。

**边界（别过度解读）**：这是「开=命中、关=空砍」的**定性**对照，证明机制有效。
**附带完成的定量自检（PLAN §5⑤）**：本实验在 `PktLagVariance=0`、`PktLoss=0` 稳态下跑，日志逐发带 `ping` / `lerp` / `rewind` / `serverNow` / `back`，可直接核对 `(ServerNow − rewind_time) − (ping×Scale + lerp)`：开组 21 发 |差值| 最大 **0.050ms**、平均 0.018ms；关组 22 发最大 0.0007ms；**43 发全部在 ±10ms 判据内，无超标**。即回拨量不仅「机制有效」，「算得准」也已定量坐实（此前 §5⑤ 标为未做，现补记为已完成；脚本 `p4_quant.py`）。
 注：该定量自检只在稳态成立，开抖动/丢包时 `ExactPing` 平滑值会漂移，差值超 ±10ms 属预期漂移。

**场景 B 的量化证据（2026-12-06 补记）**：本实验日志同时打 `histLoc`（服务器判定位置）与 `curLoc`（P0 实际位置），可直接量化「已离开却判中」——开组 39 发命中中 **33 发（84.6%）的 `|deltaY|` 超过命中容差 74cm**（攻击半径 40 + 胶囊 34），最大 Seq=50 判定在 Y=430.8 而 P0 实际在 Y=51.9，**已离开 378.9cm（5 倍容差）仍 `hit=1`**。即 PLAN §7 讲稿第 8 条「被命中悖论」：判的是 `rewind_time` 时刻（约 623ms 前）的 P0，权威坐标全程未变、不触发和解。数据取自 `NetSyncLab-backup-2026.12.05-10.16.00.log`（主日志已被后续编辑器重启重写）。

**记录**：原始逐发日志在 `NetSyncLab.log` 第 4626~6288 行（及上述备份）；统计脚本 `p4_report.py` / `p4_mark.py`，配置脚本 `ue_p4_on.py` / `ue_p4_off.py`，均在 `C:\Users\KAFKALOVEU\AppData\Local\Temp\netsync_patch\`。零代码改动，详见 `CHANGES.md`（二十五）。

---

### 5.6 aim 夹角校验的「不误杀」验证（2026-12-06）

§6.9 的 aim 校验（`ServerAttack_Implementation()` 里 `MaxAimDeviationDeg = 90°`）落地时只到编译级，本节补真机验证。

**只验一件事：正常瞄准不会被打成非法。** 「越界是否真被拦」不在此节——伪造越界必须直发 RPC，而脚本上下文里 Server RPC 会被引擎改成本地执行，`ServerAttack` 也不是 `BlueprintCallable`，无法脚本直调。

**环境**（`ue_aimchk.py`）：`LatencyScale 0.001`、`DemoRttMs -1`（真实 ping）、靶子 `DemoDrive 1 / Speed 600 / Range 600`、`combat.AttackRange 700`；客户端 `net PktLag=100`、**`PktLoss=0`**（不丢包，排除重发变量）、`PktOrder/PktDup=0`。

| 指标 | 结果 | 判据 |
|---|---|---|
| 服务器收到攻击 | 13 发（用户实打，比要求多 3 发） | > 0 |
| **夹角超限警告** | **0 条** | 必须 0 |
| 进入判定（`判定完成`） | 13 次 | = 发数 |
| 来源 | 全部 `local=0` / `owner=BP_ThirdPersonCharacter_C_1` | **必须 P1** |
| Seq | 1~13 连续、无重复 | 幂等正常 |
| 顺带命中 | 9/13 = 69.2%（ping≈120ms） | 非判据 |

**判据为什么必须是 `local=0`**：P0 开火走 `HasAuthority()` 分支直接进 `ServerResolveAttack`，**根本不经过 `ServerAttack_Implementation`**，也就不过校验。只有 P1（远程客户端）的 RPC 才进校验分支。

**基准朝向的实测印证（顺带查清）**：`BP_ThirdPersonCharacter` 的 CDO 是 `bUseControllerRotationYaw=False` + `bOrientRotationToMovement=True` → 站着不动时 `ActorRotation` 恒 `(0,0,0)`、`ActorForwardVector` 恒 `(1,0,0)`；但 `APawn::GetActorEyesViewPoint()` 返回 **ControlRotation**：

```
BP_ThirdPersonCharacter_C_1  ctrlRot=(p356.0 y68.1 r0.0)  actorRot=(p0.0 y0.0 r0.0)
   eyesViewPoint rot = (p356.0 y68.1 r0.0)   ← 与 ctrlRot 一致
```

末发 `Seq=13` 的 `aim(yaw=63.9, pitch=-3.8)` 与服务器 `ctrlRot(yaw=68.1, pitch=-4.0)` 夹角 **4.2°**（余量 85.8°）。**若基准改用 `GetActorForwardVector()`**（恒 `(1,0,0)`），末发偏差变 **68.0°**、13 发中 `Seq=12` 到 **73.7°**，距 90° 只剩 16.3° —— 玩家往侧面一转就误杀。这组数据正面支撑了 §6.9「基准必须用眼位朝向」的理由。

**结论**：基准、`Clamp(-1,1)`、90° 上限三项在真机链路上均按预期工作，**PASS**。脚本：`ue_aimchk.py` / `p4_mark.py aimchk` / `aim_check_report.py p4aimchk`（key 前缀带 `p4`）。零代码改动，详见 `CHANGES.md`（三十二）。

---

## 6. Step 4 — 定稿

**前置**：Step 3 数据经用户确认。

### 6.1 固定口径

把 `RewindTypes.h` 的 `LatencyScaleUncalibrated` 改成定下的值，并把哨兵语义注释一并替换成结论注释（保留判定依据，引用 §5 阶段一的探针中位数、`ExactPing` 读数；阶段二命中率若判别力不足，如实写"未证伪"，不要写成"实测证明"）。

**本次实际落值（2026-12-05）= `0.001`**：依据 = 阶段一探针判 `ping=RTT` + §1.4 上排 `S_recv` 格 + 架构推导（禁客户端时间戳 → 基准只能 `S_recv` → 回退整段 RTT）；阶段二三轮命中率判别力不足，仅作未证伪旁证。用户拍板按推导定稿。注释已按此写入 `RewindTypes.h` 与 `RewindSubsystem.cpp`。

**注意**：改完之后 `CVarLatencyScale` 的默认值会自动跟着变（它取的就是这个常量），不需要改第二处。**落点只有这一个常量**——这正是 v13 拒绝「`constexpr` + CVar 并存」的原因。`ComputeRewindTime` 里系数 <=0 的 Error 早退**保留**（防御控制台设回负值），正常路径不再触发。

**顺带把 `PLAN.md` 的对应措辞同步**（见 §6.4）：`PLAN §3.3.1` 那行 `constexpr double PingScale = -1.0;`，以及同节与 §5 里的另外三处「`PingScale` 哨兵」表述，都要按新命名与新语义重写，别只改常量表。

### 6.2 `HitTest` 升级真 capsule

当前 `HitTest.cpp:35-37` 用点到线段距离 + 球近似，`CapsuleHalfHeight` 一次都没用，Z 轴完全不区分 —— 站在靶子头顶 34cm 内也算命中。改用 `ClosestPointOnSegment` + 轴向圆柱/胶囊距离。

**升级后必须用小样本复测一次**（各 5 次即可）：球近似在水平方向与真 capsule 等价，但垂直方向容差不同，可能改变边界样本的判定。若复测结论翻转，先查是否是垂直方向导致的。

### 6.3 Q6 一致性：半高与蹲伏的取整策略矛盾

现状：`CapsuleHalfHeight` 走 `Lerp` 插值，`bCrouched` 走 `Alpha < 0.5 ? A : B` 二选一。

矛盾：A 站立（88）、B 蹲下（44），`Alpha = 0.5` 插出 **66cm —— 游戏中从未存在的身高**，同时 `bCrouched` 报告的是某一端的真值。UE 的蹲伏是瞬时离散跳变，不存在「蹲了 37%」。

取**方案 i**：半高也跟 `bCrouched` 离散取值，与蹲伏状态保持一致。同时 `URewindSubsystem::RecordSnapshots()` 的 `bCrouched = false` 占位要接真实值（`Character->bIsCrouched`）。

### 6.4 `PLAN.md` → v6.1，五处

1. `PLAN §3.4` 改写为基准点版本（`S_recv − RTT − I`，并解释为什么不是 `RTT/2`）
2. `PLAN §3.4` 补一句：禁止客户端时间戳 → 服务器只能以收到时刻为基准
3. `PingScale` → `LatencyScale`，注释里的「单程/往返」双候选改为「按实测定值」
4. 补 `I` 的口径定义（`InterpWindowDemo` 是**客户端视觉滞后** = CMC 网络平滑时间，不是服务器缓冲深度）；并写明它对应 `NetworkSimulatedSmoothLocationTime`（默认 0.1s）而非 `ListenServerNetworkSimulatedSmoothLocationTime`（0.04s，仅 `NM_ListenServer` 生效）
5. 复核 `MaxRewind = 1.0s`：`ping 500 + I 100 = 600ms < 1000ms`，够用；`ping` 上到 900ms 以上要重算

### 6.5 docx 同步

桌面 CMC 版文档只同步 1~2 处口径短语（「回退量 = 往返延迟 + 客户端视觉滞后」），**不复制数值**。

### 6.6 `ResendPending`：已实现（2026-12-05，Phase 4）

原「留 TODO」已闭合：客户端 `FPendingAttack` 队列存完整参数，每 0.25s 倒序重发未 ack 指令，超 12 次（3s）丢弃；队列空则 `ClearTimer`。`net.PktLoss=20` 下实测 **51/51 送达、无重复结算**（详见 §5.5 与 `CHANGES.md` 二十九）。归属说明见 §7 表格（已同步改为「已实现」）。

### 6.7 收尾复原

`combat.AttackRange` 设回 `300`。（v14：`combat.DebugAttackInterval` 与 Driver 已不存在，这句作废。）`rewind.DemoFakeAttack` 与 `rewind.DemoRttMs` 按是否保留 demo 决定。

---

## 7. scope 边界（已与评审确认，本次不做）

| 项 | 不做的理由 |
|---|---|
| 客户端上报时间戳 | `PLAN §3.4` 明令禁止（客户端可控量不能作回拨依据） |
| ~~P3 重发实现~~ **已实现（Phase 4，2026-12-05）** | 原本不做的理由成立：重发会让 `S_recv` 后移、回退量算偏，**所以标定期间（Phase 3）必须关重发**。现已按 `FPendingAttack` + 0.25s 重发 + 12 次上限落地，`PktLoss=20` 下实测 51/51 送达；标定量不受影响（重发只在 Phase 4 验收时开） |
| 改 TPS 相机 | 自动攻击用 `EyePos`，视差为 0，改相机是白付代价 |
| 动 `Variant_*` 目录 | 模板自带，与网络同步无关 |
| `MaxAimDeviationDeg` 校验（P4） | 与口径无关，属 Phase 4 安全加固 |
| 专用靶子 Actor | 用 P0 当靶子有代价（§4.5 第 3 条），但造一个复制的靶子要重做登记/复制链路，不划算 |
| `Hit` 结果 RPC 回传给客户端 HUD | 标定看服务器日志足够；上屏是 Phase 4 表现层的事 |

**v2 的「不拆 `bDemoAutoAttack` 开关」一条已撤回**：它直接阻断 Step 3，必须在本期拆（§3.2）。

---

## 8. 裁决结论与遗留

| # | 议题 | 结论 |
|---|---|---|
| 1 | `GetPlayerPawn(World, 0)` 找靶子 | **定稿**：服务器侧可用；客户端必须用 `!IsLocallyControlled()` 筛（§4.1） |
| 2 | 「匀速段门控」 | **否**：`DemoDriveOffset` 服务器私有，客户端做不了 |
| 3 | 事后过滤 `ratio < 0.8` 剔除 | **采纳**：替代 2，服务器侧算（§4.3） |
| 4 | 「关掉装置 = 快照停」 | **限定成立**：只在当前 `BP_ThirdPersonGameMode`；`ANetSyncGameMode::PostLogin` 也会登记（§4.8） |
| 5 | `0.0005` 的语义 | **v1 错，已改**：它是「旧公式对照臂」，不是「ping 是单程」；新增 `0.002`（§1.4） |
| 6 | demo 参数可调性 | **v3 改 CVar**：6 个参数全部转 CVar，删 `ClampMax`（§3.2） |
| 7 | 完美玩家模型落点 | **v3 定**：`UDebugAttackDriver` 挂 `ANetSyncLabCharacter`，不挂 abstract PlayerController（§4.0） |
| 8 | 单旗标双职责 | **v3 拆三**：`DemoDrive` / `DemoFakeAttack` / `DemoRttMs`（§0 ①、§3.2） |

---

## 9. 执行顺序与依赖

```
Step 0（挂载核查 + C0-1 修复）—— ✅ 2026-11-28 全部通过，见 §2
  ├→ C0-1 ✅ 已修复：C++ 挂载 AttackComponent（编译 Succeeded，CDO 组件数 6→7，replicates=True）
  ├→ C0-2 ✅ PlayerControllerClass = BP_ThirdPersonPlayerController_C（仍选角色落点）
  ├→ C0-3 ✅ DefaultGameMode = BP_ThirdPersonGameMode_C
  ├→ C0-4 ✅ PostLogin + BeginPlay 双入口都在（v3 表述已修正）
  └→ C0-5 ✅ 无 CMC 子类、BP 零覆盖 → 引擎默认 Exponential + 0.1s
       └→ Step 1（9 文件：6 改 + 3 新增；含 §3.8 探针组件 + Generate 工程 + 编译验证 + V0~V4）
                 └→ Step 2（CVar 化后切标定配置 + 站位（v14：站位已自动化，Driver 已作废））
                      └→ Step 3（阶段一探针定行 → 阶段二两点扫描定列 → 数据交用户确认）
                           └→ Step 4（定稿 + 复核 + 复原）
```

**Step 1 之前不要动 `LatencyScale`**：取 ping 还是 0、判定体还是空的，改数值不会有任何可观测变化。

**Step 3 阶段二之前必须确认 `rewind.DemoRttMs = -1`**：否则 `Scale` 不参与计算，两组数据完全相同。同理**阶段一做完要关掉 `rewind.PingProbe`**，否则探针 RPC 会干扰命中率统计。

**每步完成后**：按项目规则跑 UBT 编译 + Generate 工程文件（**Step 1 新增 3 个文件，这步不能省**），并在 `CHANGES.md` 顶部追加台账条目。

**编译前提醒**：`lib.rsp` 的孤立 `/DEF` 会每次重建 makefile 复发，标准流程是「跑一次造 makefile → 删 `/DEF` → 再跑一次」，详见 `CHANGES.md` 事实区。

---

## 10. 待办问题清单（本次不修，登记备查）

| 编号 | 问题 | 位置 |
|---|---|---|
| P3 | `ResendPending()` 空函数，未 ack 指令永久滞留；重发还会导致 `S_recv` 基准偏移。**归属已定（见 §11 V13-13）**：`PLAN §3.8` 的「`net.PktLoss=20` 下 50/50 送达」属 **Phase 4** 验收，**Phase 3 只验幂等**（重复 `Seq` 被丢弃、50 次只结算 50 次伤害）。重发不能和标定同时做——重发让 `S_recv` 比玩家按下晚一大截，`rewind_time` 会回拨过头、污染标定量 | `AttackComponent.cpp:117`（`ResendPending`）、`:46`（重发 TODO） |
| P4 | aim 只有长度校验，`MaxAimDeviationDeg = 90` 从未使用 | `AttackComponent.cpp:50` |
| P7 | `Lerp` 的 `int64 Tick` 参数冗余（唯一调用点就传 `A.Tick`）；`Num()==1` 子条件冗余 | `SnapshotBuffer.h:72/92/48` |
| P8 | ~~`bDemoAutoAttack` 默认 true，切 false 撞 `checkf`~~ → 成员已删（§3.2），**消解**。v13 起「未标定」走的是**有意的早退 + Error 日志**（§3.2(3)），不是崩溃 | — |
| **P9** | **`UAttackComponent` 在 C++ 全工程无挂载点** —— 已实测确认（BP 组件数 0、构造函数无 `CreateDefaultSubobject`、无 `*Attack*` 资产、事件图无 `AddComponent`、`StartAttack` 零调用者） | **已修复（2026-11-28）**：`ANetSyncLabCharacter` 加 `CreateDefaultSubobject<UAttackComponent>`，编译 Succeeded、CDO 组件数 6→7、`replicates=True`。见 §2.2 |
| **P10** | ~~`ANetSyncLabPlayerController` 是否被使用未核实~~ → **已核实**：`PlayerControllerClass` 指向其 BP 子类，但落点仍选角色（§2.3），**此条消解为「不需要」** | — |
| 新 4 | P1 客户端上 `GetPlayerPawn(World, 0)` 返回 P1 自己（PlayerIndex 本地语义） | — |
| 新 6 | `rewind.DemoDrive` 关掉时的「快照空转」只在当前 GameMode 下成立 | `NetSyncGameMode.cpp:44-58` |

---

## 11. 修订记录

### v16.2 → v16.3

| 编号 | 问题 | 处理 |
|---|---|---|
| **V16.3-1** | aim 夹角校验（§6.9）只有编译级证据，台账（三十一）自己写着「没有跑不为误杀的实机验证」 | 新增 §5.6：13 发全 `local=0`、0 条超限警告、13 次进入判定 → PASS；并补实测数据证明基准必须用 `GetActorEyesViewPoint`（用 `GetActorForwardVector` 会把末发从 4.2° 变成 68.0°、最大 73.7°，距 90° 仅 16.3°） |

### v16.1 → v16.2

来源：2026-12-05 Phase 4 开/关回拨对照实测完成。**结论、系数、公式、流程均未变，只补效果验证数据。**

| # | 问题 | 处置 |
|---|---|---|
| **V16.2-1** | §5.4 只记到 Step 4 定稿与「阶段二判别力不足」，没有定稿后「回拨机制到底有没有用」的实测证据，下次接手会把 Phase 4 对照当成没做 | 新增 §5.5：开 `0.001` / 关 `1e-7` 两组真人点击对照，开 76.2%（16/21）vs 关 13.6%（3/22），差 62pp；`back` 与 `deltaY` 逐发吻合 `600cm/s × 回拨窗`，附配置表、判读与边界说明。指向 `CHANGES.md`（二十五）原始日志 |
| **V16.2-2** | 头部状态行停在 Step 4，未反映 Phase 4 对照已完成 | 版本 v16.1→v16.2，状态行补「Phase 4 开/关回拨对照已实测通过」；PLAN v6.5→v6.6 同步（§5 Phase 4、§6 场景 C、修订第 74 条） |

### v16 → v16.1

来源：2026-12-05 用户追问「UE 官方文献有说明，哪需要自己测」后查证。**结论、系数、流程均未变，只补证据层级。**

| # | 问题 | 处置 |
|---|---|---|
| **V16.1-1** | §1.4 写「行由阶段一探针定」，但 UE 5.6 源码已能定 `ExactPing = 整段 RTT`——探针不是必需，讲稿说「不实测就不知道」会被追问文献时站不住 | §1.4 加「证据层级」：源码 `NetConnection.cpp` 的 `RTT = CurrentTime − OutLagTime` → `UpdatePing` → `ExactPing`；官方 API 文档只给单位不给定向语义；探针 234.5 vs 234.0ms 降为复核。PLAN v6.4→v6.5 第 73 条同步，§7 讲稿第 15 条改口径 |
| **V16.1-2** | `AttackComponent.cpp` 取值处注释仍写「语义未定、由阶段一探针判定」，与定稿结论矛盾 | 注释改为「整段 RTT + 源码证据链 + 探针复核」，备份 `AttackComponent.cpp.bak-20261205-1731`。两阶段流程 / 探针组件 / 判据表 / 系数 0.001 全部保留 |

### v15 → v16

来源：2026-12-05 用户明确「按方案来 = 填方案里的数字」，Step 4 系数定稿。**改代码常量 + 全文口径同步，公式结构与判定逻辑未变。**

| # | 问题 | 处置 |
|---|---|---|
| **V16-1** | 阶段二三轮判别力不足，系数一直空着（哨兵 -1），演示要脚本临时设值才能跑 | 定稿 `0.001`（§1.4 上排 S_recv 格）；依据 = 阶段一探针 ping=RTT + §3.4② 架构推导（禁客户端时间戳→基准只能 S_recv→回退整段 RTT）+ 毫秒转秒单位换算；阶段二只作未证伪旁证，不伪造成实测证明 |
| **V16-2** | 方案头部与 §5.4 仍写「未定稿、哨兵保留」，§6.1 只写"改成实测值"没落值 | 头部版本 v15→v16、状态改为 Step 4 已定稿并编译通过；§5.4 加「后续定稿」段；§6.1 写明实际值 `0.001` 与判定依据 |
| **V16-3** | 代码常量 / CVar 注释 / 启动日志分类 / ComputeRewindTime 早退提示仍写"未标定哨兵" | `RewindTypes.h` 常量 -1.0→0.001 + 结论注释；`RewindSubsystem.cpp` 的 CVar 描述、启动日志 scale 分类（定稿/对照臂/非法负值）、非法值 Error 文案同步；`RewindSubsystem.h` 注释同步。**系数 <=0 的早退分支保留**作防御。UBT 重试后 `Succeeded` |
| **V16-4** | `PLAN.md` 与桌面 docx 讲稿口径未同步 | PLAN v6.3→v6.4，修订记录第 72 条写明「原设计 / 改成什么 / 为什么」；全文五类（公式块 / 常量表+注释 / 类表 / 讲稿第 4、15 条 / 风险清单三条）同步；docx 讲稿按办公文档技能改并磁盘校验 |

### v14 → v15

来源：2026-12-05 阶段二三轮实测收口（用户指令：按方案来，不填常数、不定稿）。**改动仅限状态与修订记录，公式 / 常量 / 判据表一字未动。**

| # | 问题 | 处置 |
|---|---|---|
| **V15-1** | 头部状态停在「Step 3 待跑」，与工程现状不符（阶段一已判 RTT，阶段二已跑三轮） | 状态行改为「Step 3 已跑完、判别力不足、未进 Step 4、哨兵保留」；版本 v14 → v15 |
| **V15-2** | §5.4 只写「数据必须给用户看」，没记录实际结论，下次接手会以为标定还没做 | §5.4 末尾加「实测收口」段：三轮配置 / 命中率 / 为什么判不出来 / 停在 Step 3 的原因，指向 CHANGES 原始日志 |
| **V15-3** | `PLAN.md` 仍是 v6.2，没记阶段二已跑但未定稿 | 同步升 v6.3，修订记录加第 71 条，措辞与本文一致 |

### v13 → v14

来源：2026-12-04 全面审查 + 工程现状核对（用户指令：文档改成实测值、配置清单对齐代码、事实错误更正）。

| # | 问题 | 处置 |
|---|---|---|
| **V14-1** | §4.0 `DebugAttackDriver` 整节写的是「Step 3 的唯一数据源」，但该组件已取消（CHANGES 2026-11-29（八）：用户自己操控 P1 攻击，`IA_Attack` + 左键接通） | §4.0 标题下加作废说明；正文保留作设计记录（aim 取 Mesh 位置 + 胶囊半高的结论仍对，只是改由真人瞄准代替）；§6.7、§9 同步 |
| **V14-2** | §4.5 第 1 条要求「P1 走到 P0 约 200cm 处」，靠人手走，没有任何机制保证；不站对实验不成立 | 已落地：`rewind.DemoAttackerOffsetX`（默认 -200）+ `OnPossess` 自动站位 + 两次补放（PLAN v6.2 第 65 条）；§4.5 表第 1 条改写 |
| **V14-3** | §4.4 配置清单没写各项的工程默认值，容易漏设（`DemoRttMs` 默认 100、`AttackRange` 默认 300） | 清单逐行标注默认值；`net.PktLag` 那行写明「只在 P1 窗口设、设完读实测 `ExactPing`」；补「开火间隔别撞 4 秒周期」 |
| V14-4 | §3.8 代码骨架注释写「`World->GetTimeSeconds()` 是 float」——UE 5.6 里它是 double | 注释改为「受暂停 / 时间膨胀影响，且要单一时钟」；代码侧注释已同步 |
| V14-5 | 头部状态停在「Step 1 待执行、零新增代码改动」，与工程现状不符 | 状态行更新为：Step 0 / Step 1 已落地，Step 3 待跑 |
| V14-6 | 头部仍把 `待评审-延迟补偿口径争议.md` 列为配套阅读 | 该文件已删除（争议全部落地），头部注明 |
| V14-7 | §4.5 没提判定几何对真人瞄准的限制 | 第 5 条补：水平瞄准时侧向容差只剩约 37cm（74cm 里被 64cm 眼高吃掉），这种 miss 与延迟无关，读阶段二命中率时要记着 |

**实现现状补充（v14，写在这里免得再丢）**：`ServerAttack` 的去重已换成窗口位图（PLAN v6.2 第 67 条），但**真实 RPC 链路从未端到端验证过**——编辑器脚本里调 RPC 会被引擎改成本地执行（`AActor::GetFunctionCallspace` 的 `GAllowActorScriptExecutionInEditor` 分支），脚本测不了，要人在 P1 窗口点一次左键、看服务器日志里有没有 `Seq=… local=0 ping=…` 这行。

### v12 → v13

来源：用户指出「哨兵那个不是等着我来写吗，怎么目的变了，你忘记路线规划了」。核对 `PLAN §3.3.1 / §5` 后确认——**方案擅自推翻了 PLAN 的两处设计，且没做交代**。

| # | 问题 | 处置 |
|---|---|---|
| **V13-1** | **推翻了哨兵设计**：v1~v12 把 `PingScale = -1.0` 删掉、默认填 `0.001`，理由是「Step 3 会实测，哨兵使命结束」。这是时序颠倒——PLAN 是「先标定 → 再定死」，哨兵保护的正是「标定没做」这段 | §3.1 整节重写：哨兵保留、更名 `LatencyScaleUncalibrated`、默认 `-1`；补「三层门禁」与「第四种同症状故障」的论证 |
| **V13-2** | 首次使用处的 `checkf` 在 Shipping 会被移除，只靠断言等于发行版裸奔（`PLAN §3.3.1` 原文要求改早退） | §3.2(3) 改成 `if (!(Scale > 0.0)) { UE_LOG(Error, ...); return ServerTimeSeconds; }` |
| **V13-3** | `constexpr` 与 CVar 若并存 = 两处真源 | §3.1 定案：只保留 CVar 一处参与计算，`constexpr` 仅作「CVar 初始化默认值的来源」；给两阶段分工表 |
| **V13-4** | **漏掉 PLAN §5 的往返探针**（`PLAN §5`），把标定路线整个换掉却没记录 | 新增 §3.8：`URewindPingProbe` 组件（`.h`/`.cpp` 完整可粘贴）+ 挂在 `ANetSyncLabPlayerController` + Subsystem 驱动 + 判「行」对照表 + 稳态前提 |
| **V13-5** | Step 3 单层扫描无法判读 `0.001`——而它恰是最可能的正确答案 | §5 重构成两阶段：5.1 探针定「行」→ 5.2 两点扫描定「列」；判据表按阶段重写 |
| V13-6 | §1.4 第 2 条「不需要先判定 ping 语义」与新增的阶段一冲突 | 补分层说明：追求「能打中」时不需要，追求「说得清为什么能打中」时必须 |
| V13-7 | 验收判据缺一条「哨兵还活着」的验证 | §3.7 新增 **V0**：不设 `LatencyScale` 时应打 Error 且回退量 = 0 |
| V13-8 | §6.1 常量名与「删掉候选注释」的处置过时 | 改为改 `LatencyScaleUncalibrated` + 同步 `PLAN §3.3.1 / §5` 四处措辞 |
| V13-9 | §9 执行顺序写着「4 文件」「三点扫描」 | 改「**9 个文件（6 改 + 3 新增）**」——此前算「5 文件（4 改 + 1 新增）」时漏了 §3.8 的探针 3 个文件与 PC 挂载的 2 处；「阶段一 → 阶段二」；补「阶段一做完关掉 `PingProbe`」「新增文件后必须跑 GenerateProjectFiles」 |
| V13-10 | §3.8 / §5.1 稳态前提漏写 `net.PingExcludeFrameTime=0`，只在判据的「排查项」里出现 | 补进前提（为 1 时 `ExactPing` 扣掉服务器帧时间会**系统性偏低**，而探针不会偏低——两者一高一低直接让判据失效）。同步 `PLAN §5`。 |
| V13-11 | 探针样本数三处表述不一致：`DrivePingProbe` 在 8 个打印、§3.8 稳态段写「16 个样本中位数」、§5.1 写「8 个以上」 | 统一为「每 0.5s 一对，环冲封顶 16；**8 个打一次、16 个再打一次，两次一致才算进稳态**」，代码同步改为 `if (N == 8 \|\| N == 16)` |
| V13-12 | 阶段一判据「探针 ≈ `ExactPing`」没有量化阈值，中小 `net.PktLag` 下无法判读 | 两张判据表都补「差 < 30%」阈值与 **30%~200% 灰色带**：探针跨 ≥1 帧、系统性偏大 16~33ms，小 `net.PktLag` 下占比过高 → 把 `net.PktLag` 加到 200ms 以上重测 |

| V13-13 | **「50/50 送达」与分阶段硬冲突**：`PLAN §3.8` 要求 `net.PktLoss=20` 下 50/50 送达，但 P3 把 `ResendPending()` 登记为「本次不修」，没有重发就不可能 50/50 | **归属划清**：50/50 属 **Phase 4** 验收，**Phase 3 只验幂等**（重复 `Seq` 被丢弃、50 次只结算 50 次伤害）。理由不只是「重发没写」——**重发会让服务器 `S_recv` 比玩家按下晚一大截、`rewind_time` 回拨过头，直接污染 Phase 3 正在标定的量**，两者不能同时验。同步 `PLAN §3.8` 与 §10 的 P3 |
| V13-14 | **「P0 开火 = 什么」三处互斥**：`PLAN §7/§9/§12` 说「只剩插值窗口 ≈0.1s」，本文件 V3 判据说「= 0，不是 0.1」 | 以**代码为准**定死：`StartAttack()` 里 `Owner->HasAuthority()` 分支直接 `ServerResolveAttack(Seq, **0.f**, Aim)`，`LerpMilliseconds` 传的是 0（只有非权威分支才传 `InterpWindowDemo*1000`），所以 **P0 开火回退量 = 0**。V3 判据是对的，**PLAN 三处已改**；并补「若 P0 算出 0.1，说明有人给 `LerpSeconds` 塞了默认值」与「V0/V3 同值不同路径」的区分 |
| V13-15 | **故障计数不只是「三 vs 四」，枚举都对不上**：本文件 3 处写「三种（含哨兵漏检）→ 多出第四种 = 静默用未标定系数」，而 `PLAN §5/§9` 的四类是「①二次减半 ②取错 P0 的 ping ③补偿本身没生效 ④哨兵漏检」——**同一个数字、两套清单** | 统一到 PLAN 枚举。并修正一处因果表述：给默认值 `0.001` **不是「多出第五种」，而是把 ④ 伪装成正常**（唯一线索「未标定」的 Error 也没了） |
| V13-16 | **行号引用全线失效**：本文件 34 处 `PLAN.md:行号` 涉及 11 个行号，PLAN 从 481 行增到 487 行后全部指错（如「`PLAN.md:370` 列的三种」实际指向「场景 A」）；另有 9 处源码行号（`RewindSubsystem.cpp:155/162/163/137/143/204-226/218-224/298-299`、`AttackComponent.cpp:101`）因回退后文件差 1~2 行而偏移 | **PLAN 引用 → 章节号**（§3.3.1 / §3.4 / §5 / §9 / §12），**源码引用 → 函数名**（`URewindSubsystem::ComputeRewindTime()` 等）。行号会随文档增删和代码重写反复漂，章节号/函数名不会。顺带删掉 §11 末尾「行号引用全部准确」那条已失效的结论 |
| V13-17 | `GetPingInMilliseconds()` 的代码注释预设了语义：「单位毫秒，**语义是 RTT**」 | 语义正是 §5 阶段一要标定的东西，注释先预设等于把待测结论写成已知。改为「单位毫秒，**语义未定**，由 §5 阶段一判定，注释也不许预设」 |
| V13-18 | §3.2 的 `RewindCVars.h` 代码块只 `#include "CoreMinimal.h"`，**照抄编译不过**：`CoreMinimal.h` 不含 `HAL/IConsoleManager.h`（grep 实测零匹配），`TAutoConsoleVariable` 未声明 | 补 `#include "HAL/IConsoleManager.h"`，并在代码块后补一段说明。**这是落地时踩到的，不是推演。** |
| V13-19 | Step 1 的 9 个文件一次改完编译不过：§3.8 的 `DrivePingProbe` / `PingProbeTimer` / `rewind.PingProbe` 依赖 `RewindPingProbe.h`，而探针文件本身也在同一批 | 落地时按依赖拆成 4 批：①`RewindTypes.h` 更名 ②`RewindSubsystem` CVar 化（**不含**探针驱动）③探针 3 文件 + PC 挂载 + 驱动 ④`AttackComponent` 判定体。文件清单不变，只改落地顺序；每批单独编译到 `Result: Succeeded` 再进下一批 |
| V13-20 | **`rewind.DemoFakeAttack` 默认 `1` 的理由已消失**：它默认开是因为「真实攻击接通前没有别的触发入口」；改成真人按键（`IA_Attack` + 左键）之后，默认开只会每 2 秒刷一条 `[REWIND-DEMO]` 并画一堆 `DrawDebug` 线，把真人攻击的日志埋掉。同时 §3.2 对照表「默认值不变 ⇒ 行为不变」这句话也不成立了 | 默认值 `1` → **`0`**；**保留开关不删代码**（还有两个用处：无人按键时产生回拨样本、不按键就能验判据 V0）；对照表标题改「只有两处刻意改动」，并补一段为什么保留 |
| V13-21 | **`rewind.DemoDrive` 默认 `1` 会抢玩家控制权**：`DemoDriveTarget()` 每帧 `SetActorLocation` 硬推位置，而「靶子」是 `TActorIterator<APawn>` 找到的第一个 Pawn —— 服务器上那基本就是 P0。真人操控时表现成「我的角色自己往旁边飘」，看起来像 bug | 默认值 `1` → **`0`**。前提是把「目标登记」从 demo 里拆出去（角色 `BeginPlay` 调 `RegisterTarget(this)`），否则关掉 DemoDrive 就没人登记目标、判定体打出「目标数=0」。**顺序不能反**：先拆登记，再关驱动 |

**说明**：§11 里更早的历史条目（V3-1、V8-6 等）保留「三组／三点扫描」原文，那是当时的设计如实记录，不追改。**自 v13 起，标定是两阶段，候选是两点。**

### v11 → v12

来源：用户批准修 C0-1，改动落地并编译 + 引擎实测验证通过。另外修正全篇日期误标（此前按对话摘要写成 11-29，实际系统日期为 **2026-11-28**）。

| # | 变化 | 处置 |
|---|---|---|
| **V12-1** | C0-1 从「不通过」变「已修复」 | §2.1 表格判定列补修复结论；§2.2 标题加「已执行」，新增执行记录表（改动文件 / 备份 / 编译 / 组件数 / 复制标志 / 访问器 / 未动清单） |
| **V12-2** | 记录编译期两个环境坑 | §2.2 末尾补：UBT 吞 cl 报错的取正文办法；`lib.rsp` 孤立 `/DEF` 会每次重建 makefile 复发，标准流程改三步走 |
| V12-3 | §9 执行顺序、§10 P9 状态同步 | §9 的 C0-1 节点改为「已修复」并去掉「待执行」子节点；P9 标「已修复」 |
| V12-4 | 版本号与日期 | 头部 v11 → **v12**，日期统一为 2026-11-28 |

### v10 → v11

来源：用户要求「把编辑器拉起来自己做 Step 0 核查」。用 yes-ue-mcp（HTTP MCP JSON-RPC，端口 8767）实测 5 项，结果全部落表。

| # | 变化 | 处置 |
|---|---|---|
| **V11-1** | §2 从「待核查的空表」改为「实测结果表 + 后果 + 修法 + 落点裁决」，每行都写实测依据（组件数、属性值、源码行号、grep 结果） | §2 整节重写，新增 2.1 结果表 / 2.2 C0-1 修法 / 2.3 落点裁决 / 2.4 输入资产现状 |
| **V11-2** | **C0-1 实测不通过**（硬闸）：BP 组件数 0、C++ 构造函数无 `CreateDefaultSubobject<UAttackComponent>`、无 `*Attack*` 资产、事件图无 `AddComponent`、`StartAttack` 零调用者 | §2.2 给出只改 1 处的 C++ 挂载代码（角色落点），并核实三套 Variant 角色直接继承 `ACharacter` 不受影响 |
| **V11-3** | **C0-4 原表述错误**：v3 写「当前 GameMode 不是 `ANetSyncGameMode`，所以 `DemoDrive` 是唯一登记来源」。实测 `BP_ThirdPersonGameMode` 的父类**正是** `ANetSyncLabGameMode`，`PostLogin` + `BeginPlay` 两个登记入口都在 | §2.1 的 C0-4 行直接写明修正；§3.7 依赖该前提的判断随之放宽 |
| **V11-4** | **C0-2 从「未核实」变「已核实但不用」**：`PlayerControllerClass` 确认指向 `ANetSyncLabPlayerController` 的 BP 子类，落点技术上可行 | §2.3 给出「仍选角色落点」的三条理由（`GetMesh()` 拿不到、`GetPawn()` 多一层空指针、CMC 读取路径更短）；§4.0 里「未核实」的措辞同步失效 |
| **V11-5** | C0-5 实测闭环：无 CMC 子类、BP 零覆盖 → 引擎默认 `Exponential` + `0.1s`，`I` 前提成立 | §2.1 列出 `:704/:708-709/:710` 三个源码锚点 |
| **V11-6** | 顺带发现主流程**没有攻击输入动作**（`IA_*` 只有 Jump/Look/MouseLook/Move） | §2.4 登记，仍属 scope 外（`DebugAttackDriver` 定时驱动已够） |

### v9 → v10

来源：v9 落盘后的排版与重复检查（1 处表格断裂 + 1 处功能重复）。

| # | 问题 | 处置 |
|---|---|---|
| **V10-1** | **判据表被切断**：V9-3 的说明段（「`靶子SmoothLoc` 与 `自机SmoothLoc` 必须相等」）插到了表格中间，`| > 1.3 |` 那一行掉在表格外，markdown 渲染后 `> 1.3` 档不再属于表格 | `> 1.3` 移回表内（`< 0.1` 之后、`= -1` 之前），说明段移到表格下方 |
| **V10-2** | **功能重复**：§4.0 里 V7-3 加的「可选加固」代码块（比对 `MyCMC` 与 `TargetCMC` 的平滑参数）与 V9-3 的自检判据做的是同一件事 | 删掉该代码块，改为一句「探针已在自检日志里，别再写一遍」 |
| V10-3 | 上述代码块里的 `TargetCMC` 与自检代码块里的 `TargetCMC` 同名，同一函数体内会 shadow | 随代码块删除一并消除 |

### v8 → v9

来源：v8 落盘后核对（1 处编译错误 + 1 处虚假安全感 + 2 处小瑕疵）。

| # | 问题 | 处置 |
|---|---|---|
| **V9-1** | **跨 TU 引用 `static` CVar，编译不过**：`CVarDemoDriveSpeed` 在 `RewindSubsystem.cpp` 里是 `static`（文件内链接），`DebugAttackDriver.cpp:519` 直接引用它 → 未声明的标识符 | 去掉 `static`，新增 `Rewind/RewindCVars.h` 放 `extern` 声明；§3.2(1) 补说明，并注明「新增 `.h` 后要跑 GenerateProjectFiles」 |
| **V9-2** | **「通过子系统取值」这条路不可行**（v8 未提，但是最容易被想到的替代方案）：`ShouldCreateSubsystem` 限定 `NetMode != NM_Client`，P1 客户端 `GetSubsystem<URewindSubsystem>()` 返回 `nullptr`，而 Driver 只跑客户端 | §3.2(1) 写明此路不通，并给备选 `IConsoleManager::FindConsoleVariable` |
| **V9-3** | **自检给出虚假安全感**：自检的 `I_eff` 读的是**靶子**的 CMC，而实际发出的 `LerpMs` 读的是**攻击方**的 CMC；两者不等时 `r` 仍显示正常，但服务器拿到的 `I` 是错的 | 自检日志加打 `自机SmoothLoc`，并补判据「`靶子SmoothLoc` 必须等于 `自机SmoothLoc`」——给「同 CDO」前提配探针 |
| V9-4 | `r = -1`（拿不到靶子 CMC 时的占位值）在判据表里没有对应档，读到会不知道怎么办 | 判据表补一行 `= -1` → 占位符不是测量结果，先查 C0-1/C0-5 |
| V9-5 | `- VertErr 独立判（见上）` 是多余引导，上一条已说完 | 删掉前置从句，直接进「横向用比值」 |

### v7 → v8

来源：v7 落盘后的正文核对（4 处内部不一致 + 1 处判据脆弱 + 1 个边界 + 1 处措辞）。

| # | 问题 | 处置 |
|---|---|---|
| **V8-1** | `:545` 陈旧引用「§4.0 自检日志第三条判据（`MaxHoriz < 30cm`）」—— v7 已改三档，`30cm` 这个数不存在了 | 改为「§4.0 自检日志里 `r < 0.1` 那一档」 |
| **V8-2** | v7 的三档里 `50~70cm` 说了两遍（旧条目 + 新条目），实际是四条含重复 | 删旧条目，统一成一张比值判据表 |
| **V8-3** | 判据让人「先把 CMC 的两个时间字段打进日志」，但日志只打了 `SelfCheckCount/VertErr/HorizDiff/MaxHoriz`，指令没有支撑 | 日志补 `CMC.SmoothLoc`、`CMC.SmoothLocLS`、`v`、`期望`、`r` 五个字段 |
| **V8-4** | §1.6 说「只有接近 0 或超过 70cm 才排查」，§4.0 说「10~40cm 也要查」—— 中间那段两处打架 | §1.6 改为「探底（`r < 0.1`）或明显超过 `v × I`」两端，与 §4.0 比值判据对齐 |
| **V8-5** | 判据用绝对厘米，会被 `rewind.DemoDriveSpeed` 带偏（速度调成 400 时期望只有 40cm，落进「偏小」区间被误判成走了 0.04 分支） | 改比值 `r = MaxHoriz / (v_eff × I_eff)`，四档：`0.7~1.3` 正常 / `≈0.4` 走了 0.04 / `<0.1` 没开 / `>1.3` 有增益 |
| **V8-6** | §1.6 的降风险结论没写适用范围 | 补 `\|ΔI\| ≲ 120ms`（B 组要命中需 `v × \|ΔI\| < 74cm`，`v=600` 即 `<123ms`）；超出则 B 也脱靶，落进「三组都偏低」 |
| **V8-7** | 「小一个量级」措辞不准：`0.0001` 是 `0.0005` 的 1/5，只有 `0.00003` 是 1/16 | 改为「分别是它的 1/5 和 1/16（小 5~16 倍）」 |

### v6 → v7

来源：v6 落盘后的正文核对。v6 的 5 条修订条目都写进了 §11，但**其中 1 条没有正文落点**，另 1 条判据会在特定分支误报。

| # | 问题 | 处置 |
|---|---|---|
| **V7-1** | **V6-5 只写进修订表，正文没有落点** —— `I` 偏差「被 Scale 拟合吸收」的结论在 §1~§6 里一处也找不到，等于没写 | 新增 **§1.6**：两种常数偏差源（`ΔI` 与 `Δs/2`）及其 `ΔScale` 量级、与候选间距的对比、「`MaxHoriz` 略小于 60cm 属正常」的判读 |
| **V7-2** | 自检判据「`MaxHoriz < 30cm` → 平滑没开」会与「实际走了 0.04s 分支（24cm）」混淆，把人引去查 C0-5 | 判据改三档：`< 10cm` 才算没开；`10~40cm` 提示可能走了 `ListenServerNetworkSimulatedSmoothLocationTime`（0.04 → 24cm）；`50~70cm` 正常 |
| V7-3 | 「同 CDO」只是前提，没被验证 | §4.0 加可选加固：Driver 里比对攻击方与靶子的 CMC 平滑参数，不一致打 warning（不改 `StartAttack` 签名） |

### v5 → v6

来源：v5 落盘后的逐节核对（4 条收口 + 1 条并入）。v5 的技术判断（0.04s 不生效、平滑只作用在 Mesh）经源码复核成立。

| # | 问题 | 处置 |
|---|---|---|
| **V6-1** | **§0 ③ 自相矛盾**：`v5` 只改了节标题（「可能判反」→「吃掉 B 组余量」）并新增了准确段落，但**旧段末两句「偏差方向对 A 组有利 → 可能把结论判成推导被推翻」原样留着**，与同节下文「不会判反、阈值 RTT < 447ms」直接冲突 | 删除旧段末两句，改为「严重程度按实际算，别夸大——见下段」，精确论证只保留一处 |
| **V6-2** | `Disabled` 模式只靠 C0-5 人工检查，漏查就凭空多补 60cm | §4.0 的 `LerpMs` 加三元兜底：`NetworkSmoothingMode == Disabled` → 上报 `0`。把人工检查项变成代码级不变量 |
| **V6-3** | 自检日志只打「首次攻击」，三角波折返点处平滑偏移趋近 0 → `HorizDiff ≈ 0` 会误报成「平滑没开」 | 改为前 6 次各打一条、取 `MaxHoriz` 判定；补周期依据（半幅 600 / 速度 600 → 单程 2s、整周期 4s，3 秒必采到匀速段）；判据改「6 次 `MaxHoriz` 仍 < 30cm」 |
| **V6-4** | `LerpMs` 读的是**攻击方**自己的 CMC，而决定视觉滞后的是靶子的 CMC | 补「同 CDO」前提说明：默认两者同值；蓝图单独改过某个角色才会不一致，`StartAttack` 拿不到靶子所以只能取自己的 |
| **V6-5** | `I` 的偏差来源只算了「常数偏差」，漏了包到达滞后 | 并入 V5-7 的降风险结论：最新复制值本身还晚 `Δs/2`（30Hz 下约 16ms），同样是常数，`ΔScale ≈ 0.00003`，约为候选间距的 1/16 → 一并被 Scale 拟合吸收。实测 `MaxHoriz` 略小于 60cm 属正常，不必回头查 |

### v4 → v5

来源：第三轮方案复审（引擎源码级核对）。核心论断（平滑只作用在 Mesh 上）被源码印证，但三处配套没跟上，另补两项增量。

| # | 问题 | 处置 |
|---|---|---|
| **V5-1** | `I` 的语义仍写「客户端插值窗口」，实际已是「客户端视觉滞后（= CMC 平滑时间）」 | §1.1 符号表 / §4.7 字段 / §6.4 第 4 条三处改口径；并写明对应 `NetworkSimulatedSmoothLocationTime`（0.1s，`:704`），而 `ListenServerNetworkSimulatedSmoothLocationTime`（0.04s，`:706`）只在组件 NetMode 为 `NM_ListenServer` 时生效（`:12088`）→ 客户端是 `NM_Client`，走 0.1s |
| **V5-2** | 没核实 `NetworkSmoothingMode`：若为 `Disabled`（`:8012/8175` 直接跳过平滑）则无视觉滞后，`I = 0.1s` 变成纯过补偿 | 新增 Step 0 **C0-5**；§4.5 前置第 6 条 |
| **V5-3** | `TargetChar` 未判空，非 Character 目标会崩 | §4.0 代码加判空 + `continue` |
| **V5-4** | 「可能把结论判反」夸大 | §0 ③ / §4.0 改为：`ping = 500ms` 时 B 组仍命中（余量 74→14cm）、A 组仍脱靶；判反阈值 `RTT < 447ms`；真正危害是 B 组余量被平滑锯齿（±10cm）+ aim 量化（5.5cm）吃掉，命中率掉到 90% 以下、看起来像「判别力不足」 |
| **V5-5** | `I` 靠人工常量维持，改 CMC 参数就会漂 | §4.0 改为客户端从 CMC 读 `NetworkSimulatedSmoothLocationTime` 上报 `lerp_msec`（该字段本就在允许上报清单内，`PLAN §3.4` 禁的是时间戳） |
| **V5-6** | 「Mesh 原点正好在胶囊底」未验证 | §4.0 新增启动自检日志：`VertErr ≈ 0`（重建对）+ `HorizDiff ≈ v × I`（平滑开着），一条日志同时验两件事 |
| **V5-7** | `I` 的常数偏差风险未评估 | 记录降风险结论：偏差会被 Scale 拟合吸收 —— `ΔScale = ΔI / ping`，`ΔI = 0.05s`、`ping = 500ms` 时仅 `0.0001`，远小于候选间距 `0.0005`。**不影响「哪个 Scale 命中率最高」，只影响对 Scale 的语义解释** |

### v3 → v4

来源：第三轮方案复审（3 条：1 硬 + 2 小）+ 1 条文档索引修正。

| # | 问题 | 处置 |
|---|---|---|
| **V4-1** | **aim 取 `GetActorLocation()` 引入 `v × I` 系统性偏差**：Capsule 位置是不平滑的复制值，玩家看到的是平滑后的 Mesh；用 Capsule 瞄准等于瞄「更新 `I`」的位置，判定点旧 60cm、余量只剩 14cm，且偏差方向对 A 组有利 → 可能把推导判反 | §0 ③；§4.0 aim 改为 `Mesh 位置 + CapsuleHalfHeight`，附引擎源码依据（`CharacterMovementComponent.cpp:8366/8397`）与自洽佐证（`I` = `SmoothLocationTime` = 0.1s） |
| V4-2 | `DebugAttackDriver` 缺 include 列表 | §4.0 末尾补 5 个 include |
| V4-3 | §3.2(5) 标题写「6 个 UPROPERTY」，实际成员 5 个（CVar 6 个，因拆出 `DemoFakeAttack`） | 标题改「5 个」，正文补一句「CVar 侧共 6 个」 |
| V4-4 | 头部「v2 → v3 的修订明细见 §10」写错章节（§10 是待办清单，§11 才是修订记录） | 改为「v3 → v4 见 §11」 |

### v2 → v3

来源：外部复审 5 条（2 硬 + 3 小）+ 自查新增 2 条。

| # | 问题 | 处置 |
|---|---|---|
| **V3-1** | **单旗标双职责**：`bDemoAutoAttack` 同时控「装置」与「延迟来源」，Step 2 与 Step 3 互斥；靶子要动就必然绕过 `Scale`，三组数据全同 | §0 ①；§3.2 拆成 `DemoDrive` / `DemoFakeAttack` / `DemoRttMs(-1=真实)`；§5.2 加「三组完全相同」诊断行；§8 撤回 v2 的 scope 判断 |
| **V3-2** | **`AttackComponent` 全工程无挂载点** | 新增 Step 0（C0-1~C0-4）；§10 登记 P9 |
| V3-3 | `DemoDriveRangeCm` / `DemoAttackIntervalSeconds` 也是 `EditAnywhere`，同样没有面板入口；后者还带 `ClampMax=10` | §3.2(1) 6 个 demo 参数全改 CVar，删 UPROPERTY 与 clamp；附逐项默认值对照表 |
| V3-4 | 「完美玩家模型」没有落点 | 新增 §4.0 `UDebugAttackDriver`，挂 `ANetSyncLabCharacter`（不是 abstract PC）；含 aim 来源、生效条件、依赖检查、日志 |
| V3-5 | 客户端 HUD 的 `hit` 也算不出来 | §4.7 客户端只留 `ping`/`scale`/`back`；`hit` 归服务器 |
| V3-6 | 「改成 0.0005 后立刻减半」不准确 | §3.7 V2 改为「减少 `ping/2000` 秒（`0.6 → 0.35`），`I` 不参与缩放」 |
| V3-7 | §3.1 注释说「实测」但未实测 | 改为「源码链静态确认，Phase 3 Step 3 复核」 |
| **自查-1** | 外部建议的 aim `GetMesh()->GetComponentLocation()` 会瞄脚底，比胶囊中心低 ~88cm > 74cm 容差 → 系统性 miss | §4.0 改用 `Target->GetActorLocation()`，并说明 `HitTest.cpp:30` 的 `TargetCenter` 来源。**⚠️ v4 已推翻此处置**：「瞄脚底」的判断对，但退回 Capsule 位置会丢掉网络平滑（平滑只作用在 Mesh 上），v4 改为「Mesh 位置 + 胶囊半高」，见 §11 的 V4-1 |
| **自查-2** | `RecordSnapshots`（:69）在 `DemoDriveTarget`（:84）之前，快照晚一帧 | §4.8 说明：两侧同源等量，不构成比较偏差 |

### v1 → v2

来源：外部复审 15 条，全部采纳。

| # | 问题 | 处置 |
|---|---|---|
| 1 | `0.0005` 的语义绑错（把「公式选择」和「ping 语义」压成一个常数） | 重写 §1.4（两张对照表）；改三点扫描 `0.0005/0.001/0.002`；判据改「取最高，不预设语义」 |
| 2 | §1.3 表格「依赖对称假设」与正文「不需要」矛盾 | 表格改为「精度取决于 `ExactPing` 是否等于真实 RTT，与上下行如何分配无关」 |
| 3 | `ExactPing` 单位写反 | 按引擎源码改正：`PlayerState.cpp:50/62/85/438-443` + `NetConnection.cpp:2912` |
| 4 | 判别力余量依赖「`PktLag` 是单程」未验证假设 | 门槛改实测 `ExactPing ≥ 500ms`，推导全用 `ping_ms` |
| 5 | `delta`/`ratio` 客户端算不出来 | 标为服务器专属 |
| 6 | 缺玩家间距前置 | §4.5 第 1 条 |
| 7 | 靶子 = P0，每 tick 强拽权威玩家 | §4.5 第 3 条：P0 全程不得输入 |
| 8 | demo 假攻击污染日志 | 现由 `rewind.DemoFakeAttack 0` 解决（比 v2 的 `Interval=999` 干净） |
| 9 | 日志判 `>= 0.0008` 是魔数 | 改三分支 + else 自定义 |
| 10 | demo 单程变量命名污染 | `DemoOneWayLatencyMs` → `rewind.DemoRttMs`，「单程」一词从代码清除 |
| 11 | 缺 include | `GameFramework/Pawn.h`、`GameFramework/PlayerState.h`、`Kismet/GameplayStatics.h` |
| 12 | §7 #1 已定稿却标「待确认」 | 改定稿 |
| 13 | 攻击范围用函数内常量 | 改 CVar `combat.AttackRange` / `combat.AttackRadius` |
| 14 | `ECVF_Cheat` 在 Shipping 不可改 | 加一行注释 |
| 15 | Step 3 用球近似，升级 capsule 后需复测 | §6.2 加小样本复测 |
| 16 | 振幅 600 与 `AttackRange=300` 冲突（632cm 超射程） | §4.2b |
| 17 | `net.PingExcludeFrameTime=1` 会低估 `ExactPing` | §1.3 / §3.4 / §4.4 |

### 已核实无误（无需改动）

`PLAN.md` 的引用已统一改为章节号（原先按行号引用，PLAN 每增删内容就整体失效）；`ANetSyncGameMode` 确有 `PostLogin` + `RegisterTarget`；`RecordSnapshots()` 在开关判断之前；公式推导、`RTT/2` 判别基数、`MaxRewind=1s` 够用、Q6 方案 i 成立。
