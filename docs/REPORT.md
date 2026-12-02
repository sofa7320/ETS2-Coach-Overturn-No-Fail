# 欧洲卡车模拟 2 · 客车翻车任务失败绕过（DLL Hook 版）详细研究报告

| 项目 | 内容 |
|---|---|
| 报告日期 | 2026-12-03 |
| 游戏 | Euro Truck Simulator 2（Steam） |
| 安装路径 | `<游戏目录>` |
| 主程序 | `bin\win_x64\eurotrucks2.exe`，53,747,600 字节 |
| 文件版本 | **1.62.3.3**（`1.62.3.3 (7173c707daa083ad5e30a8dda5d5c1a4791a36ca)`） |
| SHA-256 | `055EC5343D53BD427DE54B06ECA74937F0D348DBB0C5D71862EDDDCF45E2DB66` |
| 最终状态 | **成功**：DLL 随游戏自动加载，运行内存中翻转 1 字节，实机翻车后任务不再失败 |
| 磁盘修改 | **无**。`eurotrucks2.exe` 与安装前逐字节一致（哈希复核通过） |

---

## 0. 执行摘要

1. 客车 DLC 的“翻车 → 任务失败”判定位于 `eurotrucks2.exe` 的
   `player_bus_job` 更新函数内，是一个读取车辆对象 `+0x470` 标志位的条件分支：
   `cmp byte ptr [rcx+0x470],0` + `je`。
2. 本次没有采用“改磁盘 exe”的方案，而是编写了一个 **SCS SDK 插件 DLL**：
   `ets2_coach_hook.dll`。游戏在载入存档时会自动扫描
   `bin\win_x64\plugins\*.dll`，加载它并调用 `scs_telemetry_init`。
3. DLL 在 `DllMain` / `scs_telemetry_init` 中：
   - 校验宿主进程必须是 `eurotrucks2.exe`；
   - 用唯一字符串 `@@bus_job_bus_overturned_text@@` 的 RIP 相对引用来定位目标分支；
   - 校验 `cmp` + `je` + 失败块（引用渐隐文案、以 `call` 结束）结构；
   - 校验已知 9 字节签名 `80 B9 70 04 00 00 00 74 27`；
   - 只在**恰好 1 个候选**时，用 `VirtualProtect` 把内存中的 `0x74`（`je`）改成
     `0xEB`（`jmp`），随后恢复页保护并 `FlushInstructionCache`；
   - 任何一项校验不通过都**不写入任何字节**，并在日志中说明原因。
4. 实机证据链：
   - 游戏日志：`loading 'ets2_coach_hook' ... plugins/ets2_coach_hook.dll`；
   - Hook 日志：`RESULT: PATCHED`，`orig=0x74 new=0xEB`；
   - 运行中游戏进程只读内存：`...C0BF` 处为 `EB 27`（`jmp 0x...C0E8`）；
   - 用户实机把客车开翻后，**没有出现任务失败界面，任务继续**；
   - 退出游戏时游戏日志：`unloaded 'ets2_coach_hook'`，正常卸载。
5. 代价与限制：车辆本身仍会翻，翻车后需要用游戏自带的复位/救援把车拉起来；
   本工具不修改物理、经济、任务数据、UI 或网络同步，只跳过“翻车 → 失败”的
   那一次 UI/流程调用。

---

## 1. 需求与约束

### 1.1 功能需求

- 在客车（Coach）任务中，车辆倾覆（侧翻/翻车）后不再强制结束运输任务。
- 开启游戏后自动生效，不需要每次手动运行注入器。
- 不破坏游戏内的其他内容：卡车任务、客车站点/乘客/满意度/奖励、极端加速度
  失败、物理与存档等都不应受影响。

### 1.2 工程约束

- **安全第一**：不损坏设备、不损坏游戏、不误改无关内存。
- 产物统一放在项目目录；只有为了“自动加载”才向游戏 `plugins` 目录放入一个 DLL。
- 需要进游戏时由用户本人操作；agent 只负责日志/数据的收集与分析。
- 工作结束后给出详尽报告，无论成功与否。

### 1.3 为什么优先选择 DLL Hook 而不是改 exe

- 改磁盘 exe 会让 Steam 校验/游戏更新后静默失效，且用户难以判断当前状态；
- 内存补丁不落盘，游戏退出即恢复，风险更低；
- DLL 可以通过官方插件机制自动加载，满足“开启游戏就工作”；
- 如果以后游戏更新导致布局变化，DLL 可以自动检测并安全放弃，而不是改坏文件。

