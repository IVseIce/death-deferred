# Death Deferred 项目设计与实施基线

> 文档状态：Draft v0.1  
> 最后更新：2026-07-17  
> 项目目录：`DeathDeferred`  
> 目标平台：Skyrim Special Edition 1.5.97、Skyrim Anniversary Edition 1.6.x（首批验证 1.6.640 与 1.6.1170）  
> 实现语言：现代 C++（C++23）  
> 主要技术栈：SKSE64、CommonLibSSE-NG、Address Library  

本文档是 Death Deferred 后续开发的设计基线（single source of truth）。功能、架构、配置、测试与发布工作均应依照本文档推进。任何会改变玩家可见行为、存档策略、依赖或兼容范围的改动，都应先更新本文档并记录决策。

---

## 1. 项目摘要

Death Deferred 是一个轻量、事件驱动、以原生 SKSE DLL 为核心的玩家死亡延缓模组。

当玩家处于战斗中并将受到致命生命伤害时，模组检查触发条件、次数限制和配置的资源费用。条件全部满足时，本次死亡被拦截，玩家暂时免疫生命伤害，支付资源，播放一个原版 Skyrim 视觉效果，将生命恢复至配置比例，并获得一组随机的临时属性惩罚。属性惩罚在玩家脱离战斗一段时间后解除。达到一个重置周期内的触发上限、仍在冷却、资源不足或不满足其他条件时，模组不干预，游戏按原逻辑处理死亡。

默认设计不使用 Papyrus、不创建任务、不修改任务阶段、不注入 AI Package、不进行逐帧轮询，并尽量不携带 ESP/ESL。所有高频路径必须无堆分配、无日志格式化、无库存遍历；较重操作只允许在已经判定为致命伤害之后执行。

### 1.1 默认玩家体验

- 仅在玩家处于战斗状态时生效。
- 每次成功触发消耗 1 个已填充黑色灵魂石、1 个龙魂或一笔金币；资源模式可配置。
- 成功触发后将生命设为最大生命的 30%。
- 1.5 秒内免疫生命伤害。
- 成功触发后有独立的 3 秒触发冷却；保护结束但冷却未结束时再次遭遇致命伤害，会正常死亡。
- 每次从生命、耐力、魔法中随机选择 1–3 个不同属性。
- 每个选中属性独立产生 20%–60% 的临时最大值惩罚。
- 同一场战斗内多次触发时惩罚默认叠加，但每项属性的总惩罚默认封顶为 90%，避免最大值归零或变成负数。
- 脱离战斗 30 秒后移除本次战斗积累的全部惩罚；期间重新进入战斗会取消清除倒计时。
- 一个重置窗口内最多成功触发 3 次。
- 重置窗口从第一次成功触发开始计算，24 个游戏内小时后惰性重置。

所有 min/max 配置允许设为相同值，以获得确定结果。

---

## 2. 目标、非目标与质量属性

### 2.1 功能目标

1. 在进入玩家死亡状态之前拦截可识别的致命生命伤害。
2. 严格按照“保护 → 消耗 → FX → 恢复生命 → 应用惩罚”的玩家可见顺序完成触发。
3. 支持黑色灵魂石、龙魂、金币三种费用模式。
4. 支持触发次数、重置时间、保护时间、冷却、恢复比例、随机属性数量、惩罚比例和脱战清除延迟等配置。
5. 在 1.5.97 与主流 1.6.x 运行时上使用同一套代码；目标是同一 DLL。
6. 提供 INI 配置；在不引入硬依赖的前提下，可选接入 SKSE Menu Framework 的 Mod Control Panel。
7. 支持新游戏、现有存档、读档、连续读档和配置热应用。

### 2.2 工程目标

- 原生 C++ 实现；默认不使用 Papyrus。
- 无逐帧 update loop。
- 非玩家伤害路径的额外开销接近一个指针比较和一次分支。
- 玩家非致命伤害路径不做库存扫描、表单查找、随机数生成或 UI 操作。
- 依赖版本固定，构建可复现。
- 游戏对象操作只在游戏主线程执行。
- 所有随机、配置校验、费用选择和状态转换逻辑可脱离 Skyrim 进行单元测试。
- 失败时优先回退到原版死亡行为，而不是让玩家获得免费保护或进入半完成状态。

### 2.3 非目标

- 不实现完整死亡替代系统、复活点、尸体回收、传送、装备掉落或 Souls-like 货币系统。
- 不拦截 NPC 死亡。
- 不修改任务、任务别名、任务阶段或对话条件。
- 不主动支持其他死亡替代模组同时接管同一次玩家死亡；此类模组应视为功能冲突。
- 不保证尚未发布的未来 Skyrim 运行时无需更新即可工作。
- 不保证引擎直接调用 `Kill()`、控制台命令、强制剧情死亡或所有 killmove/斩首路径都能被拦截；是否覆盖这些路径必须由兼容性测试决定。

### 2.4 对“可随时卸载且不影响存档”的精确定义

这个要求不能解释为“触发过模组后存档内容完全不变”。金币、灵魂石、龙魂和生命值的变化本身就是玩家要求的游戏结果，保存游戏时自然会进入主存档。

本项目对卸载安全的目标定义为：

- 不创建 Papyrus 实例、任务别名或持久引用。
- 默认不向主存档写入 Death Deferred 自定义表单引用。
- 运行状态只写入 SKSE co-save 的独立记录；DLL 缺失时记录被忽略，不阻止主存档加载。
- 保护与属性惩罚不得依赖卸载后仍留在玩家身上的永久 ActorValue 修改。
- 移除 DLL 和 INI 后，存档仍能正常加载，玩家不会持续处于保护或惩罚状态。

是否真正达到上述目标，必须通过“惩罚期间保存 → 退出 → 移除模组 → 加载”的专项测试证明，不能只依据 API 表面行为作出承诺。

---

## 3. 关键架构决策

### ADR-001：首选纯 SKSE DLL，暂不创建 ESL

