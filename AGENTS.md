# DivaStageSwap — Agent 协作与开发规范

本项目为《初音未来 Project DIVA Mega Mix+》（Windows x64 / PC 1.03 / DivaModLoader）独立子项目，目标实现 **参考 DIVA X 的跨歌曲舞台切换**（一期播前替换，二期 `TaskStage` 预加载池播中热切；本地开发模式，直接复用父目录 `DivaResearcher` 的共享规范、逆向资料与工具链）。

## 1. 必读起步文档（按顺序）

1. **本项目方案书**：[../shared/docs/proposals/02_CROSS_SONG_STAGE_SWITCH.md](../shared/docs/proposals/02_CROSS_SONG_STAGE_SWITCH.md)
2. **跨项目共用总索引**：[../shared/INDEX.md](../shared/INDEX.md)
3. **PC 1.03 逆向索引与避坑清单**：[../shared/docs/REVERSE_ENGINEERING_INDEX.md](../shared/docs/REVERSE_ENGINEERING_INDEX.md)（地址与偏移事实源：[../DivaInGameSearch/src/native_layout.h](../DivaInGameSearch/src/native_layout.h)）
4. **ReDIVA 语义参考（仅作架构对照，不照抄 RVA/枚举）**：
   - [../shared/docs/rediva_deepwiki/README.md](../shared/docs/rediva_deepwiki/README.md)（重点看 `local/2.1_pv_playback_system.md`、`local/3.1_rendering_pipeline.md`、`local/5.2_auth3d_animation_system.md`）
   - 本地只读源码：[../shared/thirdparty/ReDIVA/src/CRE/stage.hpp](../shared/thirdparty/ReDIVA/src/CRE/stage.hpp)、[stage.cpp](../shared/thirdparty/ReDIVA/src/CRE/stage.cpp)、[light_param.cpp](../shared/thirdparty/ReDIVA/src/CRE/light_param.cpp)、[pv_game.cpp](../shared/thirdparty/ReDIVA/src/ReDIVA/pv_game/pv_game.cpp)
5. **UI / 自测 / 构建与资产规范**：
   - UI 风格与 DX11/HDR 宿主：[../shared/docs/UI_DESIGN_AND_FRAMEWORK.md](../shared/docs/UI_DESIGN_AND_FRAMEWORK.md)
   - 实机自测与截图工具链：[../shared/docs/AGENT_SELF_TEST_AND_AUTOMATION.md](../shared/docs/AGENT_SELF_TEST_AND_AUTOMATION.md)（工具在 [../shared/tools/](../shared/tools/)）
   - 多语言与工程约定：[../shared/docs/I18N_AND_BUILD_CONVENTIONS.md](../shared/docs/I18N_AND_BUILD_CONVENTIONS.md)
   - 已解包游戏资产（只读，含 `stage_data.bin` / `pv_db.txt`）：[../shared/docs/EXTRACTED_ASSETS_INDEX.md](../shared/docs/EXTRACTED_ASSETS_INDEX.md)

## 2. 本项目专属工程原则（四大必防坑点）

- **光照必须解耦**：切场后禁止无脑沿用原曲 `set_pv_cut(field)`，默认应切换为目标舞台默认光照（`set_stage(target_stage_id)`）并支持禁用原曲动态灯光 Auth3D（`light_auth_3d_id`），同时保留“沿用原曲光照”开关供用户切换。
- **精准屏蔽原曲场景 Auth3D，严禁误杀镜头与道具**：换舞台时屏蔽绑定旧舞台的 `field.auth_3d_list`，但必须保留 `CAMPVxxx`（镜头）、`ITMPVxxx`（角色道具）与 `CHREFF`（角色特效）。
- **区分 2D 背景场（`STGAETBACK`）与 3D 舞台场**：默认仅替换 3D 舞台场（或允许按主舞台 ID 替换），避免破坏纯 2D 片头/过场。
- **控制 `TaskStage` 槽位与显存上限**：二期播中热切复用预加载池（ReDIVA 参考上限 37 槽位），切回选歌界面必须确认舞台模型/纹理正常卸载，不泄漏显存。

## 3. 通用红线

- 未经用户明确要求，禁止修改或自增版本号。
- 玩家可见文案写入 `locales/*.toml`（仅支持 `zh-CN`、`en`、`ja`），不在代码硬编码；开发者诊断日志保持中文。
- 游戏内帧回调不得阻塞等待，不在 `DllMain` 中初始化业务；保留其他 Mod 的输入与函数 hook 链。
- ReDIVA 为街机版参考，PC 1.03 的 RVA、结构体偏移与舞台 ID 必须经 `DivaMegaMix.exe`（`SizeOfImage=602353664`）实机/反汇编核对；注意 MSVC LTCG 易失寄存器保护。
- 自动单测、离屏 WARP 预览、静态反汇编不能冒充实际游戏通过；实机验收须保留换台前后截图并开图核对（舞台渲染、受光/阴影、无悬浮旧场景穿帮）。
- 键盘/界面自动化统一使用 AutoHotkey v2，逐步断言、失败即停；不得强杀游戏、自动演奏或未授权改写存档/其他 Mod/加载顺序。
- 禁止修改 `../shared/thirdparty/ReDIVA`、已提取 CPK/FARC 资产树及 `../DivaInGameSearch` 等只读事实源。

## 4. 当前状态与接手入口

- **新对话必读 [docs/SLOT_UX_SPEC.md](docs/SLOT_UX_SPEC.md)**（槽位与画廊交互唯一事实源，配合 `scripts/verify_ux.ps1` 验收）与 **[docs/STATUS.md](docs/STATUS.md)**（现状、下一步、代码结构、关键设计决定、构建/预览/部署要点、已知风险）。
- 进度总览与配置说明：[README.md](README.md)；验收记录与实机验收步骤：[docs/ACCEPTANCE.md](docs/ACCEPTANCE.md)。
- PC 1.03 舞台链路逆向结论：[docs/RE_PC103_STAGE.md](docs/RE_PC103_STAGE.md)；地址与偏移事实源：[src/native_layout.h](src/native_layout.h)。
- 构建 `scripts/build.ps1`（含 `HookSiteCheck` 离线演练，只读映射游戏本体；编译器必须英文输出，脚本已处理）；离线截图 `build/release/StageSwapPreview.exe --smoke …`（见 README）；部署 `scripts/deploy.ps1`（构建通过后**实时复检** `DivaMegaMix.exe`，未运行则直接部署，运行中拒绝且不强杀，保留已有 `settings.ini`）。
- 逆向辅助脚本在 `tools/re/`（只读读取游戏映像；派生文件写入 `artifacts/re/`，不入库）。
