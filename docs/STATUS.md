# DivaStageSwap 现状与接手说明

> 最后更新：2026-12-06（午间，含实机日志反馈与 HRC 道具修正）。新对话先读本文，再按需读 [README.md](../README.md)、[ACCEPTANCE.md](ACCEPTANCE.md)、[RE_PC103_STAGE.md](RE_PC103_STAGE.md)。

## 1. 一句话现状

- **播前替换（Phase 2 MVP）**：已实机确认可用（用户 2026-12-06 反馈“成了”）。
- **独立面板（交互第一步）**：已部署，**实机日志证明可用**（多首歌通过面板保存并替换成功、恢复原舞台正常、运行时目录可读）。
- **选歌确认时自动弹出面板**：**实机已核对**，确认 6→7→8、取消 8→6、开始游戏 8→6→10→-1。
- **手持道具丢失（PV28 F2nd 换夏日偶像后葱消失）**：已实机复测通过。统一由 `keep_original_items`（面板“选项”页已接好开关，默认开）控制：保留原曲 `stage_indices` 供 `STGPVnnnHRC` 加载、放行 `STG*_HRC_*`（F2nd 75 个 + 官方 297 个），并针对 F2nd PV028（`STGPV711S01_EFF_105` 双葱）按需保留 `STGPV711S01` 对象集预加载。实机确认双葱与小初音均正常显示，Sweet Magic 正常。
- **目标舞台缺地板/背景/主光源（如 PV257 → STGPV239S01 机场、STGD2PV037S01_SNOW 初恋终结之时）**：已实机复测并 D3D11 截帧验收通过。跨曲换舞台时自动从内存 `pv_db` 提取目标舞台常驻场景 Auth3D（≥60% 场次，排除 `_HRC_`/`_LT_`；支持 `_SNOW`/`_RAIN`/`_CLONE` 变体回退匹配基础舞台名，以及多阶段轮换 `EFF` 兜底取最高频 1 项）与常驻灯光 Auth3D（≥50% 或多阶段灯光兜底取最高频，仅 `lighting=target`），通过原生 `category_load_req` → 首次 `change_field` 后 `Handle::create` + `Handle::load_req (0x2E1210)` 加载播放，切到未替换场自动隐藏，`task_stage_close (0x5C09B0)` 对称销毁释放。实机确认机场与雪夜地铁站台均完整呈现。

## 2. 进度表

| 项 | 状态 | 说明 |
| --- | --- | --- |
| Phase 1 静态逆向 | 完成 | `RE_PC103_STAGE.md` 第 1–8 节（含 Auth3D 完整生命周期与 `task_stage_close`） |
| 播前替换 + 光照解耦 + 屏蔽旧场景 Auth3D | **实机可用** | Hook `task_stage_set_stage_indices`、`task_stage_close`、`set_pv_cut`、`change_field` |
| 目标舞台常驻场景 & 动态灯光 Auth3D 携带 | **实机可用** | 自动读内存 `pv_db` 提取目标舞台常驻 `EFF`/`EFF_LT`（含 `_SNOW`/`_RAIN`/`_CLONE` 变体回退与多阶段兜底），`Handle::create` + `load_req (0x2E1210)` 加载，退出对称释放 |
| 单曲替换范围（`pv.<id> = 舞台,all\|main`） | 完成 | 未写范围时用全局 `scope` |
| 运行时舞台目录（含 DLC / Mod 曲包） | 实机可用 | 从游戏内存读 pv_db 与舞台库，帧内分批读取，后台整理 |
| 面板 UI（F7） | 实机可用（保存/恢复有日志证据） | 检索、16:9 预览、整首换 / 只换主舞台、已设置页、选项页（含 `keep_original_items`）、选曲标记 |
| 选曲背景预览（方案 1） | 完成 | `SPR_SEL_PV%03d_SONG_BG%03d`，离线已验证能从真实 CPK 解码 |
| 选歌确认自动弹出（旁观模式） | 状态值实机已核对 | 旁观模式的输入手感待用户反馈 |
| 保留原曲手持道具（HRC 与舞台内嵌道具） | **实机可用** | 局部 `RawVecI32` 提交 `TaskStage`，保留原曲 `stage_indices` 供 HRC 加载；`keep_original_items` 开启时放行 `STG*_HRC_*` 及 `STGPV711S01_EFF_105` 并按需保留对象集；面板选项页已接开关 |
| 输入隔离 | 完成，待实机 | Hook `GetInputState 0x2AC970`（与 DEMS/DIGS 同一入口，Detours 链式共存） |
| 舞台缩略图批量生成（预览方案 2） | **未开始** | 用户希望后续做：给每个舞台渲染专属缩略图，替代“借用歌曲选曲背景” |
| Phase 3 播中热切 / 按源舞台映射 | **未开始** | 入口见 `RE_PC103_STAGE.md` 第 7 节 |

