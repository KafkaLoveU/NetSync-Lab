# NetSync-Lab：CMC 基础上补命中延迟补偿（rewind）— 技术规格 v6.8

> 目标读者：实现者（你自己）。**本文件是常量 / 公式 / 阈值 / 换算系数的唯一真源**（§3.3.1 常量表；§10 只记结论）。
> 配套桌面《NetSync-Lab-学习方案-CMC版.docx》是学习路线图，只讲路线与直觉，不复制数值。
> **实现主体 = `D:\UE\NetSync-Lab\NetSyncLab`（现成 UE 5.6 ThirdPerson C++ 模板工程，Variant 变体完整保留但不参与）。`ue5-warrior` 完全不参与、不改造、不移植。**

## 修订说明

> **历史条目里的数值（66ms / 200ms / 150ms / 100ms / `1/2000.0` 等）都是当时的记录快照，当前值一律以 §3.3.1 真源表为准；版本迭代不再回改历史条目，后续也不要拿它们当当前值。**

### v5（定稿，依据 warrior 代码核查）

1. **落点改回 NetSync-Lab 干净模板**：warrior 是纯单机项目（0 个 `bReplicates` / `DOREPLIFETIME` / Server RPC / `HasAuthority`），且带一堆单机专属系统（存档续关、波次 GameMode 写死 `GetPlayerPawn(this,0)`、背包注释"单机：默认不复制"、AI 敌人生成、投掷物对象池）。在它上面做 rewind，等于先把整个单机 ARPG 改造成联机游戏。**结论：独立干净模板一步到位。**
2. **删掉"移植回 warrior"**：移植前提是 warrior 变联机，成本远超收益。简历两个项目并列，集成能力靠讲接口设计证明。
3. **§3.4 命中判定改为服务器主动 shape query**，不复用本地 overlap 事件链路。
4. **Phase 0 改为"空模板开联网 PIE、确认 CMC 预测激活"**。
5. **保留核心分工**：CMC 管预测/和解/插值三件套（读源码学原理，不重写），rewind 自己按 Valve 从零写。

### v5.1（技术口径修订，依据外部评审 + 逐条核对原文）

6. **回拨公式统一并加 clamp**：v5 只有 `RTT/2` 而无回拨上限，且 Word 里写的是含糊的"测得包延迟"——两份不一致。统一为 `clamp(ServerNow − RTT/2 − InterpWindow, ServerNow − MaxRewind, ServerNow − MinRewind)`，明确 `RTT/2` 是服务器侧测得的**单程**估计。
7. **优先用历史 Transform 构造 query，不动实体**：v5 只写了"临时设回目标（或直接用历史 Transform 构造查询）"，未说清优先级与副作用。明确"不动实体"为首选，并写明 `SetActorLocation` 的风险。
8. **攻击指令改 ack 语义**：删掉 v5 的"冗余最近 N 条 / 贴 Gambetta"——Gambetta 的冗余针对**连续移动输入流**（丢几帧由后续新指令覆盖），攻击是**离散事件**，固定 N 在连丢下会永久丢失。改为"保留所有未 ack 指令按 Seq 重发"，或"可靠 RPC + Seq 去重"。
9. **快照查询改为相邻两帧插值、不对齐 tick**：v5 的"判定用 tick 对齐"会引入 ≤1 tick 量化误差（30Hz≈33ms，600uu/s≈20uu）。
10. **§5 教条表述修正**：可靠 RPC 对低频离散事件不是错，错的是不做 Seq 去重 / 不丢陈旧指令。
11. 补：快照字段含碰撞体尺寸、开火 origin/aim 来源与校验、Phase 4 定义攻击者、开/关 rewind 对照实验、自测口径澄清；进阶项收进 §12 不冲淡主线。

### v5.2（可行性 / 一致性收口，依据第二轮外部评审逐条核对）

12. **评审第四部分「PLAN 3 处硬冲突」为误判**：它依据的是 v5 或更早版本。v5.1 的 §3.8（ack 语义、明写"固定 N 已删"）、§9（两帧插值、不对齐 tick）、§2/§4（快照含碰撞体尺寸）均已修正，**本次不重复改**。仅接纳其暴露的真实缺口：快照时间戳的类型 / 时钟域，并顺手补 `LastAckedSeq`。
13. **时钟域写死**：`ServerNow` 与快照 `Timestamp` 统一**服务器侧 `double` 时间轴**，缓冲存 `double`，绝不用客户端时间，也不要与引擎时间轴混算。（v6.2 更正：UE 5.6 的 `GetTimeSeconds()` 本来就返回 double，这里「float 版」的说法有误；「不混用」这条不变。）评审给的 `WorldTimeSecondsDouble` 不是 UE 的确切 API 名，实现时以引擎提供的 double 时间为准。
14. **InterpWindow 给上界**：这是客户端唯一允许上报的量，v5.2 前只写"有界"却没给数值，等于留作弊口子。改为先 `clamp(lerp_msec, 0, MaxInterpWindow)`，超出按上限取并 HUD 告警；`MaxInterpWindow` 写成项目常量（默认 2×快照间隔，30Hz 约 66ms，可配），不硬编码，避免削掉合法的更大插值窗口。**⚠️ 此 66ms 默认值已在 v5.3 改为 200ms（见第 21 条）；本条仅留作历史记录。**
15. **目标复制频率**：固定目标 Pawn 高 `NetUpdateFrequency` 并关 `net.UseAdaptiveNetUpdateFrequency`；由此带来的额外陈旧本 demo 不建模，README 记"已知简化"（§12）。**不改主线公式**，避免范围膨胀。
16. **演示运行模式写死 Listen Server**：DS 不渲染，`DrawDebug*` / HUD 在专用服务器上根本不可见，而 `rewind_time` / RTT / 回拨位移都在服务器。改为 PIE `Play As Listen Server` + 2 玩家（服务器权威仍成立）；若用 DS，调试量必须经 Client RPC / 复制下发。删掉 §12「只在服务器窗口显示」这个不成立的最小做法。
17. **验收条件可复现**：`net.PktLoss` 是百分比随机丢包，做不出确定的"连丢 4 包"。改为 `net.PktLoss=20` 下连打 50 次、服务器日志计数 50/50 送达。
18. **消除自相矛盾**：§3.5 / §3.7 / §7 残留的"判完恢复权威位置""各自回拨 → 还原""回拨目标到 rewind_time"措辞，与 §3.4"实体从未移动、无需 restore"打架，统一为"用历史变换判定，权威位置全程未变"。
19. **Phase 4 收敛范围**：MVP 攻击者锁定"第二个 PIE 客户端手动开火"，AI 敌人标可选（不为了演示 rewind 顺带做寻路 + 攻击节奏）。
20. **Valve 章节引用**：Word 论文表的"第 2~3 节"改为"Lag Compensation 一节"，避免页码级引用不准。

### v5.3（默认值 / 告警 / 时钟落地 / 演示角色，第三轮评审闭环）

21. **`MaxInterpWindow` 默认改 200ms**：v5.2 修订说明自己承认"会削掉常见 100ms 插值窗口"，默认值却仍是 2×快照间隔 ≈ 66ms——**承认了却没改，等于没闭环**。66ms < demo 实际用的 100ms，默认配置下诚实玩家每次被钳约 34ms（600uu/s × 0.034 ≈ 20uu），症状正是"瞄着打不中"。改为 `MaxInterpWindow = 0.200`，并补 `WarnInterpWindow = 0.150`、`InterpWindowDemo = 0.100`，写进 `RewindTypes.h` 与 §3.3 常量表；若改 tick rate 可用 `max(2×TickInterval, 0.150)` 自适应，但不得低于 150ms。**⚠️ 该自适应公式已在 v5.4 删除，见第 27 条。**
22. **告警分级**：v5.2 所有分支都写"超出按上限取并 HUD 告警"，合法高延迟玩家与可疑作弊走同一分支，上限偏小时正常网络持续刷屏。改为 ≤150ms 不告警 / 150~200ms 只记 verbose / >200ms 才钳到上限并记可疑告警（日志计数 + HUD 节流提示）；`rewind_time` 落在缓冲外属**配置/网络异常**，单独记 warning，不算作弊。
23. **double 从"写类型"落到"怎么拿"**：`UWorld::GetTimeSeconds()` 与 `AGameStateBase::GetServerWorldTimeSeconds()` **都返回 float**，"把 float 塞进 double 变量"精度已经丢了，Phase 2 照 v5.2 写等于没改。（v6.2 更正：UE 5.6 里这两个函数本来就返回 double，「float」这个前提是错的；自建轴的理由改为「全链路只有一条轴」，见 §3.4。）改为在 `URewindSubsystem` 里**自建连续 double 轴**（每 tick `ServerTimeSeconds += (double)DeltaSeconds`，同时记 `TickIndex`），或 `FPlatformTime::Seconds()`；快照 `Timestamp` 与 `ServerNow` 全走这一条，单位秒（double）。`lerp_msec` / `ExactPing` 是毫秒，转秒后参与运算；客户端上报的只是**相对偏移量**，不参与绝对时间轴。
24. **演示角色写死 P1 打 P0**：Listen Server 下 P0 是主机本地玩家（`RTT=0`），只有 P1 有网络延迟。v5.2 只写"开 `net.PktLag` 演示"却没指定攻击方，在 P0 窗口开火会得到 `RTT/2 = 0`、`rewind_time` 只剩插值窗口，看起来像"公式少算了一半"而不是"没生效"。Phase 3/4、§6 场景 A/B 统一为 **P1 攻击 / P0 当靶子**，`net.PktLag=100` 在 **P1 窗口控制台**设；并补 `RTT/2` 必须取**攻击方 P1 的 `ExactPing`**（取 P0 就是 0）。
25. **文档工作流**：本次仍两份同步改。评审建议"只维护 PLAN.md、docx 从 md 生成"——两份定位不同（实现规格 vs 学习路线图），直接合并会丢掉一半内容；改完另行征求意见，本次不擅自换工作流。

### v5.4（单一真源 + ping 语义待标定，第四轮评审 + 工作流切换）

26. **文档工作流切到方案 A（用户选定）**：`PLAN.md` §3.3 常量表 / §10 确认点为**唯一真源**；桌面 docx 只讲路线与直觉，**不再复制任何常量数值**（200/150/100 及其推导值、验收阈值全部换成常量名或「见 PLAN §x」）。docx 引言改为「口径以 PLAN.md §3.3 常量表与 §10 确认点为准，本文只讲路线与直觉，不复制数值」。以后改数值只动本文件。B 方案（md→docx 生成链）不采用：收益只是零手工同步，却要额外扛表格样式与 Word 会话占用（早期踩过 `file is occupied`）。
27. **删掉自适应公式，只留一个值**：v5.3 §3.3 同一段既写「默认 200ms」又写「若改 tick rate 用 `max(2×TickInterval, 0.150)`」，30Hz 下公式算出 **150ms**，与 200ms 直接打架。根因是**插值窗口是渲染延迟，本不该由服务器 tick 推导**——v5.2 把上界绑到 `2×快照间隔`，才连锁引出 66ms 太小、150 vs 200 矛盾。现统一 `MaxInterpWindow = 0.200` 单值，换 tick rate 不动它，只需确认 `InterpWindowDemo` 仍小于它。
28. **时间轴二选一讲清取舍**：`DeltaSeconds` 累加跟的是**游戏世界时间轴**，暂停 / 子弹时间 / 时间膨胀自动跟随，`URewindSubsystem` **主推这条**；`FPlatformTime::Seconds()` 是单调**真实时间**，游戏时间伸缩下**会与游戏轴脱钩**，仅在确认 demo 全程不暂停、不伸缩时才用。**二选一，全链路只用一条**，快照 `Timestamp` 与 `ServerNow` 绝不混用两条轴。
29. **ExactPing 语义不写死，Phase 3 先标定**：单位确认是毫秒（`GetPingInMilliseconds()` 在本地/服务器返回 `ExactPing`，其他情况返回 `Ping*4`），`/2000.0` 的量纲换算没错；但社区实测 `net.PktLag=100`（双向）时 PlayerState 报约 50ms 而非 100ms，即**可能已经是单程**，此时公式再 `/2` 就是二次减半，症状仍是"瞄着打不中"、锅在 ping 语义不在公式。因此 `/2000.0` 标为**待标定假设**、`/1000.0` 列为候选；Phase 3 增加标定步骤（P1 打 `ExactPing` 日志 + 固定 `net.PktLag` 下量一次 rewind 位移，对照预期回拨 ≈ 单程延迟 + `InterpWindow`），确认系数 1× 还是 0.5× 后再定死。也可自己用 ack 时间戳测单程，绕开这个歧义。**⚠️ 本条中「报约 50ms」只作现象举例；v5.5 起不再作为 `net.PktLag → RTT` 的换算依据，也不再用「量 rewind 位移」做标定，见第 33 条。**
30. **已知简化补一条**：`ExactPing` 是 4 桶 / 约 1 秒重算的平滑值，延迟突变下会滞后；demo 只做固定延迟演示，不建模这个滞后（§12）。

### v5.5（结构归位 + 标定口径去预设，第五轮评审）

31. **§3.3 拆成「插值」与「常量真源」两节**：v5.4 把常量表 / 告警分级 / 已知简化塞在 `### 3.3 实体插值` 中间，插值小节被从中间劈开、收尾句孤零零挂在末尾；而 docx 全文都引「PLAN §3.3 常量表」，翻过去先看到"实体插值—CMC 提供，读源码学"，像引错章节。现 §3.3 只留插值三句并指向紧随的 **§3.3.1 常量与阈值真源**；常量表、告警分级、已知简化、编译期护栏全归 §3.3.1。选「单独立 3.3.1」而非「移到 §3.4 开头」：常量表被 §3.4 / §3.8 / §4 / §5 / §9 / §10 到处引用，是**全局真源**，塞进"你攻击时"那节既不合语义又会把已经很长的流程撑得更长；用 `3.3.1` 编号还让现有「§3.3」引用不失效。**历史修订条目里写的「§3.3 常量表」一律指现在的 §3.3.1。**
32. **§10 删掉常量副本，文件内部只留一处真源**：v5.4 刚立"唯一真源"，§10 第 7 条却把五个常量数值又抄了一遍，改一个数值要改两处；§10 第 10 条还写"以 §3.3 与本节为准"，等于承认两处真源。现第 7 条改为"常量一律见 §3.3.1，本文他处不复制数值"、第 10 条改为"本节只记结论、不复制数值"；连带把 §6 与 §10 第 9 条重复的弱网验收数值收成「见 §3.8」。
33. **删掉所有 `net.PktLag → RTT` 的预设换算，标定改为单时钟往返测量**：v5.4 里 §6 场景 A 写「`net.PktLag=100` → 100ms RTT（单程 50ms）」，§3.4 / 修订说明又写「`net.PktLag=100` 时 PlayerState 只报约 50ms」，两个口径互斥；而本轮评审给的「RTT ≈ 2×PktLag」和两者都不同——**这恰好证明不实测就写死必然错**：UE 版本、PIE 多窗口下 cvar 作用域、变量设在客户端还是服务器都会改变这个关系。现 `net.PktLag` **只用来造延迟、不用来推断延迟**；Phase 3 只记录三个量（`net.PktLag` 设定值仅留档 / P1 的 `ExactPing` 读数 / **服务器用自身时钟测的往返 `RTT`**），用后两个反解 `PingScale = (RTT/2) / ExactPing`。**把评审建议的「实测 rewind 位移」换成「服务器自测往返 RTT」**：位移要除以速度、受 P0 移动方向影响，且回拨量本身由待定的 `PingScale` 决定，会绕成循环；单时钟 echo/ack 往返测量无同步问题、不依赖 `net.PktLag` 方向语义，一步定死。§3.4 / §5 / §6 / §9 / §10 / §7 讲稿同步。**⚠️ v5.6 补了稳态前提与判据式表述，见第 36、38 条。**
34. **`TickIndex` 表述统一**：§4 表格、§9 风险条、docx 伪代码与正文仍是「累加 `(double)DeltaSeconds` + `TickIndex`」的并列写法，照字面实现就是 `ServerTimeSeconds += DeltaSeconds + TickIndex`，时间轴每 tick 多一个整数。全链路统一为 `ServerTimeSeconds += (double)DeltaSeconds;` **并 `++TickIndex`（仅用于对齐/校验，不参与时间累加）**。
35. **两条可选建议的处置**：① 采纳编译期护栏 `static_assert(WarnInterpWindow > InterpWindowDemo && MaxInterpWindow > WarnInterpWindow)`，写进 §3.3.1 常量表，防阈值顺序漂移导致告警分级静默失效（人眼查不出）。② 「用 ack 时间戳测单程」**修正后采纳、但不提升为主线**：跨时钟测不到真·单程，测的是往返 `RTT` 再 `/2`（§12 仍假设上下行对称）；因此写成与 `ExactPing` 并列的**备选路线**——服务器用自身时钟测往返直接把 `RTT/2` 填进公式，此时 `ExactPing` 与 `PingScale` 一起退场。两条路二选一、不混用，主线仍走 `ExactPing` 标定（成本低、贴 UE 生产做法）。**⚠️ 该备选路线 v5.6 仍未采纳，改走哨兵值方案，见第 37 条。**