**决定：** 第一实现基线为纯 SKSE DLL，无 ESP/ESL、无 Papyrus。

**原因：**

- 最符合热安装/卸载和避免脚本残留的要求。
- 不占用插件槽，不产生缺失表单依赖。
- 原版 FX 可通过 `Skyrim.esm` 表单在运行时查找并播放。
- 核心逻辑不需要任务、全局变量或脚本。

**限制：** 纯 DLL 无法天然提供一个数据定义的、可在“Active Effects”中显示名称与说明的真正 `Spell/MagicEffect`。因此文中“DEBUFF（spell）”在纯 DLL 基线中解释为“具有等价游戏效果的原生临时 Debuff”，不承诺出现在 Active Effects 菜单。

**回退方案：** 如果技术验证证明无法同时做到 HUD 正确显示、存档无残留和低冲突，则新增一个可选极简 ESL，只包含 3 个无脚本 Magic Effect/Spell（Health、Stamina、Magicka）。启用该方案前必须由项目所有者确认接受：活动效果可能被序列化，离线卸载期间不能再宣称绝对零表单残留。

### ADR-002：CommonLibSSE-NG 单 DLL 多运行时

**决定：** 使用 CommonLibSSE-NG 的多运行时目标，目标为同一 DLL 支持 1.5.97 与 1.6.x。

CommonLibSSE-NG 官方说明支持 SE、AE、VR 的任意组合，并能让同一 DLL 覆盖 AE 1.6.629 前后的 ABI 布局。项目只启用 SE/AE，不将 VR 纳入首发范围。

**版本策略：**

- 依赖必须固定到已测试 tag 或 commit，禁止跟踪浮动 `main`。
- 截至 2026-07-17，CommonLibSSE-NG GitHub “Latest release”仍为 v3.7.0；本地 AutoMod Toolkit 也固定到 v3.7.0。
- **实现锁定（2026-07-18）：** 项目使用 `vcpkg-configuration.json` 中固定的 Color-Glass registry baseline `9eae9f03f03e0ca96fce5031f44f4e64cd6debdc` 与 builtin baseline `908da3a305a0a8028d9602ab241b433652b3df69`；本次解析得到 `commonlibsse-ng` v3.5.3（source commit `d5ac01b5935f7b057f337cfd316d886dce3266a4`）。该可复现实现锁优先于“最新 release”字样。
- 若开发期需要主分支上的新逆向定义，应固定到具体 commit，并在依赖清单记录来源、日期与原因。
- 端用户仍需为自己的游戏运行时安装匹配的 SKSE64 与 Address Library 数据包。

### ADR-003：INI 是权威配置源，原生菜单是可选适配层

**决定：** `Data/SKSE/Plugins/DeathDeferred.ini` 是唯一持久配置源。

SKSE Menu Framework 集成只负责读取/修改同一份配置快照。核心 DLL 在该框架缺失时必须正常加载和工作。不得让 Windows 加载器因为找不到 `SKSEMenuFramework.dll` 而拒绝加载 Death Deferred。

优先实现方式：

1. 核心始终包含 INI 配置服务。
2. 菜单功能放在可选适配模块中。
3. 通过运行时探测/API 握手或单独的可选桥接 DLL 注册页面，避免硬链接依赖。
4. 菜单点击 Apply 时执行完整校验，成功后原子替换配置快照并写回 INI。

SkyUI MCM 不作为默认方案，因为它通常引入 ESP、Quest 与 Papyrus 生命周期，违背核心约束。

### ADR-004：只拦截正常生命伤害，不兜底劫持所有死亡

**决定：** 首发版本只在“玩家即将因普通生命伤害到达致死阈值”这一窄路径安装一个前置 hook，不默认 hook `PlayerCharacter::Kill`/`KillImpl` 作为全局兜底。

**原因：** 全局死亡 hook 更容易改变剧情强制死亡、控制台命令、任务脚本和其他死亡系统的语义。窄伤害 hook 更符合“不干扰特定任务脚本流程”的要求。

**已知结果：** 某些直接 `Kill()`、特殊 killmove、斩首或引擎内部死亡路径可能绕过 Death Deferred。这些情况应记录为兼容边界，而不是通过更激进的 hook 在首发版本中强行覆盖。

### ADR-005：事件驱动，无逐帧逻辑

核心只使用：

- 一条致命伤害前置 hook。
- SKSE 生命周期消息（DataLoaded、NewGame、PostLoadGame、Revert 等）。
- 玩家相关战斗状态事件。
- 到期任务/单次计时器，用于保护和脱战清除。

不使用每帧 `Update`、固定频率库存扫描或 Papyrus `OnUpdate`。

---

## 4. 行为规范

### 4.1 触发资格

一次潜在致命伤害必须同时满足：

1. 目标是当前玩家角色。
2. 插件已启用且初始化完整。
3. 伤害影响 Health，且应用后生命会达到引擎死亡阈值。
4. 玩家当前 `IsInCombat()` 为真。
5. 玩家未处于加载、主菜单、角色初始化或插件状态回滚阶段。
6. 当前不在触发重入保护中。
7. 当前不在 3 秒触发冷却中。
8. 本重置窗口的成功次数未达到上限。
9. 所选费用可用且能够在主线程上原子消费。
10. 当前状态没有被兼容规则明确排除。

任一条件失败时，调用原始伤害逻辑，不改变伤害、不消费资源、不增加次数。

### 4.2 保护与冷却

- `InvulnerabilitySeconds`：成功触发后，无条件吞掉对玩家 Health 的负向伤害，默认 1.5 秒。
- `CooldownSeconds`：禁止新的 Death Deferred 触发，默认 3 秒。
- 两者独立计时，均使用单调时钟，避免系统时间回拨。
- 默认 `CooldownSeconds >= InvulnerabilitySeconds`；若用户配置相反，允许但记录警告。
- 保护期间不屏蔽耐力/魔法消耗，不切换 God Mode，不设置 Essential，不修改伤害抗性。
- 保护只影响 Health 伤害；治疗正常生效。

