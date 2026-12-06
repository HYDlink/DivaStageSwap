#pragma once
#include "catalog_runtime.h"
#include "native_hooks.h"
#include "settings.h"
#include "stage_catalog.h"
#include "stage_preview.h"
#include <imgui.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace diva::stageswap {
namespace fs=std::filesystem;

// 参数 size 为字号；建立字体图集并套用当前主题。
void SetupStyle(float size);

// 独立面板：选曲界面右侧，按当前歌曲选择目标舞台（整首换 / 只换主舞台），写回 settings.ini。
class Panel {
public:
    fs::path home,game;
    SwapSettings settings;   // 面板持有的设置副本，保存时整体写回
    ParsedHotkey hotkey;
    std::string uiOutputMode="auto";
    float uiWhiteNits=0.0f;
    float fontSize=19.0f;
    bool open=false;
    // 旁观模式：自动弹出时键盘/手柄仍归游戏；鼠标在面板上或正在输入文字时才归面板。
    bool passive=false;
    bool passiveTextInput=false;  // 上一帧 io.WantTextInput
    bool passiveMouseOver=false;  // 上一帧 io.WantCaptureMouse
    bool fontDirty=false;
    bool styleDirty=false;
    ImVec4 hdrBackgroundBounds{0,0,0,0};

    bool HitTestPanel(float x,float y) const {
        return open && hdrBackgroundBounds.z>hdrBackgroundBounds.x && hdrBackgroundBounds.w>hdrBackgroundBounds.y
            && x>=hdrBackgroundBounds.x && x<=hdrBackgroundBounds.z
            && y>=hdrBackgroundBounds.y && y<=hdrBackgroundBounds.w;
    }

    std::function<void()> onFirstOpen;
    std::function<void()> onOpen;
    // 数据来源；离线预览程序注入假数据。
    std::function<std::shared_ptr<const StageCatalog>()> readCatalog;
    std::function<SongSelectState()> readSongSelect;
    std::function<ActiveSlotInfo()> readActiveSlot;
    std::function<fs::path()> readCloudPath;
    std::function<PreviewImage(int32_t)> peekPreview;
    std::function<LastSwap()> readLastSwap;
    std::function<RuntimeStatus()> readStatus;
    std::function<SwapSettings()> loadSettings;
    std::function<bool(const SwapSettings&)> saveSettings;
    std::function<void(const std::string&)> diagnostic;

    void ReloadSettings();
    bool ShouldDrawBadge();
    // 本帧是否需要进入 ImGui 帧：面板打开、显示标记，或确认窗口状态需要处理自动弹出/收起。
    bool WantsFrame();
    void Draw();
    // 切换面板操作的歌曲（预选其当前设置）。
    void SetSourceSong(int32_t pvId);
    // 宿主在热键 / 关闭时调用：旁观转完整接管、退回旁观、快捷应用/还原、用户主动关闭。
    void Promote();
    void DemoteToPassive();
    bool IsAutoOpened() const { return autoOpened_; }
    void RequestQuickApply(bool demoteAfter);
    void RequestQuickRestore(bool demoteAfter);
    void QueueListMove(int delta) { pendingMove_+=delta; }
    bool IsStagesTab() const { return tab_==0; }
    void OnUserClosed();
    int32_t SourceSong() const { return sourcePv_; }
    // 供离线预览：模拟选中某个舞台、输入检索词、切换页签。
    void PreviewSelect(int32_t stage) { selectedStage_=stage; }
    void PreviewSearch(const std::string& text);
    void PreviewTab(int tab) { tab_=tab; }

private:
    void DrawBadge(const SongSelectState& sel,const StageCatalog* cat);
    void DrawWindow(const StageCatalog* cat,const SongSelectState& sel);
    void DrawSourceHeader(const StageCatalog* cat);
    void DrawPreview(const StageCatalog* cat,float height);
    void DrawModeRow(const StageCatalog* cat);
    void DrawSearchRow(const StageCatalog* cat);
    void DrawResults(const StageCatalog* cat,float height);
    void DrawFooter(const StageCatalog* cat);
    void DrawConfiguredTab(const StageCatalog* cat);
    void DrawOptionsTab();
    void RefreshResults(const StageCatalog* cat);
    void SyncSelectionForTarget();
    void Apply(const StageCatalog* cat,int32_t stage);
    void Restore();
    bool Save();
    void SetStatus(const char* text,bool error);

    int32_t sourcePv_=-1;
    bool follow_=true;
    ActiveSlotInfo activeSlot_{};
    bool bindToSlot_=false;
    int tab_=0;
    int32_t selectedStage_=-1;
    int32_t hoveredStage_=-1;
    bool scrollToSelected_=false;
    bool focusSearch_=false;
    SwapScope pendingScope_=SwapScope::All;
    char search_[256]{};
    std::string lastQuery_;
    int filter_=0;
    int lastFilter_=-1;
    uint64_t lastGeneration_=0;
    std::vector<StageHit> results_;
    std::string status_;
    bool statusError_=false;
    std::string loggedReason_;
    ImVec2 lastDisplay_{0,0};
    bool firstFrame_=true;
    float measuredBelow_=0.0f;
    float measuredFooter_=0.0f;
    bool autoOpened_=false;     // 当前面板由确认窗口自动打开
    bool autoDismissed_=false;  // 本次确认窗口内用户已关闭，不再自动打开
    bool lastConfirming_=false;
    bool pendingQuickApply_=false;
    bool pendingQuickRestore_=false;
    bool pendingDemoteAfter_=false;
    bool clearImGuiFocus_=false;
    int pendingMove_=0;
};

}
