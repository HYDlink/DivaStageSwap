#pragma once
#include "catalog_runtime.h"
#include "native_hooks.h"
#include "settings.h"
#include "stage_catalog.h"
#include "stage_preview.h"
#include "stage_thumbnail.h"
#include <imgui.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace diva::stageswap {
namespace fs=std::filesystem;

// 参数 size 为实际像素字号，uiScale 为样式缩放倍率（按分辨率自动缩放 × 用户自定义缩放）。
void SetupStyle(float size,float uiScale=1.0f);

// 独立面板：选曲界面右侧，按当前歌曲管理独立舞台槽位与逐条映射，写回云存档 / settings.ini。
class Panel {
public:
    fs::path home,game;
    SwapSettings settings;   // 面板持有的设置副本，保存时整体写回
    ParsedHotkey hotkey;
    ParsedHotkey hotNext,hotPrev;   // 播中热切轮切（默认 Ctrl+F7 / Ctrl+Shift+F7）
    std::string uiOutputMode="auto";
    float uiWhiteNits=0.0f;
    float fontSize=19.0f;
    float uiScaleEffective=1.0f;  // 当前生效的最终缩放倍率（autoScale * settings.uiScale）
    float builtScale=0.0f;        // 上一次构建字体图集时的缩放倍率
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
    std::function<fs::path()> readCloudPath;
    std::function<PreviewImage(int32_t)> peekPreview;
    std::function<LastSwap()> readLastSwap;
    std::function<RuntimeStatus()> readStatus;
    std::function<SwapSettings()> loadSettings;
    std::function<bool(const SwapSettings&)> saveSettings;
    std::function<void(const std::string&)> diagnostic;
    // 二期：舞台缩略图与播中热切。
    std::function<PreviewImage(const std::string&)> peekThumbnail;
    std::function<ThumbnailSource(const std::string&)> thumbnailSource;
    std::function<bool(const std::string&)> thumbnailBlank;
    std::function<std::pair<size_t,size_t>()> thumbnailCounts; // 预置 / 本地补抓
    std::function<HotSwitchState()> readHotSwitch;
    std::function<bool(int32_t)> requestHotSwitch;
    std::function<StudioState()> readStudio;
    // 窗口是否处于前台激活态；未设置时默认 true（离线预览与单测）。
    std::function<bool()> isWindowActive;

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
    bool IsStagesTab() const { return tab_==0 || hotMode_; }
    // 收藏当前选中舞台（Ctrl+D）。
    void RequestToggleFavorite() { pendingToggleFavorite_=true; }
    // 播中热切：在“按播前设置 + 已预加载舞台”之间轮切（delta=±1），面板关闭时也可用。返回是否已排队。
    bool HotCycle(int delta);
    bool InPv() const;
    void OnUserClosed();
    // 窗口失活/失焦时的安全收口：收起面板并清掉所有挂起与文本聚焦，但不置 autoDismissed_。
    void OnWindowDeactivated();
    int32_t SourceSong() const { return sourcePv_; }
    // 供离线预览：模拟选中某个舞台、输入检索词、切换页签、切换专注刷图态。
    void PreviewSelect(int32_t stage) { selectedStage_=stage; }
    void PreviewSearch(const std::string& text);
    void PreviewTab(int tab) { tab_=tab; }
    void PreviewPerSource(int32_t sourceStage) { perSourceMode_=true; sourceStageSel_=sourceStage; }
    void PreviewFocusGallery(bool focus) { galleryFocus_=focus; leftRatio_=focus?0.22f:0.40f; }

private:
    void DrawBadge(const SongSelectState& sel,const StageCatalog* cat);
    void DrawWindow(const StageCatalog* cat,const SongSelectState& sel);
    bool DrawStageImage(const StageCatalog* cat,int32_t stageIdx,ImVec2 a,ImVec2 b,float rounding,int32_t fallbackPv=-1);
    int32_t EffectiveTargetForSource(const StageCatalog* cat,int32_t sourceStage) const;
    void DrawDualPane(const StageCatalog* cat);
    void DrawMappingPane(const StageCatalog* cat,float width,bool narrow);
    void DrawSlotBar(const StageCatalog* cat,float width,bool narrow);
    void DrawSlotManagePopup(const StageCatalog* cat,StageSlotRef target);
    void DrawGalleryPane(const StageCatalog* cat,float width,bool focused);
    void RestoreSourceStage(const StageCatalog* cat,int32_t sourceStage);
    void DrawConfiguredTab(const StageCatalog* cat);
    void DrawOptionsTab();
    void DrawStudioOverlay(const StudioState& studio);
    void DrawHotWindow(const StageCatalog* cat,const HotSwitchState& hot);
    std::vector<int32_t> HotOrder(const StageCatalog* cat,const HotSwitchState& hot) const;
    std::vector<int32_t> FavoriteIndices(const StageCatalog* cat) const;
    void ToggleFavorite(const StageCatalog* cat,int32_t stage);
    std::vector<int32_t> SourceStages(const StageCatalog* cat) const;
    void RefreshResults(const StageCatalog* cat);
    void SyncSelectionForTarget();
    void Apply(const StageCatalog* cat,int32_t stage);
    void Restore();
    bool Save();
    void SetStatus(const char* text,bool error);

