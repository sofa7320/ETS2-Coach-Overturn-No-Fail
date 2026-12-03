# ETS2 客车翻覆不作废

[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](LICENSE)

> Euro Truck Simulator 2 客车（Coach）任务中，车辆倾覆后不再强制判定任务失败。
>
> 通过官方 SCS SDK 插件机制自动加载的 DLL，在游戏进程内存中打最小补丁；
> **不修改磁盘上的 `eurotrucks2.exe`**，删除 DLL 并重启游戏即可完全恢复。

- 仓库 slug：`ETS2-Coach-Overturn-No-Fail`
- 适用版本：**Euro Truck Simulator 2 1.62.3.3**
- 目标 exe SHA-256：`055EC5343D53BD427DE54B06ECA74937F0D348DBB0C5D71862EDDDCF45E2DB66`
- 许可证：**GNU GPL v3.0**（`GPL-3.0-only`）
- 版本：**1.0.1**
- 详细 Hook 报告：[docs/REPORT.md](docs/REPORT.md)
- 正常翻覆补丁说明：[docs/NORMAL_OVERTURN.md](docs/NORMAL_OVERTURN.md)
- 纯文本说明：[使用说明.txt](使用说明.txt)

## 两个版本（1.0.1 起）

从 v1.0.1 起，每次 Release 提供两个 DLL，分别打包为两个 zip。**一次只能安装一个。**

| 版本 | DLL | 行为 | 状态 |
|---|---|---|---|
| 翻覆不判失败（默认） | `ets2_coach_hook.dll` | 客车仍会自动扶正；翻车后任务不失败 | 稳定，向后兼容 v1.0.0 |
| 正常翻覆（Normal Overturn） | `ets2_coach_hook_normal_overturn.dll` | 关闭客车自动扶正 + 翻车后任务不失败 | **实验性**，需实机确认 |

“正常翻覆”版本的目标是让客车像卡车一样**翻停后保持倾覆**，而不是自己站起来；
它不会改变任务失败旁路，两个补丁叠加后才是“正常翻车 + 任务继续”。

> 正常翻覆版本会同时影响 `suspension_class: bus` 和 `heavy` 的初始化助力
> （报告中的 B1 补丁是 bus/heavy 共用分支）。请先在单人模式测试；如果你只想要
> “翻车不判失败”，请使用默认 DLL。

## 效果

### 默认 DLL（翻覆不判失败）

客车任务中车辆翻车后，不再弹出“任务失败”界面，任务继续。
车辆本身仍然处于翻车状态，需要玩家使用游戏自带的复位/救援功能把车拉起。

### 正常翻覆 DLL

在默认 DLL 的基础上，额外关闭：

1. 客车/重型的初始化扶正助力（`mov dl,1 → mov dl,0`）；
2. 客车 `suspension_class: bus` 的每帧扶正力（`jne → jmp`，跳过该块）；
3. `g_suspension_auto_reset` 的一个自动复位门控（`je → jmp`）。

三处补丁独立校验、独立写入；任何一处找不到锚点都会在日志中标记
`PARTIAL`，不会猜测地址。默认 DLL 不执行这三处物理补丁。

## 原理

### 任务失败旁路

`player_bus_job` 更新函数中有一段判定：

```asm
1405AC0B8  80 B9 70 04 00 00 00   cmp byte ptr [rcx+0x470], 0   ; “已翻车”标志
1405AC0BF  74 27                  je  0x1405AC0E8               ; 未翻车才跳过失败
```

DLL 在内存中把 `0x74`（`je`）改成 `0xEB`（`jmp`），使翻车时也跳过失败界面调用。
选择与定位不依赖固定地址：通过唯一字符串
`@@bus_job_bus_overturned_text@@` 的 RIP 相对引用、`cmp/je` 结构与失败块结构
共同确认目标；任何校验不通过时只记录日志，不写入任何内存。

### 正常翻覆附加补丁（仅 normal 版本）

| 补丁 | 位置（1.62.3.3） | 原始 | 修改 | 作用 |
|---|---|---|---|---|
| B1 | `0x1405D63CF` | `B2 01` | `B2 00` | 初始化助力 `dl=0` |
| B2 | `0x140624F82` | `0F 85 …` | `E9 … 90` | 跳过 bus 每帧扶正力 |
| B3 | `0x140853F31` | `74 27` | `EB 27` | 跳过 auto_reset 门控 |

详细逆向与证据见 [docs/NORMAL_OVERTURN.md](docs/NORMAL_OVERTURN.md)。

## 安装

### 方式一：从 Release 下载

每次 Release 有两个 zip：

- `ETS2-Coach-Hook-v1.0.1-overturn-unchanged.zip`（默认）
- `ETS2-Coach-Hook-v1.0.1-normal-overturn.zip`（实验）

解压后把其中的 DLL 复制到：

```
<游戏目录>\bin\win_x64\plugins\
```

如果 `plugins` 文件夹不存在，请手动创建。**只放一个 DLL**；如果两个都放，
游戏会同时加载两个插件。默认安装文件名使用 `ets2_coach_hook.dll`。

### 方式二：脚本安装

```powershell
# 默认：翻覆不判失败，不改物理
powershell -ExecutionPolicy Bypass -File .\tools\install.ps1

# 实验：正常翻覆 + 任务不失败
powershell -ExecutionPolicy Bypass -File .\tools\install.ps1 -Variant normal

# 游戏路径特殊时
powershell -ExecutionPolicy Bypass -File .\tools\install.ps1 -GamePath "D:\SteamLibrary\steamapps\common\Euro Truck Simulator 2" -Variant normal
```