---

## 2. 环境与样本

### 2.1 目标环境

| 项 | 值 |
|---|---|
| 操作系统 | Windows 11 x64（10.0.26300） |
| CPU | x86_64 处理器（测试机） |
| 内存 | 32 GB（测试机） |
| 游戏启动参数 | `-homedir "<homedir>"`（重要：日志/存档不在默认 Documents） |

### 2.2 样本哈希与版本

| 文件 | 大小 | SHA-256 |
|---|---|---|
| `eurotrucks2.exe`（工作区副本与游戏目录） | 53,747,600 | `055EC5343D53BD427DE54B06ECA74937F0D348DBB0C5D71862EDDDCF45E2DB66` |
| `ets2_coach_hook.dll`（构建并安装） | 189,440 | `69B4D3B30BCF48F56154FA0948038400796778C6AB56D3796F856FA3EB4CE5FE` |

PE 关键字段：

```
ImageBase         0x140000000
AddressOfEntry    0x1439BE310
SizeOfImage       0x39F8000
Machine           0x8664 (x64)
TimeDateStamp     0x6AF6FD2F (1794571567)
DllCharacteristics 0x8160 (DYNAMIC_BASE, NX_COMPAT, GUARD_CF, ...)
```

版本资源：

```
CompanyName     = SCS Software
FileDescription = Euro Truck Simulator 2 - Steam
FileVersion     = 1.62.3.3 (7173c707daa083ad5e30a8dda5d5c1a4791a36ca)
ProductVersion  = 1.62.3.3
```

### 2.3 前期研究复盘（第三方，未包含在仓库）

一份第三方前期研究给出的关键结论（该研究资料未包含在本仓库中）：

- 翻车判定**不在任何 `.sii` 数据文件**中，而是编译进主程序；
- 目标分支在 VA `0x1405AC0BF`，文件偏移 `0x5AB4BF`；
- 原字节 `0x74`（`je`）改为 `0xEB`（`jmp`）后，翻车不再触发失败界面；
- 他们采用“备份 exe + 单字节磁盘补丁 + 特征串校验 + 一键还原”的方案。

该报告中的原始 exe SHA-256（未打补丁版本）为 `055EC534…DB66`，与测试机
`eurotrucks2.exe` 完全一致，说明测试机同样是 1.62.3.3 构建，可以直接沿用其
逆向结论作为交叉验证。

本研究的增量：

| 维度 | 他人方案 | 本方案 |
|---|---|---|
| 修改对象 | 磁盘 exe 文件 | 运行进程内存 |
| 自动生效 | 打补丁后永久生效 | 插件 DLL 随游戏自动加载 |
| 游戏更新 | 需重新打补丁，可能被覆盖 | DLL 语义定位；不匹配则安全放弃 |
| 可逆性 | 需要 `.bak` 还原 | 删除 DLL 并重启即恢复 |
| 校验 | 9 字节特征串 | 特征串 + 字符串引用 + 失败块结构 + 唯一性 |
| 日志 | 脚本输出 | 每次启动写日志，含地址/字节/结果 |

---

## 3. 静态逆向分析

### 3.1 目标字符串与交叉引用

在 `eurotrucks2.exe` 中定位到：

| 字符串 | VA | 文件偏移 |
|---|---|---|
| `@@bus_job_bus_overturned_text@@` | `0x1422B57D8` | `0x22B49D8` |
| `@@bus_job_failed_overturned_fade_text@@` | `0x1422B57F8` | `0x22B49F8` |
| `@@bus_job_extreme_acceleration_text@@` | `0x1422B5870` | `0x22B4A70` |

对翻车文案做 RIP 相对引用（`lea r64, [rip+disp32]`）扫描，唯一命中：

```
VA 0x1405AC0C1   48 8D 05 10 97 D0 01   lea rax, [rip+0x1D09710]  -> 0x1422B57D8
```

对渐隐文案的引用：

```
VA 0x1405AC0D2   48 8D 05 1F 97 D0 01   lea rax, [rip+0x1D0971F]  -> 0x1422B57F8
```

### 3.2 函数边界

用 PE `.pdata`（x64 unwind 表）解析出包含目标分支的函数：

```
函数范围：0x1405AC062 .. 0x1405AC20A（0x1A8 字节）
```

### 3.3 关键反汇编

