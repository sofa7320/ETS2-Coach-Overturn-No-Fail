# ETS2 客车翻覆不作废

[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](LICENSE)

> Euro Truck Simulator 2 客车（Coach）任务中，车辆倾覆后不再强制判定任务失败。
>
> 通过官方 SCS SDK 插件机制自动加载的 DLL，在游戏进程内存中修改 1 个字节；
> **不修改磁盘上的 `eurotrucks2.exe`**，删除 DLL 并重启游戏即可完全恢复。

- 仓库 slug：`ETS2-Coach-Overturn-No-Fail`
- 适用版本：**Euro Truck Simulator 2 1.62.3.3**
- 目标 exe SHA-256：`055EC5343D53BD427DE54B06ECA74937F0D348DBB0C5D71862EDDDCF45E2DB66`
- 成品 DLL SHA-256：`69B4D3B30BCF48F56154FA0948038400796778C6AB56D3796F856FA3EB4CE5FE`
- 许可证：**GNU GPL v3.0**（`GPL-3.0-only`）
- 详细报告：[docs/REPORT.md](docs/REPORT.md)
- 纯文本说明：[使用说明.txt](使用说明.txt)

## 效果

客车任务中车辆翻车后，不再弹出“任务失败”界面，任务继续。
车辆本身仍然处于翻车状态，需要玩家使用游戏自带的复位/救援功能把车拉起。

本工具不修改物理、经济、客车站点、乘客、满意度、奖励、卡车任务，
也不修改游戏 exe、存档或任何 `.scs` 文件。

## 原理

`player_bus_job` 更新函数中有一段硬编码判定：

```asm
1405AC0B8  80 B9 70 04 00 00 00   cmp byte ptr [rcx+0x470], 0   ; “已翻车”标志
1405AC0BF  74 27                  je  0x1405AC0E8               ; 未翻车才跳过失败
```

DLL 在内存中把 `0x74`（`je`）改成 `0xEB`（`jmp`），使翻车时也跳过失败界面调用。
选择与定位不依赖固定地址：通过唯一字符串
`@@bus_job_bus_overturned_text@@` 的 RIP 相对引用、`cmp/je` 结构与失败块结构
共同确认目标；任何校验不通过时只记录日志，不写入任何内存。

## 安装

### 方式一：直接下载成品 DLL

1. 从 [dist/ets2_coach_hook.dll](dist/ets2_coach_hook.dll) 下载，或从 Releases 下载。
2. 关闭游戏。
3. 把 `ets2_coach_hook.dll` 复制到：

   ```
   <游戏目录>\bin\win_x64\plugins\
   ```

   如果 `plugins` 文件夹不存在，请手动创建。
4. 启动游戏，载入存档即可，不需要启动器或注入器。

### 方式二：脚本安装

```powershell
# 在仓库根目录运行；脚本会自动查找 Steam 库中的 ETS2
powershell -ExecutionPolicy Bypass -File .\tools\install.ps1

# 游戏路径特殊时手动指定
powershell -ExecutionPolicy Bypass -File .\tools\install.ps1 -GamePath "D:\SteamLibrary\steamapps\common\Euro Truck Simulator 2"
```

脚本会校验目标 exe 的 SHA-256；不是已分析版本时会拒绝（可用 `-Force` 跳过）。

## 验证是否生效

1. 游戏日志 `game.log.txt` 出现：

   ```
   loading 'ets2_coach_hook' '.../plugins/ets2_coach_hook.dll'
   ```

2. DLL 同目录的 `ets2_coach_hook.log` 出现：

   ```
   RESULT: PATCHED
   ```

   - `mode=1`：同一构建精确匹配；
   - `mode=2`：按语义锚点匹配（版本略有差异但结构一致）。

3. 如果出现下列结果，说明当前 exe 不匹配，DLL 没有写入任何内存：

   ```
   STRING_NOT_FOUND
   REFERENCE_NOT_FOUND
   AMBIGUOUS_REFERENCE
   PATCH_FAILED
   ```

   此时需要针对该版本重新分析。

也可在游戏运行时用只读方式核验目标字节：

```powershell
python .\tools\verify_live_patch.py
```

期望输出 `branch bytes: eb27`。

## 临时禁用与卸载

临时禁用（不删除 DLL）：在 DLL 同目录创建空文件 `ets2_coach_hook.off`，
下次启动跳过补丁。

卸载：

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\uninstall.ps1
```

或直接删除 `plugins\ets2_coach_hook.dll`，重启游戏即恢复原版行为。

## 从源码构建

需要：

- Windows x64
- [Zig](https://ziglang.org/) 0.14.x（`zig` 在 PATH 中，或用 `-Zig` 指定）
- Python 3.x（仅离线测试需要 `pefile`、`capstone`）

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
python .\tests\test_hook.py
```

离线测试需要把游戏自带的 `eurotrucks2.exe` 复制到仓库根目录（不会提交到仓库）。

## 安全设计

1. **宿主校验**：只有主模块名为 `eurotrucks2.exe` 时才操作；其他进程加载只记录 `BAD_HOST`。
2. **语义定位**：字符串引用 + `cmp/je` + 失败块 + 精确签名 + 唯一性，逐项校验。
3. **最小写入**：只改 1 字节（短跳转）；写完恢复页保护并刷新指令缓存。
4. **失败安全**：任何异常都返回错误状态，不猜测地址、不写入。
5. **可逆**：不落盘，删除 DLL 并重启游戏即完全恢复。

## 兼容性

- 仅针对**客车任务**的翻车失败；卡车/挂车任务不经过该分支。
- 极端加速度失败不受影响。
- 仅对 1.62.3.3 做过完整实机验证；其他版本可能语义匹配，也可能安全放弃。
- Convoy 未实测；TruckersMP 等第三方联机未验证。
- 游戏更新后请查看 `ets2_coach_hook.log` 的 `RESULT` 行。

## 仓库结构

```
.
├─ src/ets2_coach_hook/hook.c   DLL 源码
├─ dist/ets2_coach_hook.dll     成品 DLL
├─ 使用说明.txt                 纯文本简要说明
├─ build.ps1                    构建脚本（zig）
├─ tests/test_hook.py           离线单元测试
├─ tools/                       安装/卸载/状态/日志/只读核验
├─ docs/REPORT.md               详细研究报告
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