    // 独立舞台槽位辅助
    StageSlotRef CurrentSlot() const;
    const StageSlotData* ReadSlotData(StageSlotRef ref) const;
    StageSlotData* MutableSlotData(StageSlotRef ref);
    std::string FormatSlotButtonLabel(StageSlotRef ref,bool compact) const;
    void SwitchSlot(StageSlotRef ref);
    void CreateSongSlot(bool copyCurrent);
    void DeleteSongSlot(int index);
    void ClearSlot(StageSlotRef ref);
    void StepSlot(int delta);

    int32_t sourcePv_=-1;
    bool follow_=true;
    bool openRenamePopup_=false;
    StageSlotRef renameTarget_{};
    StageSlotRef contextSlot_{};
    char renameBuf_[64]{};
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
    struct GalleryItem {
        StageHit hit;
        int32_t groupPv=-1;           // >0 表示同曲折叠后的代表卡片
        std::vector<int32_t> members; // 该曲包含的全部场景下标
        bool blank=false;             // 纯黑/暗场缩略图
    };
    std::vector<StageHit> results_;
    std::vector<GalleryItem> galleryItems_;
    bool groupBySong_=true;
    bool lastGroupBySong_=true;
    int32_t expandedGroupPv_=-1;
    int32_t lastExpandedGroupPv_=-1;
    std::string status_;
    bool statusError_=false;
    std::string loggedReason_;
    ImVec2 lastDisplay_{0,0};
    bool firstFrame_=true;
    ImVec2 lastHotDisplay_{0,0};
    bool firstHotFrame_=true;
    float measuredBelow_=0.0f;
    float measuredFooter_=0.0f;
    bool autoOpened_=false;     // 当前面板由确认窗口自动打开
    bool autoDismissed_=false;  // 本次确认窗口内用户已关闭，不再自动打开
    bool lastConfirming_=false;
    bool pendingQuickApply_=false;
    bool pendingQuickRestore_=false;
    bool pendingDemoteAfter_=false;
    bool clearImGuiFocus_=false;
    float uiScaleDraft_=0.0f;
    bool uiScaleEditing_=false;
    int pendingMove_=0;
    // 方案 H：焦点自适应伸缩双栏 + 逐条映射
    bool perSourceMode_=false;     // 兼容 PreviewPerSource 与逐条映射状态
    bool wholeSongMode_=false;     // 多舞台曲：true = 整首统一替换，false = 按左栏选中源舞台逐条替换
    bool galleryFocus_=false;      // false = 均衡态（左 40% / 右 60%，2 列），true = 专注刷图态（左 22% / 右 78%，3 列）
    float leftRatio_=0.40f;        // 左栏当前平滑插值比例
    int32_t sourceStageSel_=-1;    // 当前选中的源舞台下标
    bool pendingToggleFavorite_=false;
    std::vector<std::string> lastFavorites_;
    bool hotMode_=false;           // 本帧绘制的是 PV 播中热切窗口
    int32_t hotSelected_=-2;       // 热切窗口选中项（-1 = 按播前设置，-2 = 未选）
    bool hotScroll_=false;
};

}
