# DivaStageSwap 现状与接手说明

> 最后更新：2026-12-20（已归档 `shared/thirdparty/PD_Tool`、落盘共用 Auth3D 参考 [../../shared/docs/AUTH3D_A3DA_REFERENCE.md](../../shared/docs/AUTH3D_A3DA_REFERENCE.md) 与本项目适配总文档 [AUTH3D_STAGE_ADAPTATION.md](AUTH3D_STAGE_ADAPTATION.md)；已完成独立模块 `auth3d_adapter.*` / `auth3d_runtime_patch.*`，实现 A1+A2 同曲跨子舞台共享与多舞台显隐修补（已实机验证 `PV045 → STGPV612S01` 黑天空根治）及 A3 天空/云/海面防瞬移去跳变平滑（构建与 CTest 5/5 通过，待部署实机验收））。新对话先读本文与 [AUTH3D_STAGE_ADAPTATION.md](AUTH3D_STAGE_ADAPTATION.md)，再按需读 [README.md](../README.md)、[PHASE2_PROPOSAL.md](PHASE2_PROPOSAL.md)、[ACCEPTANCE.md](ACCEPTANCE.md)、[RE_PC103_STAGE.md](RE_PC103_STAGE.md)。

## 1. 一句话现状

- **2026-12-08 摄影棚稳定化 + 方案 H 面板大重构 + 4K 缩放**：
  - **摄影棚模式（实机可用，已产出 513+ 张 WebP）**：新增固定正面全景镜头（Hook `UpdateCamera 0x2FA9F0` + 覆写全局 `CameraData 0xCC2B590` + `CalcCameraMatrix 0x2FC3A0`）、隐藏全部角色/阴影/原曲道具（`rob_chara::set_disp_flag 0x4E3890` + `playdata[0..5]`）、静态链接 `libwebp v1.5.0` 直接编码 480×270 WebP（全幅 16:9 构图，单张 6–35 KB）、过滤无歌曲使用的废弃空壳舞台（如缺 `.farc` 的 `STGNS027/028`），并挂接 `Auth3d::Light::ctrl (0x2D2B10)` 过滤越界 `light_id` 彻底根治 `0x432AE0` 访问违例；同时移除游玩/PV 自动补抓，选项页只保留单一摄影棚开关。
  - **面板方案 H 重构 + 4K 缩放（离线 WARP 验收通过，已部署待实机细调）**：改为焦点自适应伸缩双栏（默认均衡态左 40% / 右 60% 2 列画廊，搜索或点「专注刷图」平滑缩至左 22% / 右 78% 3 列画廊；左栏永不隐藏，单舞台曲竖排大对比、多舞台曲一列一行 `原图 → 目标图` 逐条映射；右栏多列 WebP 卡片画廊 + 独立 `★ 收藏` 标签，打开与点选不乱滚）；新增分辨率自动基准缩放（`DisplaySize.y / 1080`）+ 选项页 `ui_scale`（`0.75x–1.75x`）自定义缩放。
