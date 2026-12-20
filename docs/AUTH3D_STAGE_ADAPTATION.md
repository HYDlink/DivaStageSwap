# 跨曲舞台切换 · Auth3D（A3DA）适配总文档

> 最后更新：2026-12-20
> 适用范围：`DivaStageSwap`（Windows x64 / PC 1.03 `DivaMegaMix.exe`，`TimeDateStamp=1666920875`、`SizeOfImage=602353664`）。
> 本文是**跨曲换舞台后所有 A3DA / Auth3D 适配策略、PC 1.03 内存布局、全库普查事实与独立模块架构的唯一事实源**。后续上下文压缩或新对话接手 Auth3D 适配工作前，先读本文。

---

## 1. 权威参考源码与共用文档（本地只读归档）

- **跨项目共用 Auth3D 参考文档（格式、插值/外推公式、PC 1.03 运行期内存布局与全库实测分布）**：
  - [../../shared/docs/AUTH3D_A3DA_REFERENCE.md](../../shared/docs/AUTH3D_A3DA_REFERENCE.md)
- **PD_Tool（korenkonder 出品，A3DA 文件结构与插值权威实现）**：
  - 本地路径：`../shared/thirdparty/PD_Tool/`
  - 结构定义：`../shared/thirdparty/PD_Tool/KKdBaseLib/Auth3D.cs`、`KKdBaseLib/KF.cs`
  - 插值算法：`../shared/thirdparty/PD_Tool/KKdBaseLib/Interpolation/A3DAI.cs`、`KKdBaseLib/A3DAKey.cs`、`KKdMainLib/A3DA.cs`
- **ReDIVA（引擎运行期数据结构语义对照，不可照抄 RVA/偏移）**：
  - `../shared/thirdparty/ReDIVA/src/CRE/auth_3d.hpp`、`auth_3d.cpp`
- **PC 1.03 偏移事实源与离线校验**：
  - [src/native_layout.h](../src/native_layout.h)、[tests/hook_site_check.cpp](../tests/hook_site_check.cpp)、[docs/RE_PC103_STAGE.md](RE_PC103_STAGE.md)

---

## 2. 问题本质：为什么跨曲换舞台必须适配 A3DA？

DIVA 的一个 3D 舞台由两层资产组成：
1. **静态舞台壳（`stage_data.bin` + `objset/stg*.farc`）**：由 `TaskStage::disp` 直接绘制 `object_ground`、`object_ring`、`object_sky`、`object_reflect`、`object_refract`，**没有自身时间轴**。
2. **场景 Auth3D（`.a3da` 文件，由 `pv_field.txt` 的 `auth_3d_list` / `light` 驱动）**：美术在 Maya / Softimage 制作并导出的 60fps 3D 动画场景，**拥有完全独立于 DSC 的时间线与 Fcurve 关键帧**（控制每个物件的 `visibility`、`trans`、`rot`、`scale`、贴图切换/UV 滚动、材质发光、甚至灯光与后处理）。

全库 `stage_data.bin` 共 1023 个舞台中，有 **664 个舞台 `object_sky == -1`**（没有静态天空盒）；许多舞台连天空球、海面、主地板或主建筑都打包在 `.a3da` 里。换舞台时必须携带目标舞台的常驻 `.a3da` 才能呈现完整场景。

但原曲 `.a3da` 是严丝合缝卡着**原曲整首歌的时间线、切舞台节奏和镜头切点**写死的。跨曲循环播放（`set_looped(true)`）后，必然触发四类冲突：
- **切子舞台隐身冲突**：原曲在某时刻切到另一子舞台，总控 `.a3da`（如 `*_EFF_SI_*`）便将当前舞台的天空/海面 `visibility` 置 `0` → 播到一半背景突然变黑，过几秒又突然亮回（实机典型案例：`PV045 Dear → STGPV612S01`，第 3762 帧 / 62.7s 首次变黑，整曲约 46% 时长黑天）。
- **同曲跨子舞台共享归属冲突**：多舞台曲常把所有子舞台的天空/海面塞进主舞台命名的总控 `.a3da`（如 `STGPV612S03` 使用 `STGPV612S01_EFF_SI_001`），严格按目标舞台前缀匹配会直接漏带，且 `S03` 物件在第 0 帧默认 `visibility = 0`。
- **卡原曲切镜点的单帧瞬移/猛转冲突**：原曲在切镜那一帧把天空球/云层/海面 1 帧瞬移几百米或旋转几十~近 300 度以微调构图；换到别的歌后落在平稳镜头中段，表现为“云层缓慢平移着，突然啪一下瞬移跳变”（实机典型案例：`STGPV612S01_EFF_SKY01` 平时 `-0.19°/s` 慢飘，但在 10 余个时间点出现 `±200~704m` 位移跳变与 `29°~292°` 单帧猛转）。
- **其他原曲绑定机关**：土法隐藏（1 帧甩到 `y = ±500~1000m` 或 `scale = 0`）、`ObjectHRC` 骨骼节点开关、`tex_pat` 屏幕/昼夜切换、场景 `.a3da` 夹带 `light`/`fog`/`post_process` 等。

