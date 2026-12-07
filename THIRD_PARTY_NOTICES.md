# 依赖与数据来源

| 内容 | 版本 | 来源与许可证 |
| --- | --- | --- |
| Dear ImGui 核心、Win32、DX11 后端 | v1.88（与 DivaExtraModuleSets 同一份，含 FramebufferScale 补丁） | https://github.com/ocornut/imgui ，MIT（`licenses/ImGui.txt`） |
| Microsoft Detours | v4.0.1 | https://github.com/microsoft/Detours ，MIT（`licenses/Detours.md`） |
| toml++ | v3.1.0 | https://github.com/marzer/tomlplusplus ，MIT（`licenses/toml++.txt`） |
| libwebp | v1.5.0（静态链接至 `DivaStageSwap.dll`） | https://chromium.googlesource.com/webm/libwebp ，BSD-3-Clause（`licenses/libwebp-COPYING.txt`）；用于舞台缩略图 WebP 编解码，无外部运行库依赖 |
| MmlCpkBridge.dll / DivaTextureDecoder.dll | 接口版本 82380（与 DivaExtraModuleSets 同一份构建） | 基于 MikuMikuLibrary 与 bcdec，许可证见 `licenses/MikuMikuLibrary*.md`、`licenses/bcdec.txt`；只读解析 CPK/FARC/精灵图 |
| DIVA Mod Loader 接口 | — | https://github.com/blueskythlikesclouds/DivaModLoader ，MIT（`licenses/DivaModLoader.md`） |
| ReDIVA / QuantumSwitch / NewClassics / MikuMikuSwitchPlugin | — | 结构语义、选曲状态布局与界面配色参考，各附原许可证文本 |

- 面板检索可选读取 DivaInGameSearch 的 `song_aliases_reference.toml` / `song_aliases.toml`（只读，不修改）。
- 中文与日文字体在运行时只读使用 Windows 系统字体目录（`%WINDIR%\Fonts`），不重新分发字体文件。