- **二期 M1–M3**：舞台可读标题与别名检索、舞台收藏、逐个映射 + PV 播中热切已实现并部署。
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
| 二期 M1 舞台命名与别名检索 | 完成，待实机 | 主标题：别名 > 本主歌名 > 第一首实际使用者（跨编号 / F2nd）> 通用舞台“代表曲 等 N 曲 · 通用舞台 n”；别名表 `stage_aliases.toml`（可选） |
| 二期 M2 舞台收藏 | 完成，待实机 | 行尾星标 / `Ctrl+D`；未搜索时置顶并画分隔线，搜索时同分收藏优先；`favorites =` 写入 Steam 云存档 `DivaStageSwap.dat`（与舞台映射同一文件，本地 `settings.ini` 同步一份；旧云存档没有收藏时自动补写一次） |
| 云存档文件名修正 | 完成，待实机 | 游戏的 Steam Auto-Cloud 只同步存档目录下的 `*.dat`（以 `remotecache.vdf` 核实：游戏的 4 个 `<hash>.dat` 与 `DivaExtraModuleSets.dat` 在列，`DivaStageSwap.ini` 与游戏自己的 `.ldat` 都不在）。此前的 `DivaStageSwap.ini` 实际从未云同步。现改为 `DivaStageSwap.dat`（内容仍是文本格式）；启动时若只有旧 `.ini`，按“映射取旧文件、缺少的收藏取本地 settings.ini”写成 `.dat`，旧文件改名 `DivaStageSwap.ini.migrated`；若 `.dat` 已存在（如从云端下载），以 `.dat` 为准，旧文件只改名不合并 |
| 二期 M3 逐个映射 | 完成，待实机 | 底栏第三段“逐个映射”（多舞台曲才出现），`pv.<id>.stage.<源> = 目标\|none`，优先于整首 / 主舞台设置；整首“恢复原舞台”会一并清除 |
| 二期 M3 播中热切 | 完成，待实机 | 进入 PV 时额外预加载前 `hot_switch_pool`（默认 4）个收藏舞台；PV 中 F7 打开精简切换窗口，`Ctrl+F7` / `Ctrl+Shift+F7` 轮切；游戏线程内按 `change_field` 同序调用 `get_stage_info`→`set_stage`→`check`→`set_stage_display`；只能切到已预加载舞台（state 6 不能中途加载新舞台） |
| 二期 M4 舞台缩略图 | **实机可用（已产出 513+ 张 WebP）** | 预置包 `thumbnails/` + 摄影棚批量渲染 `thumbnail_cache/`（固定正面全景镜头 + 隐藏全部角色与道具 + 480×270 WebP 直编 + 过滤空壳舞台 + `Auth3d::Light::ctrl` 越界防护）；已移除带角色的游玩自动补抓，选项页仅留摄影棚单开关 |
| 方案 H 伸缩双栏面板 + 4K 缩放 | **已完成部署，待实机手感微调** | 左栏固定映射表（单曲竖排大对比 / 多曲逐条 `原 → 现` 箭头行）+ 右栏 2/3 列 WebP 画廊与 `★ 收藏` 墙；自动基准缩放（`Display.y / 1080`）+ `ui_scale` 滑条 |
| 二期 M5 站位偏移 | **未开始** | 用户要求暂不做 |

## 3. 下一步（按优先级）

1. **实机复测 HRC 修正**：PV28 换 STGPV624S01，葱应出现；日志有 `已把 stage_indices 恢复为原曲列表供道具对象集加载：STGPV711HRC`。再试 SING&SMILE（PV238）等手持道具歌。
2. **继续收集面板反馈**：旁观模式输入手感、面板位置是否挡确认窗口、DLC/Mod 曲包预览图。
3. **“目标舞台的歌曲专属动画”**（用户可能会问）：目标歌 pv_field 里的场景 Auth3D（如 `STGPV624S01_EFF_*`）属于那首歌的数据，换舞台时不会带过来；若要带，需要按目标歌的 field 额外加载这些 Auth3D 并按时间播放，属于 Phase 3 级别工作。
4. 根据反馈调整。可能要调的地方：
   - 面板位置可能挡住游戏的确认窗口：窗口宽 42%，靠右。
   - 选曲标记的位置：右上角，可能和原生 UI 重叠，可用 `show_badge` 关闭。
   - 字号：默认 19。
5. **光照/泛光解耦补漏（独立小修复）**：用户反馈 *Luka Luka ★ Night Fever*（`pv_213`）换舞台后过亮/泛光异常。待实机排查 `DSC_FT_BLOOM` / `DSC_FT_STAGE_LIGHT` / `glow` 残留与 2D AET 泛光层，补齐 `lighting=target` 下的后处理复位与拦截。
6. **二期功能规划**：详见 [PHASE2_PROPOSAL.md](PHASE2_PROPOSAL.md)（M1 舞台命名与搜索重构、M2 舞台收藏、M3 舞台逐个切换/播中热切、M4 舞台缩略图生成与缓存、M5 演出站位偏移与角色位移控制）。

## 4. 代码结构

