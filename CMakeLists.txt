cmake_minimum_required(VERSION 3.24)
project(DivaStageSwap VERSION 0.2.3 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_options(
  $<$<COMPILE_LANGUAGE:CXX>:/utf-8>
  $<$<COMPILE_LANGUAGE:CXX>:/W4>
  $<$<COMPILE_LANGUAGE:CXX>:/permissive->)
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
# Release 也生成 PDB，便于定位崩溃（不随 Mod 分发）。
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/Zi>)
add_link_options(/DEBUG /OPT:REF /OPT:ICF)

set(DETOURS_DIR third_party/vendor/detours-source/src)
add_library(detours STATIC
  ${DETOURS_DIR}/detours.cpp
  ${DETOURS_DIR}/modules.cpp
  ${DETOURS_DIR}/disasm.cpp
  ${DETOURS_DIR}/image.cpp
  ${DETOURS_DIR}/creatwth.cpp
  ${DETOURS_DIR}/disolx86.cpp
  ${DETOURS_DIR}/disolx64.cpp
  ${DETOURS_DIR}/disolia64.cpp
  ${DETOURS_DIR}/disolarm.cpp
  ${DETOURS_DIR}/disolarm64.cpp)
target_include_directories(detours PUBLIC ${DETOURS_DIR})
set_property(TARGET detours PROPERTY CXX_STANDARD 14)
target_compile_options(detours PRIVATE /permissive /W0)

# libwebp 静态库（仅编核心编解码器 webp，用于舞台缩略图 WebP 编码与解码）。
set(WEBP_BUILD_ANIM_UTILS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_CWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_DWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_GIF2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_IMG2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_VWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPINFO OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_LIBWEBPMUX OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPMUX OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBP_JS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_FUZZTEST OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/vendor/libwebp EXCLUDE_FROM_ALL)

add_executable(I18nGen tools/i18n_gen.cpp)
target_include_directories(I18nGen PRIVATE third_party/vendor/toml)

file(GLOB I18N_LOCALES CONFIGURE_DEPENDS locales/*.toml)
set(I18N_OUT ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_custom_command(OUTPUT ${I18N_OUT}/i18n_keys.h ${I18N_OUT}/i18n_data.inc
  COMMAND I18nGen ${CMAKE_CURRENT_SOURCE_DIR}/locales ${I18N_OUT}
  DEPENDS I18nGen ${I18N_LOCALES})
add_custom_target(i18n_generated DEPENDS ${I18N_OUT}/i18n_keys.h ${I18N_OUT}/i18n_data.inc)

# 纯逻辑：替换决策、Auth3D 适配、设置、舞台目录与检索（不触碰游戏内存）。
add_library(stage_swap_core STATIC
  src/stage_policy.cpp
  src/auth3d_adapter.cpp
  src/settings.cpp
  src/stage_catalog.cpp
  src/thumbnail_image.cpp)
target_include_directories(stage_swap_core PUBLIC src)
target_link_libraries(stage_swap_core PUBLIC normaliz)

# 运行时：原生 Hook、Auth3D 运行期修补、运行时目录读取、界面（ImGui DX11）。
add_library(stage_swap_ui STATIC
  src/native_hooks.cpp
  src/auth3d_runtime_patch.cpp
  src/catalog_runtime.cpp
  src/i18n.cpp
  src/panel.cpp
  src/host.cpp
  src/ui_theme.cpp
  src/stage_preview.cpp
  src/stage_thumbnail.cpp
  src/ui_color_output.cpp
  src/ui_color_profile.cpp
  third_party/vendor/imgui/imgui.cpp
  third_party/vendor/imgui/imgui_draw.cpp
  third_party/vendor/imgui/imgui_tables.cpp
  third_party/vendor/imgui/imgui_widgets.cpp
  third_party/vendor/imgui/backends/imgui_impl_win32.cpp
  third_party/vendor/imgui/backends/imgui_impl_dx11.cpp)
add_dependencies(stage_swap_ui i18n_generated)
target_include_directories(stage_swap_ui PUBLIC src ${I18N_OUT} third_party/vendor/imgui third_party/vendor/imgui/backends
  PRIVATE third_party/vendor/toml third_party/vendor/libwebp/src)
target_link_libraries(stage_swap_ui PUBLIC stage_swap_core detours webp d3d11 dxgi d3dcompiler imm32 dwmapi windowscodecs ole32 oleaut32)

add_library(DivaStageSwap SHARED src/mod.cpp)
target_link_libraries(DivaStageSwap PRIVATE stage_swap_ui)

# 离线预览：WARP 渲染面板并截图（不加载游戏、不写设置）。
add_executable(StageSwapPreview WIN32 src/preview.cpp)
target_link_libraries(StageSwapPreview PRIVATE stage_swap_ui windowscodecs shell32 ole32)

enable_testing()
add_executable(StagePolicyTests tests/stage_policy_tests.cpp)
target_link_libraries(StagePolicyTests PRIVATE stage_swap_core)
add_test(NAME 舞台替换决策与设置解析 COMMAND StagePolicyTests)

add_executable(CatalogTests tests/catalog_tests.cpp)
target_link_libraries(CatalogTests PRIVATE stage_swap_core)
add_test(NAME 舞台目录检索与设置写回 COMMAND CatalogTests)

add_executable(DllCheck tests/dll_check.cpp)
add_test(NAME DML导出检查 COMMAND DllCheck "$<TARGET_FILE:DivaStageSwap>")

add_executable(HostInputTests tests/host_input_tests.cpp)
target_link_libraries(HostInputTests PRIVATE stage_swap_ui)
add_test(NAME 宿主输入状态机与IME回归 COMMAND HostInputTests)

# 离线 Hook 点演练：需要本机已安装的 PC 1.03 游戏本体（只读映射，不执行游戏代码）。
set(DIVA_GAME_EXE "E:/SteamLibrary/steamapps/common/Hatsune Miku Project DIVA Mega Mix Plus/DivaMegaMix.exe" CACHE FILEPATH "DivaMegaMix.exe 路径")
add_executable(HookSiteCheck tests/hook_site_check.cpp)
target_include_directories(HookSiteCheck PRIVATE src)
target_link_libraries(HookSiteCheck PRIVATE detours)
if(EXISTS "${DIVA_GAME_EXE}")
  add_test(NAME 游戏本体Hook点离线演练 COMMAND HookSiteCheck "${DIVA_GAME_EXE}")
endif()