保护期间脚本调用 `Kill()`仍可杀死玩家。脚本通过 DamageAV 造成的 Health 伤害是否被保护取决于它是否经过同一伤害路径。这是“短暂无敌”与“绝不影响任何脚本伤害”之间无法完全消除的语义冲突，测试和发布说明必须明确记录。

### 4.3 费用模式

支持：

- `FilledBlackSoulGem`：默认消耗一个已填充黑色灵魂石。默认排除可重复使用的 Black Star，避免把神器当作普通消耗品。
- `DragonSoul`：默认消耗 1 个龙魂。
- `Gold`：默认建议费用 1000 金币；最终默认值在平衡测试后确认。

可选扩展：

- `FallbackOrder`：允许按配置顺序寻找替代资源；默认关闭，避免玩家以为会消耗灵魂石却实际扣除金币。
- 黑色灵魂石识别不应只看显示名称。优先结合原版表单、本地 FormID 和 ExtraSoul/灵魂大小验证。
- 费用检查与消费必须在同一游戏主线程事务中完成。预检查通过但消费失败时，模组应放弃触发并允许原伤害执行。

### 4.4 生命恢复

- 默认设为触发时有效最大生命值的 30%。
- 语义是“设置到目标值”，不是“额外治疗 30%”，以保证低血量和溢出伤害场景一致。
- 目标值至少为 1.0，并受当前有效最大生命约束。
- 按用户指定流程，生命恢复发生在新一层 Debuff 应用之前；若新 Debuff 降低最大生命，最终当前生命可能被引擎钳制到新的最大值。

### 4.5 随机属性惩罚

候选集合固定为：

- Health
- Stamina
- Magicka

算法：

1. 在 `[AttributeCountMin, AttributeCountMax]` 内均匀抽取整数 N。
2. 对三个候选属性做无放回随机选择，取得 N 个不同属性。
3. 对每个属性分别在 `[PenaltyPercentMin, PenaltyPercentMax]` 内抽取惩罚百分比。
4. 以触发前、不含 Death Deferred 自身惩罚的有效最大值为基准，计算本层绝对惩罚值。
5. 默认允许不同触发层叠加，但每项属性的总惩罚不得超过 `TotalPenaltyCapPercent`，默认 90%。
6. 保存每层实际应用的绝对值，清除时按实际值精确回滚，不按清除时的最大值重新计算。

配置不变量：

- `1 <= AttributeCountMin <= AttributeCountMax <= 3`
- `0 <= PenaltyPercentMin <= PenaltyPercentMax < 100`
- `PenaltyPercentMax <= TotalPenaltyCapPercent < 100`
- min 与 max 相等时结果固定。

随机引擎应可注入 seed，生产环境每个新会话初始化一次，单元测试使用固定 seed。随机数不参与非致命伤害路径。

### 4.6 Debuff 生命周期

- 首次成功触发后状态变为 Active。
- 同一场战斗内后续成功触发增加一层惩罚。
- 玩家离开战斗时启动 `DebuffClearDelaySeconds` 倒计时，默认 30 秒。
- 倒计时期间重新进入战斗会取消该倒计时。
- 倒计时到期时必须再次在游戏主线程检查玩家仍未处于战斗中，才清除全部层。
- 禁用插件、开始新游戏或执行状态 Revert 时立即清除内存态 Debuff。
- 读档不得把上一存档的内存态错误带到新存档。

### 4.7 次数与重置窗口

- `MaxTriggersPerWindow` 默认 3。
- 只有完整成功的触发才增加计数。
- 第一次成功触发时记录 `windowStartGameDays`。
- 每次资格检查时使用游戏 Calendar 的累计天数计算经过的游戏小时。
- 当经过时间 `>= ResetWindowGameHours`（默认 24）时，将计数清零并结束旧窗口；下一次成功触发建立新窗口。
- 这是游戏内时间，受等待、睡眠和 timescale 影响；保护、冷却和脱战清除使用现实秒数。
- 计数和窗口起点通过 SKSE serialization 写入 co-save，以避免读档无条件刷新次数。

---

## 5. 触发流程与状态机

### 5.1 致命伤害流程

```text
收到玩家 Health 伤害
        |
        v
快速门禁：启用？玩家？Health？战斗中？
        | 否
        +----------------------------> 原版伤害流程
        |
        v
保护期内？ ---- 是 ----> 吞掉 Health 伤害并返回
        |
        v
是否致命？ ---- 否 ----> 原版伤害流程
        |
        v
刷新重置窗口 -> 检查冷却/次数/兼容规则/资源
        | 任一失败
        +----------------------------> 原版伤害流程
        |
        v
进入 Triggering（重入锁）并阻止本次致命伤害
        |
        v
建立保护截止时间 -> 消耗资源 -> 播放 FX
        |
        v
设置生命为目标比例 -> 生成并应用 Debuff 层
        |
        v
增加次数 -> 建立冷却 -> 发布通知/日志 -> 离开重入锁
```

内部实现可以为了原子性先完成费用预检查，但玩家可观察到的副作用顺序必须与上图一致。

### 5.2 核心状态

```text
Uninitialized
    -> Ready
Ready
    -> Triggering
Triggering
    -> ProtectedAndCoolingDown
ProtectedAndCoolingDown
    -> CoolingDown
CoolingDown
    -> Ready

任意 Ready/Protected/CoolingDown 状态可同时带有 DebuffActive 子状态。
DebuffActive --离战斗--> ClearPending --重新战斗--> DebuffActive
ClearPending --倒计时到期且仍脱战--> DebuffInactive
```

状态转换只能由主线程提交。INI/菜单线程只能构造不可变配置快照，不能直接访问 Skyrim 对象。

### 5.3 失败策略

