# DivaStageSwap — 跨歌曲舞台切换（PC 1.03 DML 插件）

方案书：[../shared/docs/proposals/02_CROSS_SONG_STAGE_SWITCH.md](../shared/docs/proposals/02_CROSS_SONG_STAGE_SWITCH.md)；协作规范：[AGENTS.md](AGENTS.md)；**现状与接手说明：[docs/STATUS.md](docs/STATUS.md)**。

## 当前进度

| 阶段 | 状态 |
| --- | --- |
| Phase 1 静态逆向定址 | 完成：[docs/RE_PC103_STAGE.md](docs/RE_PC103_STAGE.md)、[src/native_layout.h](src/native_layout.h) |
| Phase 2 播前替换 MVP + 光照解耦 | 已部署，**实机确认可用**（2026-12-06） |
| Phase 2 独立面板（整首换 / 只换主舞台、检索、选曲背景预览） | 代码完成、自动测试与 WARP 离线截图通过、已部署；**待实机验收**（[docs/ACCEPTANCE.md](docs/ACCEPTANCE.md)） |
| 舞台缩略图批量生成（预览方案 2） | 未开始 |
| Phase 3 播中热切 + 舞台偏移 | 未开始（入口见逆向文档第 7 节） |

## 工作原理（一期）

1. **拦截 `task_stage_set_stage_indices`（`0x5C0C90`，仅限加载调用点 `0x25ED8B`）**：此时 `pv_game` 的 `field_data` 已构建完毕。按设置把 3D 舞台场的 `stage_index` 改为目标舞台，并原地改写 `pv_game.stage_indices`，让 TaskStage 只预加载目标舞台（模型/纹理/舞台光照/常驻特效/HRC 对象集）。`STGAETBACK` 与无舞台场不动。
2. **光照解耦（`set_pv_cut 0x43B360`）**：替换场跳过原曲按镜头光照，保留 `stage_set` 已套用的目标舞台默认光照；`lighting = original` 时沿用原曲。
3. **保留原曲手持道具**：游戏紧接着按 `stage_indices` 里的 `STGPVnnn` 舞台名拼出 `STGPVnnnHRC` 道具对象集（如 PV028 的葱）。TaskStage 拿到目标列表后，插件把 `stage_indices` 恢复为原曲列表，让道具照常加载（`keep_original_items`）。
4. **屏蔽原曲场景 Auth3D（`change_field 0x247D00` 后处理）**：替换场中名称以 `STG` 开头的 Auth3D 与原曲灯光 Auth3D 被 `set_visible(false)/set_enabled(false)`；镜头 `CAMPV`、道具 `ITMPV`、角色特效 `EFFCHRPV` 不受影响。
5. 不修改 pv_db、游戏文件、存档与成绩；构建或 Hook 点字节不符时不安装任何 Hook。

## 面板（F7）

选曲界面按 **F7**（`hotkey` 可改）在右侧打开独立面板：