### v5.6（标定闭环：判据 / 占位 / 稳态，第六轮评审）

36. **删掉循环论证，改判据式表述**：v5.5 §5 写「UE 自己的 `ExactPing` 本来就是往返测出来的」，把待验证结论当成了前提——整节的前提恰恰是"它可能已经是单程"。**测量机制是往返 ≠ 存进 `ExactPing` 的数值就是 RTT**（不同版本 / 实现可能已折半）。改为判据：读数 ≈ 自测 `RTT` → 代表 RTT、`PingScale ≈ 1/2000.0`；读数 ≈ `RTT/2` → 已代表单程、`PingScale ≈ 1/1000.0`。两条判据与 `PingScale = (RTT/2) / ExactPing` 自洽。§3.4 / §7 讲稿 / §9 同步。
37. **`PingScale` 给占位值 + 首次使用护栏**：v5.5 §3.3.1 只写了「标定前不许写死」的注释，`constexpr double` 却必须初始化才能编译；图省事填 `0.0` 又忘了检查时，`RTT/2` 恒为 0、回拨只剩 `InterpWindow`——**症状与「延迟补偿没生效」、「取错 P0 的 ping（=0）」完全一样，三种故障长得一模一样**。改为 `constexpr double PingScale = -1.0;` 哨兵 + 首次使用处 `checkf(PingScale > 0.0, TEXT("PingScale 未标定：先按 §5 做 Phase 3 标定"));`。评审另给的「走备选路线让 `PingScale` 退场」**本次不采纳**：第 36 条的判据本就是为 `ExactPing` 主线设计的，退场会把它降级成纯讲稿素材；且退场要一次性清理全文与 docx 里 7 处「反解 PingScale」措辞，上轮刚定的主线来回摇摆。该路线更干净，记为 §12 **可选演进**，切换时必须全量清理。
38. **标定补稳态前提**：`ExactPing` 是 4 桶 / 约 1 秒重算的平滑值，自测 `RTT` 是瞬时值；设完 `net.PktLag` 立刻采会读到平滑爬坡段，比值可能差一倍，然后误判成"系数错了"。§5 Phase 3 增补：先设 `net.PktLagVariance=0`、`net.PktLoss=0`（关抖动与丢包，避免污染往返测量），**设完 `net.PktLag` 等 ≥2 秒**（跨两个重算周期），**连采 3 次读数一致**再反解；自测 `RTT` 同样取多次稳定值。§7 / §9 / §12 同步。
39. **顶部措辞消歧 + 顺带收掉一处副本**：第 3 行「唯一真源（§3.3.1 常量表、§10 确认点）」与 §10 第 10 条「本节只记结论、不复制数值」轻微冲突，改为「（§3.3.1 常量表；§10 只记结论）」。另收掉评审没提的一处：换算系数 `1/2000.0` / `1/1000.0` 在 §3.4 与 §5 各写了一遍，现**只在 §5 判据处保留**，§3.4 改为引用，避免下次改系数又要改两处。

> ⚠️ 两份文档始终**一次性同步修订**；v5.4 起口径数值只在本文件 §3.3.1 改，docx 只做文字层同步（路线与直觉）。**v5.6 的 4 处全在规格层，docx 通过章节引用自动跟随，未改动 docx**——这是方案 A 降低同步面的预期效果。

### v5.7（信任模型 + 幂等 + 落地缺口，第七轮评审）

40. **aim / origin 来源改正（唯一真错误）**：v5.6 §3.4③ 写「origin/aim 由服务器用自身状态构造、不信赖客户端上报的瞄准方向」——攻击方本地预测领先服务器 RTT/2，服务器用自己的当前朝向去 trace，快速转身时必打偏，「瞄哪打哪」不成立。Valve 原文 shooter 的 origin/angles 取自 client command。改为：**aim / origin 取自客户端命令并做有界校验（夹角上限 / 值域 / 非法丢弃），只有命中结果绝不采信**；§3.4① 攻击指令字段补 aim / origin。
41. **ack 幂等与验收**：补服务器单调 `LastProcessedSeq` 丢弃 `Seq ≤ LastProcessedSeq`（ack 丢失时重发会重复伤害）；验收加「重复攻击只结算一次伤害」与攻击间隔 ≥0.5s（避免撞未 ack 上限 96、测的是队列溢出而非可靠性）；`LastAckedSeq` 回传通道写明走可靠小包、攻击走不可靠。
42. **Subsystem 落地与定量自检**：明确 `URewindSubsystem` 为 `UTickableWorldSubsystem` + `ShouldCreateSubsystem` 仅服务器创建 + `HasAuthority()` 守卫（或 GameMode 驱动）；Phase 3 完成标志加 HUD 并排显示 `RTT/2` / `InterpWindow` / 实测回拨位移 / 差值（±10ms），把「命中/空砍」定性对照升级为「回拨量算对了」的定量证明；自测 RTT 改独立自定义 RPC（禁复用 `GetPingInMilliseconds()` / `AvgLag`，否则 `PingScale` 退化恒等式；含 ≤1 帧应用开销）。
43. **其余一致性收口**：`-1.0` 漏检症状按「RTT/2 为负、被 clamp 上界夹住」讲准；Phase 0 改在 P1 窗口确认预测/纠正；组件补 `SetIsReplicated(true)`；快照不足两帧用最旧帧不插值并计数；overlap `AddIgnoredActor(攻击方)`；`TickInterval` 与 `NetServerMaxTickRate` 一致；§3.1+3.2 拆成两节；ping 探针去「ack」歧义；§10 标题改「结论清单」。本次同步改了 docx（第 2 行口径 + Phase 0/3 讲述），数值仍未复制。

### v5.8（替换事故修复 + 三处真源/前提收口，第七轮评审补丁）

44. **修第 222 行替换事故（我的补丁错误）**：v5.7 的 overlap 补丁把 old 锚点误写成 `melee=active 窗口 overlap）…`，把 `HitTest()` 后面的 `（hitscan 射线 / ` 吃掉，变成 `HitTest()melee=active 窗口 overlap）…`，括号不配对、读起来像「HitTest 只有 melee」。这是替换事故不是设计问题，按 v5.6 原文还原为 `HitTest()（hitscan 射线 / 近战 overlap）以历史变换为输入`，保留新增的 `AddIgnoredActor` 句。
45. **单调丢弃补升序前提（否则误丢攻击）**：v5.7 §3.8 写了「丢弃 `Seq ≤ LastProcessedSeq` 的重发」却和「乱序靠 Seq 排序」分离；`net.PktOrder=1` 下 Seq=5 先到、Seq=3 后到，3 会被单调丢弃当成已处理重发误丢（它从未被处理）→ 攻击丢失，与 50/50 送达验收直接冲突。补：**服务器按 Seq 升序处理（乱序先缓存等待）**再判重；不升序就改用在途 Seq 的窗口 bitset，二选一，别用「单调值 + 一到就丢」。
46. **aim / origin 校验阈值进真源表**：v5.7 §3.4③ 只写「夹角上限 / 合理半径」没给值也没归真源，方案 A 在这里漏口、实现必然写魔数。§3.3.1 常量表新增 `MaxAimDeviationDeg = 10.0`（度）、`MaxOriginOffsetCm = 100.0`（厘米），§3.4③ 改用常量名引用、不复制数值。（**v5.9 已删 `MaxOriginOffsetCm`，origin 改服务器眼位构造，见第 48 条**。）
47. **±10ms 判据补适用范围**：`ExactPing` 是 4 桶平滑值，演示一开 `net.PktLagVariance` / `net.PktLoss`，差值漂移是预期的，HUD 会持续报超差、被误读成公式错。Phase 3⑤ 注明：该判据只在关掉 variance / loss 的稳态下有效，抖动 / 丢包下超差属预期漂移、不算公式错。

### v5.9（origin 服务器构造 + 阈值放宽，第八轮评审）

48. **删 `MaxOriginOffsetCm`，origin 改服务器眼位构造**：v5.8 的 `MaxOriginOffsetCm = 100`（厘米）会把 TPS 每次正常攻击判非法——摄像机挂在弹簧臂末端（模板默认 400cm），客户端上报的 origin 距胶囊中心约 400cm，远超 100cm 上限。采纳「origin 由服务器 `AActor::GetActorEyesViewPoint()` 构造、客户端只报 aim」：眼位基于权威位置 + 蹲伏姿态，根本不需要偏移上限常量，也消除了「伪造起点」的口子（若让客户端报 origin，校验口子得开到 ≥500cm，形同虚设）。**与 v5.7 修 #1 不冲突**：那次修的核心矛盾在 aim 朝向（服务器用自己当前朝向 trace 会打偏），origin 起点用服务器眼位是另一件事，正是 §3.4③ 立的「区分几件事」。
49. **`MaxAimDeviationDeg` 10° → 90°**：10° 会把快速转身（300~400°/s）一个 RTT（100ms）转过的 30~40° 判非法，**与 v5.7「必须接收客户端 aim 才能瞄得准」的初衷正好相反**。放宽到 90°——覆盖正常转身余量，仍挡得住 >90° 的瞬移式甩狙（打背后目标）；不搞「按 RTT/2 动态放宽」（要再标定 RTT，增加复杂度，与 demo simplicity 冲突）。注释写明防的是瞬移甩狙、不是正常转身。
50. **补两处一致性**：§9 新增「校验阈值别卡死正常攻击」坑——两种误杀都表现成「攻击全被丢弃」，极易误诊成 Server RPC 没通 / `SetIsReplicated` 漏设，写明排查顺序（先看服务器收没收到、再看是不是被校验丢）；§12 新增「TPS 眼位 / 摄像机朝向不同源的视差」——origin 用眼位、aim 用摄像机朝向，近距目标有视差，demo 靶子放远绕开、README 记一笔，真实工程别照搬。本次同步改了 docx 四处（伪代码 / 正文长段 / 防露馅表 / 自测题），数值仍不复制。

### v6.0（工程对齐审计，第九轮评审；本次只改规格层，docx 仅同步口径）

51. **A 类——照着做会出错，优先级最高**：
    - **A1 归因修正**：此前说「改 C++ 基类不影响蓝图」**不准确**。`BP_ThirdPersonCharacter` 继承 `ANetSyncLabCharacter`，改基类默认值**会**影响它（除非蓝图显式 override）。真正无效的是文档让你**新建 `ANetSyncCharacter`**——没有任何蓝图继承它，写了等于没写，且易与现有 `ANetSyncLabCharacter` 混淆。另：引擎 `Pawn.cpp:84` 确认 `APawn` 构造函数已 `bReplicates = true` + `SetReplicatingMovement(true)`，`Actor.cpp:284` 才是 `bReplicates = false`。故「显式 bReplicates、别指望默认值」对 AActor 成立，对 Pawn / Character 不成立。§9 与 §4 同步改写。
    - **A2 origin 上报口径残留共 4 处**（外部评审报 3 处，漏掉 §9）：§0 / §4 表 / §7 讲稿 / §9 统一为「客户端只报 aim，**origin 由服务器眼位构造**（v5.9）」。
    - **A3 Subsystem 签名硬错**：UE 5.6 `WorldSubsystem.h:30` 真签名 `virtual bool ShouldCreateSubsystem(UObject* Outer) const override;`；写成 `(UWorld* World)` 且缺 `const` 会 `override` 编译失败。§2 与 §4 同步。
52. **B 类——文档与工程脱节**：「干净空项目 / ThirdPerson 模板瘦身」改为「现成完整 ThirdPerson C++ 模板为底座，Variant 变体完整保留但不参与」；结构树删掉不存在的 `NetSyncCharacter.h/.cpp`，改为复用 `ANetSyncLabCharacter` + `BP_ThirdPersonCharacter`；`PLAN.md` 画在工程根上一级（事实位置）；§4 待建类统一标「待新建」，命名避开与 `ANetSyncLabCharacter` / `ANetSyncLabGameMode` 混淆。
53. **C 类 + 两个补充坑**：hitscan / melee 双开关改为「MVP 近战 active 窗口 overlap，hitscan 仅可选对照演示」（与 §3.7 一致）；`NetServerMaxTickRate` 表述改为「当前沿用引擎 `BaseEngine.ini` 默认 30Hz，项目 ini 未覆盖属正常；要改在 `DefaultEngine.ini` 显式覆盖并同步 `TickInterval`」；驱动方式**定死 Subsystem**，删掉 GameMode 驱动二选一。补两个会真的炸的坑：① `UTickableWorldSubsystem::GetStatId()` 是 `PURE_VIRTUAL`（`WorldSubsystem.h:68`），子类必须实现；② override `ShouldCreateSubsystem` 必须先 `Super::ShouldCreateSubsystem(Outer)`，否则编辑器预览世界 / inactive world 也会建实例跑快照。

### v6.1（口径与方案 v13 对齐：整段 RTT + 哨兵恢复 + 两阶段标定）

54. **回拨量改为整段 `RTT`，不是 `RTT/2`**：`ServerNow` 是**服务器收到命令的时刻**（`S_recv`），比玩家按下的 `T_c` 晚 `D_up`；从 `S_recv` 推到玩家屏幕上看到的世界要退 `D_up + D_down + I = RTT + I`。`RTT/2 + I` 只在基准为 `T_c` 时成立（Source 系靠 `CUserCmd` 的 tick 映射）。本项目无客户端时间戳，基准只能落在 `S_recv`。两式恒等：`(S_recv − RTT/2) − RTT/2 − I = S_recv − RTT − I`。§3.4② / §9 / §10.5 同步。
55. **常量更名 `PingScale` → `LatencyScaleUncalibrated`**：语义是「`ExactPing`(ms) → 秒，目标恒为真实 RTT」，不是「单程系数」。**候选是四格不是两个**（见 §5 二维表）：上排 `0.0005`（`T_c`）/ `0.001`（`S_recv`），下排 `0.001`（`T_c`）/ `0.002`（`S_recv`）——`0.001` 在两格里都出现、数值相同而物理结论相反，所以必须先探针定「行」。§3.3.1 / §3.4 / §4 / §7 / §9 / §10 / §12 同步。
56. **哨兵保留，首次使用改「早退 + 打 Error」**：`checkf` 在 Shipping 会被移除，发行版会退化成「静默少补」。同症状故障从三种变**四种**，门禁要三层：`constexpr` 哨兵 + 运行时早退 + Phase 3 的 V0 验收。
57. **Phase 3 改两阶段标定**：阶段一用独立往返探针定 ping 语义（定「行」，候选从 3 缩到 2）；阶段二用命中率在两候选里定基准点（定「列」）。删掉原三点扫描——`0.0005/0.001/0.002` 里有一对是「同一基准点 + 不同 ping 语义假设」，物理含义重复，混在一起扫等于把两个自由度当成一个。
58. **`net.PingExcludeFrameTime=0` 写进稳态前提**：为 1 时会从 RTT 里扣掉服务器帧时间，`ExactPing` 系统性偏低。
59. **§12「上下行不对称」结论更新**：全程口径（整段 `RTT`）不依赖对称假设；只有「基准前移 + 减 `RTT/2`」才依赖。
60. **与配套方案的同步约束**：`方案-Phase3延迟补偿落地.md`（v13）与本文件的口径、常量名、标定流程必须逐字一致；改一处要同时改另一处，桌面 docx 只跟口径短语。
61. **v6.1 收口（同日二次核对：5 处 `RTT/2` 残留 + 计数口径 + 判据量化）**：
    - **口径改了但没跟全**：§2 目录树、§4 类表、§7 讲稿 4 与 14、§12 仍写着 `RTT/2`。其中**讲稿 4 是口述公式**（`clamp(ServerNow − RTT/2 − InterpWindow, …)`），与 §10.5 直接矛盾，面试会照着念错——统一改为 `LatencySeconds`（= `ExactPing` × 系数），并把「P0 开火 = 少算一半」纠正成「**直接归零**」（整段 RTT 口径下没有半程可少）。
    - **§5 的「三者同症状」同步成四种**：补上「延迟补偿本身就没生效」，与 §3.3.1 / §9 的「四种」对齐。
    - **第 55 条与 §3.3.1 注释只列了 `S_recv` 列两个候选**，实际四格，`0.001` 在两格里都出现；已改为明确指向 §5 二维表。
    - **阶段一判据补量化**：加「差 < 30%」阈值，并补 **30%~200% 灰色带**——探针「收到就回」跨 ≥1 帧、系统性偏大 16~33ms，小 `net.PktLag` 下这个误差占比过高会落在灰区判不了，须把 `net.PktLag` 加到 200ms 以上重测（§12 已记这个开销）。