- hook 地址、签名或 trampoline 安装失败：拒绝加载功能并写出明确日志；不得继续半初始化。
- 原版表单或 FX 查找失败：禁用该非关键 FX，核心仍可工作。
- 费用表单/ActorValue 不可用：该费用模式不可触发，允许原版死亡。
- Debuff 应用失败：回滚已应用的本层惩罚；是否完成救命触发由实现测试决定，首选仍保留已完成的救命并记录错误，避免在已吞掉致命伤害后再次调用死亡逻辑。
- 配置重载失败：保留上一份有效配置，不应用部分字段。
- serialization 记录损坏或版本未知：丢弃自定义状态并安全重置，不影响主存档加载。

---

## 6. 技术架构

### 6.1 模块划分

建议目录和职责：

```text
src/
  Plugin.cpp                  SKSE 入口、消息注册、初始化顺序
  Hooks/LethalDamageHook.*    唯一致命伤害关键 hook
  Core/TriggerController.*    状态机与原子触发事务
  Core/EligibilityService.*   战斗、冷却、次数与排除规则
  Core/RuntimeState.*         每存档运行状态
  Cost/ResourceService.*      灵魂石、龙魂、金币策略
  Effects/ProtectionService.* 保护窗口
  Effects/DebuffService.*     随机选择、应用、叠加、回滚
  Effects/FxService.*         原版 FX 查找与播放
  Config/ConfigService.*      INI 读取、校验、原子快照、写回
  Persistence/Serialization.* SKSE co-save 版本化记录
  Events/CombatEventSink.*    脱战/重入战斗逻辑
  UI/MenuBridge.*             可选 SKSE Menu Framework 适配
  Diagnostics/Logger.*        日志与诊断统计
include/DeathDeferred/
tests/
```

纯业务模块不得包含全局 Skyrim singleton。通过窄接口注入玩家状态、库存、时钟和随机数，便于单元测试。

### 6.2 关键 hook 选择原则

具体函数、REL ID、AE/SE offset 不能在设计阶段凭猜测写死。第一阶段必须通过 CommonLib 类型、反汇编和运行时日志确认下列候选路径：

1. 能在 Health 值落到死亡阈值之前观察和替换本次伤害。
2. 能区分目标是玩家且 ActorValue 是 Health。
3. 不需要 hook 每个攻击来源。
4. 1.5.97、1.6.640、1.6.1170 均有稳定 Address Library relocation。
5. 与常见 combat overhaul 的冲突面最小。

`TESHitEvent` 只能作为诊断或来源补充，不能作为死亡拦截主机制，因为事件通常不能可靠地撤销已经提交的伤害。

实现不得用裸绝对地址。优先使用 CommonLibSSE-NG 的 `REL::RelocationID`/`VariantID`、版本化 offset 和 trampoline。每个目标运行时必须做字节签名或函数前导验证；验证失败时 fail-open 到原版行为并输出错误。

### 6.2.1 已否决的实现：`PlayerCharacter` vtable 写入

2026-07-18 的 1.5.97 实机测试已否决将 `PlayerCharacter::VTABLE` 中候选 `HandleHealthDamage` 槽位替换为自定义 thunk 的方案。虽然静态 vtable 地址与玩家实例 vptr 一致，且“直接返回”表面上可阻止死亡，但回调的真实 ABI 未被验证；转发原函数会在主菜单加载阶段卡死，在 thunk 内调用 `GetActorValue`、`RestoreActorValue` 等游戏 API 则会在玩家受伤时重入伤害链并损坏返回地址。

因此本项目禁止以 `write_vfunc` 修改该槽位，禁止把该槽位作为功能候选重新打包。后续仅可采用已确认 ABI 的独立 call-site/trampoline，或先通过只读的公开观察接口验证 ActorValue 变化时机和参数；在验证未完成前不安装任何游戏内存 hook。

### 6.2.2 Phase 1 只读 ActorValue 时序观测

Actor Value Generator 2.2.1.6 的公开源码与用户实际 DLL 导出均已核对。其 Version 2 API 提供 `RegisterForActorValueChange`，回调 ABI 为：

```cpp
void(RE::Actor* target,
     RE::Actor* cause,
     RE::ActorValue actorValue,
     RE::ACTOR_VALUE_MODIFIER modifier,
     float before,
     float after);
```

上游源码使用 `REL::RelocationID(37523, 38468)` 在 SE/AE 的 ActorValue 修改 call-site 安装 5 字节 branch，并在调用原函数前后发出通知。这一信息来自上游提交 `77666ec38672f96ab6801a82444c77f8241c7a73`，不等于 Death Deferred 已采用该 hook。

Death Deferred 0.4.x 的诊断构建只通过导出的 `AVG_RequestInterfaceImpl` 注册回调。0.4.0 实测确认其 `before/after` 是对应 modifier 的旧值和新值，而不是 HUD 当前生命；其中 `modifier=2` 的负向跃变代表伤害，连续小幅正向变化代表生命恢复。0.4.1 曾在 AVG 回调返回后通过 SKSE TaskInterface 投递主线程只读快照，但第一次 `PlayerCharacter::GetActorValue(Health)` 虚调用即在用户的 1.5.97 模组环境中跳转到无效地址 `0x021FE0000000`，因此该方案已撤回。0.4.2 只保留玩家 `Health + kDamage` 负向变化的原始参数记录，不排队、不调用任何 Skyrim API，也不修改参数或玩家状态。AVG 缺失或 API 版本不匹配时必须 fail-open。该依赖仅用于确定 1.5.97 的变化时序，生产版本不依赖 AVG。上游当前原版 ActorValue 通知路径把 `cause` 传为 `nullptr`，因此本阶段不以攻击者字段作为判断依据。

### 6.3 Debuff 后端技术验证

这是项目最高风险点，必须在完整功能开发前解决。

首选候选为“纯内存 Native AV Overlay”：

- 不写入玩家永久 ActorValue storage。
- 只在查询玩家 Health/Stamina/Magicka 有效最大值和 HUD 相关值时叠加 Death Deferred 的瞬态修正。
- 当前值在最大值降低时按规则钳制。
- 插件卸载后 hook 消失，底层 ActorValue 未被污染。

该方案只有在确认以下条件后才能采用：