---

## 3. 全库 A3DA 普查数据（基础包实测，2026-12-20）

扫描 `artifacts/preview-data/pv_field.txt`（710 个非 2D 舞台 → 403 个携带场景 Auth3D，涉及 538 个独立 `.a3da`，其中磁盘已解包 499 个）：

| 特征类别 | 命中 `.a3da` 数 | 典型样例与说明 |
| --- | ---: | --- |
| 整曲级长动画（`play_control.size >= 3600f` / 60s） | **205** | 按原曲整首节奏编排，非短循环环境动画 |
| `visibility` 0↔1 开关跳变 | **124** | 含多舞台总控（`STGPV612S01_EFF_SI_001`、`STGPV613S01_EFF_SI_000`、`STGPV604S01_EFF_SI_000`、`STGD2PV061S02_EFF_002` 等）与单舞台道具/背景切换 |
| 1–2 帧位置瞬移（`trans` ≥ 5m） | **70** | 天空/海面切镜移位（`STGPV612S01`、`STGPV613S01`、`STGPV610S01`）及土法隐藏（`STGPV234S01`/`238S01`/`242S01`/`261S01` 甩到 `y=±500~1000m`） |
| 1–2 帧角度猛转（`rot` ≥ 11°） | **76** | `STGPV612S01_EFF_SKY01` 单帧转 292°、`STGPV613S01_EFF_SKY/CLOUDE` 单帧转 29° 等 |
| 缩放到 0 藏/现（`scale` 0↔1） | **33** | `STGPV253S06` 烟花、`STGPV638S01`、`STGPV263S12` 建筑、`STGPV228S04` 3D 歌词 |
| 贴图切换（`tex_pat`） | **58** | 大屏画面/水面/日夜贴图随原曲切换 |
| 场景 `.a3da` 夹带 `fog`/`post_process`/`light` | **1** | 仅 `STGPV638S01_EFF_003` 夹带 `light`（无 `fog`/`post_process`） |

专项复核（扩展至全库 1723 份已解包舞台场景 `.a3da`）：
- **天空/云/海面单帧瞬移对象**：基础包 72 个对象（涉及 `STGPV612S01/S03`、`STGPV613S01`、`STGPV610S01`、`STGPV238S01`、`STGPV242S01`、`STGPV435S04`、`STGPV740S05`、`STGPV253S06` 等）。
- **多舞台总控场景（`>=2` 子舞台前缀）**：`STGPV612S01_EFF_SI_001/002`、`STGPV613S01_EFF_SI_000`、`STGPV604S01_EFF_SI_000`、`STGD2PV061S02_EFF_002/003`、`STGD2PV055S01_EFF_001`、`STGPV435S05_EFF_001`、`STGPV736S01_EFF_102`。
- **互补双天空/多背景轮换（严禁误改）**：`STGPV239S01_EFF_001`（5 块背景无缝互补，缺口 0%）、`STGPV642S01_EFF_002`（`SKY_A + SKY_B` 互补，缺口 0%）、`STGPV642S03_EFF_002`（玻璃舞台/飞船互补）。
- **土法远移切换（`trans` 甩到 `±500~10000m`）**：全库天空/云/海面共 36 条轨道，部分属成对昼夜互补切换（如 `STGPV238S01_SKY_DAY3/NIGHT3` 在 `0 ↔ 500m` 互换、`STGPV234S01_SKY1/SKY2` 在 `-1000 ↔ 0m` 互换），不得把互补对全部锁到原点导致重影。
- **欧拉角过零（`mod 2π`）与 `EPType`**：全库存在 5933 处 `359°→1°` 假跳变（含 `STGPV638S01_EFF_003/005`）；`STGPV612S01_EFF_SKY01.rot.y` 带 `ep_type_post = 1 (Linear)`，`STGPV740S05` 云层带 `(3,3) CycleOffset`。
- **词边界命名陷阱**：简单子串 `_SKY`/`_SEA` 会误中 `STGPV253S06_EFF_FIRE_SKYBLUE`（天蓝烟花）与 `STGPV253S05_SEARCHLIGHT`（探照灯），必须按词边界匹配。
- **零/极低频项核实**：1723 份舞台 `.a3da` 中，天空/云/海面 `scale -> 0` 为 **0 例**、Hold 长间隔 `trans/rot` 跳变为 **0 例**、`event / camera_auxiliary / fog / dof` 为 **0 份**；`tex_transform`（443 份）与 `material_list` 属于应保留的舞台动态。