### v6.2（工程现状对齐 + 三处事实更正；2026-12-04，依据当日全面审查与 PIE 实测）

62. **「`GetTimeSeconds()` 是 float」是错的，全文更正为 double**：UE 5.6 的 `UWorld::GetTimeSeconds()`（`Engine/.../World.h`）与 `AGameStateBase::GetServerWorldTimeSeconds()`（`GameStateBase.h`）声明都返回 `double`。原文 7 处写成「float / 存进 double 也没用」：v5.2 第 13 条、v5.3 第 23 条、§3.4 时钟域、§5 Phase 2、§7 讲稿 6、§9 时钟域、§10.8。**口径不变**：全链路仍只用 `URewindSubsystem` 自建的 `ServerTimeSeconds` 轴，不直接用引擎时间——理由从「精度」改为「全链路只有一条轴、由谁累加一眼可见」。
63. **记录频率：原设计 → 实测值**。
    - **原设计**：目标 Pawn「固定高 `NetUpdateFrequency` 并关 `net.UseAdaptiveNetUpdateFrequency`」（v5.2 第 15 条）+「记录按服务器 tick 定步长」（`TickInterval = 1/30`）。
    - **工程现状（实测）**：代码与 ini 都没显式设置这两项。`BP_ThirdPersonCharacter` 的 `NetUpdateFrequency` 是模板/引擎默认 **100**；`net.UseAdaptiveNetUpdateFrequency` 引擎默认 **0**（`BaseEngine.ini`，自适应降频本来就关着）——原设计要的前提**已由引擎默认满足**，不需要再写代码。快照按**服务器每帧**记录，PIE Listen Server 实测约 **50 帧/秒**；`TickInterval` 常量没有被任何代码使用。
    - **处置**：文档改成实测值，不改代码。「查询按 `rewind_time` 在相邻两帧插值、不对齐帧」不变。「对齐的量化误差」相应从「30Hz ≈ 33ms ≈ 20 单位」改为「50 帧/秒 ≈ 20ms ≈ 12 单位」。
64. **§2 目录树 / §4 类表按工程现状更新状态标记**。**已建**：`Rewind\`（`URewindSubsystem`、`FSnapshotBuffer`（`SnapshotBuffer.h`，结构体不是 UCLASS）、`RewindTypes.h`、`RewindCVars.h`、`URewindPingProbe`）、`Combat\`（`UAttackComponent`、`UHitTest`）、`GameMode\NetSyncGameMode`（**已建但未启用**：默认 GameMode 仍是 `BP_ThirdPersonGameMode`，父类是模板的 `ANetSyncLabGameMode`，不是 `ANetSyncGameMode`）。**仍待新建**：`UI\WBP_NetSyncDebug`、`README.md`。函数名 `RewindAndHitTest()` 从未落地，实际是 `URewindSubsystem::SampleHistory()`（取样、结果分级）+ `UAttackComponent` 逐目标调 `UHitTest::DoHitTest()`（判定）。`DoHitTest` 现状是**纯几何判定**——目标中心到「眼位 + aim × 射程」线段的最短距离 ≤ 攻击半径 + 胶囊半径，以历史变换为输入、**不查物理场景**（历史变换不在物理场景里，查到的是当前权威位置）；物理 shape query 留给 Phase 4 的掩体遮挡。
65. **站位前置写进规格（配套方案 §4.5 的落地）**：新增 CVar `rewind.DemoAttackerOffsetX`（默认 `-200`，`0` = 关）。远程玩家（P1）登录时，服务器在 `ANetSyncLabPlayerController::OnPossess` 里把它放到「本地玩家（P0）当前位置 + X 轴偏移」，并在 1 秒后、2 秒后按**第一次记下的站位点**补放两次——出生流程末尾客户端会带回一小段初速度，把刚放好的 Pawn 带偏 30~50cm（实测三次，方向不定）。基准只在第一次放时取一次：靶子被 `DemoDrive` 驱动后，P1 不会被拽着跟靶子走。
66. **判定日志分级（§3.3.1「退化帧单独统计」的落地）**：`SampleHistory` 带 `ERewindSampleResult` 出参（`Ok` / `TooEarly` / `TooLate`），不再靠一个布尔标记。每发三行日志：攻击参数行（`ping / lerp / back / aim`）、逐目标行（`sample=ok|too_early|too_late  judged=0|1  hit=0|1`）、汇总行（`目标数 / 有效判定 / 剔除 / 命中数`）。**统计命中率只算 `sample=ok` 的样本**；`too_early` / `too_late` 与「`SampleHistory()` 返回 false」的未判定都计入「剔除」，不再静默跳过。
67. **§3.8 幂等实现选「窗口 bitset」**：`UAttackComponent::ReserveSeqForProcessing()` 维护在途窗口 `[SeqWindowBase, SeqWindowBase + 96)` 内的已处理集合 `ProcessedSeqs`。只丢两类：已处理过的、早于窗口基线的；乱序到达的新 Seq 照常处理；前面压着 ≥96 条未到时窗口前移并打 Warning。ack = `SeqWindowBase − 1`（连续已处理的最大 Seq），不会误 ack 空洞后面的指令。原实现「单调值 + 一到就丢」是 §3.8 明令禁止的组合，已替换。**未经真实网络验证**：编辑器脚本里调 RPC 会被引擎改成本地执行（`AActor::GetFunctionCallspace` 的 `GAllowActorScriptExecutionInEditor` 分支），所以脚本测不了这条链路，要人在 P1 窗口点左键验。
68. **候选值表述更正（§7 讲稿 15 / §4）**：原文「标定后由人改成 0.001 或 0.002」把二维表压成了一列。正确表述：候选是 §5 二维表四格（`0.0005` / `0.001` / `0.002`，`0.001` 占两格），阶段一探针定「行」、阶段二命中率定「列」。**2026-11-29 阶段一已判 `ExactPing` ≈ RTT（上排）**，阶段二的两个候选因此是 `0.0005`（`T_c`）/ `0.001`（`S_recv`）。
69. **修订记录顺序**：v6.1 原排在 v6.0 之前，按版本号升序挪到 v6.0 之后；内容一字未改。
70. **阶段二前置配置写进 §5**（原 §5 只写了标定流程，没写工程默认值与标定值的差）：`rewind.DemoRttMs -1`（默认 100）、`combat.AttackRange 700`（默认 300）、`rewind.PingProbe 0`、`rewind.DemoFakeAttack 0`、P1 窗口 `net PktLag` 设完读实测 `ExactPing`；开火间隔别取靶子往返周期（4 秒）的整数分之一。

### v6.8（Phase 5 HUD 落地；2026-12-06）

76. **HUD 实现方式从计划中的 UMG 改为纯 C++ `AHUD`，并落地**（改的是实现载体，不改任何常量 / 公式 / 判据）：原 §2 目录树与 §4 类表写 `UI\WBP_NetSyncDebug`（Widget Blueprint，【待新建】），实际实现为 `UI\NetSyncDebugHUD.h/.cpp` 的 `ANetSyncDebugHUD : AHUD`——调试面板只需要几行字 + 两个球，UMG 要建资产拖控件，AHUD 改内容只改一行字符串。数据链路：`USTRUCT FAttackDebugSummary`（新增 `Combat/AttackDebugTypes.h`）+ `UFUNCTION(Client, Reliable) ClientReportAttackResult` 由服务器结算后回传攻击方；`URewindSubsystem` 另存一份全局摘要供 P0 窗口读取（P1 攻击时写的是 P1 组件的成员，P0 的 HUD 访问不到）。**实测**：P1 实打 4 发，面板 `ping 126.7 / back 226.7 / hit YES 1中1判定0剔除 / deltaY 136.0 / aim dev 0.00 / seq 4` 与日志逐项吻合；`deltaY` 恒约 135cm = 600cm/s × 0.223s。**调试球只在服务器世界画**（客户端画面是插值结果，画服务器判定点会双重影像），用 `SDPG_Foreground` 穿透角色（否则 `curLoc` 就是靶子自己的位置、被胶囊整个包住看不见），`LifeTime=0` + 每帧重画保证只留最新一对。详见 `CHANGES.md`（三十四）。

### v6.7（aim 夹角校验实机验证 PASS；2026-12-06）

75. **§5 Phase 4 的 aim 夹角校验从「仅编译级」升为「已实机验证」**（不改任何常量 / 公式 / 判据）：`net PktLag=100`、`PktLoss=0`、`LatencyScale=0.001`、靶子动，用户以 P1 实打 13 发——全部 `local=0`（真正的远程客户端链路）、0 条 `aim 夹角 … 超过上限` 警告、13 次进入 `ServerResolveAttack`，`Seq` 1~13 连续无重复。末发 `Seq=13` 的 `aim(yaw=63.9,pitch=-3.8)` 与服务器 `ctrlRot(yaw=68.1,pitch=-4.0)` 夹角 **4.2°**，余量 85.8°。**辅助结论**：`BP_ThirdPersonCharacter` 是 `bUseControllerRotationYaw=False` + `bOrientRotationToMovement=True`，站着不动 `ActorForwardVector` 恒为 `(1,0,0)`，若基准取它则末发偏差变 68.0°、最大 73.7°（距上限仅 16.3°）→ 实测正证了「基准必须取 `GetActorEyesViewPoint`」这条设计。**未验**：越界是否真被拦（构造越界需伪造 RPC，脚本上下文 Server RPC 会被改成本地执行，无法实机复现），仅代码路径静态核对。详见配套方案 §5.6 与 `CHANGES.md`（三十二）。

### v6.6（Phase 4 开/关回拨对照实测：开 76.2% vs 关 13.6%；2026-12-05）

74. **Phase 4「开/关 rewind 对照」已实测完成，补记效果证据**（不改任何常量 / 公式 / 判据）：§5 Phase 4 与 §6 场景 C 原写「做开/关对照以证明效果」，当时是待办；现已跑完——P1 打 P0、靶子 600cm/s、真实 ping≈522ms、`net PktLag=500`，唯一变量 `rewind.LatencyScale`：开 `0.001`（定稿）21 发命中 16 = **76.2%**（`back`≈623ms、位移≈375cm），关 `1e-7` 22 发命中 3 = **13.6%**（`back`≈100ms、位移≈60cm），差 62pp。位移 = 靶速 × 回拨窗逐发吻合，证明回拨确实取样到历史位置。**这是定性对照（机制有效），不替代 §5⑤ 的定量自检（回拨量算对了）；后者仍未做。** 配 `PktLagVariance=0`、`PktLoss=0` 稳态，无抖动/丢包。详见配套方案 §5.5 与 `CHANGES.md`（二十五）。

### v6.5（ping 语义证据层级补充：源码可定，探针降为复核；2026-12-05）

73. **不变更任何结论或数值，只补证据来源的层级**（用户追问「UE 官方文献不是有说明吗，哪需要自己测」后查证）：
    - **原设计**：`ExactPing` 是 RTT 还是单程「必须由 Phase 3 阶段一实测判定」，理由是官方 API 文档只写「毫秒」、且 `net.PktLag → RTT` 无可靠换算。
    - **改成什么**：语义 = **整段 RTT**，由 UE 5.6 源码确定——`NetConnection.cpp` 的 `RTT = CurrentTime − OutLagTime`（发包到收 ack 的完整往返）→ `NewLag` → `APlayerController::UpdatePing` → `APlayerState::UpdatePing`（`InPingInMs = InPing×1000`）→ `ExactPing = 4 桶 Sum/Count`；旁边 `NetPing` 记 `EPingType::RoundTrip`（官方文档也列了这个枚举）。官方 `GetPingInMilliseconds()` / `ExactPing` 文档确实只有单位、没有往返语义，所以依据是源码不是文档。阶段一探针实测 234.5ms vs `ExactPing` 234.0ms（差 0.5ms）与本结论一致，**降为复核，不再是定案必需**。
    - **为什么改**：结论没变（此前实测和推导都得出 RTT），但"必须实测"这个论断在源码证据面前不成立；讲稿若说"不实测就不知道"，被追问官方文献时站不住。改为"源码能定、我实测复核过"更准确。
    - **同步范围**：§3.4 源头句、§7 讲稿第 15 条、§9 风险条；方案 §1.4 加「证据层级」说明；源码 `AttackComponent.cpp` 的 ping 取值注释（备份 `AttackComponent.cpp.bak-20261205-1731`）。**两阶段流程、探针组件、判据表、系数 `0.001` 全部保留未动**。

### v6.4（系数定稿 0.001：按架构推导收口，全文口径同步；2026-12-05）

72. **系数从哨兵定稿为 `0.001`——路线偏离必须写清**（用户 2026-12-05 明确指令「按方案来 = 填方案里的数字」）：
    - **原设计**：`LatencyScaleUncalibrated = -1.0` 哨兵，阶段二命中率扫描定「列」，B>90%/A<30% 或反向才算定稿（§5）。
    - **改成什么**：`RewindTypes.h` 常量改为 `0.001`（上排 S_recv 格），CVar 默认值自动跟随；`ComputeRewindTime` 对系数 <=0 的 Error 早退**保留**为防御分支（控制台可设负值），但正常路径不再触发。
    - **为什么**：① 系数本质是毫秒→秒单位换算（1ms = 0.001s），不是实验拟合量；② 基准只能落 `S_recv`（禁客户端上报按键时刻防作弊，拿不到 `T_c`，必须补上行段），故回退整段 RTT——这是 §3.4② 的硬推导，不依赖实验；③ 阶段一探针已判 `ExactPing=RTT`（定行），阶段二三轮命中率判别力不足、方向支持但未证伪，用户据此拍板按推导定稿。**没有把"命中率未证伪"写成"实测证明"，避免伪造证据。**
    - **同步范围（口径变更=全文替换，五类全改）**：§3.3.1 常量表 + 注释、§3.4 公式说明、§5 Phase 3 状态、§7 讲稿第 4/15 条、§9 风险清单三条、§10 第 5 条；配套方案 v15 → v16、桌面 docx 讲稿、源码 `RewindTypes.h` / `RewindSubsystem.h/.cpp` 注释与启动日志分类。改完反向 grep 扫旧符号（`-1.0` / 哨兵 / 未标定 / 待标定 / 候选 / 未定稿），引用只写章节号 / 函数名不写行号。

### v6.3（阶段二三轮实测收口：判别力不足，哨兵保留；2026-12-05）

71. **Step 3 已执行完，未定稿**：阶段一探针判 `ExactPing ≈ RTT`（上排）；阶段二在上排两候选 `0.0005`（`T_c`）/ `0.001`（`S_recv`）做三轮命中率扫描（`net.PktLag` 250ms / 250ms / 500ms，真人 P1 点左键，按方案 §4.3 用 `|delta|/(v×back)` 剔跨折返）。三轮均未落在 §5 判据的任何强区间：250ms 两轮 B>A 但 52.6%/66.7% 与 59.1%/57.9% 互相矛盾；500ms 一轮 33.3%/39.1% 两组都 <50%。`back` 逐发吻合 `ping×Scale+100ms`、`ratio` 均值 0.986~0.994、超补偿 0 发 → 公式与取样正确，§5 列的系统性误差项（站位 / 射程 / 帧时间扣减）已排除；混淆源是真人瞄准散布（靶子 600cm/s，100ms 误差 = 60cm，水平侧向容差仅 37cm），它压过两组 86~165cm 的取样点之差。**处置：停在 Step 3 不进 §6 定稿，`LatencyScaleUncalibrated` 保持哨兵 -1，等可控瞄准的实测再定列。** §3.3.1 常量表与 §3.4 公式口径一字未改——候选与判据仍然有效，只是没有数据能选边。原始逐发数据见 `CHANGES.md`（二十一）22:25 / 22:35 补记；配套方案升 v15，§5.4 有同样的实测收口段。


---

## 0. 一句话目标

在 `D:\UE\NetSync-Lab\NetSyncLab`（现成 UE 5.6 ThirdPerson C++ 模板工程，Variant 变体完整保留但不参与）启用 UE 网络（PIE `Play As Listen Server` + 2 玩家）。`ACharacter` 自带的 `UCharacterMovementComponent` 直接提供**客户端预测 / 服务器和解 / 实体插值**三件套，项目**不重写这三件**，只做"读源码 + 对照 Gambetta 学原理"。**自己从零写的唯一核心算法是命中延迟补偿（rewind）**：服务器维护位置历史，攻击时由服务器算 `rewind_time`、用历史变换做形状查询（优先不动实体，无需 restore）——重点演示同一套延迟补偿在被命中方视角下的不对称体感。全程**服务器权威**：客户端只上报 `lerp_msec` 与**有界校验后的 aim**（§3.4③），**origin 由服务器眼位构造，绝对时间戳与命中结果一律不采信**。

**复刻的是什么**：Valve《Latency Compensating Methods》的回拨—判定—还原算法，不是"做出一把枪"。命中几何（射线 / 近战 overlap）只是测试形状，改的是几何、不是回拨范式。

**为什么是独立项目**：目标是"理解本意 + 能复刻实现"。干净环境里出的问题必是自己写的代码，CMC 三件套的效果不被单机逻辑盖住，代码也能干净地拿出来讲。

---

## 1. 分工与依据

### 1.1 CMC 管三件套，rewind 自己写

- **CMC（`UCharacterMovementComponent`）**：`ACharacter` 默认组件，联网后自动做——本地即时模拟、`SavedMoves` 缓存、`ServerMove`（不可靠 RPC + 冗余）上报、服务器权威模拟、`ClientAdjustPosition` 纠正、`Replay` 重放、`Mesh` 视觉平滑。即 Gambetta Part II/III 的预测 + 和解 + 插值，**生产级，不用自己写**。你要做的是读源码把每一步和论文对上号，面试能讲清 `SavedMoves` / `ServerMove` / `ClientAdjustPosition` 各自干嘛。
- **CMC 不含命中延迟补偿**：它管"移动"，不管"打中谁"。攻击的回拨判定必须自己按 Valve 写。
- **分工一句话**：CMC 管三件套（读源码学原理，不重写）；rewind 自己写（CMC 没有 + 是"复刻论文"的硬证据）。

### 1.2 为什么不用 warrior（决策留痕）

| 核查项 | warrior 实测 | 对本项目的影响 |
|--------|--------------|----------------|
| 角色 | `AWBaseCharacter : public ACharacter`，CMC 在用且未被替换 | ✅ 架构前提成立 |
| GAS | `WAbilitySystemComponent` / `WAttributeSet` 齐 | ✅ 但本项目不需要 GAS |
| 命中几何 | `WWeaponBase` 用 `UBoxComponent` + `OnComponentBeginOverlap` → 委托 → `GameplayEvent` → 蓝图技能施加 GE | ⚠️ 全链路本地事件驱动、无 `HasAuthority`，要改成服务器主动 query 才能挂 rewind |
| 联网 | 全项目 0 处 `bReplicates` / `DOREPLIFETIME` / Server RPC / `HasAuthority` | ❌ 要先做单机→联机整体改造 |
| 单机系统 | 存档续关（GameInstance 每端独立）、波次（`GetPlayerPawn(this,0)`、`GetAuthGameMode` 客户端为 nullptr）、背包（明确注释"单机：默认不复制"）、AI 敌人、目标锁定、投掷物对象池（WorldSubsystem 各端一份） | ❌ 每个都要判断怎么改，调试噪音大 |
| 工程配置 | UE 5.6，`Engine` 模块已含复制/RPC/CMC 复制 | ✅ 基础联机不需要加 `NetCore` / `OnlineSubsystem`；若新建骨架目录，只补 include path，不是加模块依赖 |

> 结论：warrior 保持不动，继续作为 ARPG 学习项目。简历两个项目并列，各讲一个重点。面试若问"能否集成到真实工程"，讲接口设计与集成要点即可（见 §7），不必真做。

---

## 2. 项目结构（现成 ThirdPerson 模板，最小改动）

```
D:\UE\NetSync-Lab\
├─ PLAN.md                          # 本文件（唯一真源；在工程根目录的上一级）
└─ NetSyncLab\                      # 工程根：UE 5.6 ThirdPerson C++ 模板（已建好，不新建项目）
   ├─ NetSyncLab.uproject           # EngineAssociation GUID 指向 D:/UE/UE_5.6
   ├─ Config\DefaultEngine.ini      # 默认地图 Lvl_ThirdPerson / GameMode BP_ThirdPersonGameMode
   ├─ Content\ThirdPerson\
   │  ├─ Blueprints\BP_ThirdPersonCharacter.uasset
   │  │     # 实际运行角色；继承 ANetSyncLabCharacter，bReplicates / bReplicateMovement 实测均为 True
   │  └─ Variant_Combat / Variant_Platforming / Variant_SideScrolling
   │        # 模板自带，完整保留、不删、不参与（删了要改关卡引用，风险大收益零）
   ├─ Source\NetSyncLab\
   │  ├─ NetSyncLabCharacter.h/.cpp      # 现有 abstract 基类（ACharacter）；蓝图继承它，**不新建角色类**
   │  ├─ NetSyncLabGameMode.h/.cpp       # 现有 abstract 空壳；实际运行 BP_ThirdPersonGameMode
   │  ├─ Variant_Combat\                 # 现成近战系统（DoAttackTrace 用 SweepMultiByObjectType），判定逻辑可复用
   │  ├─ Variant_Platforming\ / Variant_SideScrolling\   # 保留不动
   │  ├─ NetSyncLabPlayerController.h/.cpp  # 【已有】本次加：远程玩家登录时触发演示站位（OnPossess，见 §5）
   │  ├─ Rewind\                         # 【已建】
   │  │  ├─ RewindSubsystem.h/.cpp       # 服务器权威：自建 double 时间轴 + SnapshotBuffer + SampleHistory()（两帧插值取样，结果分级）
   │  │  ├─ SnapshotBuffer.h             # FSnapshotBuffer：每目标 {Tick, FTransform, 碰撞体尺寸, double Time} 环形缓冲（存最近 1s）
   │  │  ├─ RewindTypes.h                # 常量真源（见 §3.3.1） + 取样结果枚举 ERewindSampleResult
   │  │  ├─ RewindCVars.h               # 跨编译单元共享的 demo CVar 声明
   │  │  └─ RewindPingProbe.h/.cpp      # 往返探针（§5 阶段一用）
   │  ├─ Combat\                         # 【已建】
   │  │  ├─ AttackComponent.h/.cpp       # 攻击指令（ack 语义）（Seq 窗口去重）→ 取样 + 判定 + 分级日志
   │  │  └─ HitTest.h/.cpp               # 服务器主动判定：历史变换 + 胶囊半径的纯几何距离判定（不动实体；物理查询留给 Phase 4 遮挡）
   │  ├─ GameMode\                       # 【已建、未启用】
   │  │  └─ NetSyncGameMode.h/.cpp       # PIE Listen Server + 2 玩家；P1 攻击 / P0 当靶子（默认 GameMode 仍是 BP_ThirdPersonGameMode，父类 ANetSyncLabGameMode）
   │  └─ UI\NetSyncDebugHUD.h/.cpp      # 【已建 2026-12-06】AHUD 子类，DrawHUD() 画调试面板 + 调试球（不用 UMG）
   └─ README.md                          # 【待新建】论文命中几何对照 + 篇目索引 + 回拨公式 + 已知简化