```
0x1405AC096  4C 8B 05 13 8F 16 03        mov r8, [rip+0x3168F13]     ; 全局对象
0x1405AC09D  49 8B 88 D0 35 00 00        mov rcx, [r8+0x35D0]
0x1405AC0A4  E8 87 45 DD FF              call 0x140380630            ; 运行时状态查询
0x1405AC0A9  84 C0                       test al, al
0x1405AC0AB  75 3B                       jne 0x1405AC0E8             ; 状态不允许检查 -> 跳过
0x1405AC0AD  49 8B 80 B0 31 00 00        mov rax, [r8+0x31B0]
0x1405AC0B4  48 8B 48 18                 mov rcx, [rax+0x18]         ; 玩家车辆对象
0x1405AC0B8  80 B9 70 04 00 00 00        cmp byte ptr [rcx+0x470], 0 ; ← “已翻车”标志
0x1405AC0BF  74 27                       je 0x1405AC0E8              ; ← 未翻车才跳过
0x1405AC0C1  48 8D 05 10 97 D0 01        lea rax, [rip+0x1D09710]    ; @@bus_job_bus_overturned_text@@
0x1405AC0C8  48 89 44 24 60              mov [rsp+0x60], rax
0x1405AC0CD  4C 8D 44 24 60              lea r8, [rsp+0x60]
0x1405AC0D2  48 8D 05 1F 97 D0 01        lea rax, [rip+0x1D0971F]    ; @@bus_job_failed_overturned_fade_text@@
0x1405AC0D9  48 8D 54 24 68              lea rdx, [rsp+0x68]
0x1405AC0DE  48 89 44 24 68              mov [rsp+0x68], rax
0x1405AC0E3  E8 C8 52 38 00              call 0x1409313B0            ; 触发任务失败界面
0x1405AC0E8  ...                         继续后续逻辑（极端加速度检查等）
```

语义：

- `[rcx+0x470]` 是“车辆已翻车”标志，来自运行时物理/碰撞状态，不由任何
  `.sii` 配置决定；
- `je` 的作用是“未翻车则跳过失败触发”；
- 把 `je` 改为无条件 `jmp` 后，翻车时也不会进入失败块，而其余逻辑（包括
  后面的极端加速度判定）仍照常执行。

### 3.4 对照组：极端加速度

同一函数稍后：

```
0x1405AC138  mov rcx, [rax+0x1D58]        ; bus_economy_data 实例
0x1405AC13F  movss xmm2, [rcx+0x16C]      ; failure_acceleration_limit.x
0x1405AC15D  movss xmm2, [rcx+0x170]      ; .y
0x1405AC17D  movss xmm2, [rcx+0x174]      ; .z
...
0x1405AC1CD  lea rax, [@@bus_job_extreme_acceleration_text@@]
0x1405A...   call 0x1409313B0             ; 同一个失败界面函数
```

这说明“翻车失败”使用同一个失败界面函数，但阈值不是数据驱动；因此数据模组
无法解决翻车问题，而代码补丁可以精确命中。

### 3.5 插件自动加载机制

在 exe 中定位到字符串与代码：

| 字符串 | 说明 |
|---|---|
| `%s/plugins` | 插件目录（游戏二进制所在目录下的 `plugins`） |
| `scs_telemetry_init` | 游戏通过 `GetProcAddress` 解析的遥测初始化入口 |
| `scs_telemetry_shutdown` | 遥测关闭入口 |
| `scs_input_init` / `scs_input_shutdown` | 输入 SDK 入口 |
| `loading '%s' '%s'` | 加载日志（名字 + 路径） |
| `unable to find any required function inside '%s'` | DLL 没有必需导出时拒绝 |
| `HKEY_LOCAL_MACHINE\SOFTWARE\SCS Software\%s\Plugins` | 注册表补充插件路径 |

游戏实际日志（本次运行，1.62.3.3s）：

```
00:00:34.116 : loading 'ets2la_plugin'       '.../plugins/ets2la_plugin.dll'
00:00:34.124 : loading 'ets2_coach_hook'     '.../plugins/ets2_coach_hook.dll'
00:00:34.230 : loading 'scs-telemetry'       '.../plugins/scs-telemetry.dll'
00:00:34.232 : loading 'scs_sdk_controller'  '.../plugins/scs_sdk_controller.dll'
00:00:34.236 : loading 'SHETS2Telemetry_x64' '.../plugins/SHETS2Telemetry_x64.dll'
00:00:34.239 : loading 'TSNETS2DataPluginTelemetry' '.../plugins/TSNETS2DataPluginTelemetry.dll'
00:00:34.247 : loading 'TSNETS2Telemetry_x64'       '.../plugins/TSNETS2Telemetry_x64.dll'
```