- **当前歌曲**：跟随选曲高亮的歌，显示原舞台（主舞台 / 开场舞台 / 3D 场景数 / 舞台种类数）、当前设置和上次进入本曲的替换结果。
- **预览**：左侧 16:9 大图为候选舞台所属歌曲的选曲背景（`SPR_SEL_PVnnn_SONG_BG`，通用舞台取第一首使用它的歌）；右侧为舞台名、内部名、使用歌曲列表与原舞台对照小图。图片经 `MmlCpkBridge.dll` / `DivaTextureDecoder.dll` 从官方 CPK、DLC 与已启用 Mod 的 `spr_db` 读取。
- **检索**：歌名、假名读音、罗马音（含 shi/si 等变体）、英文名、别名（可选读取 DivaInGameSearch 的 `song_aliases_reference.toml` / `song_aliases.toml`）、PV 编号（`45`、`pv045`）、舞台名；过滤“全部 / 歌曲舞台 / 通用舞台”。搜索框内 ↑↓/PageUp/PageDown 选择，回车应用；列表双击应用。
- **整首换 / 只换主舞台**：底栏切换；已设置的歌曲切换范围立即保存。“应用到本曲”写入 `pv.<id> = 舞台,all|main`，“恢复原舞台”删除该曲设置（有全局目标时写 `none`）。
- **已设置**页列出所有单曲设置，可定位或移除；**选项**页可切换总开关、光照、屏蔽项、选曲标记与主题。
- 舞台目录在运行时从游戏的 pv_db 与舞台数据库读取（含 DLC 与 Mod 曲包），进入选曲后在帧回调里分批读取、后台整理，不阻塞画面。
- 面板打开时屏蔽游戏对玩家输入的响应（Hook `GetInputState`，与其他 Mod 共存）；Esc、F7 或标题栏 × 关闭。
- **选歌确认时自动弹出**（`auto_open_on_confirm`，默认开）：在选曲界面按确认、出现“游玩 / PV 鉴赏 / 练习”窗口时（选曲状态机 7/8），面板以**旁观模式**自动弹出当前歌曲：键盘与手柄仍归游戏，可以照常选模式；鼠标在面板上时归面板；点搜索框输入时临时接管键盘（Esc 退出输入）。按 F7 转为完整接管；窗口关闭（开始游戏或取消）时自动收起；本次窗口内手动关闭后不再弹出。

## 配置（mods/DivaStageSwap/settings.ini）

```ini
enabled = true
target_stage =            ; 全局目标舞台名，留空=不替换
scope = all               ; 默认范围：all | main（只替换出现最多的主舞台）
hotkey = F7               ; 面板热键
ui_theme = pearl          ; pearl | classic
language = auto           ; auto | zh-CN | en | ja
show_badge = true         ; 选曲界面右上角显示替换标记
; ==== 单曲设置（面板保存时重写本标记之后的 pv.* 行） ====
pv.45 = STGD2NS069,all    ; 单曲：舞台[,all|main]；none = 该曲保持原样
lighting = target         ; target | original
hide_scene_auth3d = true
hide_light_auth3d = true
keep_original_items = true   ; 保留原曲手持道具（STGPVnnnHRC）
verbose_log = false
```

面板与手动编辑都在下一次进入 PV 加载时生效。面板保存时保留注释与键的顺序，原子写回。舞台名可参考 `stage_data`（例：`STGPV001S01`、`STGD2NS050`、`STGNS001`）。

## 构建 / 测试 / 部署

```powershell
pwsh -NoProfile -File scripts/build.ps1     # MSVC + CMake NMake，静态 CRT；运行 CTest
pwsh -NoProfile -File scripts/deploy.ps1    # 游戏运行时拒绝；备份 config.toml；保留已有 settings.ini
```

CTest：`舞台替换决策与设置解析`、`舞台目录检索与设置写回`（单测）、`DML导出检查`（Init/PostInit/D3DInit/OnFrame/OnResize）、`游戏本体Hook点离线演练`（只读映射 `DivaMegaMix.exe`，核对 Hook 点字节/调用关系、输入函数特征、pv_db 获取器、语言目录调用点、难度表步长，并演练 Detours 挂接与卸载）。均为自动回归，**不等于实机通过**。

离线截图（WARP，会话 0 可用，不加载游戏、不写设置）：

```powershell
build/release/StageSwapPreview.exe --smoke --output artifacts/preview/panel.png --game <游戏目录> --bridge third_party/vendor/mml-bridge `
  --pv-field <pv_field.txt> --pv-field <mdata_pv_field.txt> --stage-names <舞台名表> --reference <song_aliases_reference.toml> `
  --language zh-CN --theme pearl --pv 45 [--select STGPV001S02] [--search 关键词] [--tab 0|1|2|-1]
```

`--tab -1` 只画选曲标记。目录由 pv_field 文本构建，结构与运行时一致；预览图走真实 CPK 解码。

## 致谢

结构语义参考 korenkonder/ReDIVA（只读对照，RVA 均为 PC 1.03 实测）；Hook 使用 Microsoft Detours（MIT）；界面使用 Dear ImGui（MIT），宿主、主题、多语言与精灵图解码沿用 DivaExtraModuleSets / DivaInGameSearch。第三方声明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
