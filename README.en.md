# DivaStageSwap

English · [简体中文](README.md)

A [DivaModLoader](https://github.com/blueskythlikesclouds/DivaModLoader) plugin for *Hatsune Miku: Project DIVA Mega Mix+* (PC Steam 1.03): swap any song's 3D stage to another song's stage directly from Song Select without repacking, while keeping original camera work, character choreography, and held props.

![DivaStageSwap Song Select stage switcher panel screenshot](docs/images/stage-swap-panel.jpg)

![DivaStageSwap multi-stage per-stage mapping screenshot](docs/images/stage-swap-multistage.jpg)

![DivaStageSwap live in-PV stage hot-switch screenshot](docs/images/stage-swap-hot-switch.jpg)

## Installation

1. Install [DivaModLoader](https://github.com/blueskythlikesclouds/DivaModLoader).
2. Download the latest `DivaStageSwap-v*.zip` from [Releases](https://github.com/HYDlink/DivaStageSwap/releases/latest).
3. Extract the `DivaStageSwap` folder into your game's `mods/` directory (confirming `mods/DivaStageSwap/DivaStageSwap.dll` exists).
4. Enable `DivaStageSwap` in your mod manager (or `config.toml`).

## Usage

### In-game panel (recommended)
1. On **Song Select**, press **`F7`** to open the Stage Swap panel on the right (when the song confirmation popup opens, it also expands passively without blocking mode selection).
2. Search by **song title, kana, romaji, PV ID, or stage name**, and preview each candidate stage's thumbnail.
3. Choose the swap scope (**Whole song** to replace all 3D scenes, or **Main stage** / per-stage mapping for multi-stage songs) and apply.
4. Takes effect immediately when starting Rhythm Game or Watch PV without modifying original game files or scores.

### Favorites, per-stage mapping, hot-switching & Steam Cloud sync
- Click the star or press **`Ctrl + D`** to favorite a stage; favorites pin to the top when the search box is empty.
- For multi-stage songs, assign individual replacement stages for Main stage / Stage 2 / Stage 3 / etc.
- Favorite stages are preloaded when entering a PV: press **`F7`** during playback to open the live switch list, or press **`Ctrl + F7` / `Ctrl + Shift + F7`** to cycle preloaded stages on the fly.
- Watch PV automatically captures real stage thumbnails for stages missing previews. You can also enable **Studio Mode** in Options and enter Watch PV once to batch-capture all missing stage thumbnails.
- Mappings and favorites are saved to `DivaStageSwap.dat` inside your Steam save directory so they sync automatically with **Steam Cloud** (legacy `DivaStageSwap.ini` migrates automatically on first launch).

### Default Controls

| Key | Action |
| --- | --- |
| `F7` | Open / close the Stage Swap panel (focuses panel when in passive mode; opens live switcher during PV) |
| `Up` / `Down` / `PageUp` / `PageDown` | Navigate candidate stages in search |
| `Enter` / Double-click | Apply selected stage |
| `Ctrl + D` | Toggle favorite on stage |
| `Ctrl + F7` / `Ctrl + Shift + F7` | Cycle preloaded stages live during PV playback |
| `Esc` | Close panel |

## Configuration (`settings.ini`)

Settings are stored in `mods/DivaStageSwap/settings.ini` (changes made in-panel save automatically):
- `hotkey`: Panel toggle key (default `F7`).
- `target_stage`: Optional global override stage name (leave empty to disable global override).
- `lighting`: `target` (use target stage lighting, default) or `original` (keep original song lighting).
- `keep_original_items`: `true` keeps original held props (e.g. leeks).
- `language`: `auto` follows the game language, or set `en` / `ja` / `zh-CN`.
- `ui_theme`: `pearl` or `classic`.
- `favorites`: Favorited stages (managed directly via the star button in-panel).
- `hot_switch` / `hot_switch_pool`: Enable in-PV hot-switching and preload pool size (`0–8`, default `4`); `hot_next_hotkey` / `hot_prev_hotkey` customize cycle keys.
- `thumbnail_capture`: `pv` (capture missing thumbnails in Watch PV, default), `always`, or `off`.
- `thumbnail_studio` / `thumbnail_studio_batch`: Batch thumbnail studio mode toggle and batch size (`1–16`, default `8`).
- `pv.<id>.stage.<source> = <target>`: Per-stage mapping entries (written automatically by the panel).
- Optional `stage_aliases.toml`: `STAGE_NAME = "Custom Alias"` to display and search custom stage aliases.

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party component licenses.