## 3. 下一步（按优先级）

1. **实机复测 HRC 修正**：PV28 换 STGPV624S01，葱应出现；日志有 `已把 stage_indices 恢复为原曲列表供道具对象集加载：STGPV711HRC`。再试 SING&SMILE（PV238）等手持道具歌。
2. **继续收集面板反馈**：旁观模式输入手感、面板位置是否挡确认窗口、DLC/Mod 曲包预览图。
3. **“目标舞台的歌曲专属动画”**（用户可能会问）：目标歌 pv_field 里的场景 Auth3D（如 `STGPV624S01_EFF_*`）属于那首歌的数据，换舞台时不会带过来；若要带，需要按目标歌的 field 额外加载这些 Auth3D 并按时间播放，属于 Phase 3 级别工作。
4. 根据反馈调整。可能要调的地方：
   - 面板位置可能挡住游戏的确认窗口：窗口宽 42%，靠右。
   - 选曲标记的位置：右上角，可能和原生 UI 重叠，可用 `show_badge` 关闭。
   - 字号：默认 19。
5. 预览方案 2：舞台缩略图批量渲染（离线或游戏内截帧），缓存到 Mod 目录，`StageCatalog` 增加缩略图路径。
6. Phase 3：播中热切。

## 4. 代码结构

| 文件 | 作用 |
| --- | --- |
| `src/mod.cpp` | DML 导出：`Init`（设置、语言、宿主、回调接线）、`PostInit`（装 Hook、初始化目录）、`D3DInit`、`OnFrame`（选曲状态日志、目录 Tick、输入泵、绘制）、`OnResize` |
| `src/native_layout.h` | **所有 RVA / 偏移的事实源**：舞台链路、pv_db、ModeInfo、PVSelectorSwitch 状态机、输入、语言 |
| `src/native_hooks.*` | 3 个舞台 Hook 与输入 Hook；`PrepareSwap` 在 SEH 保护下改写 field 舞台与预加载列表；`GetLastSwap()` 供面板显示；`SetInputCapture()` |
| `src/stage_policy.*` | 纯逻辑：替换计划（全部 / 主舞台、2D 背景不动、预加载列表重算） |
| `src/settings.*` | 解析与写回 `settings.ini`：原子写；保留注释与行尾注释；`pv.*` 行统一写在“单曲设置”标记之后；热键解析 |
| `src/stage_catalog.*` | 纯逻辑：舞台名解析（`STGPVnnnSmm` / `STGD2PV` / `STGNS` / `STGD2NS` / `STGAETBACK`）、主舞台与开场舞台、使用者、预览来源、检索（移植 DIGS 的规范化和罗马音）、DIGS 参照表解析 |
| `src/catalog_runtime.*` | 游戏内读取：pv_db（歌名 +0x08、读音 +0x28、难度 +0xB0、field +0x1D8）和舞台库（调 `0x5C2750/0x5C0D00`）；每帧 256 个舞台或 16 首歌；后台线程 `FinalizeCatalog`；`ReadSongSelect()` 读选曲状态；`GameLanguage()` |
| `src/stage_preview.*` | 选曲背景解码缓存（从 DEMS 的 `module_preview` 改写）：扫描 DML 启用的 Mod `spr_db` 与游戏 CPK，后台线程解码，宽度超过 1100 时缩小，最多缓存 32 张 |
| `src/panel.*` | 面板 UI（`Panel` 类）：页签、当前歌曲、预览、检索、列表、底栏、已设置页、选项页、选曲标记、旁观模式自动弹出 |
| `src/host.*` | ImGui 宿主（从 DEMS 移植）：WndProc 接管、IME、输入隔离、HDR / Luma 色彩输出；新增旁观模式的消息路由 |
| `src/ui_theme.*`、`ui_color_*`、`search_ui_style.h`、`i18n.*`、`utf8_util.h` | 与 DEMS / DIGS 共用的主题、色彩、多语言（`i18n.cpp` 去掉了 HUD 标签函数；language 键允许有空格） |
| `src/preview.cpp` | 离线 WARP 预览程序 `StageSwapPreview.exe` |
| `locales/*.toml` | 玩家可见文本（zh-CN / en / ja），由 `tools/i18n_gen.cpp` 生成头文件 |
| `tests/` | `stage_policy_tests`、`catalog_tests`、`dll_check`（5 个导出）、`hook_site_check`（只读映射游戏本体核对字节与调用关系，并演练 Detours） |
| `third_party/vendor/` | detours、imgui 1.88、toml++、`mml-bridge/`（`MmlCpkBridge.dll` + `DivaTextureDecoder.dll`，接口版本 82380）、`licenses/` |

