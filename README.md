# DivaStageSwap

《初音未来 Project DIVA Mega Mix+》（PC 1.03）DivaModLoader 插件：无需改包，在选曲界面直接把任意歌曲的 3D 舞台替换为另一首歌的舞台，保留原曲镜头、角色动作与手持道具。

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
