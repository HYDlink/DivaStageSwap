# 验收记录

## 自动回归（2026-12-06，本机 MSVC 14.38 / CMake 4.2.3）

| 项目 | 结果 |
| --- | --- |
| `StagePolicyTests` 舞台替换决策（全部/主舞台/保留原舞台/2D 背景/同舞台/无目标）与设置解析 | 通过 |
| `DllCheck` DLL 加载与 `Init`/`PostInit` 导出 | 通过 |
| `HookSiteCheck` 映射真实 `DivaMegaMix.exe`：构建身份、4 个 Hook 点字节、加载调用点 rel32、`change_field→set_pv_cut/get_stage_info`、`DSC/开场→change_field` 调用关系；Detours 挂接 3 处（含 `jcc rel32` 重定位与 7 字节桩）、跳板保留原序言、卸载后字节恢复 | 通过 |

以上均不代表实机通过。

## 部署（2026-12-06 00:29）

- `scripts/deploy.ps1` 部署到 `E:\SteamLibrary\...\mods\DivaStageSwap`；`config.toml` 的 `priority` 末尾追加 `"DivaStageSwap"`（唯一改动，前后文件备份在 `artifacts/deployment/20261206-002951/`）。
- 部署后的 `settings.ini` 打开了演示项 `pv.45 = STGD2NS069`（Dear 换到通用舞台），全局 `target_stage` 为空，其余歌曲不受影响。

## 实机反馈（2026-12-06）

用户确认 Phase 2 播前替换在游戏内生效（“成了”）。

## 面板（2026-12-06）自动回归

| 项目 | 结果 |
| --- | --- |
| `CatalogTests`：舞台名解析（歌曲/D2/通用/2D 背景/测试/Mod 自定义/后缀）、检索规范化与罗马音、参照表解析、目录派生（主舞台/开场/使用者/预览来源）、检索（歌名/罗马音/英文/译名/PV 编号/舞台名/过滤）、单曲范围解析、settings.ini 写回（保留注释与行尾注释、重写 pv.*、追加新键、往返一致、二次写回不变）、热键解析 | 通过 |
| `DllCheck`：Init/PostInit/D3DInit/OnFrame/OnResize 导出 | 通过 |
| `HookSiteCheck`：新增 GetInputState 尾部特征、pv_db 获取器 RIP 目标、语言目录调用点、难度查询字节与 0x530 步长 | 通过 |
| WARP 离线截图 `--confirm`：模拟确认窗口（状态 8），面板以旁观模式自动弹出、搜索框不抢焦点 | 通过（`artifacts/preview/confirm.png`） |
| WARP 离线截图（1920×1080，真实 pv_field + 舞台名表 + DivaInGameSearch 参照表，选曲背景走真实 CPK 解码）：选择舞台页（中文珍珠白 / 英文经典 / 日文）、检索、已设置页、选项页、选曲标记 | 布局与图片正常（`artifacts/preview/*.png`） |

构建修正：编译器输出改为英文（`VSLANG=1033`）。中文 `/showIncludes` 前缀未被 CMake 识别，头文件改动不会触发重编译；改头文件后曾出现 `Host` 布局不一致导致的预览程序崩溃，干净重建后消失，并已验证改 `panel.h` 会重编依赖它的 4 个源文件。

以上均不代表实机通过。

## 面板实机证据（2026-12-06 用户游玩日志）

- 面板保存与替换生效：`面板：PV812 -> STGNS008（all） 已保存` 后 `PV812 舞台替换：目标=8(STGNS008) 替换field=126/127`；PV62、PV28、PV642 同样生效；“恢复原舞台”也有记录。说明运行时目录（pv_db 场景读取）在实机可用。
- 确认窗口状态：`选曲状态 6 -> 7（确认窗口）`、`7 -> 8`、取消 `8 -> 6`、开始游戏 `8 -> 6 -> 10 -> -1`；每次进入 7 都记录了“自动以旁观模式弹出”。
- **用户反馈的问题**：PV28（ミクミクにしてあげる）换成夏日偶像舞台（STGPV624S01）后葱消失。根因：手持道具对象集 `STGPVnnnHRC` 由游戏按 `stage_indices` 里的舞台名拼出（见 RE 文档第 1 节），列表改成目标舞台后加载的是 `STGPV624HRC`。已修：TaskStage 提交后把列表恢复为原曲（`keep_original_items = true`）；离线核对通过，**待实机复测**（日志应出现 `已把 stage_indices 恢复为原曲列表供道具对象集加载：STGPV711HRC`）。

## 2026-12-06 午后实机验收（HRC 道具 + 目标舞台常驻 Auth3D）