## 5. 换舞台到底换了什么（技术口径，回答用户时用）

| 内容 | 来源 | 换舞台后 |
| --- | --- | --- |
| 舞台模型、贴图、天空/地面、反射等 | 舞台数据（stage_data）对象集 | **换成目标舞台** |
| 舞台默认光照（light/fog/glow/IBL 参数） | 舞台数据，`stage_set` 时套用 | 默认（`lighting=target`）用**目标舞台**；跳过原曲按镜头光照 `set_pv_cut` |
| 原曲按镜头光照（`light_pvXXX_cNNN`） | 原曲 | 默认跳过；`lighting=original` 时保留（叠在目标舞台上可能不协调） |
| 原曲动态灯光 Auth3D（field `light`） | 原曲 pv_field | 默认隐藏（`hide_light_auth3d`） |
| 原曲场景 Auth3D（`STG*` 前缀，绑旧舞台的物件/特效） | 原曲 pv_field `auth_3d_list` | 默认隐藏（`hide_scene_auth3d`） |
| 原曲粒子特效（`play_eff_list` / `effect_rs_list`） | 原曲 pv_field | 照常播放（未处理；若与旧舞台强绑定可能悬空） |
| 镜头 `CAMPV`、角色道具 Auth3D `ITMPV`、角色特效 `EFFCHRPV` | 原曲 | **保留** |
| 手持道具对象集 `STGPVnnnHRC` 与 `_HRC_` 动画 | 游戏按舞台名拼出 / 原曲 `pv_field` | `keep_original_items`（面板选项页可控，默认开）开启时**保留**（含 F2nd PV028 双葱 `STGPV711S01_EFF_105`） |
| 角色、动作、DSC、口型、服装 | 原曲 / 存档 | 不受影响 |
| 目标舞台常驻场景/灯光 Auth3D（如 `STGPV239S01_EFF_001` / `EFF_LT_001`、`STGD2PV037S01_EFF_002`） | 目标舞台源曲 `pv_field` | **自动携带并循环播放**（排除 `_HRC_` 与低频转场；支持变体回退与多阶段兜底；切到未替换场自动隐藏；退出 PV 对称卸载） |
| 目标歌专属粒子（`play_eff_list`）与 2D AET 层 | 目标歌 | **不会带过来** |
| NPR、镜头模糊、阴影开关（field 0x160/0x164/0x168） | 原曲 field | 沿用原曲 |

## 6. 关键设计决定（不要轻易推翻）