- HUD、恢复、消耗和战斗计算看到一致的有效最大值。
- 不会递归调用或对 NPC 生效。
- 与 TrueHUD、HUD 改造和属性修改模组兼容。
- hook 数量和调用频率仍满足性能预算。

第二候选为引擎 Temporary Modifier + 精确回滚。采用前必须证明该 modifier 在“惩罚期间保存、移除 DLL 后加载”场景不会残留。仅凭正常退出时回滚不合格，因为用户可能在模组仍启用时保存后离线卸载。

第三候选是可选极简 ESL Spell。它最接近用户描述的“DEBUFF（spell）”，但不能满足最严格的零表单存档目标，因此必须显式批准后才能成为默认方案。

### 6.4 原版 FX

- 优先复用 `Skyrim.esm` 中的 `TESEffectShader` 或 `BGSArtObject`。
- 使用 `TESDataHandler::LookupForm(localFormID, "Skyrim.esm")` 或经过验证的 EditorID 查找，避免依赖加载顺序中的完整 FormID。
- FX 表单类型和存在性在 DataLoaded 后验证并缓存；伤害 hook 内不做查找。
- 默认 FX 的准确 EditorID/FormID 暂不在本文档中猜测。实现阶段应在用户实际 Skyrim Data 目录中使用 toolkit/xEdit 等检查候选，再记录最终选择。
- FX 缺失或被覆盖时不得影响救命逻辑。

### 6.5 线程模型

- hook、库存消费、ActorValue、FX 和状态提交：游戏主线程。
- INI 文件读取可以在辅助线程准备，但应用配置必须通过主线程任务提交。
- UI 渲染只读取不可变配置草稿和诊断快照，不直接操作玩家对象。
- 脱战计时可使用可取消的 `std::jthread`/deadline scheduler；到期后只向 SKSE TaskInterface 投递一次主线程检查。
- 禁止 detached thread，插件关闭/重置时必须可取消并 join。

### 6.6 存档与序列化

SKSE serialization 记录建议使用唯一四字符 type，例如 `DDST`，并包含 schema version。

```text
StateRecord v1
  uint32 schemaVersion
  uint32 triggersUsed
  double windowStartGameDays
  bool windowActive
  DebuffState debuffState          仅在纯内存后端验证后启用
  uint64 logicalGeneration
```

回调：

- Save：写入一条紧凑、版本化记录。
- Load：先清理当前内存态，再验证并加载记录；依据当前游戏天数执行过期重置。
- Revert/NewGame：取消计时、清空计数和 Debuff 状态。
- Form delete：默认不需要，因为纯 DLL 状态不保存动态表单。

不序列化绝对内存地址、裸指针、steady_clock time point 或运行时完整 FormID。

---

## 7. 配置契约

建议初版 `DeathDeferred.ini`：

```ini
[General]
bEnabled = true
bRequireCombat = true
uMaxTriggersPerWindow = 3
fResetWindowGameHours = 24.0
fCooldownSeconds = 3.0
fInvulnerabilitySeconds = 1.5
fRestoreHealthPercent = 30.0

[Cost]
sMode = FilledBlackSoulGem
uBlackSoulGemCount = 1
uDragonSoulCount = 1
uGoldCost = 1000
bAllowFallback = false
sFallbackOrder = FilledBlackSoulGem,DragonSoul,Gold
bAllowBlackStar = false
bRequireFilledBlackSoulGem = true

[Debuff]
uAttributeCountMin = 1
uAttributeCountMax = 3
fPenaltyPercentMin = 20.0
fPenaltyPercentMax = 60.0
fTotalPenaltyCapPercent = 90.0
fClearDelaySeconds = 30.0
bStackWithinCombat = true

[Visual]
bEnableFx = true
sFxForm = auto
bShowNotification = true

[Compatibility]
bInterceptUnattributedHealthDamage = true
bInterceptDuringKillmove = false
bEnableMenuFrameworkIntegration = true

[Diagnostics]
sLogLevel = info
bEnableTraceOnTrigger = false
```

### 7.1 配置应用规则

- 解析结果先进入临时对象，全部字段通过后才替换当前配置。
- 未知键记录 warning，但不阻止加载，以便前后版本兼容。
- 非有限浮点数、负时间、反向 min/max、无效枚举和超范围百分比视为错误。
- 配置错误时保留上一份有效快照；首次加载失败则使用内建默认值并输出明确日志。
- 菜单 Apply 与 INI 重载调用同一个校验函数。
- `bEnabled` 从 true 切为 false 时立即结束保护并清除 Death Deferred 的瞬态 Debuff。
- 影响当前窗口上限/时长的配置从下一次资格检查起生效；不得倒扣已经消耗的资源。

### 7.2 配置版本

INI 添加只读注释或字段 `uConfigVersion`。字段重命名时保留至少一个版本的兼容读取，并在写回时迁移到新格式。

---

## 8. 兼容性与安全边界

### 8.1 预期兼容

- 任务与剧情模组：项目不修改任何任务记录或 Papyrus 实例。
- HUD 模组：只要 Debuff 后端使用正常 ActorValue 语义；纯 overlay 后端必须专项验证 TrueHUD 等。
- 战斗模组：大多数只改变伤害计算的模组应兼容，因为 Death Deferred 只在最终致命 Health 伤害点检查。
- 生存、经济和库存模组：资源消费走原生库存/ActorValue API，不直接编辑存档。
- 动画模组：不强制播放长动画，不禁用控制，不发送行为事件。

### 8.2 已知或潜在冲突

- 其他玩家死亡拦截、Last Stand、Death Alternative、Respawn 类 DLL：可能与同一函数 hook 或同一死亡语义冲突。默认建议二选一。
- 修改玩家 ActorValue getter/storage 的 DLL：可能与 Native AV Overlay 冲突。
- 将黑色灵魂石替换为自定义表单的模组：需要可配置表单列表或关键词扩展。
- 直接强制 `Kill()`、剧情死亡或特殊斩首：可能按设计绕过本模组。
- 同一伤害入口上的 inline hook：即使技术上能链式调用，执行顺序也可能改变结果，必须记录已知组合。