说明游戏在载入存档时按目录枚举并加载全部 DLL；本 DLL 的插件导出满足其
“至少一个 telemetry/input 入口”的检查，因此被保留并初始化。

> 备注：同一份日志里 `TSNETS2DataPluginTelemetry` 报了
> “Detected unsupported game version … 1.62.3.3s / failed telemetry api
> initialization with result -7”。这是该第三方插件自身只支持 1.61.x 的旧问题，
> 与本 Hook 无关；它发生在本 DLL 加载之后，不影响本 DLL 的加载与补丁。

---

## 4. 方案比较与选型

| 方案 | 原理 | 自动生效 | 风险/成本 | 结论 |
|---|---|---|---|---|
| A. 数据模组 | 改 `.sii` 阈值 | 是 | 翻车判定无数据字段，不可行 | 排除 |
| B. 磁盘单字节补丁 | 改 exe `0x5AB4BF` | 是（永久） | 改动磁盘、更新覆盖、需备份还原 | 可用但不如内存方案 |
| C. 注入器 + 内存补丁 | 外部进程注入 | 否（需手动/启动器） | 需要额外工具，体验差 | 排除 |
| D. 代理 DLL（dinput8/winmm 等） | DLL 劫持 | 是 | 与现有 ReShade/ SnowyMoon 冲突；需转发全部导出；风险高 | 备选 |
| E. 官方 SDK 插件 DLL | `plugins` 目录自动加载 | **是** | 只增加一个 DLL；失败安全；无需改 exe | **采用** |

在 E 方案内部，补丁形式又比较了：

1. **函数入口 detour（MinHook 式）**：需要改写函数序言、维护 trampoline，
   对 1 字节分支来说改动面更大；
2. **失败界面函数 hook**：需要区分两个调用者（翻车、加速度），依赖返回地址，
   更脆弱；
3. **条件跳转就地改写**：只改 1 字节，语义等价于“无条件跳过失败块”，
   与前期研究验证过的方案一致，影响面最小。

最终采用 **E + 3**：官方插件 DLL 承载，运行时把 `je` 改为 `jmp`。

---

## 5. DLL 设计与实现

### 5.1 总体结构

```
eurotrucks2.exe 启动
   │
   ├─ 载入存档
   │    └─ 扫描 bin\win_x64\plugins\*.dll
   │         ├─ LoadLibrary(ets2_coach_hook.dll)
   │         │    └─ DllMain(DLL_PROCESS_ATTACH)
   │         │         ├─ 校验宿主 = eurotrucks2.exe
   │         │         ├─ 定位/校验/打内存补丁
   │         │         └─ 写 ets2_coach_hook.log
   │         └─ GetProcAddress(scs_telemetry_init)
   │              └─ scs_telemetry_init() -> 记录结果并返回 0
   │
   └─ 游戏中每帧执行 player_bus_job 更新
        └─ 0x1405AC0BF: EB 27 -> 翻车时直接跳到 0x1405AC0E8
```

### 5.2 导出接口

```c
__declspec(dllexport) unsigned int scs_telemetry_init(unsigned int version, const void *params);
__declspec(dllexport) void scs_telemetry_shutdown(void);
```

- 返回 `SCS_RESULT_ok`（0），确保游戏保留插件；
- 不注册任何遥测回调，不碰遥测数据；
- 游戏传入的 `sdk_version` 本次为 `65537`（`0x10001`，SDK 1.1 接口），本 DLL
  不依赖该版本号，仅记录到日志。

### 5.3 宿主校验

```c
GetModuleFileNameW(NULL, path, ...);   // 主模块（exe）路径
name_is_game(path);                    // 不区分大小写比较 eurotrucks2.exe
```

不是游戏进程时：

- `DllMain` 不执行补丁；
- `scs_telemetry_init` 只记录 `RESULT: BAD_HOST`；
- 绝不触碰任何内存。

这条规则保证：杀毒软件扫描、Python 单元测试、其他程序误加载 DLL 时都安全。

### 5.4 内存中的定位算法

不依赖固定地址，按以下顺序定位：

1. **找字符串**：在模块所有已映射节中查找
   `@@bus_job_bus_overturned_text@@\0`，得到 `string_rva`；
2. **找引用**：扫描可执行节中的 REX.W `lea r64,[rip+disp32]`，计算目标 VA，
   收集所有指向该字符串的引用；