---

## 4. PC 1.03 运行期内存布局（已静态反汇编 + `HookSiteCheck` 核对）

全部定义在 [src/native_layout.h](../src/native_layout.h)，经 `llvm-objdump` 反汇编核对并写入启动特征字节校验（特征不符时自动降级停用，不影响基础换舞台）：

### 4.1 `Auth3dManager` 场景槽位数组
- 基址：`base + 0x14AC188`（`kAuth3dScenes`），共 `0x100`（256）槽，步长 `0xC90`（`0x2E16E8` 核对）。
- 句柄映射：`slot = handle & 0x7FFF`，先校验 `handle >= 0 && slot < 0x100` 且 `Scene.my_handle (+0x004) == handle`。

### 4.2 `auth_3d_detail::Scene`（步长 `0xC90`）
| 偏移 | 类型 | 语义 | 校验指令 |
| --- | --- | --- | --- |
| `+0x000` | `int32_t` | `M_uid` | — |
| `+0x004` | `int32_t` | `my_handle` | `0x2E16FB` |
| `+0xB50/+0xB58` | `Object*` | `std::vector<Object> object_holder`（begin/end，步长 `0xC40`） | `0x2DCC3A / 0x2E037C` |
| `+0xB68/+0xB70` | `Object**` | `std::vector<Object*> object_list`（根对象指针） | `0x2E0EA0` |
| `+0xBB0/+0xBB8` | `HierarchyObject**` | `object_hrc_list`（待按需核对内部偏移） | `0x2E0F08` |
| `+0xBE0/+0xBE8` | `MultiHierarchyObject**` | `m_object_hrc_list`（待按需核对内部偏移） | `0x2E0F58` |
| `+0xC70` | `int32_t` | `load_state`（`0` 未加载、`1` 加载中、`2` 就绪 `S_DONE`） | `0x2E0192 / 0x2E0B09` |

### 4.3 `auth_3d_detail::Object`（步长 `0xC40`，`0x2DCC51 / 0x2E03EF` 核对）
`ModelTransform` 位于 `+0x000`（`0x2CF380 ModelTransform::get` 核对，每条 `Fcurve` 占 `0x48` 字节）：

| 偏移 | 类型 | 语义 | 校验指令 |
| --- | --- | --- | --- |
| `+0x000` | `mat4` | `model_transform.matrix` | `0x2DEF50` |
| `+0x040 / +0x088 / +0x0D0` | `Fcurve[3]` | `fcurve_scale.x / y / z` | `0x2CF397..0x2CF3BD` |
| `+0x118 / +0x160 / +0x1A8` | `Fcurve[3]` | `fcurve_rotation.x / y / z` | `0x2CF3DD..0x2CF411` |
| `+0x1F0 / +0x238 / +0x280` | `Fcurve[3]` | `fcurve_translation.x / y / z` | `0x2CF431..0x2CF465` |
| `+0x2C8` | `Fcurve` | `fcurve_visibility` | `0x2CF485` |
| `+0x310 / +0x31C / +0x328` | `vec3[3]` | 当前帧 `scale / rotation / translation` | `0x2CF3E7..0x2CF48F` |
| `+0x334` | `uint8_t` | 当前帧 `visibility`（`comiss xmm0, 0.5f; setae`） | `0x2CF4B0 / 0x2DEF72` |
| `+0xAF8` | `std::string` | `name`（MSVC 32 字节 SSO） | `0x2DDF68` |
| `+0xB18` | `std::string` | `uid_name`（查 `obj_db` 的对象名） | `0x2D97BF -> 0x466A00` |
| `+0xB38` | `std::string` | `parent_name` | `0x2DDF50` |
| `+0xC08 / +0xC10` | `Object**` | `child_object_list` | `0x2DEEE1` |
| `+0xC38` | `uint32_t` | `obj_uid`（`object_info`） | `0x2D983A / 0x2DCC46` |