### 8.3 任务脚本保证的边界

本项目保证不写任务数据、不改阶段、不吞 SKSE/Papyrus 任务事件，也不伪造玩家死亡事件。

不能同时保证“所有脚本造成的 Health 伤害永远不受影响”和“保护期内任何 Health 伤害都无效”。默认以保护语义为准：经过被 hook 的 Health 伤害路径会在保护期内被吞掉；直接 `Kill()`不拦截。这一边界应在发布页醒目标注。

### 8.4 安装与卸载

纯 DLL 基线安装：

```text
Data/
  SKSE/
    Plugins/
      DeathDeferred.dll
      DeathDeferred.ini
```

可在现有存档安装。卸载时移除 DLL/INI；若最终使用纯内存 Debuff 后端，不要求清洁存档流程。若启用可选 ESL 后端，发布说明必须改为建议先禁用效果、脱战等待 Debuff 清除、保存后再卸载，并明确不再承诺任意时刻零残留。

---

## 9. 性能预算

Release 构建目标：

- NPC 或非 Health 伤害路径：常数时间快速返回，不分配内存。
- 玩家非致命 Health 伤害：读取配置快照、当前生命和伤害，常数时间返回。
- 库存遍历、随机抽取、FX、通知：只在判定为致命后执行。
- 无逐帧回调。
- 无常驻高频后台轮询。
- Release 默认不记录每次 hit；只记录初始化、配置错误、成功触发摘要和异常。
- 保护期分支使用缓存 deadline，不创建 timer。
- 表单、ActorValue 标识和 FX 指针在 DataLoaded 后缓存。

建议验收指标：

- 非目标/非致命 hook 路径无 heap allocation（通过 profiler 或定制 allocator 计数验证）。
- 10 万次纯逻辑资格检查基准无异常抖动。
- heavy modded 实机 60 分钟战斗测试中无持续线程占用、无日志洪泛、无可测帧时间回归。

---

## 10. 构建、依赖与代码规范

### 10.1 建议工具链

- Visual Studio 2022 Build Tools，Desktop development with C++。
- CMake 3.24+ 与 CMakePresets。
- C++23。
- CommonLibSSE-NG，固定 tag/commit。
- Address Library for SKSE Plugins。
- spdlog（由 CommonLib 提供或固定版本）。
- Catch2 或等价轻量测试框架。
- 轻量 INI 库，固定版本；若选择 SimpleIni/clib-util，必须避免引入无关运行时功能。
- 可选 SKSE Menu Framework SDK，不得成为核心硬依赖。

### 10.2 AutoMod Toolkit 的使用方式

项目早期曾借助外部模板工具生成初始 SKSE 工程。该工具不属于项目运行时依赖，也不再随仓库分发。当前仓库直接维护 CMake、CommonLibSSE-NG 链接和现代 `SKSEPluginInfo` 元数据；构建入口是 `scripts/Configure.ps1`。CommonLibSSE-NG 的运行时兼容性由 Address Library relocation 提供。

所有后续 toolkit 命令都必须带 `--json`，并在继续之前检查 JSON 的 `success` 字段。

### 10.3 建议项目结构

```text
DeathDeferred/
  CMakeLists.txt
  CMakePresets.json
  vcpkg.json                    若采用 vcpkg
  cmake/
  include/DeathDeferred/
  src/
  tests/
  config/DeathDeferred.ini
  package/SKSE/Plugins/
  docs/
  PROJECT_DESIGN.zh-CN.md
  README.md
  LICENSE
```

### 10.4 代码规范

- `.clang-format`、`.editorconfig`、UTF-8。
- MSVC `/W4 /WX /permissive- /utf-8`；第三方头的 warning 单独隔离。
- RAII 管理 trampoline、回调注册、线程和计时器生命周期。
- 禁止拥有语义不明的裸指针；游戏对象使用非拥有观察指针并只在主线程短期使用。
- 公共 API 使用明确单位后缀：`Seconds`、`GameHours`、`Percent`。
- 业务逻辑不抛异常穿过 hook 边界；hook 顶层必须 noexcept-safe。
- 配置与序列化都有 schema/version。
- 不在静态初始化阶段访问 SKSE、日志目录或游戏 singleton。
- 不在 `DllMain` 做游戏逻辑。

---

## 11. 测试计划与验收标准

### 11.1 纯逻辑单元测试

- 致命/非致命阈值。
- 战斗门禁。
- 保护、冷却、次数上限组合。
- 24 游戏小时边界、等待/睡眠跨窗口。
- min=max 的固定随机结果。
- 无放回属性选择。
- 多层惩罚和 90% 封顶。
- 费用策略、fallback 和消费失败回滚。
- 配置合法/非法/未知键/旧版本迁移。
- serialization v1、损坏记录、未知版本。
- Revert/NewGame 清理。

### 11.2 运行时功能矩阵

至少测试：

| 维度 | 场景 |
|---|---|
| 运行时 | 1.5.97、1.6.640、1.6.1170 |
| 伤害 | 近战、箭、魔法、龙息、毒/持续伤害、跌落、反伤、脚本 DamageAV |
| 死亡路径 | 普通致死、killmove、斩首、直接 Kill、控制台 kill |
| 资源 | 满/空黑魂石、Black Star、龙魂 0/1、多/少金币、消费时库存变化 |
| 状态 | 战斗中、脱战瞬间、30 秒倒计时、重新入战、菜单暂停、等待、睡眠 |
| 触发 | 保护期多 hit、1.5–3 秒区间再致死、3 次上限、24 小时边界 |
| 存档 | 触发前后保存、保护中保存、Debuff 中保存、快速读档、跨存档连续加载 |
| 配置 | 启用/禁用、热 Apply、非法 INI、min=max、运行中改变上限 |

### 11.3 卸载安全门槛

必须执行并记录：