3. **校验分支**：对每个引用地址 `L`：
   - `L-2` 处是 `0x74`（短 `je`）或 `0xEB`（已补丁），或者
   - `L-6` 处是 `0F 84`（近 `je`），或者 `E9 ... 90`（已补丁的近跳转）；
   - `L-9` 起 7 字节必须是 `80 /7 ib` 且 `imm8==0`（`cmp r/m8, 0`），
     允许任意基址寄存器与任意 `disp32`；
   - 计算 `je` 目标，必须落在 `L+7` 之后 0x100 字节内、可执行节内；
   - `L+7 .. je_target` 之间必须存在一条 `E8 rel32` 调用，且其结束地址
     恰好等于 `je_target`；
   - 如果找到了渐隐文案字符串，失败块内必须存在指向它的 `lea`。
4. **唯一性**：合法候选必须恰好 1 个；多于 1 个直接放弃（`AMBIGUOUS`）；
5. **精确签名**：再校验 9 字节
   `80 B9 70 04 00 00 00 74 27` 全模块只出现 1 次且位于同一位置；
   若签名不匹配但语义校验通过，则按 `mode=2`（未知构建）继续，并在日志标注；
6. **已补丁检测**：如果分支字节已经是 `0xEB`/`0xE9`，记录 `ALREADY_PATCHED`，
   不重复写。

### 5.5 写入

```c
VirtualProtect(p, len, PAGE_EXECUTE_READWRITE, &old);
p[0] = 0xEB;                                  // 短 je -> 短 jmp，位移 0x27 不变
FlushInstructionCache(GetCurrentProcess(), p, len);
VirtualProtect(p, len, old, &tmp);
```

- 短跳转：只改 1 字节，`EB 27` 与 `74 27` 的目标完全一致；
- 近跳转（未来构建）：`0F 84 rel32` → `E9 rel32' + 90`，共 6 字节，
  其中第 6 字节填 `NOP` 保持后续指令对齐；
- 写入后恢复原始页保护；
- `VirtualProtect` 失败 → `PATCH_FAILED`，不写入。

### 5.6 日志

日志位置：DLL 同目录 `ets2_coach_hook.log`（即游戏 `plugins` 目录）。

每次加载写两类记录：

```
event=dllmain / event=scs_telemetry_init
image base=0x7FF7703A0000 size=0x39F8000 timestamp=0x6AF6FD2F
host=E:\...\eurotrucks2.exe
overturn_string_rva=0x22B57D8 fade_string_rva=0x22B57F8 lea_refs=1
cmp_rva=0x5AC0B8 struct_disp=0x470 branch_rva=0x5AC0BF branch_len=2
je_target_rva=0x5AC0E8 orig=0x74 new=0xEB exact_sig_hits=1 mode=1
RESULT: PATCHED
```

`scs_telemetry_shutdown` 也会记录一行，便于确认游戏正常卸载插件。

### 5.7 开关与卸载

- `.off` 开关：在 DLL 同目录创建空文件 `ets2_coach_hook.off`，下次启动
  `ensure_patch()` 检测到后直接返回 `DISABLED_BY_FLAG`，不写内存；
- 删除 DLL：游戏重启后插件不再加载，内存补丁自然不存在；
- `tools/install.ps1` / `tools/uninstall.ps1` 封装了以上操作。

### 5.8 构建

- 编译器：`zig cc 0.14.1`，目标 `x86_64-windows-gnu`；
- 命令见 `build.ps1`；
- 产物：
  - `build/ets2_coach_hook.dll`（release）
  - `build/ets2_coach_hook_test.dll`（带离线测试导出）
- DLL 导入：`KERNEL32.dll` + UCRT API set（`api-ms-win-crt-*`，Windows 10/11
  自带）；没有额外第三方运行库依赖。

---

## 6. 安全设计与失败模式

### 6.1 设计原则

1. **能不动就不动**：只写 1 个字节；不 patch 磁盘、不写注册表、不改存档、
   不改物理/经济数据；
2. **先验证再写**：字符串、引用、cmp、je、失败块、唯一性、签名，全部通过才写；
3. **失败即放弃**：任何一步异常都返回错误状态，绝不“猜一个地址”去写；
4. **最小宿主**：只在 `eurotrucks2.exe` 主模块上工作；
5. **可逆**：删除 DLL / 重启游戏即可恢复。

### 6.2 状态机