脚本会校验目标 exe 的 SHA-256；不是已分析版本时会拒绝（可用 `-Force` 跳过）。
脚本会移除另一种命名的插件，避免同时加载两个。

## 验证是否生效

1. 游戏日志 `game.log.txt` 出现：

   ```
   loading 'ets2_coach_hook' '.../plugins/ets2_coach_hook.dll'
   ```

2. DLL 同目录的 `ets2_coach_hook.log` 出现：

   ```
   variant=normal-overturn
   RESULT: PATCHED
   physics_b1: PATCHED ...
   physics_b2: PATCHED ...
   physics_b3: PATCHED ...
   physics_result: ALL_PATCHED
   ```

   - `mode=1`：同一构建精确匹配；
   - `mode=2`：按语义锚点匹配（版本略有差异但结构一致）；
   - 默认 DLL 只会有 `variant=overturn-unchanged` 和 `RESULT`，没有 `physics_*` 行。

3. 正常翻覆 DLL 必须看到 `physics_result: ALL_PATCHED` 才表示三处物理补丁都命中；
   如果显示 `PARTIAL`，说明有锚点不匹配，物理行为可能不完整，请把日志发回来。

4. 如果出现下列结果，说明当前 exe 不匹配，DLL 没有写入任何内存：

   ```
   STRING_NOT_FOUND
   REFERENCE_NOT_FOUND
   AMBIGUOUS_REFERENCE
   PATCH_FAILED
   ```

   此时需要针对该版本重新分析。

## 临时禁用与卸载

临时禁用（不删除 DLL）：在 DLL 同目录创建空文件 `ets2_coach_hook.off`，
下次启动跳过补丁。

卸载：

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\uninstall.ps1
```

或直接删除 `plugins` 下的 `ets2_coach_hook.dll` /
`ets2_coach_hook_normal_overturn.dll`，重启游戏即恢复原版行为。

## 从源码构建

需要：

- Windows x64
- [Zig](https://ziglang.org/) 0.14.x（`zig` 在 PATH 中，或用 `-Zig` 指定）
- Python 3.x（仅离线测试需要 `pefile`、`capstone`）

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
python .\tests\test_hook.py
python .\tests\test_physics_patches.py
```

`build.ps1` 会生成：

- `build/ets2_coach_hook.dll`（默认）
- `build/ets2_coach_hook_normal_overturn.dll`（正常翻覆）
- 对应的两个测试 DLL
- `dist/` 下的两个发布 DLL 和 `SHA256SUMS.txt`

离线测试需要把游戏自带的 `eurotrucks2.exe` 复制到仓库根目录（不会提交到仓库）。

## 安全设计

1. **宿主校验**：只有主模块名为 `eurotrucks2.exe` 时才操作；其他进程加载只记录 `BAD_HOST`。
2. **语义定位**：字符串引用 + `cmp/je` + 失败块 + 精确签名 + 唯一性，逐项校验。
3. **最小写入**：默认 1 字节；正常翻覆版 1 + 6 + 1 = 8 字节，均在验证后写入。
4. **失败安全**：任何异常都返回错误状态，不猜测地址、不写入；物理补丁独立失败。
5. **可逆**：不落盘，删除 DLL 并重启游戏即完全恢复。

## 兼容性

- 默认 DLL：仅针对**客车任务**的翻车失败；卡车/挂车任务不经过该分支。
- 正常翻覆 DLL：额外修改 bus/heavy 物理分支；**实验性**，只建议单人模式测试。
- 极端加速度失败不受影响。
- 仅对 1.62.3.3 做过完整实机验证；其他版本可能语义匹配，也可能安全放弃。
- 正常翻覆 DLL 的物理锚点是 1.62.3.3 的精确结构；1.63 若改动该函数可能
  显示 `PARTIAL`，需要重新分析。
- Convoy 未实测；TruckersMP 等第三方联机未验证。
- 游戏更新后请查看 `ets2_coach_hook.log` 的 `RESULT` / `physics_result` 行。

## 仓库结构

```
.
├─ src/ets2_coach_hook/hook.c   DLL 源码（两个变体由编译宏切换）
├─ dist/ets2_coach_hook.dll     默认 DLL（翻覆不判失败）
├─ dist/ets2_coach_hook_normal_overturn.dll  正常翻覆 DLL（实验）
├─ 使用说明.txt                 纯文本简要说明
├─ build.ps1                    构建脚本（zig，两个变体）
├─ package.ps1                  把两个变体分别打成 release zip
├─ tests/test_hook.py           任务失败旁路离线测试
├─ tests/test_physics_patches.py 物理补丁离线测试
├─ tools/                       安装/卸载/状态/日志/只读核验
├─ docs/REPORT.md               任务失败 Hook 详细报告
├─ docs/NORMAL_OVERTURN.md      正常翻覆补丁说明
├─ docs/evidence/               脱敏后的证据（哈希、日志关键行、测试输出）
├─ LICENSE                      GNU GPL v3.0
└─ NOTICE.txt                   商标与免责声明
```

## 许可

本项目以 **GNU General Public License v3.0** 发布，SPDX 标识：
`GPL-3.0-only`。完整文本见 [LICENSE](LICENSE)。

```
Copyright (C) 2026 sofa7320
```

## 免责声明

Euro Truck Simulator 2 是 SCS Software 的商标。本项目与 SCS Software
无隶属关系，也未获得其背书。仓库不包含游戏可执行文件、`.scs` 数据包或
任何游戏资源；使用前请确保你拥有正版游戏。使用本工具的风险由使用者自行承担，
请优先在单人模式下使用。
