# DivaStageSwap

[English](README.en.md) · 简体中文

《初音未来 Project DIVA Mega Mix+》（PC 1.03）DivaModLoader 插件：无需改包，在选曲界面直接把任意歌曲的 3D 舞台替换为另一首歌的舞台，保留原曲镜头、角色动作与手持道具。

[演示视频](https://www.bilibili.com/video/BV1fZCMzmEj6/)

![DivaStageSwap 选曲界面舞台切换面板实机截图](docs/images/stage-swap-panel.jpg)

![DivaStageSwap 多舞台逐个映射实机截图](docs/images/stage-swap-multistage.jpg)

![DivaStageSwap PV 播放中热切舞台实机截图](docs/images/stage-swap-hot-switch.jpg)

## 安装方法

1. 在 [Releases](https://github.com/HYDlink/DivaStageSwap/releases) 下载最新 `DivaStageSwap-v*.zip`。
2. 解压得到 `DivaStageSwap` 文件夹，放入游戏根目录的 `mods/` 下（确保路径为 `mods/DivaStageSwap/DivaStageSwap.dll`）。
3. 在 DivaModLoader 管理器（或 `config.toml`）中启用 `DivaStageSwap`。

## 使用方式

### 游戏内面板（推荐）
1. 进入 **选曲界面**，按 **`F7`** 打开右侧舞台切换面板（选歌确认弹出模式窗口时也会自动以旁观模式展开，不影响选模式）。
2. 在搜索框中输入 **歌名 / 假名 / 罗马音 / PV 编号 / 舞台名** 检索目标舞台，右侧可预览对应歌曲背景图。
3. 选择替换范围：**整首换**（替换全部 3D 场景）或 **只换主舞台**，点击 **应用到本曲** 即可。
4. 开始游玩或进入 PV 鉴赏时生效，不修改任何游戏原文件与存档成绩。

### 收藏、逐个映射与播中切换
- 列表行尾点 **☆** 或按 **`Ctrl+D`** 收藏舞台，不搜索时收藏置顶。
- 多舞台歌曲可选底栏的 **逐个映射**，为“主舞台 / 舞台 2 …”分别指定目标舞台。
- 进入 PV 时会额外预加载前几个收藏舞台；播放中按 **`F7`** 打开切换列表，或用 **`Ctrl+F7` / `Ctrl+Shift+F7`** 轮切（只能切到已预加载的舞台）。
- PV 鉴赏时会自动给缺图的舞台截一张缩略图，之后面板大图显示真实舞台截图。
- 想一次生成全部舞台截图：选项页打开 **摄影棚模式**，进入一首 PV 鉴赏，画面定格后会自动逐批加载并截取所有缺图的舞台（顶部有进度，完成后从暂停菜单退出）。
- 收藏与舞台设置一起保存在 Steam 存档目录的 `DivaStageSwap.dat`，随云存档同步（游戏只同步 `.dat` 文件；旧版的 `DivaStageSwap.ini` 会在首次启动时自动迁移）。

### 常用快捷键
| 操作 | 作用 |
| --- | --- |
| `F7` | 打开 / 关闭舞台切换面板（旁观模式下按 `F7` 转为完整控制） |
| `↑` / `↓` / `PageUp` / `PageDown` | 在搜索框中切换候选舞台 |
| `Enter` / 双击列表项 | 应用选中的舞台 |
| `Esc` | 关闭面板 |

## 常见设置（`settings.ini`）

配置文件位于 `mods/DivaStageSwap/settings.ini`（面板内的修改会自动保存于此）：
- `hotkey`：面板快捷键（默认 `F7`）。
- `target_stage`：全局默认目标舞台名（留空表示不全局替换）。
- `lighting`：`target`（使用目标舞台光照，默认）或 `original`（沿用原曲光照）。
- `keep_original_items`：`true` 保留原曲手持道具（如葱等）。
- `language`：`auto` 跟随游戏语言，或设为 `zh-CN` / `en` / `ja`。
- `ui_theme`：`pearl` 或 `classic`。
- `favorites`：收藏的舞台（面板里点星标即可）。
- `hot_switch` / `hot_switch_pool`：播中切换开关与预加载数量（0–8，默认 4）；`hot_next_hotkey` / `hot_prev_hotkey` 轮切热键。
- `thumbnail_capture`：`pv`（仅 PV 鉴赏补抓缩略图，默认）、`always` 或 `off`。
- `thumbnail_studio` / `thumbnail_studio_batch`：摄影棚批量渲染开关与每批加载数（1–16，默认 8）。
- `pv.<编号>.stage.<源舞台> = 目标舞台`：逐个映射（面板“逐个映射”会自动写入）。
- 可选 `stage_aliases.toml`：`舞台名 = "别名"`，面板标题显示别名并可检索。