| 状态 | 含义 | 是否写内存 |
|---|---|---|
| `PATCHED` | 定位并写入成功 | 已写 1 字节 |
| `ALREADY_PATCHED` | 分支已经是 `jmp` | 否 |
| `STRING_NOT_FOUND` | 找不到翻车文案 | 否 |
| `REFERENCE_NOT_FOUND` | 找不到/校验失败的唯一引用 | 否 |
| `AMBIGUOUS_REFERENCE` | 合法候选多于 1 个 | 否 |
| `BAD_IMAGE` | PE 头异常 / 非 x64 | 否 |
| `PATCH_FAILED` | `VirtualProtect` 失败 | 否 |
| `BAD_HOST` | 不是 `eurotrucks2.exe` | 否 |
| `DISABLED_BY_FLAG` | 检测到 `.off` | 否 |

### 6.3 失败安全测试（离线）

`tests/test_hook.py` 把真实 `eurotrucks2.exe` 按 PE 节布局映射到私有内存，
调用与正式 DLL **完全相同**的扫描/补丁函数，验证：

| 用例 | 输入 | 期望 | 结果 |
|---|---|---|---|
| 1 正常镜像 | 原始 exe | `PATCHED`，仅 `0x5AC0BF` 一字节变化 | PASS |
| 2 重复执行 | 已打补丁镜像 | `ALREADY_PATCHED`，不再变化 | PASS |
| 3 磁盘已补丁 | 分支预置 `EB` | `ALREADY_PATCHED` | PASS |
| 4 文案缺失 | 改坏字符串 | `STRING_NOT_FOUND`，零写入 | PASS |
| 5 失败块损坏 | NOP 掉 `call` | `REFERENCE_NOT_FOUND`，零写入 | PASS |
| 5b 未知位移 | `[rcx+0x478]` 替代 `0x470` | 语义模式 `mode=2` 仍正确打补丁 | PASS |
| 6 垃圾镜像 | 4KB 非 PE 数据 | `BAD_IMAGE`，零写入 | PASS |

测试输出见 `docs/evidence/offline-tests.txt`。

### 6.4 定位耗时

离线对完整镜像重复执行“扫描 + 定位 + 补丁”20 次：

```
min 71.24 ms  avg 73.86 ms  max 76.93 ms
```

说明 DLL 在游戏加载存档时的额外延迟约 0.07 秒，可忽略；游戏日志里其他插件
的加载时间也证明了没有明显卡顿。

---

## 7. 实机验证

### 7.1 自动加载

游戏日志（`<homedir>\Euro Truck Simulator 2\game.log.txt`）：

```
00:00:34.124 : loading 'ets2_coach_hook'
    'E:/SteamLibrary/steamapps/common/Euro Truck Simulator 2/bin/win_x64/plugins/ets2_coach_hook.dll'
00:00:35.951 : [ets2la_plugin] Detected matching game version: Euro Truck Simulator 2 1.62.3.3s
```

### 7.2 Hook 日志

```
[2026-12-03 01:25:14] event=dllmain sdk_version=0 version=1.0.0
[2026-12-03 01:25:14] image base=0x7FF7703A0000 size=0x39F8000 timestamp=0x6AF6FD2F
[2026-12-03 01:25:14] host=<游戏目录>\bin\win_x64\eurotrucks2.exe
[2026-12-03 01:25:14] overturn_string_rva=0x22B57D8 fade_string_rva=0x22B57F8 lea_refs=1
[2026-12-03 01:25:14] cmp_rva=0x5AC0B8 struct_disp=0x470 branch_rva=0x5AC0BF branch_len=2
[2026-12-03 01:25:14] je_target_rva=0x5AC0E8 orig=0x74 new=0xEB exact_sig_hits=1 mode=1
[2026-12-03 01:25:14] RESULT: PATCHED
[2026-12-03 01:25:16] event=scs_telemetry_init sdk_version=65537 version=1.0.0
...
[2026-12-03 01:25:16] RESULT: PATCHED
[2026-12-03 01:32:51] scs_telemetry_shutdown
```

说明：

- `event=dllmain` 证明 DLL 确实被游戏自动加载（不是手动注入）；
- `event=scs_telemetry_init` 证明游戏识别并初始化了插件；
- `RESULT: PATCHED` 出现两次是设计行为：DllMain 先完成补丁，init 只是再次
  确认（幂等），实际内存只写了一次；
- `scs_telemetry_shutdown` 证明退出时插件被正常卸载。

### 7.3 运行中内存只读核验