- **只改加载期数据**：不改 pv_db、游戏文件和存档。构建或 Hook 点字节不符时不装任何 Hook。
- **面板设置与 Hook 设置相互独立**：面板写 `settings.ini`；Hook 在每次进入 PV 时按文件修改时间重读。面板打开时也会重读，以吸收手动编辑。
- **目录在运行时读取**，不依赖离线数据，DLC 和 Mod 曲包因此自动出现。DIGS 的参照表只用来补充英文名、译名和别名，可选、只读。
- **预览借用歌曲的选曲背景**：舞台名里有 PV 编号的取该曲；通用舞台取第一首使用它的歌。说明栏会写明图片来源。
- **旁观模式**（只在自动弹出时使用）：键盘和手柄归游戏；鼠标在面板上方时归面板；输入文字时接管键盘；F7 转为完整接管；确认窗口关闭时自动收起；本次窗口内用户关过就不再弹出。
- **热键 F7**：DEMS 用 F8；DIGS 用 Ctrl 组合键和 Ctrl+F9。

## 7. 构建、测试、预览、部署（远程 Windows）

- 连接方法见上级 `AGENTS.md`。远程 PowerShell 用 `-EncodedCommand` 或上传 `.ps1` 后用 `pwsh -File` 执行。项目里的 `.ps1` 是无 BOM 的 UTF-8，要用 pwsh 运行。
- 构建：`pwsh -NoProfile -File scripts/build.ps1`（CMake NMake、静态 CRT、Release 带 PDB，跑 4 项 CTest）。
  - **必须用英文编译器输出**（脚本里已设 `VSLANG=1033`）。中文 `/showIncludes` 前缀会让头文件依赖失效，结果是不同目标文件里的结构布局不一致，曾导致崩溃。
  - 构建目录缺少 `.vslang-1033` 标记时，脚本会自动清掉重配。
- 离线截图（会话 0 能用）：用法见 README 的“离线截图”。
  - 数据在 `artifacts/preview-data/`（`pv_field.txt`、`mdata_pv_field.txt`、`stage_names.txt`，不入库）。
  - 参照表用 `<游戏>/mods/DivaInGameSearch/song_aliases_reference.toml`。
  - 常用参数：`--confirm` 模拟确认窗口；`--tab -1` 只画选曲标记。
  - 预览程序已处理 `WM_GETMINMAXINFO`：会话 0 桌面很小，不处理的话窗口会被压缩，截图非等比拉伸。
- 部署：`pwsh -NoProfile -File scripts/deploy.ps1`。
  - 游戏运行时拒绝部署。
  - 会备份 `config.toml`，在 `priority` 末尾追加。
  - 保留已有的 `settings.ini` 和日志。
  - 一并复制两个桥接 DLL 和 `licenses/`。
- 实机自测：SSH 在会话 0，拉不起游戏，必须由用户在场，或用用户自己启动的 `shared/tools/selftest/desktop_bridge.ps1`。不得用计划任务跨会话（那属于系统改动）。
- 崩溃定位：Release 带 PDB。用事件日志 1000 里的偏移，跑 `cdb -z <exe/dll> -y build\release -c "ln <模块>+<偏移>"` 解析。

## 8. 部署现场（2026-12-06 午间）

- 游戏目录：`E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus\mods\DivaStageSwap`。
- 用户已用面板保存过多首歌（`pv.28/45/62/642` 等）。新键 `keep_original_items` 尚未写入，按默认值 `true` 运行。
- 部署备份：`artifacts/deployment/<时间戳>/`。

## 9. 已知风险与待核对

- `pv_db` difficulty 的 field 向量（`+0x1D8/+0x1E0`，元素 `0x230`）是静态推断。运行时有逐项校验（stage_index 越界就判定布局不符，目录不可用，并写日志）。如果实机日志出现“pv_db 结构与已核查布局不符”，就先查这里。
- 播放列表的确认走状态 9，目前不会自动弹出。
- 实机舞台名与解包资产里的 pv_field 不一定一致（PV28 实机用 `STGPV711S01`，解包 `pv_field.txt` 写的是 `STGPV028S01`）：判断问题以运行时日志为准。
- 旁观模式的键盘透传依赖游戏从窗口消息或 `GetInputState` 取输入。如果游戏另有输入通道，可能出现面板和游戏同时响应。
- 面板宽 42%、靠右，可能挡住游戏确认窗口的右侧。
- 部署目录里的两个桥接 DLL 与 DIGS、DEMS 的同名 DLL 是同一份，接口版本 82380，按完整路径加载。