1. **自动回归（4/4 通过）**：
   - `StagePolicyTests`：新增 `STG*_HRC_*` 放行、`STGPV711S01_EFF_105` 舞台内嵌道具保留、目标舞台常驻 Auth3D 筛选（含 `_SNOW` 变体回退与多阶段 `EFF` 兜底）回归用例，全部通过。
   - `HookSiteCheck`：新增 `task_stage_close (0x5C09B0)` Detours 挂接/卸载演练、10 处 Auth3D 原生调用点（含 `Handle::load_req 0x2E1210`）与 `pv_db_pv_field+0x10/+0x58` 字节核对，全部通过。
2. **实机验证（用户复测 + D3D11 截帧对比，全部通过）**：
   - **PV028《みくみくにしてあげる♪ -F2nd Edition-》→ `STGPV624S01`**：`keep_original_items=true` 下双葱（`STGPV711S01_EFF_105`）与小初音（`STGPV711S01_HRC_201`）均正常出现，旧舞台方块/激光保持屏蔽；**Sweet Magic** 实机正常。
   - **PV257《shake it!》→ `STGPV239S01`（PV239《トリコロール・エア・ライン》机场）**：D3D11 截帧对比确认从黑地板毛坯壳恢复为完整白色镜面反光地板、粉紫飞机霓虹天花板、蓝天、地球仪、发光柱与主光源。
   - **PV257《shake it!》→ `STGD2PV037S01_SNOW`（PV037《初恋终结之时》下雪版）**：D3D11 截帧确认命中 `_SNOW` 变体回退与多阶段兜底（`STGD2PV037S01_EFF_002`），从纯黑宇宙下雪恢复为完整雪夜地铁站台。
   - **PV047《ジェミニ / Gemini》（`STGD2PV047S01`）、PV064《Innocence》（`STGD2PV064S01`）、PV214（`STGD2PV214S01`）**：用户实机逐一确认通过。

## 面板实机验收（剩余项）

1. 进入选曲，按 F7：右侧出现面板，“当前歌曲”跟随高亮歌曲；日志无“舞台目录未就绪”的持续报错。
2. 输入歌名（中/日/英/罗马音）或 PV 编号，列表正确；悬停 / 选择时左侧大图切换为对应歌曲的选曲背景（DLC 与 Mod 曲包也有图）。
3. 面板打开时按方向键、确认键，游戏选曲不应移动；Esc/F7 关闭后恢复正常。
4. 选一个舞台点“应用到本曲”，进入该曲：舞台已替换，日志出现 `范围=all(单曲设置)`；回到选曲，“上次进入本曲”显示替换场数；右上角出现替换标记。
5. 对多舞台歌曲（如 PV001）选“只换主舞台”，确认只有主舞台被替换。
6. “恢复原舞台”后再次进入该曲，舞台恢复原样。
7. 与 DivaInGameSearch、DivaExtraModuleSets 同时启用：各自热键、输入屏蔽互不干扰。
8. **选歌确认自动弹出**：选曲按确认出现“游玩 / PV 鉴赏 / 练习”窗口时，面板自动以旁观模式弹出（右上提示“自动弹出”）；此时用键盘/手柄仍能选模式；鼠标点面板可选舞台、应用；点搜索框可打字且游戏不响应；开始游戏或取消后面板收起。日志应出现 `选曲状态 6 -> 7`、`7 -> 8（确认窗口）` 一类记录；若实际窗口对应的状态值不同，把日志发回即可修正。

## Phase 2 播前替换实机验收步骤（参考）

本轮 Agent 只能通过 SSH（会话 0）操作，桌面会话没有运行桥接，无法拉起游戏，因此**未进行实机验证**。验收步骤：

1. 启动游戏后打开 `mods\DivaStageSwap\stage-swap-diagnostics.log`，应看到：
   - `构建校验通过，已安装 change_field / task_stage_set_stage_indices / set_pv_cut Hook。`
   - 若出现“字节不符/构建不符”，插件已自动停用，把日志发回即可。
2. 进入 PV045《Dear》（打歌或 PV 鉴赏均可），加载完成后日志应出现
   `PV45 舞台替换：目标=…(STGD2NS069) 替换field=…/… 原舞台=…(STGD2NS050) 预加载 … -> …`。
3. 画面核对（截图保留替换前后各一张）：
   - 舞台为 STGD2NS069，原舞台 STGD2NS050 不再出现；
   - 人物受光/阴影正常，无整体发灰、过曝、死黑；
   - 镜头运动、角色道具与角色特效仍在；无悬浮的旧场景物件（第 25/26 场原有 `STGD2PV045S01_EFF_*` 应被屏蔽）。
4. 结束返回选曲，再进入一首未配置的歌，确认舞台正常（会话已清空）；反复进出 2~3 次观察无崩溃、无显存明显增长。
5. 可选：`lighting = original` / `hide_scene_auth3d = false` 对照；`verbose_log = true` 会逐个列出 Auth3D 的屏蔽/保留判定。

出现崩溃时：把 `enabled = false` 或从 `config.toml` 的 `priority` 删除 `"DivaStageSwap"` 即可完全停用。