工具：`tools/verify_live_patch.py`（只 `OpenProcess(PROCESS_VM_READ)` +
`ReadProcessMemory`，不写任何内存）。

游戏运行期间输出：

```
pid=17484 base=0x7FF7703A0000 size=0x39F8000
...
0x7FF77094C0BF  eb27   jmp 0x7ff77094c0e8  <== branch
branch bytes: eb27 (expected eb27 if patched)
string: b'@@bus_job_bus_overturned_text@@'
```

对应 RVA：

```
0x7FF77094C0BF - 0x7FF7703A0000 = 0x5AC0BF
```

即目标分支在**正在运行的游戏进程**中确实已经是 `EB 27`，而不只是 DLL 日志
声称成功。

### 7.4 用户实机翻车测试

测试方式：由用户本人操作，接客车（Coach）任务，正常驾驶并故意把车开翻。

用户的确认结果：

> **成功：翻车后任务没失败。**

游戏日志中的相关记录：

```
00:05:34.720 : [Bus job selection]: from 'city.frankfurt'
00:06:13.239 : [Bus job selection]: from 'city.frankfurt'
00:06:13.239 : [Bus job selection]: from 'city.frankfurt'
```

翻车后未出现 `Job failed due to ... overturned` 相关失败记录；退出时插件正常
卸载：

```
00:08:52.815 : unloaded 'ets2_coach_hook'
```

结合 7.2/7.3 的内存证据，可以判定：

1. 翻车判定分支已被绕过；
2. 任务没有因翻车被结束；
3. 车辆仍可被游戏内复位/救援拉起并继续任务（用户已按提示操作）。

> 日志中 `Something went wrong with this configuration bus_job` /
> `attribute not handled ... bus_job.market` 等是用户现有模组/数据与 1.62
> 任务系统的兼容性警告，在补丁生效前就已存在，与本 Hook 无关；本次测试中
> 客车任务仍可正常接取与进行。

---

## 8. 兼容性与风险

| 场景 | 影响 |
|---|---|
| 单人游戏 | 正常；翻车不再终止任务 |
| 客车/旅游客运 | 站点、乘客、满意度、奖励逻辑不变 |
| 卡车/挂车任务 | 不经过该分支，完全不受影响 |
| 极端加速度失败 | 不受影响（只跳过翻车那一支） |
| Convoy（官方联机） | 补丁只在本地客户端内存；各端独立判定，未实测 |
| TruckersMP 等第三方联机 | 未验证；第三方客户端可能校验主程序/插件 |
| 游戏更新 | 语义定位可适配地址漂移；布局变化过大时主动放弃并在日志说明；不会误写 |
| Steam 完整性校验 | 不涉及 exe 文件，不会因校验而“失效”；DLL 在 plugins 目录，校验通常不检查 |
| 杀毒/反作弊 | DLL 无签名、只做内存补丁；某些反作弊可能不喜欢，但 ETS2 单人无此问题 |
| 现有 ReShade/SnowyMoon/ETS2LA 插件 | 不冲突；本 DLL 使用独立的插件入口，不替换任何现有 DLL |

---

## 9. 使用说明

### 9.1 当前状态

已安装：

```
<游戏目录>\bin\win_x64\plugins\ets2_coach_hook.dll
```

正常启动游戏、载入存档即可，无需任何额外操作。

### 9.2 安装 / 卸载

```powershell
# 安装（会校验 exe 哈希；只复制 DLL）
powershell -ExecutionPolicy Bypass -File .\tools\install.ps1

# 卸载（删除 DLL 与 .off 开关；保留日志）
powershell -ExecutionPolicy Bypass -File .\tools\uninstall.ps1
```

### 9.3 临时禁用

在 DLL 同目录创建空文件：

```
ets2_coach_hook.off
```

下次启动跳过补丁；删除该文件恢复。

### 9.4 查看日志

```powershell
# 一键收集 hook 日志 + 游戏日志（自动识别 -homedir）
powershell -ExecutionPolicy Bypass -File .\tools\collect_logs.ps1
```

关键日志位置：

- Hook：`...\bin\win_x64\plugins\ets2_coach_hook.log`
- 游戏：`<homedir>\Euro Truck Simulator 2\game.log.txt`
  （因为启动参数是 `-homedir "<homedir>"`）