| 文件 | 作用 |
| --- | --- |
| `src/mod.cpp` | DML 导出：`Init`（设置、语言、宿主、回调接线）、`PostInit`（装 Hook、初始化目录）、`D3DInit`、`OnFrame`（选曲状态日志、目录 Tick、输入泵、绘制）、`OnResize` |
| `src/native_layout.h` | **所有 RVA / 偏移的事实源**：舞台链路、pv_db、ModeInfo、PVSelectorSwitch 状态机、输入、语言 |
| `src/native_hooks.*` | 舞台/光照/输入/摄影棚/FT UI Hook 入口；携带目标舞台 Auth3D 的加载与卸载；调用 `auth3d_runtime_patch` |
| `src/auth3d_adapter.*` | **独立模块（纯逻辑）**：跨曲换舞台的 Auth3D 适配决策（舞台前缀提取、词边界天空识别、同曲跨子舞台共享筛选、A2 多舞台显隐过滤与天空黑洞兜底、A3 天空/云/海面去跳变展开与稳态锁轴），零游戏内存依赖，全量单测 |
| `src/auth3d_runtime_patch.*` | **独立模块（运行时）**：PC 1.03 `Auth3dManager` / `Scene` / `Object` / `ModelTransform` / `Fcurve` 14 处特征字节校验、SEH 安全读取与 A2/A3 原地修补（详见 [AUTH3D_STAGE_ADAPTATION.md](AUTH3D_STAGE_ADAPTATION.md)） |
| `src/stage_policy.*` | 纯逻辑：替换计划（全部 / 主舞台、2D 背景不动、原曲道具对象集保留、热切预加载池） |
| `src/settings.*` | 解析与写回 `settings.ini`：原子写；保留注释与行尾注释；`pv.*` 行统一写在“单曲设置”标记之后；热键解析 |
| `src/stage_catalog.*` | 纯逻辑：舞台名解析（`STGPVnnnSmm` / `STGD2PV` / `STGNS` / `STGD2NS` / `STGAETBACK`）、主舞台与开场舞台、使用者、预览来源、检索（移植 DIGS 的规范化和罗马音）、DIGS 参照表解析 |
| `src/catalog_runtime.*` | 游戏内读取：pv_db（歌名 +0x08、读音 +0x28、难度 +0xB0、field +0x1D8）和舞台库（调 `0x5C2750/0x5C0D00`）；每帧 256 个舞台或 16 首歌；后台线程 `FinalizeCatalog`；`ReadSongSelect()` 读选曲状态；`GameLanguage()` |
| `src/stage_preview.*` | 选曲背景解码缓存（从 DEMS 的 `module_preview` 改写）：扫描 DML 启用的 Mod `spr_db` 与游戏 CPK，后台线程解码，宽度超过 1100 时缩小，最多缓存 32 张 |
| `src/panel.*` | 面板 UI（`Panel` 类）：页签、当前歌曲、预览、检索、列表、底栏、已设置页、选项页、选曲标记、旁观模式自动弹出 |
| `src/host.*` | ImGui 宿主（从 DEMS 移植）：WndProc 接管、IME、输入隔离、HDR / Luma 色彩输出；新增旁观模式的消息路由 |
| `src/ui_theme.*`、`ui_color_*`、`search_ui_style.h`、`i18n.*`、`utf8_util.h` | 与 DEMS / DIGS 共用的主题、色彩、多语言（`i18n.cpp` 去掉了 HUD 标签函数；language 键允许有空格） |
| `src/thumbnail_image.*` | 纯 CPU：缩略图裁切区域、后缓冲像素转 RGBA8（SDR / HDR10 PQ / scRGB）、盒式缩放、文件名校验（有单元测试） |
| `src/stage_thumbnail.*` | 缩略图：扫描预置包与本地缓存、WIC 解码 / 编码后台线程、纹理 LRU、后缓冲采集（CopyResource→staging，非阻塞 Map） |
| `src/preview.cpp` | 离线 WARP 预览程序 `StageSwapPreview.exe`（二期新增 `--aliases`、`--favorites`、`--per-source <源舞台>`、`--hot <原曲舞台,预加载…>`） |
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

## 10. 二期实现要点（2026-12-07 晚）