1. 安装并加载旧存档。
2. 触发一次，确保 Health Debuff 被选中。
3. 在保护期与 Debuff 期间分别建立存档。
4. 完全退出游戏。
5. 移除 Death Deferred DLL/INI（以及可选 UI 桥）。
6. 加载两个存档，检查生命/耐力/魔法基准、HUD、战斗、等待和再次存档。
7. 使用 ReSaver/xEdit 类工具检查是否出现自定义脚本实例或缺失表单引用。
8. 重新安装并加载，确认旧 co-save 状态不会错误重复应用。

未通过此门槛不得在发布说明使用“可随时安全卸载”措辞。

### 11.4 兼容性冒烟测试

优先选择代表不同 hook 面的模组组合：

- 一个伤害/战斗 overhaul。
- Precision 类命中改造。
- TrueHUD 或另一 HUD 改造。
- 一个 ActorValue/属性成长改造。
- 一个死亡替代模组用于确认冲突诊断，而非宣称兼容。
- heavy modlist 压力环境。

### 11.5 发布验收

- 三个目标运行时均能加载同一 DLL 或明确给出分包理由。
- Address Library 缺失时有清晰错误，而不是无日志 CTD。
- 所有默认配置流程符合第 4 节。
- 无 Papyrus、无任务、默认无 ESL。
- 无逐帧轮询。
- Debug/Release 均可从干净 checkout 构建。
- Release 包只含必要文件、README、配置和许可。
- 日志不包含每 hit 噪音。
- 卸载安全门槛通过。

---

## 12. 分阶段实施路线

### Phase 0：环境与依赖确认

- 检查 CMake、MSVC、Git、SKSE SDK/运行时和 Address Library。
- 确认本机 Skyrim 1.5.97/1.6.x 测试实例或可重复切换方案。
- 固定 CommonLibSSE-NG 版本/commit。
- 建立构建 preset、格式化、单元测试和空插件加载日志。

**完成条件：** 空 DLL 在所有目标运行时加载，DataLoaded/NewGame/PostLoadGame/Revert 日志正确。

**实施记录（2026-07-18）：** 已完成 CMake/Ninja/MSVC/vcpkg 骨架，Debug 与 Release x64 DLL 均可构建，并验证导出 `SKSEPlugin_Load`、`SKSEPlugin_Query`、`SKSEPlugin_Version`。尚未在实际 Skyrim 1.5.97 或 1.6.x 进程中加载，故生命周期消息和跨运行时加载仍属于待验证项。

### Phase 1：高风险技术验证

- 找到并验证最窄的致命 Health 伤害前置 hook。
- 验证 killmove、DOT、DamageAV 和直接 Kill 的路径。
- 对 Native AV Overlay、Temporary Modifier、极简 ESL 三种 Debuff 后端做原型对比。
- 完成惩罚期间离线卸载测试。
- 确认原版 FX 候选。

**完成条件：** hook 与 Debuff 后端形成书面 ADR；1.5.97/1.6.640/1.6.1170 均有证据；卸载策略可证明。

### Phase 2：核心框架

- 配置服务和校验。
- 不可变配置快照。
- RuntimeState、状态机、时钟和随机接口。
- SKSE serialization。
- 单元测试。

**完成条件：** 业务逻辑在无游戏环境下覆盖主要分支，读档/Revert 不串状态。

### Phase 3：功能实现

- 致命伤害拦截与保护。
- 三种资源费用。
- 生命恢复。
- Debuff 随机选择、叠加、封顶和清除。
- 战斗事件和单次计时。
- FX、通知和诊断日志。

**完成条件：** 默认流程端到端通过，所有失败路径 fail-open 或精确回滚。

### Phase 4：配置界面

- 完成 INI 示例与注释。
- 实现无硬依赖的 SKSE Menu Framework 适配。
- Apply/Reset/Reload 与核心配置校验统一。

**完成条件：** 不安装菜单框架时核心仍可加载；菜单修改与 INI 一致。

### Phase 5：兼容性与优化

- 性能 profile。
- hook 冲突审计。
- heavy modlist 长时间测试。
- 日志降噪、错误信息与安全边界文档。
- fuzz/边界测试配置与 serialization。

**完成条件：** 达到第 9、11 节指标，无已知状态泄漏或持续轮询。

### Phase 6：构建与发布

- 干净 Release 构建。
- 生成标准 `Data/SKSE/Plugins` 包结构。
- 校验 DLL 元数据、依赖、哈希与 PDB 分离。
- 编写安装、升级、卸载、兼容性和故障排查说明。
- 对最终包重新执行三运行时冒烟测试。

**完成条件：** 获得可直接由 MO2/Vortex 安装的 mod archive。

---

## 13. 风险登记

| 风险 | 影响 | 概率 | 缓解措施 |
|---|---:|---:|---|
| 找不到跨版本稳定的致命伤害前置点 | 高 | 中 | Phase 1 多候选验证；只用 Address Library relocation；必要时按运行时分实现 |
| Native Debuff 无法同时驱动 HUD 与零存档 | 高 | 高 | 三后端对比；卸载门槛；必要时由用户批准极简 ESL |
| 与其他死亡/伤害 hook 冲突 | 高 | 中 | 单一窄 hook、签名验证、发布冲突清单、拒绝激进 Kill hook |
| killmove/直接 Kill 绕过 | 中 | 高 | 明确边界；提供可选实验兼容模式而非默认扩大 hook |
| 菜单框架形成硬依赖 | 中 | 中 | INI 权威；动态适配或独立桥接 DLL |
| 1.6.x 新版本更新破坏地址 | 高 | 中 | 不承诺未来版本；固定依赖；运行时白名单/签名验证 |
| 惩罚多层叠加导致最大值异常 | 高 | 中 | 总惩罚封顶、最小有效值、精确回滚、单元测试 |
| 费用预检查后消费失败 | 中 | 低 | 同主线程事务、失败时不拦截、消费接口返回明确结果 |
| co-save 损坏或旧版本不兼容 | 中 | 低 | schema、长度校验、未知版本丢弃、绝不阻止主存档加载 |