```

**自包含约束**：`URewindSubsystem` 只依赖 `AActor` / `FTransform` / 碰撞体尺寸 / 时间戳，**不依赖 GAS、不依赖角色子类、不依赖任何游戏逻辑**。目的是能单独演示、单独讲、单独审代码，不是为了往别的项目移植。

**类型与创建（不写清就永远不记录快照；v6.0 定死 Subsystem，不再二选一）**：驱动方式用 `UTickableWorldSubsystem`（普通 `UWorldSubsystem` 默认不 Tick，快照不会记录）。UE 5.6 真实签名是 `virtual bool ShouldCreateSubsystem(UObject* Outer) const override;`（`WorldSubsystem.h:30`）——**不是** `(UWorld* World)`，参数类型不符且缺 `const` 会直接编译失败。override 内部必须**先调 `Super::ShouldCreateSubsystem(Outer)`**（它做 world type 校验，挡掉编辑器预览世界 / inactive world），再叠加 `Cast<UWorld>(Outer)->GetNetMode() != NM_Client`，只在服务器创建；否则客户端也各跑一份快照缓冲。另：`UTickableWorldSubsystem::GetStatId()` 是 `PURE_VIRTUAL`（`WorldSubsystem.h:68`），子类**必须实现**，否则纯虚函数未实现、编译/链接报错：`virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(URewindSubsystem, STATGROUP_Tickables); }`。`Initialize` / `Deinitialize` 也要转发 `Super`。所有入口（`RecordSnapshots` / `SampleHistory` / 判定）用 `HasAuthority()` 守卫、客户端 early return。

运行方式：PIE `Play As Listen Server` + 2 玩家（服务器权威仍成立，且本地有渲染才画得出 HUD / `DrawDebug*`）。**窗口 0 = P0（主机本地玩家，RTT=0）；窗口 1 = P1（唯一有网络延迟的远程客户端）**，演示固定 P1 攻击 / P0 当靶子（§5 / §12）。**若改用 Dedicated Server，服务器侧调试量必须经 Client RPC / 复制下发**（DS 不渲染，见 §12）。延迟/丢包用 UE 自带变量模拟（见 §3.8，`net.PktLag` 在 P1 控制台设）。**命中几何 MVP 用近战 active 窗口 overlap**；hitscan 射线仅可选对照演示，不是主线双开关（§3.7）。

---

## 3. 四件套 + Valve 延迟补偿：实现清单

### 3.1 客户端预测（Gambetta Part II）— **CMC 提供，读源码学**

- CMC 已做的：本地即时模拟、`SavedMoves` 缓存未确认指令、`ServerMove`（不可靠 RPC + 冗余）上报。
- 你要做的：读 `UCharacterMovementComponent` 源码对照 Part II 的预测，能白板讲清，**不重写代码**。

### 3.2 服务器和解（Gambetta Part II）— **CMC 提供，读源码学**

- CMC 已做的：服务器权威模拟、`ClientAdjustPosition` 纠正（带 based move 序号）、`Replay` 重放、`Mesh` 平滑（视觉偏移）。
- 你要做的：读源码对照 Part II 的和解，把每一步与论文机制对上号。
- ⚠️ 和解只纠正**你自己的移动预测误差**，与「被命中」是两件事（见 3.6）。

### 3.3 实体插值（Gambetta Part III）— **CMC 提供，读源码学**

- 非本地 Pawn 不预测，CMC 按服务器快照在渲染时间落后一点（`InterpDelay`）做插值。
- 该 `InterpDelay` 也是 §3.4 服务器算回拨时刻的输入（客户端可随指令上报 `lerp_msec`）。这是客户端**唯一**允许上报的量，必须给上界，否则能对着已进掩体的人打回溯命中。
- 你要做的：读 CMC 怎么对远端角色插值，理解它与预测的区别。
- 常量与阈值不在本节：见紧随的 **§3.3.1 常量与阈值真源**（全项目唯一真源；docx 里写的「§3.3 常量表」也指它）。

### 3.3.1 常量与阈值真源（`RewindTypes.h`，唯一真源）

> **所有常量 / 公式 / 阈值 / 换算系数只在本节写数值**；本文件他处与桌面 docx 一律引用本节，不复制数值。改数值只改这里。

- **常量表（时间类一律 `double` 秒；角度 / 距离见注释，同为 `double`）**：

```cpp
constexpr double TickInterval     = 1.0 / 30.0;  // 服务器 tick（不参与插值窗口上界推导）；当前沿用引擎 BaseEngine.ini 默认 NetServerMaxTickRate=30，项目 Config 未覆盖属正常；若要改 tick 率，须在 DefaultEngine.ini 显式覆盖并同步本常量（MaxInterpWindow 固定值不受影响）
constexpr double InterpWindowDemo = 0.100;       // demo 客户端实际用的插值窗口
constexpr double WarnInterpWindow = 0.150;       // 超过只记 verbose，不告警
constexpr double MaxInterpWindow  = 0.200;       // 唯一上界，固定值
constexpr double MaxRewind        = 1.000;       // 快照缓冲长度
constexpr double MinRewind        = 0.000;
// 开火 aim 有界校验（§3.4③）：角度单位「度」。origin 由服务器眼位构造、不由客户端上报，故不需要「origin 偏移上限」常量
constexpr double MaxAimDeviationDeg = 90.0;    // aim 与服务器记录的该客户端历史朝向夹角上限；防的是瞬移式甩狙（>90° 打背后），不是正常转身（300~400°/s 下 100ms 可转 30~40°）
// LatencyScaleUncalibrated：ExactPing(ms) → 秒 的换算系数，目标恒为「LatencySeconds = 真实 RTT」。
// 定稿值 0.001 = ping 当往返 + 基准 S_recv → 回退 RTT + I（§1.4 二维表上排右格）。
// 判定依据：① 阶段一独立往返探针已判 ExactPing 就是 RTT（探针中位数 234.5ms vs ExactPing 234.0ms，差 0.5ms）；
//          ② 基准只能落 S_recv——服务器在收到命令时刻才算，且禁止客户端上报按键时刻（防作弊），
//             拿不到 T_c，必须把上行也补掉，故回退整段 RTT 而非 RTT/2（§3.4②）。
//          ③ 阶段二三轮命中率因真人瞄准散布判别力不足、未证伪；2026-12-05 用户拍板按架构推导定稿（见 §5 实测收口）。
// 0.001 在二维表里另出现在「ping 当单程 + 基准 T_c」格（数值相同、物理结论相反）——那是阶段一若判成单程才取的，
// 本工程阶段一已判往返，不取那格。ComputeRewindTime 对系数 <=0 仍保留 Error 早退作防御（控制台可设负值）。
constexpr double LatencyScaleUncalibrated = 0.001;
static_assert(WarnInterpWindow > InterpWindowDemo && MaxInterpWindow > WarnInterpWindow,
              "插值窗口阈值顺序被破坏：告警分级会静默失效");