- **热切的硬约束**：`TaskStage` 处于 state 6 时收到新的 `load_stage_indices` 会卸载全部舞台，因此播中不能加载新舞台。热切池只能在进入 PV 的 `task_stage_set_stage_indices` 时并入（`RemapRequest::extraPreload`，总数受 37 槽限制）。提案里的“未预加载时异步加载后切入”和 LRU 均不可行，面板对此有说明。
- **热切执行**：`RequestHotSwitch` 只排队；`TickRuntime`（帧回调）在 SEH 保护下执行。调用顺序与 `change_field 0x247DEB..` 一致：`get_stage_info(pv_game, out, stage) 0x246400` → `task_stage_info::set_stage 0x5C0740` → `check 0x5C0720` → `set_stage_display 0x5C0770(info, field+0x15C)`；无舞台时 `task_stage_current_set_stage_display(false) 0x5C09D0`。随后按 `PlanHotSwitch` 重算各 field 的替换标记，让场景 Auth3D 屏蔽与目标常驻 Auth3D 显隐跟着切换。函数字节与调用关系已加入 `HookSiteCheck`；任一不符只停用热切，不影响播前替换。
- **缩略图采集门控**：游戏类型 `*(int32*)(base+0xDAE930)`（3 = PV 鉴赏）、`pv_game+0x2DBEA` 暂停、`+0x2D3B0` 标题图状态（3 = 结束）、当前场舞台 Auth3D 就绪且显示 ≥4 秒、不是 `STGAETBACK`、本面板关闭。截图里仍会有角色和部分歌词（隐藏角色的入口未逆向），裁切只取画面中上部。
- **摄影棚定格方式（2026-12-07 修订）**：第一版用 Detours 在 `pv_data::ctrl 0x24EB50` 入口叠 Hook，叠在 `XSongPack.dll`（同样用 Detours，在 PreInit 挂了 `0x24EB50` / `restart 0x24E270`）前面，进入 X 曲包歌曲（实测 PV805）加载阶段瞬间闪退，与是否开摄影棚无关。现改为：
  - 启动时**不挂** `0x24EB50`，只核对 `pv_game::ctrl` 里的 3 个 `call 0x24EB50`（`0x242055 / 0x2428BB / 0x2623FA`），并在游戏 ±2GB 内分配手写机器码定格桩（`src/freeze_stub.h`）。
  - 摄影棚真正开始定格时才把这 3 处 E8 位移改指定格桩，`ResetStudio`（退出 / 切换 PV）时改回；平时游戏代码零改动。
  - 定格桩不定格时 `jmp 0x24EB50`（经其他 Mod 的 E9 照常进入它们的 Hook，栈与参数寄存器不变）；定格时 `rcx==pv_game+0xC8` 直接返回 `[rcx+0x2BF40]`。
  - HookSiteCheck 演练：先用 Detours 模拟其他 Mod 挂 `0x24EB50`，再在工作线程里经定格桩实际调用（3 秒超时判死循环），验证透传 / 定格 / 调用点改写与恢复。
  - 仍未实机验证；先用非 X 曲包的普通歌测试。
- **摄影棚批量渲染**（`thumbnail_studio = true`，每批 `thumbnail_studio_batch`，默认 8）：进入任意 PV、首场开始且标题图结束约 3 秒后开始，一次跑完全部缺图舞台：
  1. 定格：Hook `pv_data::ctrl 0x24EB50`，定格期间直接返回 `pv_data+0x2BF40`（与原生暂停门 `0x24EBEC..0x24EC01` 相同，但不弹菜单）；按原生暂停的做法暂停两路音乐流（`0x455540` 取流 → `0x2C9960` 是否播放 → `0x455230` 暂停）。
  2. 当前场按“已替换”处理，隐藏原曲绑定旧舞台的场景 / 灯光 Auth3D。
  3. 每批：先销毁上一批携带的 Auth3D 句柄，再经跳板直接调用原 `task_stage_set_stage_indices` 提交本批。TaskStage 已加载时收到新列表，会原生地卸载全部舞台再按新列表加载（ReDIVA `TaskStage_CtrlInner`）。轮询 `TaskStage+0x68 == 6` 且 `+0xF98` 待加载列表为空即加载完成，再创建本批携带的常驻 Auth3D。
  4. 逐个显示：在 TaskStage 37 个槽（`+0x70`，步长 `0x68`，槽 `+0` 舞台下标、`+4` load_counter）里找到舞台，构造 `task_stage_info`，依次调用 `check` → `set_stage` → `set_stage_display(true)`；稳定 1.5 秒后由 `mod.cpp` 截图，单张 10 秒、单批 120 秒超时跳过。
  5. 跑完后保持定格（`pv_game+0x2DB28` 的已加载舞台信息已过期，继续播放没有意义），从暂停菜单退出 PV。PV 里按 F7 的窗口提供“停止批量渲染”。
  - 日志：“摄影棚批量渲染开始 … 共 N 批”、每 10 批一行、逐张“已生成舞台缩略图”、最后“摄影棚批量渲染完成：成功 … 用时 …”。
  - 截图里仍有角色（隐藏角色的入口未逆向）；镜头停在开始那一刻，选一首开场镜头能看清舞台的歌效果最好。
- **摄影棚未实机验证的风险**：PC 版 TaskStage 在 state 6 收到新列表时是否与 ReDIVA 一样“先全部卸载再加载”（ctrl 本体在加壳区，只核对了加载完成判断与 state 6 写入）；定格后角色 / 镜头是否继续运动；连续上百批重载的显存回收。
- **未实机验证的风险**：热切后光照是否随 `set_stage` 正确切换（ReDIVA 的 `stage_set` 在舞台变化时会套用 light_param）；热切与 DSC 切场同帧时的先后；HDR10 / scRGB 下缩略图颜色；预加载 4 个额外舞台的加载时间与显存。