---

## 14. 待确认但不阻塞文档成立的产品决策

以下项目可在对应实现阶段确认；在确认前采用本文建议默认值：

1. 金币费用默认值是否为 1000。
2. **已确认（2026-07-18）：** 黑色灵魂石费用只接受实际装有特大灵魂的可消耗黑色灵魂石；空黑色灵魂石无效，Black Star 默认排除并保留显式配置开关。不为理论上可能误装的较小白色灵魂增加分档配置。
3. 同一场战斗的多层 Debuff 是叠加、覆盖还是只刷新持续时间；本文建议叠加并封顶 90%。
4. 脱战 30 秒是否包含暂停菜单中的现实时间；本文暂定使用单调现实时间，到期提交时再次检查战斗状态。
5. 是否需要在 Active Effects 菜单显示 Debuff。若必须显示，应重新评估极简 ESL。
6. 资源不足时是否允许 fallback；本文默认不允许。
7. 是否要拦截无攻击者来源的伤害（跌落、部分环境/DOT）；本文默认在战斗中拦截。
8. 是否需要本地化通知文本；核心逻辑不依赖通知。
9. **已确认（2026-07-18）：** 原版普通黑魂石只有空表单 `0002E500` 与预填充特大灵魂表单 `0002E504`；库存中的“（特大）”是灵魂内容附注，不是另一档容器容量。百小时实际存档只观察到空与特大两类，因此不实现灵魂等级分档。

### 14.1 Post-1.0 可选拓展：沉浸式救命容器

将“玩家制作或购买一个可充能、具有耐久的救命容器”记录为核心功能完成后的独立拓展候选，而不进入当前版本范围。候选体验为：玩家向容器投入黑色灵魂石、龙魂或金币形成一次充能；费用类型决定恢复比例、FX 或其他反馈；触发若干次后容器破裂，需要重新制作或购买。

技术上不应把它误建模为普通可嵌套库存的随身箱子。Skyrim 原版物品实例没有通用的嵌套容器库存语义；制作配方、可购买物品和稳定显示通常也需要至少一个极简 ESL。若将来立项，优先评估“独立容器物品 + DLL 内部充能/耐久状态 + 制作配方”的方案，并单独设计 serialization、丢弃/堆叠/交易行为以及卸载边界。该拓展不得反向增加当前纯 DLL 核心的依赖或 hook 面。

### 14.2 Post-1.0 可选拓展：战斗中主动净化 Debuff

增加一种独立消耗品，允许玩家在战斗中主动移除 Death Deferred 当前累计的生命、耐力与魔法惩罚。该物品的获取方式、使用动画、平衡成本和是否需要冷却留待核心功能完成后单独设计；实现时应直接调用统一的 Debuff 清理服务，不复制属性回滚逻辑，并确保使用失败时不消耗物品。

---

## 15. 资料来源与核对记录

资料于 2026-07-17 核对：

- [CommonLibSSE-NG GitHub](https://github.com/CharmedBaryon/CommonLibSSE-NG)：多运行时、单 DLL、C++23、`add_commonlibsse_plugin` 与测试能力。
- [CommonLibSSE-NG Runtime Targeting](https://github.com/CharmedBaryon/CommonLibSSE-NG/wiki/Runtime-Targeting)：SE/AE/VR 多目标说明。
- [CommonLibSSE-NG v3.7.0](https://github.com/CharmedBaryon/CommonLibSSE-NG/releases/tag/v3.7.0)：截至核对日期的 GitHub latest release。
- [SKSE 官方网站](https://skse.silverlock.org/) 与 [SKSE64 源码](https://github.com/ianpatt/skse64)：运行时对应的 SKSE 与插件接口。
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)：运行时独立 relocation 数据。
- [SKSE Menu Framework](https://www.nexusmods.com/skyrimspecialedition/mods/120352) 与 [SDK](https://github.com/Thiago099/SKSE-Menu-Framework-SDK)：原生 ImGui Mod Control Panel 集成方式。
- [UESP Skyrim:Soul Gems](https://en.uesp.net/wiki/Skyrim:Soul_Gems)：黑魂石基础表单、容量、预填充表单、Black Star 与人形黑魂始终为特大等级的规则。

网络资料只用于确认公开 API、支持范围和工具现状。具体 hook 地址、ActorValue 行为与卸载安全不能由文档或搜索替代，必须以目标运行时实测为准。

---

## 16. 项目当前结论

这个模组适合以原生 SKSE DLL 实现，核心功能不需要 Papyrus、任务或常规 ESP。CommonLibSSE-NG 允许 1.5.97 与 1.6.x 共用代码和潜在的同一 DLL；事件驱动的窄 hook 也能满足轻量化目标。

目前唯一需要在大规模实现前先解决的架构问题，是“真实 HUD 最大属性 Debuff、严格离线卸载安全、最小 hook 冲突面”三者的组合。本文没有掩盖这一点，也没有提前承诺未经测试的方案。

### 实施状态（2026-07-18）

Phase 0 至 Phase 3 的核心功能已经完成并在 Skyrim SE 1.5.97 实机验证：致命伤害拦截、三种资源消耗、恢复与保护期、次数/24 小时窗口、SKSE co-save、属性 Debuff 及脱战清除、原版 FX、音效和读档清理均已通过用户回归测试。Phase 4 的核心配置采用 INI；MCM/SKSE Menu Framework 集成保留为可选项，不是核心依赖。

当前进入 Phase 5/6 的生产化收口：移除诊断探针和 prototype 命名，固定 Release 包结构并完成兼容性说明。1.5.97 标记为 tested；1.6.x 仅完成 CommonLibSSE-NG 构建层面的兼容设计，因缺少 1.6.x 本体而标记为 should be compatible, not tested yet。容器式救命物品、战斗中主动清除 Debuff、Slow Time 等想法列入 1.0 后的扩展，不进入当前核心版本。