```

  ⚠️ **`MaxInterpWindow` 只有一个值：`0.200`（200ms）**。v5.2 的 `2×TickInterval ≈ 66ms` 小于 demo 自己用的 100ms，默认配置下诚实玩家每次被钳约 34ms（600 uu/s × 0.034 ≈ 20 单位），症状是"瞄着打不中"；v5.3 想用 `max(2×TickInterval, 0.150)` 自适应，30Hz 下却算出 150ms，又和 200ms 默认打架。**插值窗口是渲染延迟，与服务器 tick 无关**——现在删掉公式，换 tick rate 时 `MaxInterpWindow` 不动，只需确认 `InterpWindowDemo` 仍小于它。阈值顺序由上面的 `static_assert` 在编译期保证。
  ⚠️ **`LatencyScaleUncalibrated` 哨兵别填 `0.0`**：`constexpr double` 必须初始化，标定前用 `-1.0`。首次使用处要写**早退**，不能只写 `checkf`——`checkf` 在 Shipping 会被移除，发行版就成了「静默少补」：`if (!(Scale > 0.0)) { UE_LOG(LogRewindSubsystem, Error, TEXT("LatencyScaleUncalibrated 未标定，按 §5 做 Phase 3 标定")); return ServerTimeSeconds; }`。**漏检时 `Scale = -1.0` 使 `LatencySeconds` 为负**，`rewind_time = clamp(ServerNow − 负数 − InterpWindow, …)` 被**上界 `ServerNow − MinRewind = ServerNow` 夹住**，回退量 **= 0**；**若改成填 `0.0` 绕过检查，`LatencySeconds` 恒为 0、回退量 = `InterpWindow`（≈0.1s）**——两者数值不同（0 vs 0.1），但都远小于应有的 `RTT + I`，与「延迟补偿没生效」「取错 P0 的 ping（=0）」共**四种**同症状故障（回拨量异常偏小），极难分辨。所以门禁要三层：`constexpr` 哨兵 + 运行时早退 + 配套方案 §3.7 的 V0 验收；缺一层，这个故障就会伪装成别的问题。
- **告警分级**（v5.2 把所有情况都写成"超出按上限取并 HUD 告警"，合法高延迟玩家与可疑作弊走同一分支，正常网络会持续刷屏）：

| 上报 `lerp_msec` | 处理 | 级别 |
|---|---|---|
| `< 0` | 钳到 0 | verbose 日志 |
| `0 ~ WarnInterpWindow` | 原值接受 | **不告警**（含合法高延迟玩家） |
| `WarnInterpWindow ~ MaxInterpWindow` | 原值接受 | verbose 日志，不刷 HUD |
| `> MaxInterpWindow` | 钳到 `MaxInterpWindow` | **可疑告警**：warning 日志 + 计数 + HUD 节流提示一次；连续多次标记可疑 |

  `rewind_time` 落在快照缓冲外是**配置/网络异常**（`MaxRewind` 太小或 ping 过高），记 warning 但**不算作弊**，与上面分开，用最旧快照、不要外推。
- **已知简化**：目标 Pawn 保持高复制频率、自适应降频保持关闭（实测：`NetUpdateFrequency` 为模板/引擎默认 100、`net.UseAdaptiveNetUpdateFrequency` 引擎默认 0，项目未显式设置——原设计要的前提已由引擎默认满足，见 v6.2 第 63 条）；复制频率造成的额外陈旧本 demo 不建模，README 记一笔（§12）。

### 3.4 延迟补偿 —— 你攻击时（Gambetta Part IV / Valve）— **自己写**

**① 攻击输入**：客户端发起攻击 → `Server_Attack`（传输语义见 §3.8），指令带 `Seq`、`lerp_msec`（上界与分级见 §3.3.1）与**瞄准方向 `aim`（有界校验见 ③）**；**开火 `origin` 不随指令上报，由服务器用眼位自己构造**（见 ③）。

**② 回拨时刻（服务器算，clamp）**：

```
LatencySeconds = ExactPing(ms) × LatencyScaleUncalibrated   // 目标 = 真实 RTT（秒）
rewind_time    = clamp(ServerNow − LatencySeconds − InterpWindow,
                       ServerNow − MaxRewind,
                       ServerNow − MinRewind)
