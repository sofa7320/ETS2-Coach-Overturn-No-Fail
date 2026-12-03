# 客车“正常翻覆”补丁说明（Normal Overturn）

> 适用 DLL：`ets2_coach_hook_normal_overturn.dll`（v1.0.1）
>
> 目标：在保留“翻车不判任务失败”Hook 的同时，关闭客车（Coach）的自动扶正，
> 让客车能像卡车一样翻停并保持倾覆状态。
>
> 状态：**实验性**。三处物理补丁已在 1.62.3.3 镜像上通过离线结构/字节测试，
> 但仍需要实机确认；默认 DLL 不受影响。

## 1. 与默认 DLL 的关系

默认 DLL 只做一件事：把 `player_bus_job` 里的
`cmp [vehicle+0x470],0; je` 改成 `jmp`，让翻车不触发任务失败。

正常翻覆 DLL 在这 1 字节补丁之外，再打三处物理补丁：

| 补丁 | 作用 | 位置（1.62.3.3） | 原始 → 修改 |
|---|---|---|---|
| B1 | 初始化时关闭 bus/heavy 的扶正助力 | `0x1405D63CF` | `B2 01` → `B2 00` |
| B2 | 跳过 `suspension_class: bus` 的每帧扶正力 | `0x140624F82` | `0F 85 …` → `E9 … 90` |
| B3 | 跳过 `g_suspension_auto_reset` 的一个门控 | `0x140853F31` | `74 27` → `EB 27` |

三处补丁都只在**完整签名/结构校验通过且唯一**时写入；任何一处失败都只记录
`PARTIAL`，不猜测地址。任务失败旁路仍然必须先成功，否则物理补丁不会执行
（避免“车能翻但任务仍然失败”的半成品状态）。

## 2. 为什么是这三处

对 1.62.3.3 的静态分析得到以下链路：

1. 客车底盘定义带有 `suspension_class: bus`；卡车没有该字段。
2. 车辆初始化时，bus/heavy 分支调用虚函数 `[vtable+0x1A8]`，第三个参数
   `dl=1`，开启扶正/防翻模式（B1）。
3. 物理步进中，`suspension_class == bus` 时进入一段计算角度相关扶正力的块
   （B2）。
4. `g_suspension_auto_reset` 在至少两个位置门控“倾角超阈值 → 自动复位悬挂”
   的路径（B3 是其中一个明确可验证的门控）。

B3 的第二个消费点（`0x140969755` 附近）控制流与第一个不同，当前版本**没有**
打它，以避免误改手动复位/救援逻辑。如果实机发现客车仍会自动扶正，应优先
检查这个点，而不是盲目扩大补丁范围。

## 3. 实机验证方法

1. 关闭游戏，安装正常翻覆 DLL：

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\tools\install.ps1 -Variant normal
   ```

2. 启动游戏、载入存档，查看 `plugins\ets2_coach_hook.log`：

   ```
   variant=normal-overturn
   RESULT: PATCHED
   physics_b1: PATCHED ...
   physics_b2: PATCHED ...
   physics_b3: PATCHED ...
   physics_result: ALL_PATCHED
   ```

3. 接一个客车任务，找安全空地故意翻车，观察：
   - 车辆是否保持倾覆（而不是自己站起来）；
   - 是否还弹“任务失败”；
   - 复位/救援是否仍可用。

4. 如果 `physics_result: PARTIAL`，把日志发回来；如果车辆仍自动扶正但日志是
   `ALL_PATCHED`，说明还有未覆盖的复位路径（例如 B3 第二消费点），需要继续分析。

## 4. 已知风险

- **B1 是 bus/heavy 共用分支**：正常翻覆版会同时关闭 heavy 类的初始化助力。
  如果你经常驾驶 heavy 类车辆，请先备份/使用默认 DLL，并在单人模式测试。
- **B3 只打了一个门控**：第二个门控未改，保留手动复位/救援行为的可能性。
- **实验性**：未在多人/Convoy/TruckersMP 验证；不建议在联机使用。
- **版本敏感**：三处物理锚点是 1.62.3.3 的精确结构；1.63 若重构该函数，
  可能只命中部分补丁。
- **只安装一个 DLL**：默认与正常翻覆 DLL 不能同时放；安装脚本会移除另一种命名。

## 5. 离线证据

- `tests/test_physics_patches.py`：
  - 三处补丁均 `PATCHED`，且只改预期 7 个字节；
  - 第二次运行全部 `ALREADY_PATCHED`，无额外写入；
  - 破坏 B2 锚点后为 `PARTIAL`，只写 B1/B3；
  - 垃圾镜像返回 `NONE`，零写入。
- 测试输出（脱敏）见 `docs/evidence/physics-patches.txt`。
- 反汇编/字节级证据：
  - B1：`0x1405D63B2` 的 43 字节签名；`0x1405D63CE` 为 `B2 01`。
  - B2：`0x140624F71` 的 23 字节签名；`0x140624F82` 为 `0F 85` 近跳。
  - B3：`0x140853F23` 的 24 字节掩码签名；`0x140853F31` 为 `74 27`。

## 6. 许可

与主项目一致：GNU GPL v3.0（`GPL-3.0-only`）。