### 4.4 `auth_3d_detail::Fcurve`（步长 `0x48`，`0x2CD590 Fcurve::get` 核对）
| 偏移 | 类型 | 语义 | 说明 |
| --- | --- | --- | --- |
| `+0x00` | `int32_t` | `m_type` | `0=STATIC_0`、`1=STATIC_DATA`、`2=LINEAR`、`3=HERMITE`、`4=NO_INTERP(Hold)` |
| `+0x04` | `float` | `m_static_value` | `m_type == 1` 时直接返回（`0x2CD79F`） |
| `+0x08` | `float` | `m_max_frame` | 最大帧 |
| `+0x0C / +0x10` | `int32_t[2]` | `m_ep_type_pre / post` | Pre/Post Infinity（`0=Const, 1=Linear, 2=Cycle, 3=CycleOffset`） |
| `+0x14 / +0x18` | `float[2]` | `m_frame_delta / m_value_delta` | CycleOffset 增量 |
| `+0x20..+0x37` | `std::vector<KeyData>` | `m_key_data_list` | **严禁由本 Mod 分配/释放/resize** |
| `+0x38` | `size_t` | `m_key_data_size` | 关键帧个数（`0x2CD5CD`） |
| `+0x40` | `KeyData*` | `m_key_data_ptr` | 指向 `m_key_data_list.data()`，每项 `0x10` 字节 `{float frame, value, l_slope, r_slope}`（`0x2CD5E2`） |

### 4.5 内存修改铁律（防跨 CRT 崩溃）
- 本 Mod 使用静态 CRT（`/MT`），**绝不允许对游戏 `std::vector` 做 `push_back`/`clear`/`resize`/释放**。
- 安全修补方式仅限两类：
  1. **切换为静态值**：原地写 `m_type = 0` 或 `1`、`m_static_value = val`（保留 `m_key_data_list` 指针与容量原封不动，待游戏卸载时自行释放）。
  2. **原地修补现有关键帧数据**：仅改写 `m_key_data_ptr[0..m_key_data_size-1]` 内部的 `value / l_slope / r_slope` 浮点数，不增删帧、不改指针。
- 所有读写必须放在 POD-only `__try / __except` 包装函数中（遵守 MSVC SEH 规则，避免 `C2712`）。

---

## 5. 独立模块架构

为了避免 A3DA 适配逻辑散落在 `stage_policy.cpp` 和 `native_hooks.cpp` 里，全部 Auth3D 适配统一归口到两个独立模块（两层职责清晰解耦）：