### 9.5 重新构建

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
python tests\test_hook.py
```

依赖：Zig 0.14.x（`zig` 在 PATH 中，或 `build.ps1 -Zig <path>`）、
Python 3.x（离线测试需 `pefile`、`capstone`）。

---

## 10. 局限与未验证事项

1. 只做了 **1 次** 用户实机翻车测试；未覆盖所有客车车型、所有任务类型、
   所有翻车姿态（例如连续翻滚、翻车后继续翻滚）。
2. **Convoy** 未实测；理论上是本地 UI/流程分支，但联机同步行为需要进一步验证。
3. **TruckersMP** 未验证。
4. 游戏后续版本：语义定位是版本自适应的，但失败块/寄存器分配若大幅变化，
   DLL 会安全放弃；需要重新分析并更新锚点。
5. DLL 使用 UCRT API set（Windows 10/11 自带）；在更老的 Windows 上可能
   需要静态 CRT 版本。
6. 本工具不改变物理：翻车后车辆仍是翻的，必须用游戏内复位/救援；若游戏
   在“复位”时另有失败判定，本工具不会覆盖（本次测试未出现）。
7. DLL 未做代码签名；如果安全软件拦截，需要手动加入信任。
8. 用户现有模组/数据产生的 `bus_job` 兼容性警告仍然存在，属于独立问题。

---

## 11. 产物清单

| 路径 | 说明 | SHA-256 |
|---|---|---|
| `dist/ets2_coach_hook.dll` | **成品 DLL**（直接复制到 plugins 使用） | `69B4D3B30BCF48F56154FA0948038400796778C6AB56D3796F856FA3EB4CE5FE` |
| `使用说明.txt` | 纯文本简要使用说明 | — |
| `src/ets2_coach_hook/hook.c` | DLL 源码 | 见文件 |
| `build.ps1` | zig 构建脚本 | — |
| `tests/test_hook.py` | 离线单元测试 | — |
| `tools/install.ps1` / `uninstall.ps1` / `status.ps1` | 安装 / 卸载 / 状态 | — |
| `tools/snapshot_state.ps1` / `collect_logs.ps1` | 状态快照 / 日志收集 | — |
| `tools/verify_live_patch.py` | 运行中进程只读核验 | — |
| `docs/REPORT.md` | 本报告 | — |
| `docs/evidence/` | 脱敏后的测试输出、哈希与关键日志 | — |
| `LICENSE` | GNU GPL v3.0 许可证全文 | — |

---

## 12. 结论

本次工作完成了“**不改游戏 exe、随游戏自动加载、只在内存中绕过客车翻车任务失败**”
的目标：

- 通过官方 SCS SDK 插件机制实现自动加载，用户不需要启动器或手动注入；
- 通过“字符串引用 + 分支结构 + 失败块 + 精确签名 + 唯一性”的多重校验，
  把误写风险降到最低；
- 通过运行中进程只读核验，证明补丁确实落在正确的指令上；
- 通过用户实机翻车测试，确认任务不再因翻车失败；
- 整个过程中游戏 exe 未被修改（哈希一致），删除 DLL 即可完全恢复。

后续如需扩展（例如同时绕过“极端加速度失败”或适配未来版本），可以在此
DLL 上增加新的语义锚点，而不必再改磁盘文件。

---

## 13. 参考

- 第三方前期研究《ETS2_客车DLC_翻车任务失败绕过_详细研究报告》（未包含在仓库中）
  （前期磁盘补丁研究，提供地址、特征串与数据侧排查结论）。
- SCS Software Telemetry SDK 插件加载说明（第三方转载）：
  “The game loads all plugins found by … gathering all libraries from
  `plugins` subdirectory of the directory containing the game binary …”
  <https://github.com/gitter-badger/ets2-sdk-plugin/commit/7a7f8585d58b9cb94ecaf88d27af176d5e70a8e7>
- RenCloud / truckermudgeon `scs-sdk-plugin`：
  <https://github.com/truckermudgeon/scs-sdk-plugin>
- SCS `.scs` HashFS v2 格式（前期研究使用）：
  <https://github.com/Wilps93/scs_tools/blob/main/FORMAT.md>

---

## 附录 A：原始 Hook 日志（本次测试）

见 `docs/evidence/hook-log.txt`。

## 附录 B：离线测试完整输出

见 `docs/evidence/offline-tests.txt`。

## 附录 C：运行中内存核验输出

见 `docs/evidence/live-memory.txt`。

## 附录 D：最终游戏日志关键行

见 `docs/evidence/game-log-lines.txt`。

## 附录 E：哈希与版本

见 `docs/evidence/hashes.txt`。