```

⚠️ **为什么是整段 RTT，不是 RTT/2（v6.1 口径变更，务必读完）**：`ServerNow` 是**服务器收到命令的时刻** `S_recv`，它比玩家按下开火键的 `T_c` 又晚了 `D_up`。从 `S_recv` 往前推到玩家屏幕上看到的世界，要退 `D_up + D_down + I = RTT + I`；`RTT/2 + I` 只在「基准是 `T_c`」时成立（Source 系靠 `CUserCmd` 的 tick 映射拿到 `T_c`）。本项目 `ServerAttack` 没有时间戳参数（见本节 ② 末条：禁客户端上报时间戳），基准只能落在 `S_recv`，所以必须用整段 `RTT`。两式恒等：`(S_recv − RTT/2) − RTT/2 − I = S_recv − RTT − I`——同一个物理量的两种写法，差的就是基准点。

- `LatencySeconds` = **服务器测的攻击方往返延迟**：`ExactPing(ms) × LatencyScaleUncalibrated`，目标恒为真实 RTT（秒）。`APlayerState::ExactPing` 单位确认是毫秒（`GetPingInMilliseconds()` 在本地/服务器返回 `ExactPing`，其他情况返回 `Ping*4`），它代表 **RTT** 还是**单程**：UE 5.6 源码可判定，就是**整段 RTT**（`NetConnection.cpp`：`RTT = CurrentTime − OutLagTime`（发包到收 ack 的完整往返）→ `NewLag` → `APlayerController::UpdatePing` → `APlayerState::UpdatePing` 的 `InPingInMs = InPing×1000` → `ExactPing = 4 桶 Sum/Count`；旁边 `NetPing` 记 `EPingType::RoundTrip`）。**官方 API 文档只写「毫秒」不写往返语义，故以源码为准**；Phase 3 阶段一探针实测 234.5ms vs `ExactPing` 234.0ms（差 0.5ms）与本结论一致，作复核而非定案必需。**按本节的 `S_recv` 基准**对应 `0.001`（是 RTT）/ `0.002`（是单程）；若阶段二把基准证伪成 `T_c`，就改取另一行的 `0.0005` / `0.001`（见 §5 的二维表：`0.001` 在两格里都出现、含义相反）。本节不复制数值。⚠️ **若 `ExactPing` 实为单程却填了 `0.001`**，`LatencySeconds` 只有真实 RTT 的一半（「二次减半」的翻版），症状仍是瞄着打不中，锅在 ping 语义不在公式。⚠️ **`ExactPing` 读数与 `net.PktLag` 设定值之间没有可靠固定换算**：UE 版本、PIE 多窗口下 cvar 作用域、变量设在客户端还是服务器都会改变这个关系，本文档**一律不预设 `PktLag → RTT` 系数**，`net.PktLag` 只用来**造**延迟。⚠️ **必须取攻击方 P1 的，不是靶子 P0 的**——P0 本地玩家 ping=0，取错得到 `LatencySeconds = 0`（§5 / §12）。全程口径**不依赖上下行对称假设**（只用到 `D_up + D_down` 之和），但 `ExactPing` 是 4 桶约 1 秒的滑动平均，标定必须满足稳态前提（§5）。备选路线：「服务器自测往返直接填 `RTT`，让 `ExactPing` 与 `LatencyScaleUncalibrated` 一起退场」记为 §12 可选演进，**本次不走**。
- `MaxRewind` = 快照缓冲长度（1s），`MinRewind = 0`（防回拨到未来）。落在缓冲外时**用最旧快照并记 warning**，不要用外推；这是配置异常，不是作弊。
- **时钟域（要能落地，不是只写"用 double"）**：在 UE 5.6 里 `UWorld::GetTimeSeconds()` 与 `AGameStateBase::GetServerWorldTimeSeconds()` **本来就返回 double**（v6.1 及以前写成「都返回 float」是错的，v6.2 更正）——所以**不直接用它们不是为了精度**，而是为了让全链路只有一条轴、由谁累加一眼可见。在 `URewindSubsystem` 里**自建一条连续 double 轴，主推 `ServerTimeSeconds += (double)DeltaSeconds;`**，并每 tick **`++TickIndex` 仅用于对齐/校验，绝不参与时间累加**（别写成 `+= DeltaSeconds + TickIndex`）——它跟的是**游戏世界时间轴**，暂停 / 子弹时间 / 时间膨胀自动跟随。备选 `FPlatformTime::Seconds()` 是单调**真实时间**，double 精度够，但**游戏时间伸缩或暂停时会与游戏轴脱钩**，仅当确认 demo 全程不暂停、不伸缩时才用。**二选一，全链路只用一条**：快照 `Timestamp` 与 `ServerNow` 必须同走这一条，绝不混用。单位统一秒（double）；`lerp_msec` / `ExactPing` 是毫秒，转秒后参与运算；客户端上报的只是**相对偏移量**，不参与绝对时间轴。
- 客户端**不得**自报任意历史时间戳（防作弊：可对着已进掩体的人打回溯命中）。允许上报的只有 `lerp_msec`；服务器算的是**整个回拨时刻**。两者不矛盾，讲稿要说清这个区分。**这条直接决定了公式为什么是整段 `RTT`**：拿不到 `T_c` → 基准只能落在 `S_recv` → 必须把 `D_up` 也补掉（见上面 ② 的口径说明）。

**③ 开火 origin / aim 来源（防作弊，但不能因噎废食）**：**aim 必须取自客户端命令**——攻击方本地是预测的、领先服务器 RTT/2，服务器若用「自己的当前朝向」去 trace，快速转身时必然打偏，「瞄哪打哪」就不成立（Valve 原文的 shooter angles 就取自 client command）。但**origin 起点改由服务器构造**：`AActor::GetActorEyesViewPoint()`（基于服务器权威位置 + 蹲伏姿态算眼位），**客户端不报 origin**——TPS 摄像机挂在弹簧臂末端（模板默认 400cm），若让客户端报摄像机位置当 origin，就得开一个 ≥500cm 的校验口子，防伪造起点形同虚设；用服务器眼位则根本不存在这个口子（v5.8 的 `MaxOriginOffsetCm = 100` 会把每次正常攻击都判非法，已删）。必须**区分三件事**：**aim 来自客户端（且有界校验）** vs **origin 由服务器眼位构造（不采信客户端上报）** vs **命中结果绝不采信（服务器自己 query 判定）**。对客户端上报的 aim 做有界校验：夹角上限 `MaxAimDeviationDeg`（**常量见 §3.3.1 真源表，不许写魔数；90° 防的是瞬移式甩狙，不是正常转身**）、值域检查（方向向量归一化）、非法值丢弃；服务器用「眼位 origin + 客户端 aim」构造 query 射线，最终打中谁由服务器**主动 shape query** 决定，不接受客户端回报的 hit 结果。TPS 眼位与摄像机朝向不同源带来的近距视差见 §12。
**④ 快照与查询**：

- `SnapshotBuffer` 每服务器 tick 记一份 `{Tick, FTransform, 碰撞体尺寸(半径/半高/蹲伏态), double Timestamp}`。
- **记录按服务器帧；查询按 `rewind_time` 在相邻两帧之间插值**（Transform lerp + 尺寸 lerp），**不对齐到帧**。对齐会引入最多一帧的量化误差（50 帧/秒 ≈ 20ms，600 uu/s ≈ 12 单位）。实测口径见 v6.2 第 63 条：快照按服务器每帧记录（PIE Listen Server 约 50 帧/秒），不是 30Hz 定步长，`TickInterval` 常量未被使用。
- **缓冲不足两帧（可命中目标刚 spawn、或 `rewind_time` 早于首帧）**：取缓冲里**最旧的一帧、不插值**，并计数上报（HUD / 日志），别数组越界或读未初始化 Transform；这类样本单独统计，不进正常命中率。（实现：`SampleHistory` 返回 `TooEarly` / `TooLate`，日志记 `sample=… judged=0` 并计入汇总行的「剔除」；`SampleHistory()` 本身返回 false 的情况记「未判定」，见 v6.2 第 66 条。）
- **优先用插值得到的历史 `FTransform` + 碰撞体尺寸直接构造 shape query，不动实体**：`HitTest()`（MVP：近战 active 窗口 overlap；hitscan 射线仅可选对照）以历史变换为输入，判完**无需 restore**，因为实体从未被移动。**overlap 查询必须 `FCollisionQueryParams::AddIgnoredActor(攻击方)`**，否则近战会命中开火者自己。
- **仅在必要时才 teleport 回拨并在同帧 restore**（Valve 原文 / Source SDK 的做法是临时移动 hitbox + restore，合法）。但 `SetActorLocation` 会触发 `UpdateOverlaps` 导致重复命中/重复伤害、物理推挤，并可能污染 CMC 的 floor / based-movement 状态；同帧 restore 通常不会把瞬移复制给客户端，但别依赖这一点。
- ⚠️ **不要写成"被动监听 `OnComponentBeginOverlap`"**：那是本地组件事件驱动、无权威检查，无法回拨。rewind 要求服务器在指定历史时刻**主动**发起一次形状查询。

结果：你瞄/扫哪打哪。

### 3.5 延迟补偿 —— 你被命中时（Valve 重点，面试亮点）— **自己写**

- **关键**：执行**攻击方**指令时，服务器用**你在 `rewind_time` 的历史变换**做判定；用历史变换构造 query 时**实体从未移动、没有"恢复"动作**，权威位置全程未变（只有选了 teleport 路径才需要同帧 restore）。
- **权威坐标不变，不触发移动和解。** 你体感"人已离开判定盒/进掩体却仍判中"——这是延迟补偿的被击中悖论，**不是被和解拉回旧坐标**。
- Valve 没有"被命中方专属算法"，就是同一套 rewind，只是从被打方看有不对称体感。

### 3.6 两种 desync 必须分清（避免面试口误）

- **预测命中 vs 权威落空**：本地预测盒扫到敌人，服务器按权威位置判没中 → **预测误差**，靠权威结果纠正动作/受击，**不是 rewind、不是延迟补偿**。
- **权威命中 vs 你本地已离开**：服务器用你的历史位置判中，当前权威你已不在盒里 → **延迟补偿的被击中悖论**（Valve）。
- 两者撕裂感相似但成因不同，讲稿必须分开。

### 3.7 近战适配（已定死 MVP = 选项 b）

- **Valve 原文只覆盖 hitscan**，脚注飞行物不参与回拨。近战 active 窗口 = **复刻 + 题材适配**：回拨—判定—还原的范式按 Valve，只把命中几何从瞬时射线换成窗口 overlap。
- **MVP 选 (b)**：技能开始时由服务器定一个 `rewind_time`（同 §3.4 公式），整段 active 窗口共用，实现短且与 hitscan 共用一条 rewind 路径。README 写明这是简化。
- **(a) 后续增强**：每个 active tick 取"攻击方该帧视角时刻"的历史变换 → overlap 查询（实体不动，无需还原）→ 汇总命中，标为后续可选增强。
- 话术："回拨—判定—还原按 Valve；命中几何按动作游戏改成窗口 overlap。" 不说一字不差。

### 3.8 传输层与弱网模拟（ack 语义，别照搬 Gambetta 的固定 N）

- 移动指令已由 CMC 走 `SavedMoves` + 不可靠 `ServerMove`，无需自己处理。CMC 的语义是**保留所有未 ack 的 move 并重发**（上限与 UE 版本相关，常见 96/192），不是"固定最近 3 条"。
- **攻击是离散事件、不可自愈**：Gambetta Part II 的"冗余最近 N 条输入"针对的是**连续移动输入流**（丢几帧无妨，后续新指令会覆盖状态）。攻击没有这个性质，固定 N=3 在连续丢包时会**永久丢失**（"开了枪没打出去"）。§3.8 v5 写的"贴 Gambetta"是错的，已删。
- **两种合法方案二选一**：
  - **A（推荐，贴 CMC 语义）**：不可靠 RPC + **保留所有未 ack 的攻击指令**，按 `Seq` 排序重发；服务器处理完回 `LastAckedSeq`，客户端收到才从待确认表移除；设上限（如 96）与超时丢弃，防无限膨胀。⚠️ **服务器必须维护单调 `LastProcessedSeq` 并丢弃 `Seq ≤ LastProcessedSeq` 的重发**（ack 丢失时客户端会重发已处理指令，不去重就重复施加伤害）；`LastProcessedSeq`（服务器幂等边界）与 `LastAckedSeq`（客户端清理凭据）是两件事。**前提：服务器必须按 `Seq` 升序处理（乱序先缓存等待），否则 `net.PktOrder=1` 下 Seq=5 先到、Seq=3 后到，3 会被单调丢弃当成「已处理的重发」误丢——它从未被处理，攻击就永久丢失，与 §3.8 的 50/50 送达验收直接冲突。** 若不想做升序缓冲，就改用在途 `Seq` 的**窗口 bitset**（记录每个Seq是否已处理）而不是单调值，二选一，别用「单调值 + 一到就丢」这种组合。
  - **B（更简单）**：可靠 RPC + **`Seq` 去重 + 丢弃陈旧指令**。代价是 head-of-line blocking；对低频离散攻击通常可接受。**用可靠通道本身不是错**，错的是"不做 Seq 去重 / 不丢陈旧指令"。
- 无论哪种：**乱序靠 `Seq` 排序、重复靠 `Seq` 去重、过期指令忽略**。**排序是去重的前提**：先按 `Seq` 升序缓冲、再判重，别一收到就套单调丢弃（见上面 ⚠️ 的 `net.PktOrder` 例子）。
- **`LastAckedSeq` 回传通道二选一写明**（否则 head-of-line 滞后会让客户端重复重发）：**推荐 ack 走可靠小包**（只一个序号，队头阻塞代价可忽略）、**攻击指令走不可靠大包**；若 ack 也走不可靠，丢失同样触发重发，由 `LastProcessedSeq` 兜底去重。别两边都可靠，也别不写。
- UE 控制台变量：`net.PktLag`（**仅加延迟**）、`net.PktLoss`（丢包）、`net.PktLagVariance`（抖动）、`net.PktOrder`（乱序）分别验证；不混用。⚠️ **`net.PktLag` 要在 P1（远程客户端）窗口的控制台设**，P0 主机本地玩家不走网络连接，设了也不生效（§5 / §12）。**它只用来造延迟，不用来推断 RTT**（§3.4 / §5）。**验收条件**：`net.PktLoss=20` 下按 **≥0.5s 间隔**（≥ 弱网 RTT，避免撞未 ack 上限 96、测成队列溢出而非可靠性）连打 50 次，服务器日志计数 **50/50 送达**（方案 A 靠未 ack 重发、方案 B 靠可靠重传）；**并验幂等：日志确认重复 `Seq` 被去重窗口丢弃（实现见 v6.2 第 67 条）、50 次攻击只结算 50 次伤害（不多扣血）**。`net.PktLoss` 是百分比随机丢包，做不出确定的"连丢 4 包"，别拿它当验收条件。**归属（此前没写清，导致与分阶段冲突）**：「**50/50 送达**」这条属 **Phase 4** 的传输层验收，依赖 `ResendPending` 或可靠通道；**Phase 3 只验幂等那半条**（重复 `Seq` 被丢弃、50 次只结算 50 次伤害）。理由：重发会让服务器收到时刻 `S_recv` 比玩家按下晚一大截，`rewind_time` 会回拨过头，**直接污染 Phase 3 要标定的量**——标定期间不要开重发，两者不能同时验。

---

## 4. 关键 C++ 类职责（自写部分）

> v6.0 口径：**不新建角色类**。现有 `ANetSyncLabCharacter`（C++ abstract 基类）+ `BP_ThirdPersonCharacter`（实际运行蓝图）已满足复制需求；下表状态以各行的【】标记为准（v6.2 按工程现状更新；仍待新建的只有 HUD 与 README），命名刻意避开与现有 `ANetSyncLabCharacter` / `ANetSyncLabGameMode` 混淆。

| 类 | 职责 |
|---|---|
| 角色：**复用，不新建** | 现有 `ANetSyncLabCharacter`（abstract 基类）+ `BP_ThirdPersonCharacter`（实际运行）。`APawn` 构造函数已 `bReplicates = true` + `SetReplicatingMovement(true)`（`Pawn.cpp:84`），蓝图实测两项均为 True，**无需再加复制代码**。若照旧文档新建 `ANetSyncCharacter`，没有任何蓝图继承它、写了等于没写；攻击组件挂在蓝图或一个明确命名的新派生类上 |
| `URewindSubsystem`（【已建】`UTickableWorldSubsystem`；`ShouldCreateSubsystem(UObject* Outer) const` 仅服务器创建且**先调 `Super`**；必须实现 `GetStatId()`；驱动方式定死 Subsystem，见 §2） | **服务器权威、`HasAuthority()` 守卫**：**自建 double 时间轴**（主推每 tick `ServerTimeSeconds += (double)DeltaSeconds;`，并 `++TickIndex` 仅用于对齐/校验、**不参与时间累加**，与游戏世界轴一致）；每 tick 写各可命中目标 `{Tick, FTransform, 碰撞体尺寸, double Time}` 到 `SnapshotBuffer`；提供 `SampleHistory()`（按 `rewind_time` 两帧插值取样，结果分级 `Ok` / `TooEarly` / `TooLate`；判定由 `UAttackComponent` 逐目标调 `UHitTest` 完成）；算 `clamp` 后的 `rewind_time`；`LatencySeconds` 取攻击方 P1 的 `ExactPing` × `LatencyScaleUncalibrated`（**首次使用早退 + Error**，标定后由人按 §5 二维表定死——阶段一已判 `ExactPing` ≈ RTT，阶段二候选是 `0.0005` / `0.001`）；远程玩家登录时按 `rewind.DemoAttackerOffsetX` 自动站到 P0 侧向（v6.2 第 65 条） |
| `FSnapshotBuffer`（【已建】`SnapshotBuffer.h`，结构体、不是 UCLASS） | 每目标环形缓冲（存最近 1s），按 `rewind_time` 在**相邻两帧插值**取历史 Transform + 碰撞体尺寸；时间戳与 `ServerNow` 同走 `URewindSubsystem` 的 double 轴 |
| `UHitTest::DoHitTest()`（【已建】；实现现状是纯几何距离判定、不查物理场景——物理 shape query 留给 Phase 4 掩体遮挡，见 v6.2 第 64 条） | 服务器**主动**判定（规格口径为形状查询）：MVP = 近战 active 窗口 overlap（**`AddIgnoredActor(攻击方)`**）；hitscan 射线仅可选对照演示；输入是历史 `FTransform` + 碰撞体尺寸，**不动实体** |
| `UAttackComponent::ServerAttack()`（【已建】） | **组件自身 `SetIsReplicated(true)`（光 Actor 复制不够，否则 Server RPC 静默丢弃、攻击永远不到服务器——UE 新手第一坑）；`ServerAttack` 声明 `Server, Unreliable`，带 `_Validate`**；校验输入（`lerp_msec` 按 §3.3.1 分级 clamp、**aim 按 §3.4③ 有界校验；origin 由服务器眼位构造、不随指令上报**）→ 算 `rewind_time` → 对每个目标调 `SampleHistory` 取历史变换 + `DoHitTest` 判定 → 命中则施加结果 → 回 ack（窗口基线 − 1，见 v6.2 第 67 条） |
| `ANetSyncGameMode`（【已建、未启用】——默认 GameMode 仍是 `BP_ThirdPersonGameMode`，父类是模板的 `ANetSyncLabGameMode`，勿混淆） | PIE Listen Server + 2 玩家；**P1 攻击 / P0 当靶子**；靶子复用 `BP_ThirdPersonCharacter`（复制已开），如自建非 Pawn 靶子类再显式 `bReplicates = true` |
| `ANetSyncDebugHUD`（【已建 2026-12-06】，`UI\NetSyncDebugHUD.h/.cpp`，**不是** `WBP_NetSyncDebug`） | HUD：`ping` / `back`（= 回拨了多少毫秒）/ `hit`（中·判定·剔除）/ `deltaY`（判定位置 vs 目标当前位置）/ `aim dev`（aim 与眼位夹角）/ `seq`；**另在服务器世界画两颗调试球**（红=`histLoc` 判定用历史位置、绿=`curLoc` 实际位置，`SDPG_Foreground` 穿透角色 + 垂到地面的引导线，`LifeTime=0` 每帧重画所以只留最新一对）。数据来源两条：服务器读 `URewindSubsystem::GetLastAttackSummary()`（全局，P0 窗口能看到 P1 打的），客户端读自己 Pawn 的 `UAttackComponent::GetLastDebugSummary()`（由 `ClientReportAttackResult` 可靠 RPC 回传）。开关 `rewind.DebugHUD`（默认 1）。**没做**：`rewind_time` 原值、`LatencySeconds`、`InterpWindow`、可疑输入计数——这些日志里有，HUD 上没必要重复 |

---

## 5. 分阶段里程碑

- **Phase 0 — 联网起步**：用现成 UE 5.6 ThirdPerson C++ 模板工程（ACharacter + CMC 已就位，Variant 保留不参与，**无需新建项目**）；打开联网 PIE（**`Play As Listen Server` + 2 玩家**；DS 不渲染、HUD 画不出）；**认清 P0 / P1**：窗口 0（P0）= 主机本地玩家、`RTT=0`；窗口 1（P1）= 唯一有网络延迟的远程客户端。**确认 CMC 预测激活（在对的窗口看）**：在 **P1 窗口**看自己的角色「本地先动 + 被 `ClientAdjustPosition` 服务器纠正」，在 **P1 窗口**看 P0 的**远端插值**；**P0 是主机本地玩家、`RTT=0`，在其窗口看不到预测 / 纠正**（这正是 Phase 3 必须 P1 攻击的原因）。务必先确认 CMC 在联网干活，再写 rewind。
- **Phase 1 — 学三件套本意**：读 Gambetta Part II/III + `UCharacterMovementComponent` 源码，能口述预测/和解/插值。
- **Phase 2 — SnapshotBuffer**：每服务器 tick 记录各目标 FTransform + 碰撞体尺寸 + `double` 时间戳（**用 `URewindSubsystem` 自建的 double 轴，不直接用 `GetTimeSeconds()`——它在 UE 5.6 里也是 double，不用是为了全链路只留一条轴**，见 §3.4）；**Listen Server 下 HUD 直读历史轨迹**（若改 DS，调试量需 Client RPC / 复制下发，见 §12）。
- **Phase 3 — rewind 命中判定（P1 攻击，两阶段标定）**：**先标定 ping 语义（定「行」）与基准点（定「列」），全程不预设 `net.PktLag → RTT` 的换算**。**已完成**：阶段一探针判 `ExactPing=RTT`；阶段二三轮命中率判别力不足、未证伪；系数按架构推导（§3.4②）定 `0.001`，用户 2026-12-05 拍板。下面保留标定流程原文作判定依据记录，勿当成"待办"。
  **① 稳态前提（别跳过）**：P1 控制台先设 `net.PktLagVariance=0`、`net.PktLoss=0`、`net.PingExcludeFrameTime=0`（最后一项若为 1，会从 RTT 里扣服务器帧时间，`ExactPing` 系统性偏低），再按 §3.8 设一个固定 `net.PktLag`——它**只用来造延迟**，不用来推断延迟。**设完等 ≥2 秒**（`ExactPing` 是 4 桶 / 约 1 秒重算的平滑值，立刻采会读到爬坡段），然后**连采 3 次、读数一致**才继续；自测 `RTT` 也取多次稳定值。
  **② 阶段一：往返探针定 ping 语义（定「行」）**：服务器控制台 `rewind.PingProbe 1`，等 8 个以上样本（约 4 秒）拿到 `[REWIND-PROBE] RTT(median)`；在 **P1 窗口**读 `ExactPing`。**探针必须走独立自定义 RPC**（服务器发 `ClientPingProbe(T0)` → 客户端**当 tick** 回 `ServerPongProbe(T0)` → 服务器记 `T1`、`RTT = T1 − T0`）；**严禁复用 `GetPingInMilliseconds()` / `PlayerState::AvgLag`**——与 `ExactPing` 同源，对照会退化成恒等式，「测了等于没测」。客户端「收到就回」仍跨 ≥1 帧（16~33ms），自测 RTT **系统性偏大**，所以判据只比**量级**（≈RTT 还是 ≈RTT/2），别当精确延迟值（§12）。判据：

  | 观测 | 结论 | 系数候选（左 = `T_c` 基准 / 右 = `S_recv` 基准） |
  |---|---|---|
  | 探针 ≈ `ExactPing`（差 < 30%） | `ExactPing` 就是 RTT | `0.0005` / `0.001` |
  | 探针 ≈ 2 × `ExactPing`（`ExactPing` 约为探针一半） | `ExactPing` 是 RTT/2（单程） | `0.001` / `0.002` |
  | 差 3 倍以上、或读数乱跳 | **别继续** | 先查 `net.PingExcludeFrameTime`、是否在 P1 窗口读、稳态前提 |
  | 落在 30%~200% 的灰色带 | **判不了，别硬判** | 探针系统性偏大 16~33ms（跨 ≥1 帧），小 `net.PktLag` 下这个误差占比过高 → 把 `net.PktLag` 加大到 200ms 以上重测 |

  **判完立刻 `rewind.PingProbe 0`**：探针每 0.5 秒发一对 RPC，留着会干扰后面的命中率统计。
  **③ 阶段二：命中率定基准点（定「列」）**：只在阶段一剩下的**两个候选**里各跑 20 次（同一局内切 CVar，不必重启）。**标定前置配置（对齐工程默认值，v6.2）**：`rewind.DemoRttMs -1`（默认 100 是 demo 覆盖，不设它 `LatencyScale` 根本不参与计算）、`combat.AttackRange 700`（默认 300，覆盖 632cm 最远距离）、`rewind.PingProbe 0`（阶段一判完就关）、`rewind.DemoFakeAttack 0`、P1 窗口 `net PktLag` 设完**读实测 `ExactPing`**（不预设换算）；站位由 `rewind.DemoAttackerOffsetX`（默认 -200）在登录时自动完成，不用手走；开火间隔别取靶子往返周期（4 秒）的整数分之一，否则 20 发会落在同一相位。两组回退量之差 = `v × ExactPing × 0.0005`；`ExactPing = 500ms`、`v = 600cm/s` → **150cm**，是 74cm 容差的 2 倍；**若实测 `ExactPing < 250ms`，这个实验不成立**，先把 `net.PktLag` 加上去重来。判据：

  | 结果 | 结论 |
  |---|---|
  | `S_recv` 组（整段 RTT）> 90%、`T_c` 组 < 30% | 口径 = **`RTT + I`**，系数取该组值（**§3.4② 推导成立，预期结果**） |
  | `T_c` 组（半程）> 90%、`S_recv` 组 < 30% | 口径 = **`RTT/2 + I`**，**§3.4② 推导被推翻**，回头重审 |
  | 两组都 > 70% | 判别力不足 → 加大 `net.PktLag` 或靶速，重跑 |
  | 两组**完全相同** | 先查是否还在走固定 demo 延迟覆盖（`Scale` 根本没参与计算），不是数据问题 |
  | 两组都 < 50% | 另有系统性误差 → 按标定前置逐条查（站位 / 射程 / 平滑模式 / 帧时间扣减） |

  **④ 备选路线（本次不走，见 §12）**：服务器用自身时钟测到往返后**直接把 `RTT` 填进公式**，让 `ExactPing` 与 `LatencyScaleUncalibrated` 一起退场。两条路二选一，别混用。
  **⑤ 定量自检（完成标志，别只做定性对照）**：HUD **并排**显示 `LatencySeconds`、生效 `InterpWindow`、**实测回拨位移** `ServerNow − rewind_time`，以及**差值** `(ServerNow − rewind_time) − (LatencySeconds + InterpWindow)`。未 clamp 时差值应在 **±10ms** 内；超出说明 ping 语义或 `I` 取错（二次减半 / 取错 P0 的 ping=0 / 哨兵漏检）。**⚠️ 该判据只在 `net.PktLagVariance=0`、`net.PktLoss=0` 的稳态下有效**：开抖动 / 丢包时 `ExactPing` 平滑值会漂移，差值超 ±10ms 属**预期漂移**、不算公式错。当前「开=命中、关=空砍」只是**定性**对照，证明不了「回拨量算对了」——这条定量自检才是公式正确的证据。
  **「平均延迟」只由 ② 的探针定义**，别拿两套 `net.PktLag` 口径去对，否则永远对不上。**别跳过标定**——除了二次减半会伪装成"公式没生效"，还有另外三种同症状故障：`LatencyScaleUncalibrated` 哨兵漏检（`LatencySeconds` 为负、被 clamp 上界夹住）、取错 P0 的 ping（=0）、以及延迟补偿本身就没生效；**四种**都表现成「回拨量远小于应有的 `RTT + I`——要么只剩 `InterpWindow`，要么被 `clamp` 成 0；瞄着打不中」，先按本节逐项排除再怀疑公式。标定后再写 `ServerAttack` → `clamp` 后的 `rewind_time` → 两帧插值 → **服务器主动 shape query** → 命中。**固定 P1（远程客户端）攻击、P0（主机）当靶子**：`net.PktLag` 在 **P1 窗口控制台**设，`LatencySeconds` 取 **P1 的 `ExactPing` × `LatencyScaleUncalibrated`**；攻击指令按 §3.8 的 ack 语义实现。⚠️ 别在 P0 窗口开火演示——P0 是本地玩家、`ExactPing=0`，且 `HasAuthority()` 分支把 `LerpMilliseconds` 也置 0，`rewind_time` 直接等于 `ServerNow`（回退量 0）。
- **Phase 4 — 被命中场景 + 对照实验**：**同样 P1 打 P0**，只是观察视角换到 P0 窗口（看"已离开却判中"）；P1 手动开火（AI 敌人标可选，别为了演示 rewind 顺带做寻路 + 攻击节奏）；权威不动，非和解；**做开/关 rewind 对照**（开=命中，关=空砍）以证明效果——**对照已实测通过（2026-12-05）：开 76.2% / 关 13.6%，见 §6 场景 C 与配套方案 §5.5**；区分 3.6 两类 desync。**传输层验收已闭合（2026-12-05）：`net.PktLoss=20` 下 51/51 送达、重发 122 次全被去重拦下、无重复结算（见配套方案 §6.6 / `CHANGES.md` 二十九）**；`PendingSeqs` 重发已实现。**被命中视角已用数据收口（2026-12-06）：开组 39 发命中里 33 发（84.6%）超出 74cm 容差、最大离开 378.9cm 仍 `hit=1`（见 `CHANGES.md` 三十），即「已离开却判中」的量化证据**。**aim 夹角校验已落地并实机验证（2026-12-06）：`ServerAttack_Implementation()` 用眼位朝向做基准、`Dot→Acos` 求夹角、超 `MaxAimDeviationDeg(90°)` 丢弃但照常 ack；编译通过 + 「不误杀」验证 PASS（P1 实打 13 发全部 `local=0`、0 条超限警告、13 次进入判定，末发实测偏差 4.2°/余量 85.8°）**。至此 Phase 4 代码项全部落地且已验证，剩余 Phase 5（HUD / README / 讲稿）。
- **Phase 5 — HUD + 讲稿 + README**：调试面板、双场景一键演示、README 对照表与回拨公式与**已知简化清单**、面试讲稿自测。**HUD 已落地并实测（2026-12-06）：`ANetSyncDebugHUD`（纯 C++ `AHUD`，不走 UMG）+ 两颗调试球，P1 实打 4 发上面板数字与日志逐项吻合；期间修掉「球被靶子自己的胶囊挡住」（改 `SDPG_Foreground`）与「`SetLastAttackSummary` 落在 private」两个问题，见 `CHANGES.md` 三十四**。剩余：README、面试讲稿、双场景一键演示。

> 每阶段跑通再进下一阶段。卡住叫我讲，写完了叫我审。**无移植阶段**——本项目到此为止，warrior 不动。

---

## 6. 演示场景与验证

- **场景 A（P1 攻击命中）**：P1 窗口控制台按 §3.8 设 `net.PktLag` 造延迟（**只造延迟，不预设它等于多少 RTT**；换算口径见 §3.4 / §5 标定）；P1 攻击 P0 → 服务器算 `rewind_time` → 取该时刻历史变换 → 主动 shape query 命中。**MVP 用近战 active 窗口 overlap**（hitscan 射线仅可选对照），HUD 显示回拨位移。
- **场景 B（P0 被命中）★**：仍是 **P1 打 P0**，观察视角换到 P0 窗口；服务器用 P0 在 `rewind_time` 的历史位置判中，P0 的**权威位置始终不动**；体感"已离开却判中"。HUD 标"延迟补偿命中（rewind）"，**不标和解拉回**；若有视觉偏移单独标"视觉偏移（与延迟补偿无关）"。
- **场景 C（对照实验）**：同一套 **P1 打 P0** 操作，**rewind 关**时打空、**rewind 开**时命中。这是最有说服力的一帧，面试讲"为什么需要它"直接用这个。**实测（2026-12-05，见配套方案 §5.5 / `CHANGES.md` 二十五）**：开 `0.001` 21 发命中 16 = 76.2%（`back`≈623ms = ping 522 + 插值 100，位移≈375cm），关 `1e-7` 22 发命中 3 = 13.6%（`back`≈100ms，位移≈60cm）；差 62pp，位移 = 600cm/s × 回拨窗逐发吻合。⚠️ 这是定性对照（机制有效），**§5⑤ 的 ±10ms 定量自检已用本轮日志补做并通过**（回拨量算对了）：43 发 |差值| 最大 0.050ms，见配套方案 §5.5；但只在稳态成立，开抖动/丢包时差值漂移属预期，面试别把两种证据混为一谈。
- **双 desync 演示**：分别触发 3.6 两类，HUD 标注类型。
- **弱网验证**：`net.PktLag` 开/关、`net.PktLoss`、`net.PktOrder` 在 **P1 控制台**分别对比（设定值见 §3.8）；验收用 **§3.8 的弱网验收条件**。

---

## 7. 面试讲稿要点

1. "四件套解决四个矛盾：延迟、服务器权威、手感、公平。"
2. "预测 + 和解 + 插值是 CMC 做的；它不含命中延迟补偿，那一件我按 Valve 自己写。"
3. "CMC 怎么预测：本地即时模拟 + `SavedMoves` 缓存 + `ServerMove` 冗余上报 + `ClientAdjustPosition` 纠正 + `Replay` 重放 + `Mesh` 平滑。"
4. "**回拨时刻服务器算**：`clamp(ServerNow − LatencySeconds − InterpWindow, ServerNow − MaxRewind, ServerNow − MinRewind)`，其中 `LatencySeconds = ExactPing × 系数`，**目标是整段 `RTT`、不是 `RTT/2`**——服务器手里是「收到命令的时刻」，比玩家按下晚了一个上行延迟，所以上行那段也得补；`RTT/2` 只在能拿到命令生成时刻时才成立（Source 系靠 `CUserCmd` 的 tick 映射，本项目没有客户端时间戳）。`ExactPing` 取攻击方 P1 的 ping，不是靶子；系数已定稿 `0.001`（毫秒换秒 + 基准 `S_recv`，依据见下条），不是猜的。客户端**可以**上报插值窗口 `lerp_msec`，按常量表分级钳制——上界必须大于 demo 实际插值窗口，否则默认就把诚实玩家钳掉一截、瞄着打不中；只有超上界才记可疑告警，阈值到上界之间只记 verbose，不刷屏。且**绝不能**报绝对时间戳或命中结果，否则能对着已进掩体的人打回溯命中；**aim 必须上报**并按 §3.4③ 做有界校验（服务器用自己的朝向 trace 会在快速转身时打偏），**origin 不随指令上报、由服务器眼位构造**（v5.9）。服务器算的是整个时刻，两者不矛盾。"
5. "**判定结构**：服务器主动在历史位置做一次形状查询，优先用历史 `FTransform` + 碰撞体尺寸直接构造 query、不动实体；不是被动监听碰撞盒 overlap 事件——后者是本地的、没有权威，也没法回拨。Valve 原版是临时移动 hitbox + 同帧 restore，合法但要小心 `UpdateOverlaps` 重复命中和 CMC 状态污染。"
6. "**快照查询按 `rewind_time` 在相邻两帧之间插值**，不对齐到帧——对齐会引入最多一帧的误差（50 帧/秒下约 12 单位）。记录按服务器帧（实测约 50 帧/秒），查询用连续时间，这两件事不冲突；时间戳统一服务器侧 `double`，而且是 `URewindSubsystem` 里每帧累加 `DeltaSeconds` 自建的轴（`TickIndex` 只做对齐校验，不参与累加）——引擎的 `GetTimeSeconds()` 在 UE 5.6 里本来就是 double，不用它不是为了精度，是为了全链路只有一条轴、由谁累加一眼可见。"
7. "延迟补偿：服务器存历史，攻击方发起攻击时用 `rewind_time` 的历史变换做判定（优先不动实体，没有 restore 动作）；权威坐标全程未变，不触发移动和解。"
8. "被命中悖论：你已离开判定盒却仍判中，因为判的是 `rewind_time` 的你——同一套 rewind，不是被命中专属算法，也不是和解拉回。"
9. "两种 desync 分清：预测误差（本地扫到、权威没中，靠权威纠正动作）vs 延迟补偿（回拨历史位置判中，你已不在盒里）。"
10. "**攻击指令不能照搬 Gambetta 的固定 N 条冗余**：那套针对连续移动输入流，攻击是离散事件、不可自愈。我按 CMC 的 `SavedMoves` 语义保留所有未 ack 指令按 `Seq` 重发（设上限与超时，服务器回 `LastAckedSeq`），或者用可靠 RPC + `Seq` 去重。**可靠通道对低频离散事件不是错**，错的是不做去重 / 不丢陈旧指令，代价只是 head-of-line blocking。"
11. "**近战窗口是复刻 + 题材适配**：Valve 原文只讲 hitscan，我换的是命中几何，回拨—判定—还原的范式没变。"
12. "**若问能否集成到真实工程**：`URewindSubsystem` 只依赖 `AActor`/`FTransform`/碰撞体尺寸/时间戳，自包含；集成前提是工程本身服务器权威，命中判定要从本地 overlap 事件改成服务器主动 query，攻击入口接在服务器权威逻辑上。讲清边界即可，不必真做一遍。"
13. "**已知简化**：目标复制频率（`NetUpdateFrequency` 降频）会让攻击方看到的位置更旧、公式系统性少回拨；demo 里目标的 `NetUpdateFrequency` 是默认的 100、自适应降频的开关 `net.UseAdaptiveNetUpdateFrequency` 引擎默认就是 0，项目没显式设，实测确认过；这一层不建模，README 会记一笔。"
14. "**演示为什么必须 P1 打 P0**：Listen Server 下 P0 是主机本地玩家、`ExactPing=0`，只有 P1 走真实网络连接。在 P0 窗口开火会得到 `LatencySeconds=0`，且 `StartAttack` 里 `Owner->HasAuthority()` 分支直接 `ServerResolveAttack(Seq, 0.f, Aim)` 传 `LerpMilliseconds = 0`，于是 `rewind_time` **就等于 `ServerNow`、回退量 = 0**——看起来像「延迟补偿没生效」；**也不是「公式少算一半」**，整段 RTT 口径下没有半程可少。反过来，**若 P0 开火却算出 ≈0.1s，说明有人在 `ComputeRewindTime` 里给 `LerpSeconds` 塞了默认值**（§3.7 V3）；所以固定 P1 开火、P0 当靶子，`net.PktLag` 在 P1 控制台设，`ExactPing` 取 P1 的。"
15. "**ping 语义我有依据，没把结论当前提**：`ExactPing` 单位是毫秒，它代表整段 RTT 还是单程，UE 5.6 源码能定——`NetConnection.cpp` 里喂给 `UpdatePing` 的就是 `RTT = CurrentTime − OutLagTime`（发包到收 ack 的完整往返），旁边 `NetPing` 记的是 `EPingType::RoundTrip`。官方 API 文档只写「毫秒」不写这个语义，所以我查的是源码。Phase 3 我还用独立往返探针（Server→Client→Server 自定义 RPC，不复用 UE ping 链路）实测复核过：探针中位数 234.5ms、`ExactPing` 234.0ms，差 0.5ms，与源码结论一致——探针是复核，不是定案必需。测量前关掉抖动与丢包、关 `net.PingExcludeFrameTime`、等 ≥2 秒让 4 桶平滑值稳下来、连采 3 次一致。`net.PktLag` 设定值与 ping 读数之间没有可靠固定换算，所以不预设它。**系数定 `0.001` 的依据是架构，不是命中率扫描**：`ExactPing` 是毫秒、公式要秒，1ms=0.001s 是单位换算；基准只能落服务器**收到命令的时刻** `S_recv`——玩家按键时刻 `T_c` 拿不到（禁客户端上报时间戳，防对着已进掩体的人回溯命中），所以上行那段也得补，退整段 `RTT` 而非 `RTT/2`（`RTT/2` 只在 Source 系靠 `CUserCmd` tick 映射拿到 `T_c` 时才成立）。阶段二我按两候选 `0.0005`/`0.001` 各扫了命中率，三轮因真人瞄准散布（靶子 600cm/s、100ms 误差 60cm，水平容差只有 37cm）判别力不足，方向支持但没到强判据——所以结论靠架构推导定、命中率只作未证伪的旁证，这点我如实讲。`ComputeRewindTime` 对系数 <=0 保留早退 + Error（不只靠 `checkf`，Shipping 会移除断言），防控制台设回负值。"

---

## 8. Rollback（GGPO）对比节（文档一页，不实现）

- **GGPO / 回滚网络码**：1v1 格斗（街霸6、GGPO 系）用。双方各自预测、收到对方输入后回滚重算，无中央服务器权威；适合少实体、强实时对战。
- **服务器权威四件套（CMC + rewind）**：动作 RPG / 射击用。N 实体 + buff/硬直状态机需单一权威源。
- **选型**：实现服务器权威四件套（CMC 管移动 + 自写 rewind）；rollback 仅作文档一页对比。

---

## 9. 风险与坑

- **CMC 休眠陷阱**：单机 PIE 下 CMC 预测不激活；必须 Phase 0 先确认联网模式下 CMC 预测/和解/插值在跑，再写 rewind。
- **回拨公式**：用整段 `RTT`（`LatencySeconds` = `ExactPing × LatencyScaleUncalibrated`）而不是 `RTT/2`，再 `clamp` 到 `[ServerNow − MaxRewind, ServerNow − MinRewind]`。**因为基准是 `S_recv`（收到命令时刻）不是 `T_c`（生成时刻）**：`RTT/2` 会少退 `D_up`，高延迟玩家系统性打不中（v6.1 口径变更，详见 §3.4②）。**`ExactPing` 取攻击方 P1 的 ping，别取 P0（=0）**；**换算系数已定稿 `0.001`**（阶段一探针 + §3.4② 架构推导，见 §3.3.1 / §5），别再改。缓冲外用最旧快照并记 warning（配置异常、非作弊），不要外推。
- **ping 语义别猜**：`ExactPing` 单位毫秒没问题；它代表整段 RTT 由 UE 5.6 源码确定（`NetConnection.cpp` 的 `RTT = CurrentTime − OutLagTime` → `UpdatePing`），官方 API 文档只给单位不给定向语义，探针实测只作复核；**`net.PktLag` 设定值与 ping 读数之间没有可靠固定换算**（UE 版本 / PIE 多窗口 cvar 作用域、变量设在哪一端都会改变关系），文档不预设任何 `PktLag → RTT` 系数，`net.PktLag` 只造延迟。别写"UE 的 ping 是往返测出来的"就默认它是 RTT——**测量机制 ≠ 存储语义**。Phase 3 已按 §5 **两阶段标定**（阶段一探针已判 ping=RTT；阶段二命中率判别力不足未证伪），`LatencyScaleUncalibrated` 据架构推导定稿 `0.001`，别再猜别的系数。
- **系数非法值（<=0）漏检症状要讲准**：`LatencyScaleUncalibrated` 已定稿 `0.001`，但 `ComputeRewindTime` 保留防御分支——系数 <=0（含被控制台设回旧哨兵 -1）时**早退 + 打 Error**（不是只 `checkf`——断言在 Shipping 会被移除，见 §3.3.1）；**漏检时 `LatencySeconds` 为负、`rewind_time` 被 `clamp` 上界夹到 `ServerNow`，回退量 = 0**（**若填 `0.0` 绕过检查，则 `LatencySeconds` 恒为 0、回退量只剩 `InterpWindow`——数值不同，但同样远小于应有值**），与"延迟补偿没生效""取错 P0 的 ping（=0）"共**四种故障同症状**（回拨量异常偏小），先逐项排除再怀疑公式。
- **校验阈值别卡死正常攻击（否则误诊成 RPC / 组件没复制）**：origin 若让客户端报摄像机位置（TPS 弹簧臂默认 400cm），小的偏移上限会把每次攻击都判非法；aim 夹角上限若设 10°，快速转身（300~400°/s）一个 RTT（100ms）就转 30~40°，同样全丢。**两种都表现成「攻击全被服务器丢弃」**，极易误诊成 Server RPC 没通或 `SetIsReplicated(true)` 漏设（§4）。正确做法：origin 由服务器眼位构造（不设偏移上限），aim 上限放宽到 `MaxAimDeviationDeg`（§3.3.1，防瞬移甩狙而非正常转身）。调试时先看服务器有没有收到 `ServerAttack`、再看到达的指令是不是被校验丢弃。
- **输入不信赖 + 告警分级**：客户端只能报 `lerp_msec`；常量见 §3.3.1 真源表。不超 `WarnInterpWindow` 不告警、到 `MaxInterpWindow` 之间只记 verbose、**超 `MaxInterpWindow` 才钳到上限并记可疑告警**（日志计数 + HUD 节流提示），别让正常网络刷屏；**aim 必须上报且按 §3.4③ 严格有界校验，origin 由服务器眼位构造、不采信客户端上报**（v5.9）；绝对时间戳 / 命中结果一律不采信。
- **时钟域要落地且只用一条轴**：`GetTimeSeconds()` / `GetServerWorldTimeSeconds()` 在 UE 5.6 里都返回 double（v6.1 及以前写成 float 是错的），精度不是换轴的理由，换轴是为了全链路只有一条轴——主推 `URewindSubsystem` 每 tick `ServerTimeSeconds += (double)DeltaSeconds;`，**并 `++TickIndex` 仅用于对齐/校验、不参与时间累加**（别写成 `+= DeltaSeconds + TickIndex`）；`FPlatformTime::Seconds()` 是真实时间，暂停 / 子弹时间 / 时间膨胀下**会与游戏轴脱钩**，仅在确认无伸缩时才用。**全链路二选一，绝不混用**；快照与 `ServerNow` 同走一条，单位秒；毫秒量先转秒。
- **别动实体**：优先用历史 Transform 构造 query。`SetActorLocation` 会触发 `UpdateOverlaps` 重复命中、物理推挤，并污染 CMC 的 floor / based-movement；若必须 teleport，同帧 restore。
- **判定结构别写错**：不要退化成本地 `OnComponentBeginOverlap` 事件驱动；必须服务器主动 query，且只在服务器执行（`HasAuthority()` 守卫）。
- **插值不对齐帧**：记录按服务器帧（实测约 50 帧/秒）；查询在相邻两帧插值。两者不矛盾，别混成"全程定步长"或"全程对齐"。
- **攻击指令必须 ack**：固定 N 条冗余在连丢下永久丢失；用未 ack 全保留重发，或可靠 RPC + Seq 去重。
- **演示角色别搞反**：Listen Server 下 P0 本地玩家 `RTT=0`，只有 P1 有延迟。**固定 P1 攻击 / P0 当靶子**，`net.PktLag` 在 P1 控制台设；在 P0 开火会看到「延迟补偿没生效」的假象——`LatencySeconds = 0` 且 `LerpMilliseconds` 也传 0（`HasAuthority()` 分支），回退量 **= 0**，别误判成公式少算一半（§12）。
- **复制频率别降**：目标 Pawn 固定高 `NetUpdateFrequency`、关 `net.UseAdaptiveNetUpdateFrequency`；否则攻击方看到的位置更旧，公式系统性少回拨（§12）。（实测：两项都是引擎/模板默认值 100 与 0，项目未显式设置即已满足，v6.2 第 63 条。）
- **HUD 数据源**：调试量在服务器，Listen Server 本地可直读；**DS 不渲染**，必须 Client RPC / 复制下发（§2/§12）。
- **复制别再当待办（v6.0 修正）**：本工程 `APawn` 构造函数已 `bReplicates = true` + `SetReplicatingMovement(true)`（`Pawn.cpp:84`），`BP_ThirdPersonCharacter` 实测两项均为 True，联机复制已通。真正无效的是照旧文档**新建 `ANetSyncCharacter` 去写 `bReplicates`**——没有任何蓝图继承它，写了等于没写（且易与现有 `ANetSyncLabCharacter` 混淆）。只有**新建的非 Pawn Actor 靶子 / 敌人**才需要自己显式 `bReplicates = true`（`AActor` 默认 false，`Actor.cpp:284`）。改现有 C++ 基类的默认值会影响继承它的蓝图，除非蓝图显式 override，别再说"改基类不影响蓝图"。
- **Subsystem 两个会炸的坑**：① `UTickableWorldSubsystem::GetStatId()` 是 `PURE_VIRTUAL`（`WorldSubsystem.h:68`），子类不实现就编译/链接失败；② override `ShouldCreateSubsystem(UObject* Outer) const` 必须先 `Super::ShouldCreateSubsystem(Outer)`（它做 world type 校验），只判 `NetMode != NM_Client` 会让编辑器预览世界也建实例跑快照。另：签名是 `(UObject* Outer) const`，不是 `(UWorld* World)`（§2）。

---

## 10. 确认点（结论清单）

1. 实现落点：`D:\UE\NetSync-Lab\NetSyncLab`（现成 UE 5.6 ThirdPerson C++ 模板工程，Variant 完整保留但不参与；`PLAN.md` 在工程根上一级）。**warrior 不参与、不改造、不移植。**
2. 论文范围：Gambetta 四件套（Part II/III/IV）+ Valve 延迟补偿。
3. 分工：CMC 管预测/和解/插值（读源码学，不重写）；rewind 自己按 Valve 写。
4. 命中判定：服务器主动 shape query，优先用历史 Transform 构造、不动实体；**MVP 定为近战 active 窗口 overlap（§3.7 选项 b）**，hitscan 射线仅可选对照演示。
5. 回拨公式：`clamp(ServerNow − LatencySeconds − InterpWindow, ServerNow − MaxRewind, ServerNow − MinRewind)`，其中 `LatencySeconds = ExactPing(ms) × LatencyScaleUncalibrated`（目标 = 真实 RTT 秒；**基准是 `S_recv`，故用整段 RTT，不是 RTT/2**）；快照两帧插值、不对齐 tick；**系数已定稿 `0.001`**（阶段一探针定 ping=RTT + §3.4② 架构推导；阶段二命中率判别力不足未证伪，用户 2026-12-05 拍板，见 §5 实测收口），定值在 §3.3.1 常量表，`ComputeRewindTime` 对系数 <=0 保留 Error 早退作防御。
6. 传输层：移动走 CMC；攻击指令用未 ack 全保留重发（方案 A）或可靠 RPC + Seq 去重（方案 B），**不用固定 N 条冗余**；服务器端去重：实现用在途 `Seq` 窗口位图（`ProcessedSeqs` + 窗口基线，窗口 96）丢弃重复 / 过期 `Seq`、乱序新 `Seq` 照常处理（§3.8 方案 A 的窗口法，见 v6.2 第 67 条），验收验幂等（只结算一次），ack 走可靠小包回传。
7. 常量：一律见 **§3.3.1 真源表**，本文件他处不复制数值；阈值顺序由表内 `static_assert` 保证，改动时编译期即报错。
8. 时钟域与输入边界：`URewindSubsystem` 自建 double 轴（主推 tick 累加 `DeltaSeconds`，`++TickIndex` 只做对齐校验、不参与累加，与游戏世界轴一致），不直接用引擎时间轴（`GetTimeSeconds()` 在 UE 5.6 里也是 double，不用是为了只留一条轴）；全链路只用一条轴；客户端只报 `lerp_msec` 相对偏移与 aim，origin 由服务器眼位构造。
9. 演示模式：PIE `Play As Listen Server` + 2 玩家；**固定 P1 攻击 / P0 当靶子**，`net.PktLag` 按 §3.8 在 P1 控制台设（**只造延迟、不推断 RTT**）；DS 需下发调试量。弱网验收用 **§3.8 的条件**。
10. **文档真源**：所有常量 / 公式 / 阈值 / 换算系数以本文件 **§3.3.1 常量表**为准，本节只记结论、不复制数值；桌面 docx 只讲路线与直觉、不复制数值，改数值只动 §3.3.1。
11. 从 Phase 0 起步，每阶段跑通再进下一阶段。

---

## 11. 论文原文与阅读指引

> 原文不在本仓库内，以下为权威链接。不必通篇精读；按「能讲清本意 + 能写对实现」读即可。

### Gabriel Gambetta — Fast-Paced Multiplayer

系列入口：https://www.gabrielgambetta.com/

| 篇 | 内容 | 链接 | 怎么读 |
|---|---|---|---|
| Part I | 客户端–服务器架构 | https://www.gabrielgambetta.com/client-server-game-architecture.html | 有联机基础可跳过或快扫 |
| Part II | 客户端预测 + 服务器和解 | https://www.gabrielgambetta.com/client-side-prediction-server-reconciliation.html | **必读，整篇**（对应 CMC 三件套） |
| Part III | 实体插值 | https://www.gabrielgambetta.com/entity-interpolation.html | 通读一遍即可 |
| Part IV | 延迟补偿 | https://www.gabrielgambetta.com/lag-compensation.html | **必读，整篇**（rewind 蓝本） |
| Live Demo | 可调延迟的在线演示 | https://www.gabrielgambetta.com/client-side-prediction-live-demo.html | 强烈建议动手拨一拨 |

### Valve — Latency Compensating Methods

- 标题：*Latency Compensating Methods in Client/Server In-game Protocol Design and Optimization*（Yahn W. Bernier, GDC 2001）
- PDF：https://web.cs.wpi.edu/~claypool/courses/4513-B03/papers/games/bernier.pdf
- 配套实现说明（选读）：https://developer.valvesoftware.com/wiki/Source_Multiplayer_Networking

**Valve 怎么读**：精读「插值如何制造额外延迟 → **Lag Compensation 一节**的算法步骤 → Game Design Implications（被命中悖论）」；前面架构铺垫可快扫。回拨公式对照本方案 §3.4。别按"第 2~3 节"找，章节号容易记错。

### 建议阅读顺序（约半天）

Part II → 纸上推一遍 Seq/重放 → Part III → Part IV → Valve 回拨步骤与被打方体感 → 对照本文件 §3 / §7，合上文章能否不看稿复述。

---

## 12. 进阶备注（了解即可，demo 不实现）

> 这些是真实工程里的额外误差来源与实现细节，**不进主线 Phase**。面试被追问时知道"我考虑过但 demo 没做"即可，别让它们把学习方案撑爆。

- **上下行不对称**：**全程口径（整段 `RTT`）不依赖这个假设**——`RTT = D_up + D_down` 是实测总和，两段怎么分配都不影响。只有「基准前移 + 减 `RTT/2`」那种写法才假设上下行相等（Source 系即是）。生产里若要更准，用单向测量或服务器侧时间戳校准。
- **自测 RTT 含 ≤1 帧应用开销**：Phase 3 阶段一的独立 ping 探针里，客户端「收到 Probe 当 tick 回 Pong」实际仍跨 ≥1 帧（16~33ms），`T1−T0` 系统性偏大。因此它只用来判 `ExactPing` 是 RTT 还是 RTT/2 的**量级**（判据留足余量），不做精确延迟值；此开销 demo 不建模。
- **TPS 眼位 / 摄像机朝向不同源的视差**：`origin` 用服务器眼位（角色头部附近）、`aim` 用客户端摄像机朝向，两者不在同一点——近距目标会有「准星对的和射线走的不是一条线」的视差（摄像机在弹簧臂末端、距角色约 400cm）。本 demo 靶子放远（视差随距离迅速减小）绕开这一层，README 记一笔；真实 TPS 工程要从摄像机做一次准星射线再重定向到枪口 / 眼位（或直接用摄像机位置 trace），别照搬本简化。
- **`ExactPing` 是平滑值**：UE 的 ping 按 4 桶 / 约 1 秒重算，延迟突变时读数会滞后；demo 只做固定延迟演示，不建模这个滞后。**Phase 3 的稳态前提（关抖动 / 丢包、等 ≥2 秒、连采 3 次一致）见 §5**。它代表 RTT 还是单程已在 Phase 3 阶段一探针判明为 RTT（§3.4 / §5），这是另一回事。
- **Listen Server 的 P0/P1 不对称（会让演示直接卡住）**：`Play As Listen Server` + 2 玩家时，P0 是主机本地玩家、`ExactPing=0`，**只有 P1 走真实网络连接**。所有延迟相关的量（`net.PktLag`、`ExactPing`、往返 `RTT`）只对 P1 有意义；**攻击方固定 P1、靶子固定 P0**，Phase 3/4 统一。若在 P0 窗口开火，`LatencySeconds = 0` 且 `LerpMilliseconds` 也传 0，`rewind_time` 直接等于 `ServerNow`（**回退量 = 0**）——**症状就是「延迟补偿没生效」本身**（不是「少算一半」），排查时别往公式错的方向想。若换成 DS + 2 客户端，两端都有延迟、攻击者可任选（HUD 需下发，见下条），但 demo 不这么做。
- **目标 `NetUpdateFrequency`**：远端实体复制频率（含 `net.UseAdaptiveNetUpdateFrequency` 自适应降频）决定攻击方看到的插值源有多旧，会给 `rewind_time` 带来系统性「少回拨」偏差。本 demo **保持目标 Pawn 高 `NetUpdateFrequency`、自适应降频保持关闭**（实测两项均为引擎/模板默认值 100 / 0，项目未显式设置），同时用服务器帧快照绕开这一层；该偏差已知但不建模，**README 记一笔**。
- **HUD 跨端下发**：`SnapshotBuffer` 与 `rewind_time` / RTT / 回拨位移都在服务器。PIE 用 **Listen Server** 时本地玩家端可直接读、画 HUD / `DrawDebug*`；若改用 **Dedicated Server，服务器不渲染，这些调试量必须经 Client RPC 或复制变量下发到客户端再画**（"只在服务器窗口显示"在 DS 下不成立）。demo 走前者。
- **CMC `SavedMoves` 上限**：UE 版本相关（常见 96/192），本 demo 的未 ack 指令上限自定（如 96）即可，不追求与引擎数值一致。
- **碰撞体尺寸变化**：蹲伏/变形时半径与半高会变，快照需记录当帧尺寸并参与两帧插值；本 demo 若固定站立胶囊可简化，但要在 README 写明这个简化。
- **可选演进：让 `LatencyScaleUncalibrated` 退场**（本次未采纳）：既然 Phase 3 阶段一已经拿到服务器单时钟测的往返 `RTT`，可以直接把 **`RTT`（不是 `RTT/2`）** 填进公式、`ExactPing` 与系数都不进代码，语义零歧义、也省掉哨兵。本次不走，是因为主线两阶段标定正是为 `ExactPing` 设计的、保留 UE 内置 ping 更贴生产做法。**若将来切换，必须一次性清理全文与桌面 docx 里所有「反解系数 / 换算系数标定」措辞**，别只改常量表。