| 模块文件 | 所属静态库 | 职责边界 |
| --- | --- | --- |
| `src/auth3d_adapter.h`<br>`src/auth3d_adapter.cpp` | `stage_swap_core`（纯逻辑，零 Windows 依赖） | 1. 舞台前缀/子舞台归属解析（`ExtractStagePrefix`、`ExtractPvSubStageStem`）与词边界天空/云/海面判定（`IsSkyEnvObjectName`）<br>2. 目标舞台常驻 Auth3D 筛选（`SelectTargetStageAuth3d`，支持同曲跨子舞台共享与变体回退）<br>3. A2：携带场景显隐修补决策（`PlanCarriedSceneVisibility`）<br>4. A3：天空/云层/海面运动防瞬移与去跳变展开决策（`PlanCarriedSceneMotionSmoothing`，含 `mod 2π` 过零保护、Hermite 切线压平、`CycleOffset` `valueDelta` 同步、成对昼夜远移天空保护） |
| `src/auth3d_runtime_patch.h`<br>`src/auth3d_runtime_patch.cpp` | `stage_swap_ui`（运行时，封装 PC 1.03 内存访问） | 1. `VerifyAuth3dPatchSites(base, log)`：启动时集中核对 14 处 Auth3D `Scene/Object/ModelTransform/Fcurve` 偏移特征字节<br>2. `TryPatchLoadedAuth3dScene(base, handle, targetStageName, sceneName, log)`：检查 `load_state == 2`、SEH 读取 `Object`/`Fcurve`、依次执行 A2 显隐修补与 A3 天空防瞬移原地写回并输出中文诊断日志 |
| `tests/stage_policy_tests.cpp`（或独立单测） | `CTest` | 对 `auth3d_adapter` 所有纯逻辑做确定性回归 |

`native_hooks.cpp` 不再直接碰 `auth3d_scene` / `auth3d_object` / `auth3d_fcurve` 偏移，只在 `InstallHooks()` 调一次 `CheckAuth3dPatchSites`，在 `TickRuntime()` 对尚未修补的携带句柄调 `TryPatchLoadedAuth3dScene`。

---

## 6. 适配功能路线与状态

| 编号 | 适配项 | 状态 | 机制说明 |
| --- | --- | --- | --- |
| **A1** | 目标舞台常驻场景/灯光 Auth3D 携带 + 同曲跨子舞台共享 | **已实机验证** | `SelectTargetStageAuth3d` 覆盖率 ≥ 60% 筛选（多阶段兜底取最高频 1 项），排除 `_HRC_`/`_LT_`，允许同曲 `STG[D2]PVnnnS*` 共享（修复 `STGPV612S03` 漏带 `STGPV612S01_EFF_SI_001` 等 155 舞台） |
| **A2** | 多舞台总控显隐过滤 + 单舞台天空黑洞兜底 | **已实机验证** | `PlanCarriedSceneVisibility`：多舞台场景隐藏全部异舞台对象，把目标舞台主力对象（目标活跃期可见率 ≥ 50% 且熄灭期 ≥ 50% 对应异舞台活跃）设为 `STATIC_DATA(1.0)`；单舞台场景仅当所有 `_SKY/_DOME` 同时隐身 ≥ 10% 时长时常驻最强一层；自动沿 `parentName` 链穿透父 `NULL` 节点。实机确认 `PV045 Dear → STGPV612S01` 全程蓝天白云无黑屏 |
| **A3** | 天空/云层/海面瞬移与猛转平滑（扣差值去跳变） | **已完成（CTest/HookSiteCheck 通过，待实机验证）** | 仅作用于词边界匹配的 `SKY/DOME/CLOUD/CLOUDE/SEA` 目标舞台可见对象（避开 `_SKYBLUE`/`_SEARCHLIGHT` 及互补远移昼夜天空对）：<br>1. `rot.x/y/z`：以 `mod 2π` 最短角差识别真瞬转（`dt <= 2.5f` 或 `Hold` 且 `|wrap_pi(dv)| >= 0.15 rad`），纯阶跃锁稳态值，带缓动时原地扣掉阶跃增量展开后续关键帧、压平跳变段切线防 Hermite 过冲，并在 `CycleOffset` 时同步回写 `Fcurve +0x18 (m_value_delta)`，同时保留 `ep_type_post = Linear` 末帧正常飘动斜率；<br>2. `trans.x/y/z`：识别切镜瞬移（`dt <= 2.5f` 或 `Hold` 且 `|dv| >= 5.0m`，排除成对远移 `>=400m` 的昼夜互换天空），纯阶跃锁定至最长停留稳态值（如 `0`），带缓动时原地扣差值展开并压平跳变切线 |
| **A4** | 深度 A3DA 适配与调试能力 | **规划中** | 按实机反馈逐步扩展：`parent_name` 祖先节点跳变平滑（200 例天空父节点跳变）、`ObjectHRC`（75 份）/`MObjectHRC`（1 份）骨骼显隐与变换、成对远移昼夜天空选择、冻结指定帧模式与内部 Auth3D Timeline Inspector |
