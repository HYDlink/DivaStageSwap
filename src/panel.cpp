#include "panel.h"
#include "i18n.h"
#include "search_ui_style.h"
#include "ui_theme.h"
#include "utf8_util.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace diva::stageswap {
namespace {
std::string L(const char* text,const char* id) { return std::string(text)+"###"+id; }

std::string SongTitle(const CatalogSong& s) {
    if(PrefersEnglishTitles() && !s.english.empty()) return s.english;
    if(!s.name.empty()) return s.name;
    return Trf(Tx::stage_unknown_song,{{"pv",std::to_string(s.pvId)}});
}
std::string SongTitle(const StageCatalog* cat,int32_t pv) {
    if(cat) if(const auto* s=cat->FindSong(pv)) return SongTitle(*s);
    return Trf(Tx::stage_unknown_song,{{"pv",std::to_string(pv)}});
}
std::string Pad3(int v) {
    char buf[16]{};
    std::snprintf(buf,sizeof(buf),"%03d",v);
    return buf;
}
// 主标题始终用人类可读名称：舞台别名 > 本主歌名 > 第一首实际使用者（跨编号 / F2nd 舞台）> 通用舞台代表曲目。
// 内部舞台名退居副标题（仍参与检索）。
std::string StageTitle(const StageCatalog* cat,const CatalogStage& st) {
    if(!st.alias.empty()) return st.alias;
    std::string out;
    switch(st.kind) {
    case StageKind::SongStage:
    case StageKind::SongStageD2: {
        const int32_t pv=st.titlePv>0?st.titlePv:st.ownerPv;
        const auto song=SongTitle(cat,pv);
        out=st.sceneNumber>0?Trf(Tx::stage_scene,{{"song",song},{"n",std::to_string(st.sceneNumber)}})
                            :Trf(Tx::stage_song_only,{{"song",song}});
        break;
    }
    case StageKind::Common:
    case StageKind::CommonD2: {
        const std::string n=st.kind==StageKind::Common?Pad3(st.sceneNumber):"D2-"+Pad3(st.sceneNumber);
        if(st.titlePv>0) {
            const auto song=SongTitle(cat,st.titlePv);
            const size_t count=st.usedBy.size();
            out=count>1?Trf(Tx::stage_common_songs,{{"song",song},{"count",std::to_string(count)},{"n",n}})
                       :Trf(Tx::stage_common_song,{{"song",song},{"n",n}});
        } else {
            out=st.kind==StageKind::Common?Trf(Tx::stage_common,{{"n",Pad3(st.sceneNumber)}}):Trf(Tx::stage_common_d2,{{"n",Pad3(st.sceneNumber)}});
        }
        break;
    }
    default:
        out=st.titlePv>0?Trf(Tx::stage_song_only,{{"song",SongTitle(cat,st.titlePv)}})+"  ·  "+st.name:st.name;
        break;
    }
    if(!st.variant.empty() && st.kind!=StageKind::Other) out+=Trf(Tx::stage_variant,{{"variant",st.variant}});
    return out;
}
std::string StageTitle(const StageCatalog* cat,int32_t index,const std::string& fallbackName={}) {
    if(cat) if(const auto* st=cat->FindStage(index)) return StageTitle(cat,*st);
    return fallbackName;
}
std::string StageSub(const StageCatalog* cat,const CatalogStage& st) {
    std::string usage;
    const int count=static_cast<int>(st.usedBy.size());
    if(count==0) usage=Tr(Tx::stage_unused);
    else if(st.ownerPv>0 && st.usedBy.front()==st.ownerPv && count==1) usage=Trf(Tx::stage_used_by,{{"count","1"}});
    else {
        // 通用舞台或被别的歌借用：列出第一首非本主的使用者。
        int32_t first=st.usedBy.front();
        for(const int32_t pv:st.usedBy) if(pv!=st.ownerPv) { first=pv; break; }
        usage=(st.kind==StageKind::SongStage || st.kind==StageKind::SongStageD2) && first==st.ownerPv
            ?Trf(Tx::stage_used_by,{{"count",std::to_string(count)}})
            :Trf(Tx::stage_used_by_first,{{"count",std::to_string(count)},{"song",SongTitle(cat,first)}});
    }
    return st.name+"  ·  "+usage;
}

// 按 UTF-8 字符截断并加省略号，保证不超过 maxWidth。
void DrawClipped(ImDrawList* dl,ImVec2 pos,float maxWidth,ImU32 color,const std::string& text,bool bold=false) {
    if(maxWidth<=4) return;
    std::string shown=text;
    if(ImGui::CalcTextSize(shown.c_str()).x>maxWidth) {
        const float ell=ImGui::CalcTextSize("…").x;
        size_t end=shown.size();
        while(end>0) {
            do { --end; } while(end>0 && (static_cast<unsigned char>(shown[end])&0xC0)==0x80);
            if(ImGui::CalcTextSize(shown.c_str(),shown.c_str()+end).x+ell<=maxWidth) break;
        }
        shown=shown.substr(0,end)+"…";
    }
    dl->AddText(pos,color,shown.c_str());
    if(bold) dl->AddText({pos.x+0.6f,pos.y},color,shown.c_str());
}

// 右对齐小标签，返回标签左边界。
float DrawTag(ImDrawList* dl,float right,float centerY,const char* text,ImU32 bg,ImU32 fg) {
    const ImVec2 ts=ImGui::CalcTextSize(text);
    const float padX=7.0f,padY=2.0f;
    const ImVec2 min{right-ts.x-padX*2,centerY-ts.y*0.5f-padY};
    const ImVec2 max{right,centerY+ts.y*0.5f+padY};
    dl->AddRectFilled(min,max,bg,Palette().badgeRounding);
    dl->AddText({min.x+padX,min.y+padY},fg,text);
    return min.x;
}

ImU32 U32(const ImVec4& v) { return ImGui::ColorConvertFloat4ToU32(v); }

bool Segment(const char* label,bool selected,float width) {
    return ThemedTabButton(label,selected,{std::max(width,ImGui::CalcTextSize(label,nullptr,true).x+28.0f),ImGui::GetFrameHeight()+6.0f});
}

// 逐个映射里的源舞台称呼：“主舞台 / 舞台 2 / 舞台 3 …”（按首次出现顺序）。
std::string SourceLabel(const CatalogSong* song,const std::vector<int32_t>& sources,int32_t stage) {
    const int32_t main=song?song->mainStage:-1;
    if(stage==main) return Tr(Tx::source_stage_main);
    int n=2;
    for(const int32_t s:sources) {
        if(s==stage) break;
        if(s!=main) ++n;
    }
    return Trf(Tx::source_stage_n,{{"n",std::to_string(n)}});
}

std::string SlotLabel(SlotRef slot) {
    if(slot.kind==SlotKind::Song && slot.index>=0 && slot.index<10)
        return Trf(Tx::slot_song,{{"index",std::to_string(slot.index+1)}});
    if(slot.kind==SlotKind::Shared && slot.index>=0 && slot.index<26)
        return Trf(Tx::slot_shared,{{"letter",std::string(1,static_cast<char>('A'+slot.index))}});
    return Tr(Tx::slot_song_all);
}
}

void SetupStyle(float size,float uiScale) {
    auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;
    io.LogFilename=nullptr;
    io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags|=ImGuiConfigFlags_NoMouseCursorChange;

    static ImVector<ImWchar> ranges;
    ranges.clear();
    {
        ImFontGlyphRangesBuilder builder;
        builder.AddRanges(io.Fonts->GetGlyphRangesChineseFull());
        builder.AddRanges(io.Fonts->GetGlyphRangesJapanese());
        builder.AddText("★☆·—↑↓←→…–♪♫♡♥♦♣♠※◎○●△▲▽▼□■◇◆（）⤢⤡");
        for(int i=0;i<kTxCount;++i) builder.AddText(Tr(static_cast<Tx>(i)));
        builder.BuildRanges(&ranges);
    }
    wchar_t windows[MAX_PATH]{};
    GetWindowsDirectoryW(windows,MAX_PATH);
    const auto fonts=fs::path(windows)/"Fonts";
    const auto yahei=fonts/"msyh.ttc";
    const bool chinese=CurrentLocale()=="zh-CN";
    const std::vector<fs::path> candidates=chinese
        ?std::vector<fs::path>{yahei,fonts/"YuGothM.ttc",fonts/"meiryo.ttc"}
        :std::vector<fs::path>{fonts/"YuGothM.ttc",fonts/"meiryo.ttc",yahei};
    const auto primary=std::find_if(candidates.begin(),candidates.end(),[](const fs::path& p){ std::error_code ec; return fs::exists(p,ec); });
    if(primary==candidates.end()) {
        io.Fonts->AddFontDefault();
    } else {
        io.Fonts->AddFontFromFileTTF(Utf8(primary->wstring()).c_str(),size,nullptr,ranges.Data);
        std::error_code ec;
        if(!chinese && *primary!=yahei && fs::exists(yahei,ec)) {
            ImFontConfig merge;
            merge.MergeMode=true;
            io.Fonts->AddFontFromFileTTF(Utf8(yahei.wstring()).c_str(),size,&merge,ranges.Data);
        }
    }
    ApplyUiTheme(ImGui::GetStyle());
    if(uiScale>0.0f && uiScale!=1.0f) ImGui::GetStyle().ScaleAllSizes(uiScale);
}

void Panel::ReloadSettings() {
    settings=loadSettings?loadSettings():LoadSettings(home/"settings.ini");
    hotkey=ParseHotkey(settings.hotkey);
    if(!hotkey.valid) hotkey=ParseHotkey("F7");
    hotNext=ParseHotkey(settings.hotNextHotkey);
    hotPrev=ParseHotkey(settings.hotPrevHotkey);
    uiOutputMode=settings.uiColorOutput;
    if(settings.fontSize!=fontSize) { fontSize=settings.fontSize; fontDirty=true; }
    if(const auto theme=ParseUiTheme(settings.uiTheme);theme && *theme!=CurrentUiTheme()) {
        SetUiTheme(*theme);
        styleDirty=true;
    }
}

void Panel::PreviewSearch(const std::string& text) {
    std::snprintf(search_,sizeof(search_),"%s",text.c_str());
}

void Panel::SetStatus(const char* text,bool error) {
    status_=text;
    statusError_=error;
}

bool Panel::Save() {
    return saveSettings && saveSettings(settings);
}

std::vector<int32_t> Panel::FavoriteIndices(const StageCatalog* cat) const {
    std::vector<int32_t> out;
    if(!cat) return out;
    for(const auto& name:settings.favorites)
        if(const auto* st=cat->FindStageByName(name)) out.push_back(st->index);
    return out;
}

void Panel::ToggleFavorite(const StageCatalog* cat,int32_t stage) {
    const auto* st=cat?cat->FindStage(stage):nullptr;
    if(!st) { SetStatus(Tr(Tx::action_select_first),true); return; }
    const bool now=::diva::stageswap::ToggleFavorite(settings,st->name);
    const bool ok=Save();
    SetStatus(ok?Tr(now?Tx::favorite_added:Tx::favorite_removed):Tr(Tx::action_save_failed),!ok);
    if(diagnostic) diagnostic(std::string("面板：")+(now?"收藏 ":"取消收藏 ")+st->name+(ok?"":"（保存失败）"));
}

std::vector<int32_t> Panel::SourceStages(const StageCatalog* cat) const {
    const auto* song=(cat && sourcePv_>0)?cat->FindSong(sourcePv_):nullptr;
    if(!song) return {};
    auto out=DistinctSourceStages(song->fieldStages,[cat](int32_t i){ const auto* st=cat->FindStage(i); return st?st->name:std::string(); });
    // 主舞台排第一，其余按首次出现顺序（与“舞台 2 / 舞台 3 …”编号一致）。
    if(const auto it=std::find(out.begin(),out.end(),song->mainStage);it!=out.end()) std::rotate(out.begin(),it,it+1);
    return out;
}

void Panel::SyncSelectionForTarget() {
    selectedStage_=-1;
    pendingScope_=SwapScope::All;
    if(sourcePv_<=0 || !readCatalog) return;
    const auto cat=readCatalog();
    if(!cat || !cat->ready) return;
    const auto sources=SourceStages(cat.get());
    if(sources.size()<=1) {
        wholeSongMode_=true;
        perSourceMode_=false;
        sourceStageSel_=sources.empty()?-1:sources.front();
    } else {
        if(std::find(sources.begin(),sources.end(),sourceStageSel_)==sources.end())
            sourceStageSel_=sources.front();
        perSourceMode_=!wholeSongMode_;
    }
    if(!wholeSongMode_ && sources.size()>1) {
        selectedStage_=EffectiveTargetForSource(cat.get(),sourceStageSel_);
    } else {
        const auto target=ResolveTarget(settings,sourcePv_,bindToSlot_?activeSlot_.slot:SlotRef{});
        if(!target.stage.empty())
            if(const auto* st=cat->FindStageByName(target.stage)) selectedStage_=st->index;
    }
    // 方案 H：不再自动把右栏滚动到当前已选舞台，避免卷走收藏或导致画面乱跳。
}

int32_t Panel::EffectiveTargetForSource(const StageCatalog* cat,int32_t sourceStage) const {
    if(!cat || sourcePv_<=0 || sourceStage<0) return -1;
    const auto* src=cat->FindStage(sourceStage);
    if(!src) return -1;
    if(const auto it=settings.perSource.find(PvStageKey{sourcePv_,src->name});it!=settings.perSource.end()) {
        if(IsKeepOriginal(it->second)) return -1;
        if(const auto* dst=cat->FindStageByName(it->second)) return dst->index;
        return -1;
    }
    const auto resolved=ResolveTarget(settings,sourcePv_,bindToSlot_?activeSlot_.slot:SlotRef{});
    if(resolved.stage.empty()) return -1;
    if(resolved.scope==SwapScope::Main) {
        const auto* song=cat->FindSong(sourcePv_);
        if(!song || song->mainStage!=sourceStage) return -1;
    }
    if(const auto* dst=cat->FindStageByName(resolved.stage)) return dst->index;
    return -1;
}

void Panel::RestoreSourceStage(const StageCatalog* cat,int32_t sourceStage) {
    if(!cat || sourcePv_<=0 || sourceStage<0) return;
    const auto* src=cat->FindStage(sourceStage);
    if(!src) return;
    const PvStageKey key{sourcePv_,src->name};
    if(!ResolveTarget(settings,sourcePv_,activeSlot_.slot).stage.empty()) settings.perSource[key]="none";
    else settings.perSource.erase(key);
    if(sourceStageSel_==sourceStage) selectedStage_=-1;
    const bool ok=Save();
    SetStatus(Tr(ok?Tx::action_source_restored:Tx::action_save_failed),!ok);
    if(diagnostic) diagnostic("面板：PV"+std::to_string(sourcePv_)+" 逐个映射 "+src->name+" 恢复原样"+(ok?" 已保存":" 保存失败"));
}

void Panel::SetSourceSong(int32_t pvId) {
    sourcePv_=pvId;
    if(activeSlot_.valid && activeSlot_.slot.IsValid()) {
        bindToSlot_=settings.perPvSlot.contains(PvSlotKey{pvId,activeSlot_.slot});
    } else {
        bindToSlot_=false;
    }
    SyncSelectionForTarget();
    status_.clear();
}

void Panel::Apply(const StageCatalog* cat,int32_t stage) {
    if(sourcePv_<=0) { SetStatus(Tr(Tx::action_need_song),true); return; }
    const auto* st=cat?cat->FindStage(stage):nullptr;
    if(!st) { SetStatus(Tr(Tx::action_select_first),true); return; }
    const auto sources=SourceStages(cat);
    const bool isPerSource=(!wholeSongMode_ && sources.size()>1);
    if(isPerSource) {
        const auto* src=cat->FindStage(sourceStageSel_);
        if(!src) { SetStatus(Tr(Tx::action_need_source),true); return; }
        const PvStageKey key{sourcePv_,src->name};
        if(_stricmp(src->name.c_str(),st->name.c_str())==0) {
            if(!ResolveTarget(settings,sourcePv_,activeSlot_.slot).stage.empty()) settings.perSource[key]="none";
            else settings.perSource.erase(key);
        } else {
            settings.perSource[key]=st->name;
        }
        selectedStage_=stage;
        const bool ok=Save();
        SetStatus(Tr(ok?Tx::action_source_saved:Tx::action_save_failed),!ok);
        if(diagnostic) diagnostic("面板：PV"+std::to_string(sourcePv_)+" 逐个映射 "+src->name+" -> "+st->name+(ok?" 已保存":" 保存失败"));
        return;
    }
    // 整首统一替换：清除旧的逐条映射，避免互相覆盖。
    for(auto it=settings.perSource.lower_bound(PvStageKey{sourcePv_,{}});it!=settings.perSource.end() && it->first.pvId==sourcePv_;)
        it=settings.perSource.erase(it);
    const bool useSlot=bindToSlot_ && activeSlot_.valid && activeSlot_.slot.IsValid();
    if(useSlot) {
        settings.perPvSlot[PvSlotKey{sourcePv_,activeSlot_.slot}]=PvOverride{st->name,SwapScope::All};
    } else {
        settings.perPv[sourcePv_]=PvOverride{st->name,SwapScope::All};
    }
    selectedStage_=stage;
    const bool ok=Save();
    SetStatus(Tr(ok?Tx::action_saved:Tx::action_save_failed),!ok);
    if(diagnostic) {
        const std::string slotInfo=useSlot?(" ["+FormatSlotKey(activeSlot_.slot)+"]"):std::string();
        diagnostic("面板：PV"+std::to_string(sourcePv_)+slotInfo+" -> "+st->name+"（all）"+(ok?" 已保存":" 保存失败"));
    }
}

void Panel::Restore() {
    if(sourcePv_<=0) { SetStatus(Tr(Tx::action_need_song),true); return; }
    if(perSourceMode_) {
        const auto cat=readCatalog?readCatalog():nullptr;
        const auto* src=cat?cat->FindStage(sourceStageSel_):nullptr;
        if(!src) { SetStatus(Tr(Tx::action_need_source),true); return; }
        const PvStageKey key{sourcePv_,src->name};
        // 有整首 / 主舞台设置时写 none 才能让这个源舞台保持原样，否则直接删除。
        if(!ResolveTarget(settings,sourcePv_,activeSlot_.slot).stage.empty()) settings.perSource[key]="none";
        else settings.perSource.erase(key);
        selectedStage_=-1;
        const bool ok=Save();
        SetStatus(Tr(ok?Tx::action_source_restored:Tx::action_save_failed),!ok);
        if(diagnostic) diagnostic("面板：PV"+std::to_string(sourcePv_)+" 逐个映射 "+src->name+" 恢复原样"+(ok?" 已保存":" 保存失败"));
        return;
    }
    // 整首恢复时同时清除本曲的逐个映射。
    for(auto it=settings.perSource.lower_bound(PvStageKey{sourcePv_,{}});it!=settings.perSource.end() && it->first.pvId==sourcePv_;)
        it=settings.perSource.erase(it);
    const bool useSlot=bindToSlot_ && activeSlot_.valid && activeSlot_.slot.IsValid();
    if(useSlot) {
        const PvSlotKey key{sourcePv_,activeSlot_.slot};
        if(settings.perPvSlot.contains(key)) {
            settings.perPvSlot.erase(key);
        } else if(!ResolveTarget(settings,sourcePv_,SlotRef{}).stage.empty()) {
            // 本曲通用或全局设置了舞台，但用户要求该槽位恢复原舞台，则写入 none 覆盖。
            settings.perPvSlot[key]=PvOverride{"none",std::nullopt};
        }
    } else {
        // 有全局目标时写 none 才能让本曲保持原样，否则直接删除单曲设置。
        if(!IsKeepOriginal(settings.targetStage)) settings.perPv[sourcePv_]=PvOverride{"none",std::nullopt};
        else settings.perPv.erase(sourcePv_);
    }
    selectedStage_=-1;
    const bool ok=Save();
    SetStatus(Tr(ok?Tx::action_restored:Tx::action_save_failed),!ok);
    if(diagnostic) {
        const std::string slotInfo=useSlot?(" ["+FormatSlotKey(activeSlot_.slot)+"]"):std::string();
        diagnostic("面板：PV"+std::to_string(sourcePv_)+slotInfo+" 恢复原舞台"+(ok?" 已保存":" 保存失败"));
    }
}

bool Panel::ShouldDrawBadge() {
    if(open || !settings.showBadge || !settings.enabled || !readSongSelect) return false;
    const auto sel=readSongSelect();
    if(!sel.inSongSelect) return false;
    const ActiveSlotInfo slot=readActiveSlot?readActiveSlot():ActiveSlotInfo{};
    return !ResolveTarget(settings,sel.pvId,slot.slot).stage.empty() || HasSourceMappings(settings,sel.pvId);
}

void Panel::Promote() {
    passive=false;
    focusSearch_=true;
    clearImGuiFocus_=false;
}

void Panel::DemoteToPassive() {
    passive=true;
    focusSearch_=false;
    passiveTextInput=false;
    clearImGuiFocus_=true;
}

void Panel::RequestQuickApply(bool demoteAfter) {
    pendingQuickApply_=true;
    pendingDemoteAfter_=demoteAfter;
}

void Panel::RequestQuickRestore(bool demoteAfter) {
    pendingQuickRestore_=true;
    pendingDemoteAfter_=demoteAfter;
}

void Panel::OnUserClosed() {
    if(autoOpened_ && lastConfirming_) autoDismissed_=true;
    autoOpened_=false;
    passive=false;
    pendingQuickApply_=false;
    pendingQuickRestore_=false;
}

bool Panel::WantsFrame() {
    if(open || ShouldDrawBadge()) return true;
    if(!readSongSelect) return false;
    const auto sel=readSongSelect();
    return sel.confirming!=lastConfirming_ || (sel.confirming && settings.autoOpenOnConfirm && !autoDismissed_);
}

void Panel::Draw() {
    const auto catalog=readCatalog?readCatalog():nullptr;
    const StageCatalog* cat=catalog.get();
    const SongSelectState sel=readSongSelect?readSongSelect():SongSelectState{};
    const ActiveSlotInfo newSlot=readActiveSlot?readActiveSlot():ActiveSlotInfo{};
    const bool slotChanged=(newSlot.valid!=activeSlot_.valid || newSlot.slot!=activeSlot_.slot);
    activeSlot_=newSlot;
    if(follow_ && (sel.inSongSelect || sel.confirming) && sel.pvId>0 && sel.pvId!=sourcePv_) SetSourceSong(sel.pvId);
    else if(slotChanged && sourcePv_>0) {
        if(activeSlot_.valid && activeSlot_.slot.IsValid()) {
            bindToSlot_=settings.perPvSlot.contains(PvSlotKey{sourcePv_,activeSlot_.slot});
        } else {
            bindToSlot_=false;
        }
        SyncSelectionForTarget();
    }
    // 确认窗口：进入时自动以旁观模式打开，离开时收起自动打开的面板。
    if(sel.confirming && !lastConfirming_) autoDismissed_=false;
    if(sel.confirming && settings.autoOpenOnConfirm && !open && !autoDismissed_) {
        if(sel.pvId>0 && sel.pvId!=sourcePv_) SetSourceSong(sel.pvId);
        open=true;
        passive=true;
        autoOpened_=true;
        firstFrame_=true;
        if(onOpen) onOpen();
        if(diagnostic) diagnostic("确认窗口打开（选曲状态 "+std::to_string(sel.selectorState)+"），自动以旁观模式弹出 PV"+std::to_string(sel.pvId)+" 舞台面板。");
    }
    if(!sel.confirming && lastConfirming_ && autoOpened_ && open) {
        open=false;
        passive=false;
        autoOpened_=false;
    }
    if(!sel.confirming) autoDismissed_=false;
    lastConfirming_=sel.confirming;
    if(!open) { autoOpened_=false; passive=false; }
    if(cat && !cat->ready && !cat->reason.empty() && cat->reason!=loggedReason_) {
        loggedReason_=cat->reason;
        if(diagnostic) diagnostic("舞台目录未就绪："+cat->reason);
    }
    if(readStudio) DrawStudioOverlay(readStudio());
    if(!open) {
        hdrBackgroundBounds={0,0,0,0};
        passiveTextInput=false;
        passiveMouseOver=false;
        hotMode_=false;
        if(ShouldDrawBadge()) DrawBadge(sel,cat);
        firstFrame_=true;
        return;
    }
    // PV 播放中按热键：显示精简的播中热切窗口；离开 PV 时自动收起。
    const HotSwitchState hot=readHotSwitch?readHotSwitch():HotSwitchState{};
    if(hot.inPv && !sel.inSongSelect && !sel.confirming) {
        if(!hotMode_) { hotMode_=true; hotSelected_=-2; hotScroll_=true; firstFrame_=true; }
        DrawHotWindow(cat,hot);
        return;
    }
    if(hotMode_) {
        hotMode_=false;
        open=false;
        OnUserClosed();
        hdrBackgroundBounds={0,0,0,0};
        return;
    }
    DrawWindow(cat,sel);
}

// 摄影棚批量渲染进度条（截图在本 Mod 绘制界面之前完成，不会出现在缩略图里）。
void Panel::DrawStudioOverlay(const StudioState& studio) {
    if(!studio.running && !studio.finished && !studio.waitingStart) return;
    const auto& io=ImGui::GetIO();
    const float w=std::min(io.DisplaySize.x*0.5f,ImGui::GetFontSize()*34.0f);
    ImGui::SetNextWindowPos({io.DisplaySize.x*0.5f,io.DisplaySize.y*0.02f},ImGuiCond_Always,{0.5f,0.0f});
    ImGui::SetNextWindowSize({w,0},ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.85f);
    const ImGuiWindowFlags flags=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoInputs|ImGuiWindowFlags_NoSavedSettings
        |ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav|ImGuiWindowFlags_AlwaysAutoResize;
    if(ImGui::Begin("###studio_overlay",nullptr,flags)) {
        const auto& pal=Palette();
        ImGui::PushTextWrapPos(0);
        if(studio.waitingStart) {
            ImGui::TextColored(pal.groupLabel,"%s",Tr(Tx::studio_waiting));
        } else {
            const size_t processed=studio.done+studio.failed;
            const std::string head=studio.finished
                ?Trf(Tx::studio_finished,{{"done",std::to_string(studio.done)},{"failed",std::to_string(studio.failed)},{"total",std::to_string(studio.total)}})
                :Trf(Tx::studio_running,{{"done",std::to_string(processed)},{"total",std::to_string(studio.total)},{"failed",std::to_string(studio.failed)},
                                          {"batch",std::to_string(studio.batchIndex)},{"batches",std::to_string(studio.batchCount)}});
            ImGui::TextColored(pal.groupLabel,"%s",head.c_str());
            const float fraction=studio.total?static_cast<float>(processed)/static_cast<float>(studio.total):1.0f;
            ImGui::ProgressBar(fraction,{-1.0f,0.0f});
            if(studio.running) {
                std::string line=studio.loading?std::string(Tr(Tx::studio_loading)):Trf(Tx::studio_current,{{"stage",studio.current}});
                const uint64_t elapsed=GetTickCount64()-studio.startTick;
                if(processed>0 && processed<studio.total) {
                    const uint64_t remain=elapsed/processed*(studio.total-processed)/1000;
                    line+="  ·  "+Trf(Tx::studio_eta,{{"min",std::to_string(remain/60)},{"sec",std::to_string(remain%60)}});
                }
                ImGui::TextColored(SearchSecondaryTextColor(),"%s",line.c_str());
                ImGui::TextColored(SearchSecondaryTextColor(),"%s",Trf(Tx::studio_stop_hint,{{"hotkey",FormatHotkey(hotkey)}}).c_str());
            } else {
                ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(Tx::studio_exit_hint));
            }
        }
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
}

bool Panel::InPv() const {
    return readHotSwitch && readHotSwitch().inPv;
}

std::vector<int32_t> Panel::HotOrder(const StageCatalog* cat,const HotSwitchState& hot) const {
    // 第一项 -1 = 按播前设置；随后依次：收藏（收藏顺序）、播前计划、原曲、其余已预加载舞台。
    std::vector<int32_t> out{-1};
    auto has=[&](int32_t s){ return std::find(out.begin(),out.end(),s)!=out.end(); };
    auto inHot=[&](int32_t s){ return std::any_of(hot.stages.begin(),hot.stages.end(),[&](const HotSwitchStage& e){ return e.stage==s; }); };
    for(const int32_t f:FavoriteIndices(cat)) if(inHot(f) && !has(f)) out.push_back(f);
    for(const auto& e:hot.stages) if(e.planned && !has(e.stage)) out.push_back(e.stage);
    for(const auto& e:hot.stages) if(e.original && !has(e.stage)) out.push_back(e.stage);
    for(const auto& e:hot.stages) if(!has(e.stage)) out.push_back(e.stage);
    return out;
}

bool Panel::HotCycle(int delta) {
    if(!readHotSwitch || !requestHotSwitch) return false;
    const auto hot=readHotSwitch();
    if(!hot.inPv || !hot.available) return false;
    const auto catalog=readCatalog?readCatalog():nullptr;
    const auto order=HotOrder(catalog.get(),hot);
    auto it=std::find(order.begin(),order.end(),hot.hotStage);
    long pos=it==order.end()?0:static_cast<long>(it-order.begin());
    const long n=static_cast<long>(order.size());
    pos=((pos+delta)%n+n)%n;
    const bool ok=requestHotSwitch(order[pos]);
    if(diagnostic) diagnostic("热切快捷键：请求切换到 "+std::to_string(order[pos])+(ok?"":"（未接受）"));
    hotSelected_=order[pos];
    hotScroll_=true;
    return ok;
}

void Panel::DrawHotWindow(const StageCatalog* cat,const HotSwitchState& hot) {
    const auto& io=ImGui::GetIO();
    const float w=std::clamp(io.DisplaySize.x*0.30f,420.0f,std::max(420.0f,io.DisplaySize.x-40.0f));
    const float h=std::clamp(io.DisplaySize.y*0.62f,320.0f,std::max(320.0f,io.DisplaySize.y-40.0f));
    if(firstFrame_ || io.DisplaySize.x!=lastDisplay_.x || io.DisplaySize.y!=lastDisplay_.y) {
        ImGui::SetNextWindowPos({io.DisplaySize.x-w-io.DisplaySize.x*0.02f,io.DisplaySize.y*0.06f},ImGuiCond_Always);
        ImGui::SetNextWindowSize({w,h},ImGuiCond_Always);
        lastDisplay_=io.DisplaySize;
        firstFrame_=false;
    }
    ImGui::SetNextWindowBgAlpha(0.92f);
    std::string nameBuf;
    bool keepOpen=true;
    const char* title=Tr(Tx::hot_title);
    const auto order=HotOrder(cat,hot);
    if(hotSelected_==-2) hotSelected_=hot.hotStage;
    if(pendingMove_!=0 && !order.empty()) {
        auto it=std::find(order.begin(),order.end(),hotSelected_);
        long pos=it==order.end()?0:static_cast<long>(it-order.begin());
        pos=std::clamp(pos+static_cast<long>(pendingMove_),0L,static_cast<long>(order.size())-1);
        hotSelected_=order[pos];
        hotScroll_=true;
    }
    pendingMove_=0;
    if(ImGui::Begin(ThemedWindowName(title,nameBuf),&keepOpen,ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)) {
        DrawThemedWindowFrame(title);
        const ImVec2 winPos=ImGui::GetWindowPos(),winSize=ImGui::GetWindowSize();
        hdrBackgroundBounds={winPos.x,winPos.y,winPos.x+winSize.x,winPos.y+winSize.y};
        const auto& pal=Palette();
        // 当前舞台
        {
            const auto* cur=cat?cat->FindStage(hot.displayedStage):nullptr;
            const std::string curText=cur?StageTitle(cat,*cur)+"  ·  "+cur->name:std::string("-");
            DrawSearchGroupLabel(Tr(Tx::hot_current));
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(pal.songTitleText,"%s",curText.c_str());
            if(hot.pending) ImGui::TextColored(pal.groupLabel,"%s",Tr(Tx::hot_pending));
            else if(!hot.started) ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(Tx::hot_wait_start));
            ImGui::PopTextWrapPos();
        }
        ImGui::Separator();
        // 摄影棚批量渲染期间：只提供停止按钮（热切不可用）。
        const StudioState studio=readStudio?readStudio():StudioState{};
        if(studio.running || studio.finished || studio.waitingStart) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(studio.finished?Tx::studio_exit_hint:Tx::studio_panel_note));
            ImGui::PopTextWrapPos();
            if(settings.thumbnailStudio) {
                const char* label=Tr(studio.running?Tx::studio_stop:Tx::studio_turn_off);
                if(ThemedTabButton(L(label,"studio_stop").c_str(),false,{ImGui::CalcTextSize(label).x+40.0f,ImGui::GetFrameHeight()+8.0f})) {
                    settings.thumbnailStudio=false;
                    const bool ok=Save();
                    if(diagnostic) diagnostic(std::string("面板：关闭摄影棚模式")+(ok?"":"（保存失败）"));
                }
            }
        } else if(!hot.available) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(SearchSecondaryTextColor(),"%s",Trf(Tx::hot_unavailable,{{"count",std::to_string(std::max(settings.hotSwitchPool,0))}}).c_str());
            ImGui::PopTextWrapPos();
        } else {
            const float lineH=ImGui::GetTextLineHeight();
            const float rowH=lineH*2.0f+8.0f;
            const float footer=ImGui::GetTextLineHeightWithSpacing()*3.2f;
            ImGui::BeginChild("###hotlist",{0,std::max(rowH*2.0f,ImGui::GetContentRegionAvail().y-footer)},true);
            auto* dl=ImGui::GetWindowDrawList();
            const auto favs=FavoriteIndices(cat);
            const bool pearl=CurrentUiTheme()==UiTheme::Pearl;
            const ImU32 rowHover=pearl?IM_COL32(217,247,248,145):IM_COL32(48,66,72,145);
            int32_t clicked=-3;
            for(size_t i=0;i<order.size();++i) {
                const int32_t stage=order[i];
                ImGui::PushID(static_cast<int>(stage+10));
                const ImVec2 min=ImGui::GetCursorScreenPos();
                const float width=ImGui::GetContentRegionAvail().x;
                const bool selected=stage==hotSelected_;
                const bool isCurrent=stage==hot.hotStage;
                const bool hovered=ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(min,{min.x+width,min.y+rowH});
                if(selected) {
                    dl->AddRectFilled(min,{min.x+width,min.y+rowH},pal.songSelectedRow);
                    if((pal.songSelectedIndicator>>IM_COL32_A_SHIFT)&0xFF) dl->AddRectFilled(min,{min.x+4.0f,min.y+rowH},pal.songSelectedIndicator);
                } else if(hovered) {
                    dl->AddRectFilled(min,{min.x+width,min.y+rowH},rowHover);
                }
                dl->AddLine({min.x,min.y+rowH-1.0f},{min.x+width,min.y+rowH-1.0f},ImGui::GetColorU32(ImGuiCol_TableBorderLight));
                if(ImGui::Selectable("##hot",false,0,{width,rowH})) clicked=stage;
                if(selected && hotScroll_) { ImGui::SetScrollHereY(0.4f); hotScroll_=false; }
                const HotSwitchStage* info=nullptr;
                for(const auto& e:hot.stages) if(e.stage==stage) info=&e;
                float right=min.x+width-10.0f;
                const float cy=min.y+rowH*0.5f;
                if(isCurrent) right=DrawTag(dl,right,cy,Tr(Tx::hot_tag_current),pal.recommendBg,pal.recommendText)-6.0f;
                if(info && !info->ready) right=DrawTag(dl,right,cy,Tr(Tx::hot_loading),pal.browseBg,pal.browseText)-6.0f;
                if(info && info->original) right=DrawTag(dl,right,cy,Tr(Tx::hot_tag_original),pal.browseBg,pal.browseText)-6.0f;
                if(stage>=0 && std::find(favs.begin(),favs.end(),stage)!=favs.end()) {
                    const ImVec2 ss=ImGui::CalcTextSize("★");
                    dl->AddText({right-ss.x,cy-ss.y*0.5f},pearl?IM_COL32(229,93,159,255):IM_COL32(255,200,90,255),"★");
                    right-=ss.x+8.0f;
                }
                const float textX=min.x+12.0f,textW=right-textX-8.0f;
                if(stage<0) {
                    DrawClipped(dl,{textX,min.y+3.0f},textW,U32(pal.songTitleText),Tr(Tx::hot_plan),selected);
                    DrawClipped(dl,{textX,min.y+5.0f+lineH},textW,U32(pal.songMetaText),Tr(Tx::hot_plan_hint));
                } else {
                    const auto* st=cat?cat->FindStage(stage):nullptr;
                    DrawClipped(dl,{textX,min.y+3.0f},textW,U32(pal.songTitleText),st?StageTitle(cat,*st):std::to_string(stage),selected);
                    DrawClipped(dl,{textX,min.y+5.0f+lineH},textW,U32(pal.songMetaText),st?st->name:std::string());
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            const bool enter=ImGui::IsKeyPressed(ImGuiKey_Enter,false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter,false);
            if(enter && hotSelected_>=-1) clicked=hotSelected_;
            if(clicked>=-1) {
                hotSelected_=clicked;
                const bool ok=requestHotSwitch && requestHotSwitch(clicked);
                if(diagnostic) diagnostic("热切面板：请求切换到 "+std::to_string(clicked)+(ok?"":"（未接受）"));
            }
        }
        if(!(studio.running || studio.finished || studio.waitingStart)) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(SearchSecondaryTextColor(),"%s",Trf(Tx::hot_hint,{{"next",FormatHotkey(hotNext)},{"prev",FormatHotkey(hotPrev)},{"hotkey",FormatHotkey(hotkey)}}).c_str());
            ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(Tx::hot_note));
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::End();
    if(!keepOpen) { open=false; OnUserClosed(); }
    passiveTextInput=ImGui::GetIO().WantTextInput;
    passiveMouseOver=ImGui::GetIO().WantCaptureMouse;
}

void Panel::DrawBadge(const SongSelectState& sel,const StageCatalog* cat) {
    const auto target=ResolveTarget(settings,sel.pvId,activeSlot_.slot);
    std::string stage=target.stage;
    if(cat) if(const auto* st=cat->FindStageByName(target.stage)) stage=StageTitle(cat,*st);
    if(target.fromSlot && target.matchedSlot.IsValid()) stage+=" ["+SlotLabel(target.matchedSlot)+"]";
    if(HasSourceMappings(settings,sel.pvId)) stage=stage.empty()?std::string(Tr(Tx::mode_per_source)):stage+" + "+Tr(Tx::mode_per_source);
    const std::string text=Trf(Tx::badge_text,{{"stage",stage}})+"  ["+FormatHotkey(hotkey)+"]";
    const auto& io=ImGui::GetIO();
    const ImVec2 ts=ImGui::CalcTextSize(text.c_str());
    const float padX=12.0f,padY=5.0f;
    const ImVec2 max{io.DisplaySize.x-io.DisplaySize.x*0.012f,io.DisplaySize.y*0.012f+ts.y+padY*2};
    const ImVec2 min{max.x-ts.x-padX*2,io.DisplaySize.y*0.012f};
    auto* dl=ImGui::GetForegroundDrawList();
    const bool pearl=CurrentUiTheme()==UiTheme::Pearl;
    dl->AddRectFilled(min,max,pearl?IM_COL32(255,255,255,225):IM_COL32(20,26,32,215),pearl?0.0f:6.0f);
    dl->AddRectFilled(min,{min.x+4.0f,max.y},pearl?IM_COL32(229,93,159,255):IM_COL32(107,224,194,255));
    dl->AddText({min.x+padX,min.y+padY},pearl?IM_COL32(36,68,84,255):IM_COL32(230,236,240,255),text.c_str());
}

void Panel::DrawWindow(const StageCatalog* cat,const SongSelectState& sel) {
    (void)sel;
    const auto& io=ImGui::GetIO();
    const float S=std::max(uiScaleEffective,0.65f);
    // 方案 H 伸缩双栏面板：占屏宽 52%（4K 屏随 S 自动放大），为 2 列 / 3 列 WebP 画廊提供舒适视口。
    const float minW=std::min(680.0f*S,io.DisplaySize.x-24.0f);
    const float w=std::clamp(io.DisplaySize.x*0.52f,minW,std::max(minW,io.DisplaySize.x-32.0f));
    const float h=std::max(420.0f*S,io.DisplaySize.y*0.92f);
    if(firstFrame_ || io.DisplaySize.x!=lastDisplay_.x || io.DisplaySize.y!=lastDisplay_.y) {
        // 选曲界面右侧：紧贴右边缘留 1.5% 边距，纵向居中。
        ImGui::SetNextWindowPos({io.DisplaySize.x-w-io.DisplaySize.x*0.015f,(io.DisplaySize.y-h)*0.5f},
                                (io.DisplaySize.x!=lastDisplay_.x || io.DisplaySize.y!=lastDisplay_.y)?ImGuiCond_Always:ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize({w,h},(io.DisplaySize.x!=lastDisplay_.x || io.DisplaySize.y!=lastDisplay_.y)?ImGuiCond_Always:ImGuiCond_FirstUseEver);
        lastDisplay_=io.DisplaySize;
        if(firstFrame_ && !passive) focusSearch_=true;
        firstFrame_=false;
    }
    if(clearImGuiFocus_) {
        ImGui::ClearActiveID();
        clearImGuiFocus_=false;
    }
    if(pendingQuickApply_) {
        pendingQuickApply_=false;
        const bool demote=pendingDemoteAfter_;
        pendingDemoteAfter_=false;
        RefreshResults(cat);
        if(selectedStage_<0 && !results_.empty()) selectedStage_=results_.front().stage;
        Apply(cat,selectedStage_);
        if(demote) DemoteToPassive();
    }
    if(pendingToggleFavorite_) {
        pendingToggleFavorite_=false;
        if(tab_==0) {
            const int32_t stage=selectedStage_>=0?selectedStage_:hoveredStage_;
            ToggleFavorite(cat,stage);
        }
    }
    if(pendingQuickRestore_) {
        pendingQuickRestore_=false;
        const bool demote=pendingDemoteAfter_;
        pendingDemoteAfter_=false;
        Restore();
        if(demote) DemoteToPassive();
    }

    const bool panelFocused=(!passive || passiveTextInput);
    ImGui::SetNextWindowBgAlpha(panelFocused?1.0f:0.84f);
    ImGui::SetNextWindowSizeConstraints({480.0f,380.0f},{io.DisplaySize.x,io.DisplaySize.y});
    std::string nameBuf;
    bool keepOpen=true;
    const char* title=Tr(Tx::app_title);
    if(ImGui::Begin(ThemedWindowName(title,nameBuf),&keepOpen,ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)) {
        DrawThemedWindowFrame(title);
        {
            const ImVec2 winPos=ImGui::GetWindowPos(),winSize=ImGui::GetWindowSize();
            hdrBackgroundBounds={winPos.x,winPos.y,winPos.x+winSize.x,winPos.y+winSize.y};
            if(panelFocused) {
                const bool pearl=CurrentUiTheme()==UiTheme::Pearl;
                const ImU32 focusBorder=pearl?IM_COL32(0,191,203,255):IM_COL32(107,224,194,255);
                ImGui::GetForegroundDrawList()->AddRect(winPos,{winPos.x+winSize.x,winPos.y+winSize.y},
                    focusBorder,pearl?0.0f:12.0f,0,3.0f);
            }
        }
        const auto status=readStatus?readStatus():RuntimeStatus{};
        // 页签（参照 DivaInGameSearch：仅首项留斜切 overhang，相邻标签间距 4px 紧凑贴合）
        const float tabGap=4.0f*S;
        const float overhang=ThemedTabOverhang(ImGui::GetFrameHeight()+6.0f);
        if(overhang>0) ImGui::SetCursorPosX(ImGui::GetCursorPosX()+overhang);
        const std::string configuredLabel=Trf(Tx::tab_configured,{{"count",std::to_string(CountConfiguredOverrides(settings))}});
        if(Segment(L(Tr(Tx::tab_stages),"tab0").c_str(),tab_==0,100.0f*S)) tab_=0;
        ImGui::SameLine(0,tabGap);
        if(Segment(L(configuredLabel.c_str(),"tab1").c_str(),tab_==1,100.0f*S)) tab_=1;
        ImGui::SameLine(0,tabGap);
        if(Segment(L(Tr(Tx::tab_options),"tab2").c_str(),tab_==2,84.0f*S)) tab_=2;
        {
            const bool pearl=CurrentUiTheme()==UiTheme::Pearl;
            const std::string badgeText=panelFocused?std::string(Tr(Tx::app_focused_hint)):std::string(Tr(Tx::app_passive_hint));
            const ImVec2 ts=ImGui::CalcTextSize(badgeText.c_str());
            const float padX=10.0f,padY=3.0f;
            const float badgeW=ts.x+padX*2.0f;
            const float badgeH=ts.y+padY*2.0f;
            const float right=ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x;
            const float topY=ImGui::GetItemRectMin().y+(ImGui::GetItemRectSize().y-badgeH)*0.5f;
            const ImVec2 bMin{right-badgeW,topY};
            const ImVec2 bMax{right,topY+badgeH};
            const ImU32 bg=panelFocused
                ?(pearl?IM_COL32(229,93,159,255):IM_COL32(42,126,112,255))
                :(pearl?IM_COL32(225,234,240,255):IM_COL32(36,44,52,235));
            const ImU32 fg=panelFocused
                ?IM_COL32(255,255,255,255)
                :(pearl?IM_COL32(82,107,120,255):IM_COL32(165,180,190,255));
            auto* dl=ImGui::GetWindowDrawList();
            dl->AddRectFilled(bMin,bMax,bg,pearl?0.0f:4.0f);
            dl->AddText({bMin.x+padX,bMin.y+padY},fg,badgeText.c_str());
        }
        ImGui::Spacing();

        if(!status.buildSupported && readStatus) {
            ImGui::TextColored({0.82f,0.22f,0.30f,1.0f},"%s",Tr(Tx::catalog_unsupported));
        }
        if(tab_==0) {
            DrawDualPane(cat);
        } else if(tab_==1) {
            DrawConfiguredTab(cat);
        } else {
            ImGui::BeginChild("###options",{0,0},false);
            DrawOptionsTab();
            ImGui::EndChild();
        }
    }
    ImGui::End();
    if(!keepOpen) { open=false; OnUserClosed(); }
    passiveTextInput=ImGui::GetIO().WantTextInput;
    passiveMouseOver=ImGui::GetIO().WantCaptureMouse;
}

bool Panel::DrawStageImage(const StageCatalog* cat,int32_t stageIdx,ImVec2 a,ImVec2 b,float rounding,int32_t fallbackPv) {
    auto* dl=ImGui::GetWindowDrawList();
    const auto& pal=Palette();
    dl->AddRectFilled(a,b,pal.cardImageBg,rounding);
    const float w=b.x-a.x,h=b.y-a.y;
    if(w<4.0f || h<4.0f) return false;
    auto blit=[&](const PreviewImage& img) {
        if(!img.srv || img.width<=0 || img.height<=0) return false;
        const float boxAspect=w/h;
        const float imgAspect=static_cast<float>(img.width)/static_cast<float>(img.height);
        ImVec2 uv0{0,0},uv1{1,1};
        if(imgAspect>boxAspect) { const float k=boxAspect/imgAspect; uv0.x=(1.0f-k)*0.5f; uv1.x=1.0f-uv0.x; }
        else { const float k=imgAspect/boxAspect; uv0.y=(1.0f-k)*0.5f; uv1.y=1.0f-uv0.y; }
        dl->AddImageRounded(reinterpret_cast<ImTextureID>(img.srv),a,b,uv0,uv1,IM_COL32_WHITE,rounding);
        return true;
    };
    const auto* st=(cat && stageIdx>=0)?cat->FindStage(stageIdx):nullptr;
    if(st && peekThumbnail) {
        const ThumbnailSource src=thumbnailSource?thumbnailSource(st->name):ThumbnailSource::None;
        if(src!=ThumbnailSource::None) {
            const auto img=peekThumbnail(st->name);
            if(blit(img)) return true;
            if(img.loading) {
                const char* t=Tr(Tx::preview_loading);
                const ImVec2 ts=ImGui::CalcTextSize(t);
                if(ts.x<w-8.0f) dl->AddText({(a.x+b.x-ts.x)*0.5f,(a.y+b.y-ts.y)*0.5f},pal.cardPlaceholderText,t);
                return false;
            }
        }
    }
    const int32_t pv=(st && st->previewPv>0)?st->previewPv:fallbackPv;
    if(pv>0 && peekPreview) {
        const auto img=peekPreview(pv);
        if(blit(img)) return true;
    }
    return false;
}

void Panel::RefreshResults(const StageCatalog* cat) {
    if(!cat || !cat->ready) { results_.clear(); galleryItems_.clear(); return; }
    if(lastQuery_!=search_ || lastFilter_!=filter_) expandedGroupPv_=-1;
    if(lastQuery_==search_ && lastFilter_==filter_ && lastGeneration_==cat->generation && lastFavorites_==settings.favorites
       && lastGroupBySong_==groupBySong_ && lastExpandedGroupPv_==expandedGroupPv_) return;
    lastQuery_=search_;
    lastFilter_=filter_;
    lastGeneration_=cat->generation;
    lastFavorites_=settings.favorites;
    lastGroupBySong_=groupBySong_;
    lastExpandedGroupPv_=expandedGroupPv_;

    const auto favs=FavoriteIndices(cat);
    auto isFav=[&](int32_t stageIdx){ return std::find(favs.begin(),favs.end(),stageIdx)!=favs.end(); };
    auto isBlank=[&](const CatalogStage& st){ return thumbnailBlank && thumbnailBlank(st.name); };

    galleryItems_.clear();
    results_.clear();

    // 1. 已点开某首歌的子场景展开视图：直接列出该曲全部场景（主舞台与正常场在前，纯黑暗场沉底）。
    if(expandedGroupPv_>0) {
        const auto* song=cat->FindSong(expandedGroupPv_);
        const int32_t mainSt=song?song->mainStage:-1;
        for(const auto& st:cat->stages) {
            if(st.kind!=StageKind::SongStage && st.kind!=StageKind::SongStageD2) continue;
            const int32_t gpv=st.titlePv>0?st.titlePv:st.ownerPv;
            if(gpv!=expandedGroupPv_) continue;
            if(st.usedBy.empty() && !isFav(st.index)) continue;
            GalleryItem item;
            item.hit=StageHit{st.index,0,gpv,isFav(st.index)};
            item.blank=isBlank(st);
            galleryItems_.push_back(std::move(item));
        }
        std::stable_sort(galleryItems_.begin(),galleryItems_.end(),[&](const GalleryItem& a,const GalleryItem& b){
            if(a.blank!=b.blank) return !a.blank;
            const bool aMain=(a.hit.stage==mainSt),bMain=(b.hit.stage==mainSt);
            if(aMain!=bMain) return aMain;
            const auto* sa=cat->FindStage(a.hit.stage);
            const auto* sb=cat->FindStage(b.hit.stage);
            return (sa?sa->sceneNumber:0)<(sb?sb->sceneNumber:0);
        });
        for(const auto& item:galleryItems_) results_.push_back(item.hit);
        return;
    }

    // 2. 收藏墙：不折叠，按收藏顺序直接展示。
    if(filter_==1) {
        auto all=SearchStages(*cat,search_,StageFilter::All,favs);
        std::vector<StageHit> favHits;
        for(const auto& h:all) if(h.favorite) favHits.push_back(h);
        if(search_[0]=='\0') {
            std::vector<StageHit> ordered;
            for(const int32_t f:favs) {
                const auto it=std::find_if(favHits.begin(),favHits.end(),[&](const StageHit& h){ return h.stage==f; });
                if(it!=favHits.end()) ordered.push_back(*it);
            }
            favHits=std::move(ordered);
        }
        for(const auto& h:favHits) {
            const auto* st=cat->FindStage(h.stage);
            galleryItems_.push_back({h,-1,{},st && isBlank(*st)});
            results_.push_back(h);
        }
        return;
    }

    // 3. 常规列表：先检索，再过滤未被引用的占位空壳舞台（无搜索词时）。
    const StageFilter f=filter_==2?StageFilter::SongStages:filter_==3?StageFilter::Common:StageFilter::All;
    auto raw=SearchStages(*cat,search_,f,favs);
    const bool hasQuery=(search_[0]!='\0');

    if(!groupBySong_) {
        for(const auto& h:raw) {
            const auto* st=cat->FindStage(h.stage);
            if(!st) continue;
            if(!hasQuery && !h.favorite && st->usedBy.empty()) continue;
            galleryItems_.push_back({h,-1,{},isBlank(*st)});
        }
        // 非收藏项中纯黑暗场沉底。
        std::stable_partition(galleryItems_.begin(),galleryItems_.end(),[](const GalleryItem& g){ return g.hit.favorite || !g.blank; });
        for(const auto& item:galleryItems_) results_.push_back(item.hit);
        return;
    }

    // 4. 默认同曲折叠：每首歌合并为 1 张代表卡片（优先主舞台且非纯黑），记录全部子场景供 +N / 右键展开。
    std::unordered_map<int32_t,size_t> pvToSlot;
    for(const auto& h:raw) {
        const auto* st=cat->FindStage(h.stage);
        if(!st) continue;
        if(!hasQuery && !h.favorite && st->usedBy.empty()) continue;
        const bool isSong=(st->kind==StageKind::SongStage || st->kind==StageKind::SongStageD2);
        const int32_t gpv=isSong?(st->titlePv>0?st->titlePv:st->ownerPv):-1;
        if(gpv<=0) {
            galleryItems_.push_back({h,-1,{},isBlank(*st)});
            continue;
        }
        auto it=pvToSlot.find(gpv);
        if(it==pvToSlot.end()) {
            pvToSlot[gpv]=galleryItems_.size();
            GalleryItem g;
            g.hit=h;
            g.groupPv=gpv;
            g.members.push_back(h.stage);
            g.blank=isBlank(*st);
            galleryItems_.push_back(std::move(g));
        } else {
            galleryItems_[it->second].members.push_back(h.stage);
        }
    }

    // 为每个同曲分组挑选最佳代表舞台（非纯黑的主舞台 > 首个非纯黑场景 > 主舞台 > 首个场景）。
    for(auto& g:galleryItems_) {
        if(g.groupPv<=0 || g.members.size()<=1) continue;
        const auto* song=cat->FindSong(g.groupPv);
        const int32_t mainSt=song?song->mainStage:-1;
        int32_t best=g.members.front();
        int bestRank=-1;
        for(const int32_t m:g.members) {
            const auto* st=cat->FindStage(m);
            if(!st) continue;
            const bool blk=isBlank(*st);
            int rank=0;
            if(!blk && m==mainSt) rank=4;
            else if(!blk && isFav(m)) rank=3;
            else if(!blk) rank=2;
            else if(m==mainSt) rank=1;
            if(rank>bestRank) { bestRank=rank; best=m; }
        }
        const auto* bestSt=cat->FindStage(best);
        g.hit.stage=best;
        g.hit.favorite=isFav(best);
        g.blank=bestSt && isBlank(*bestSt);
    }

    // 收藏与正常舞台在前，整曲全黑或纯黑通用场沉底。
    std::stable_partition(galleryItems_.begin(),galleryItems_.end(),[](const GalleryItem& g){ return g.hit.favorite || !g.blank; });
    for(const auto& item:galleryItems_) results_.push_back(item.hit);
}

void Panel::DrawDualPane(const StageCatalog* cat) {
    const float S=std::max(uiScaleEffective,0.65f);
    const auto& io=ImGui::GetIO();
    const float targetRatio=galleryFocus_?0.22f:0.40f;
    const float dt=io.DeltaTime>0.0f?std::min(io.DeltaTime,0.1f):0.016f;
    leftRatio_+=(targetRatio-leftRatio_)*std::min(1.0f,dt*14.0f);
    if(std::fabs(targetRatio-leftRatio_)<0.002f) leftRatio_=targetRatio;

    const float availW=ImGui::GetContentRegionAvail().x;
    const float gap=10.0f*S;
    const float leftW=std::clamp(availW*leftRatio_,140.0f*S,std::max(140.0f*S,availW-260.0f*S));
    const float rightW=std::max(200.0f*S,availW-leftW-gap);
    const bool narrow=leftRatio_<0.30f;

    DrawMappingPane(cat,leftW,narrow);
    ImGui::SameLine(0,gap);
    DrawGalleryPane(cat,rightW,galleryFocus_);
}

void Panel::DrawMappingPane(const StageCatalog* cat,float width,bool narrow) {
    const float S=std::max(uiScaleEffective,0.65f);
    const auto& pal=Palette();
    const bool pearl=CurrentUiTheme()==UiTheme::Pearl;
    const auto* song=(cat && sourcePv_>0)?cat->FindSong(sourcePv_):nullptr;
    const auto sources=SourceStages(cat);
    const bool multiStage=sources.size()>1;
    if(!multiStage) {
        wholeSongMode_=true;
        perSourceMode_=false;
        sourceStageSel_=sources.empty()?-1:sources.front();
    } else if(std::find(sources.begin(),sources.end(),sourceStageSel_)==sources.end()) {
        sourceStageSel_=sources.front();
    }

    ImGui::BeginChild("###mapping_pane",{width,0},true);
    auto* dl=ImGui::GetWindowDrawList();
    const float innerW=ImGui::GetContentRegionAvail().x;
    const float lineH=ImGui::GetTextLineHeight();
    const float pad=6.0f*S;
    const float rounding=pearl?2.0f*S:6.0f*S;

    // 歌曲标题区
    {
        const ImVec2 p=ImGui::GetCursorScreenPos();
        std::string title;
        if(sourcePv_>0) title="PV"+Pad3(sourcePv_)+(song && !song->name.empty()?" "+SongTitle(*song):std::string());
        else title=Tr(Tx::source_none);
        DrawClipped(dl,p,innerW,U32(sourcePv_>0?pal.songTitleText:pal.secondaryText),title,true);
        ImGui::Dummy({innerW,lineH+2.0f*S});
        if(!narrow) {
            ImGui::Checkbox(L(Tr(Tx::source_follow),"follow").c_str(),&follow_);
            if(activeSlot_.valid && activeSlot_.slot.IsValid()) {
                const std::string slotChk=Trf(Tx::slot_bind_checkbox,{{"slot",SlotLabel(activeSlot_.slot)}});
                if(ImGui::Checkbox(L(slotChk.c_str(),"bind_slot").c_str(),&bindToSlot_)) SyncSelectionForTarget();
            }
        }
    }

    // 顶部快捷操作：整首统一 / 全部还原
    if(sourcePv_>0 && song && song->stageFields>0) {
        const float btnH=ImGui::GetFrameHeight()+2.0f*S;
        if(multiStage) {
            const float halfW=(innerW-4.0f*S)*0.5f;
            if(ThemedTabButton(L(Tr(Tx::source_whole_song),"m_whole").c_str(),wholeSongMode_,{halfW,btnH})) {
                wholeSongMode_=true;
                perSourceMode_=false;
                galleryFocus_=false;
                SyncSelectionForTarget();
            }
            ImGui::SameLine(0,4.0f*S);
            if(ThemedSecondaryButton(L(Tr(Tx::source_restore_all),"m_reset").c_str(),{halfW,btnH})) {
                const bool prevPer=perSourceMode_;
                perSourceMode_=false;
                Restore();
                perSourceMode_=prevPer;
                SyncSelectionForTarget();
            }
        } else if(!narrow) {
            if(ThemedSecondaryButton(L(Tr(Tx::action_restore),"m_reset1").c_str(),{innerW,btnH})) {
                Restore();
                SyncSelectionForTarget();
            }
        }
        ImGui::Separator();
    }

    if(!song) {
        ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(Tx::source_none));
    } else if(song->stageFields==0) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored({0.82f,0.45f,0.20f,1.0f},"%s",Tr(Tx::source_no_3d));
        ImGui::PopTextWrapPos();
    } else if(!multiStage) {
        // 单舞台曲：均衡态竖排大对比（原舞台 ↓ 当前目标）；缩窄态紧凑单卡。
        const int32_t origIdx=sources.front();
        const int32_t tgtIdx=EffectiveTargetForSource(cat,origIdx);
        const auto* origSt=cat->FindStage(origIdx);
        const auto* tgtSt=tgtIdx>=0?cat->FindStage(tgtIdx):nullptr;

        if(narrow) {
            const int32_t showIdx=tgtIdx>=0?tgtIdx:origIdx;
            const auto* showSt=cat->FindStage(showIdx);
            const float imgW=innerW;
            const float imgH=imgW*9.0f/16.0f;
            const ImVec2 a=ImGui::GetCursorScreenPos(),b{a.x+imgW,a.y+imgH};
            if(ImGui::InvisibleButton("##narrow_single",{imgW,imgH+lineH+8.0f*S})) galleryFocus_=false;
            DrawStageImage(cat,showIdx,a,b,rounding,sourcePv_);
            if(tgtIdx>=0) DrawTag(dl,b.x-4.0f*S,a.y+lineH*0.5f+4.0f*S,Tr(Tx::stage_tag_swapped),pal.recommendBg,pal.recommendText);
            DrawClipped(dl,{a.x,b.y+4.0f*S},imgW,U32(pal.songTitleText),showSt?StageTitle(cat,*showSt):std::string("-"),true);
        } else {
            const float imgW=innerW;
            const float imgH=std::min(imgW*9.0f/16.0f,ImGui::GetContentRegionAvail().y*0.36f);
            // 原舞台
            DrawSearchGroupLabel(Tr(Tx::preview_original));
            ImGui::NewLine();
            {
                const ImVec2 a=ImGui::GetCursorScreenPos(),b{a.x+imgW,a.y+imgH};
                ImGui::Dummy({imgW,imgH});
                DrawStageImage(cat,origIdx,a,b,rounding,sourcePv_);
                DrawClipped(dl,{a.x,b.y+3.0f*S},imgW,U32(pal.songTitleText),origSt?StageTitle(cat,*origSt):std::string("-"),true);
                DrawClipped(dl,{a.x,b.y+5.0f*S+lineH},imgW,U32(pal.songMetaText),origSt?origSt->name:std::string());
                ImGui::Dummy({imgW,lineH*2.0f+8.0f*S});
            }
            // 居中向下箭头
            {
                const char* arrow="↓";
                const ImVec2 as=ImGui::CalcTextSize(arrow);
                const ImVec2 p=ImGui::GetCursorScreenPos();
                dl->AddText({p.x+(imgW-as.x)*0.5f,p.y},U32(tgtIdx>=0?pal.groupLabel:pal.secondaryText),arrow);
                ImGui::Dummy({imgW,as.y+4.0f*S});
            }
            // 当前目标
            DrawSearchGroupLabel(Tr(Tx::source_target_current));
            ImGui::NewLine();
            {
                const ImVec2 a=ImGui::GetCursorScreenPos(),b{a.x+imgW,a.y+imgH};
                ImGui::Dummy({imgW,imgH});
                if(tgtIdx>=0) {
                    DrawStageImage(cat,tgtIdx,a,b,rounding);
                    dl->AddRect(a,b,U32(pal.groupLabel),rounding,0,2.0f*S);
                    DrawTag(dl,b.x-6.0f*S,a.y+lineH*0.5f+6.0f*S,Tr(Tx::stage_tag_active),pal.recommendBg,pal.recommendText);
                    DrawClipped(dl,{a.x,b.y+3.0f*S},imgW,U32(pal.songTitleText),tgtSt?StageTitle(cat,*tgtSt):std::string("-"),true);
                    DrawClipped(dl,{a.x,b.y+5.0f*S+lineH},imgW,U32(pal.songMetaText),tgtSt?tgtSt->name:std::string());
                } else {
                    dl->AddRectFilled(a,b,pal.cardImageBg,rounding);
                    dl->AddRect(a,b,ImGui::GetColorU32(ImGuiCol_Border),rounding,0,1.5f*S);
                    const char* keep=Tr(Tx::source_keep);
                    const ImVec2 ks=ImGui::CalcTextSize(keep);
                    dl->AddText({(a.x+b.x-ks.x)*0.5f,(a.y+b.y-ks.y)*0.5f},U32(pal.secondaryText),keep);
                }
                ImGui::Dummy({imgW,lineH*2.0f+8.0f*S});
            }
        }
    } else {
        // 多舞台曲：一列一行逐条箭头映射（均衡态 原图→目标图，缩窄态单图竖卡）
        int32_t restoreOne=-1;
        for(size_t i=0;i<sources.size();++i) {
            const int32_t srcIdx=sources[i];
            const int32_t tgtIdx=EffectiveTargetForSource(cat,srcIdx);
            const auto* srcSt=cat->FindStage(srcIdx);
            const auto* tgtSt=tgtIdx>=0?cat->FindStage(tgtIdx):nullptr;
            const std::string role=SourceLabel(song,sources,srcIdx);
            const bool activeRow=wholeSongMode_ || (srcIdx==sourceStageSel_);
            ImGui::PushID(static_cast<int>(i));

            if(narrow) {
                const int32_t showIdx=tgtIdx>=0?tgtIdx:srcIdx;
                const auto* showSt=cat->FindStage(showIdx);
                const float imgW=innerW-pad*2.0f;
                const float imgH=imgW*9.0f/16.0f;
                const float cardH=imgH+lineH+pad*2.5f;
                const ImVec2 cMin=ImGui::GetCursorScreenPos(),cMax{cMin.x+innerW,cMin.y+cardH};
                if(ImGui::InvisibleButton("##mrow_n",{innerW,cardH})) {
                    wholeSongMode_=false;
                    perSourceMode_=true;
                    sourceStageSel_=srcIdx;
                    galleryFocus_=false;
                    SyncSelectionForTarget();
                }
                const bool hov=ImGui::IsItemHovered();
                dl->AddRectFilled(cMin,cMax,activeRow?pal.songSelectedRow:(hov?(pearl?IM_COL32(217,247,248,145):IM_COL32(48,66,72,145)):pal.cardBg),rounding);
                dl->AddRect(cMin,cMax,activeRow?U32(pal.groupLabel):ImGui::GetColorU32(ImGuiCol_Border),rounding,0,activeRow?2.0f*S:1.0f*S);
                const ImVec2 ia{cMin.x+pad,cMin.y+pad},ib{ia.x+imgW,ia.y+imgH};
                DrawStageImage(cat,showIdx,ia,ib,rounding*0.7f,sourcePv_);
                DrawTag(dl,ia.x+ImGui::CalcTextSize(role.c_str()).x+16.0f*S,ia.y+lineH*0.5f+4.0f*S,role.c_str(),IM_COL32(0,0,0,175),IM_COL32(255,255,255,245));
                if(tgtIdx>=0) DrawTag(dl,ib.x-4.0f*S,ia.y+lineH*0.5f+4.0f*S,Tr(Tx::stage_tag_swapped),pal.recommendBg,pal.recommendText);
                DrawClipped(dl,{ia.x,ib.y+3.0f*S},imgW,U32(pal.songTitleText),showSt?StageTitle(cat,*showSt):std::string("-"),activeRow);
            } else {
                const float arrowW=ImGui::CalcTextSize("→").x+10.0f*S;
                const float thumbW=std::max(64.0f*S,(innerW-pad*2.0f-arrowW)*0.5f);
                const float thumbH=thumbW*9.0f/16.0f;
                const float cardH=thumbH+lineH+pad*2.5f;
                const ImVec2 cMin=ImGui::GetCursorScreenPos(),cMax{cMin.x+innerW,cMin.y+cardH};
                const ImVec2 btnRestoreSize{ImGui::CalcTextSize(Tr(Tx::action_remove)).x+16.0f*S,lineH+4.0f*S};
                const ImVec2 rMin{cMax.x-btnRestoreSize.x-pad,cMin.y+pad},rMax{cMax.x-pad,rMin.y+btnRestoreSize.y};
                const bool overRestore=(tgtIdx>=0) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(rMin,rMax);

                if(ImGui::InvisibleButton("##mrow",{innerW,cardH}) && !overRestore) {
                    wholeSongMode_=false;
                    perSourceMode_=true;
                    sourceStageSel_=srcIdx;
                    SyncSelectionForTarget();
                }
                const bool hov=ImGui::IsItemHovered();
                dl->AddRectFilled(cMin,cMax,activeRow?pal.songSelectedRow:(hov?(pearl?IM_COL32(217,247,248,145):IM_COL32(48,66,72,145)):pal.cardBg),rounding);
                dl->AddRect(cMin,cMax,activeRow?U32(pal.groupLabel):ImGui::GetColorU32(ImGuiCol_Border),rounding,0,activeRow?2.0f*S:1.0f*S);
                if(activeRow && ((pal.songSelectedIndicator>>IM_COL32_A_SHIFT)&0xFF))
                    dl->AddRectFilled(cMin,{cMin.x+4.0f*S,cMax.y},pal.songSelectedIndicator,rounding);

                // 左图：原舞台
                const ImVec2 la{cMin.x+pad,cMin.y+pad},lb{la.x+thumbW,la.y+thumbH};
                DrawStageImage(cat,srcIdx,la,lb,rounding*0.7f,sourcePv_);
                DrawTag(dl,la.x+ImGui::CalcTextSize(role.c_str()).x+16.0f*S,la.y+lineH*0.5f+4.0f*S,role.c_str(),IM_COL32(0,0,0,175),IM_COL32(255,255,255,245));
                DrawClipped(dl,{la.x,lb.y+3.0f*S},thumbW,U32(pal.songMetaText),srcSt?StageTitle(cat,*srcSt):std::string("-"));

                // 中间箭头
                const ImVec2 as=ImGui::CalcTextSize("→");
                dl->AddText({lb.x+(arrowW-as.x)*0.5f,la.y+(thumbH-as.y)*0.5f},U32(tgtIdx>=0?pal.groupLabel:pal.secondaryText),"→");

                // 右图：目标舞台
                const ImVec2 ra{lb.x+arrowW,la.y},rb{ra.x+thumbW,lb.y};
                if(tgtIdx>=0) {
                    DrawStageImage(cat,tgtIdx,ra,rb,rounding*0.7f);
                    DrawClipped(dl,{ra.x,rb.y+3.0f*S},thumbW,U32(pal.songTitleText),tgtSt?StageTitle(cat,*tgtSt):std::string("-"),true);
                    // 右上角小还原按钮
                    dl->AddRectFilled(rMin,rMax,overRestore?IM_COL32(200,55,70,220):IM_COL32(0,0,0,165),3.0f*S);
                    const ImVec2 rs=ImGui::CalcTextSize(Tr(Tx::action_remove));
                    dl->AddText({(rMin.x+rMax.x-rs.x)*0.5f,(rMin.y+rMax.y-rs.y)*0.5f},IM_COL32(255,255,255,240),Tr(Tx::action_remove));
                    if(overRestore && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) restoreOne=srcIdx;
                } else {
                    dl->AddRectFilled(ra,rb,pal.cardImageBg,rounding*0.7f);
                    dl->AddRect(ra,rb,ImGui::GetColorU32(ImGuiCol_Border),rounding*0.7f,0,1.0f*S);
                    const char* keep=Tr(Tx::source_keep);
                    const ImVec2 ks=ImGui::CalcTextSize(keep);
                    if(ks.x<thumbW-8.0f*S) dl->AddText({(ra.x+rb.x-ks.x)*0.5f,(ra.y+rb.y-ks.y)*0.5f},U32(pal.secondaryText),keep);
                    DrawClipped(dl,{ra.x,rb.y+3.0f*S},thumbW,U32(pal.secondaryText),keep);
                }
            }
            ImGui::PopID();
            ImGui::Dummy({1,4.0f*S});
        }
        if(restoreOne>=0) RestoreSourceStage(cat,restoreOne);
    }

    // 点击左栏空白处也能从专注刷图态平滑回弹均衡态
    if(narrow && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        galleryFocus_=false;

    ImGui::EndChild();
}

void Panel::DrawGalleryPane(const StageCatalog* cat,float width,bool focused) {
    const float S=std::max(uiScaleEffective,0.65f);
    const auto& pal=Palette();
    const bool pearl=CurrentUiTheme()==UiTheme::Pearl;
    hoveredStage_=-1;

    ImGui::BeginChild("###gallery_pane",{width,0},false);
    const float innerW=ImGui::GetContentRegionAvail().x;
    const float lineH=ImGui::GetTextLineHeight();
    const float rounding=pearl?2.0f*S:6.0f*S;

    // 顶部紧凑工具栏：搜索框 + 专注刷图切换
    bool focusBtnClicked=false;
    {
        const char* focusLabel=Tr(focused?Tx::search_restore_split:Tx::search_focus_gallery);
        const float focusW=ImGui::CalcTextSize(focusLabel).x+24.0f*S;
        const float searchW=std::max(100.0f*S,innerW-focusW-8.0f*S);
        if(focusSearch_) { ImGui::SetKeyboardFocusHere(); focusSearch_=false; }
        ImGui::SetNextItemWidth(searchW);
        const bool enter=ImGui::InputTextWithHint("###search",Tr(Tx::search_hint),search_,sizeof(search_),ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine(0,8.0f*S);
        if(ThemedTabButton(L(focusLabel,"gal_focus").c_str(),focused,{focusW,ImGui::GetFrameHeight()})) {
            galleryFocus_=!galleryFocus_;
            focusBtnClicked=true;
        }

        RefreshResults(cat);
        if(pendingMove_!=0) {
            const int delta=pendingMove_;
            pendingMove_=0;
            if(!results_.empty()) {
                auto it=std::find_if(results_.begin(),results_.end(),[&](const StageHit& h){ return h.stage==selectedStage_; });
                long pos=it==results_.end()?(delta>0?-1L:static_cast<long>(results_.size())):static_cast<long>(it-results_.begin());
                pos=std::clamp(pos+delta,0L,static_cast<long>(results_.size())-1);
                selectedStage_=results_[pos].stage;
                scrollToSelected_=true;
            }
        }
        if(enter) {
            if(selectedStage_<0 && !results_.empty()) selectedStage_=results_.front().stage;
            Apply(cat,selectedStage_);
            ImGui::ClearActiveID();
            DemoteToPassive();
        }
    }

    // 第二行：全部 / ★收藏(N) / 歌曲 / 通用 + 折叠同曲开关 + 右侧状态/数量（同 DivaInGameSearch 4px 紧凑斜切排布）
    {
        const float tabGap=4.0f*S;
        const float overhang=ThemedTabOverhang(ImGui::GetFrameHeight()+6.0f);
        if(overhang>0) ImGui::SetCursorPosX(ImGui::GetCursorPosX()+overhang);
        const std::string favLabel=Trf(Tx::search_filter_fav,{{"count",std::to_string(settings.favorites.size())}});
        if(Segment(L(Tr(Tx::search_filter_all),"f0").c_str(),filter_==0,0)) { filter_=0; expandedGroupPv_=-1; }
        ImGui::SameLine(0,tabGap);
        if(Segment(L(favLabel.c_str(),"f1").c_str(),filter_==1,0)) { filter_=1; expandedGroupPv_=-1; }
        ImGui::SameLine(0,tabGap);
        if(Segment(L(Tr(Tx::search_filter_song),"f2").c_str(),filter_==2,0)) { filter_=2; expandedGroupPv_=-1; }
        ImGui::SameLine(0,tabGap);
        if(Segment(L(Tr(Tx::search_filter_common),"f3").c_str(),filter_==3,0)) { filter_=3; expandedGroupPv_=-1; }
        if(filter_!=1) {
            ImGui::SameLine(0,10.0f*S);
            const char* grpLbl=Tr(Tx::search_group_toggle);
            const float grpW=ImGui::CalcTextSize(grpLbl).x+20.0f*S;
            if(ThemedTabButton(L(grpLbl,"f_grp").c_str(),groupBySong_,{grpW,ImGui::GetFrameHeight()+6.0f})) {
                groupBySong_=!groupBySong_;
                expandedGroupPv_=-1;
            }
        }

        std::string rightText=status_;
        if(rightText.empty() && cat && cat->ready) rightText=Trf(Tx::search_count,{{"count",std::to_string(galleryItems_.size())}});
        if(!rightText.empty()) {
            ImGui::SameLine(0,8.0f*S);
            const float availRight=ImGui::GetContentRegionAvail().x;
            if(availRight>40.0f*S) {
                const float tw=std::min(ImGui::CalcTextSize(rightText.c_str()).x,availRight);
                const ImVec2 p=ImGui::GetCursorScreenPos();
                DrawClipped(ImGui::GetWindowDrawList(),{p.x+availRight-tw,p.y+ImGui::GetStyle().FramePadding.y},tw+2.0f,
                            U32(statusError_?ImVec4(0.82f,0.22f,0.30f,1.0f):(status_.empty()?SearchSecondaryTextColor():pal.groupLabel)),rightText);
                ImGui::Dummy({availRight,ImGui::GetFrameHeight()});
            }
        }
    }

    // 若处于某曲的子场景展开态，顶部显示返回条
    if(expandedGroupPv_>0 && cat && cat->ready) {
        ImGui::Spacing();
        const char* backLbl=Tr(Tx::search_group_back);
        const float backW=ImGui::CalcTextSize(backLbl).x+22.0f*S;
        if(ThemedSecondaryButton(L(backLbl,"grp_back").c_str(),{backW,ImGui::GetFrameHeight()})) {
            expandedGroupPv_=-1;
            RefreshResults(cat);
        }
        ImGui::SameLine(0,8.0f*S);
        const auto* song=cat->FindSong(expandedGroupPv_);
        const std::string sname=song?SongTitle(*song):("PV"+Pad3(expandedGroupPv_));
        const std::string hdr=Trf(Tx::search_group_header,{{"song",sname},{"count",std::to_string(galleryItems_.size())}});
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(pal.groupLabel,"%s",hdr.c_str());
    }

    ImGui::Spacing();
    // 多列 WebP 缩略图画廊（均衡态 2 列 / 专注刷图态 3 列）
    ImGui::BeginChild("###gallery_grid",{0,0},true);
    if(!cat || !cat->ready) {
        const bool unsupported=readStatus && !readStatus().buildSupported;
        ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(unsupported?Tx::catalog_unsupported:
            (cat && !cat->reason.empty() && cat->reason.find("尚未就绪")==std::string::npos)?Tx::catalog_unavailable:Tx::catalog_loading));
        ImGui::EndChild();
        ImGui::EndChild();
        return;
    }
    if(galleryItems_.empty()) {
        ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(Tx::search_empty));
        ImGui::EndChild();
        ImGui::EndChild();
        return;
    }

    const float gridW=ImGui::GetContentRegionAvail().x;
    const float gapX=8.0f*S,gapY=8.0f*S;
    int cols=focused?3:2;
    if(gridW<240.0f*S) cols=1;
    else if(cols==3 && gridW<420.0f*S) cols=2;
    const float cardW=std::max(100.0f*S,(gridW-gapX*static_cast<float>(cols-1))/static_cast<float>(cols));
    const float cardH=cardW*9.0f/16.0f;
    const int totalRows=(static_cast<int>(galleryItems_.size())+cols-1)/cols;

    // 当前正在编辑的目标舞台（用于高亮卡片边框和“生效中”角标）
    int32_t activeTarget=-1;
    const auto sources=SourceStages(cat);
    if(!wholeSongMode_ && sources.size()>1 && sourceStageSel_>=0) {
        activeTarget=EffectiveTargetForSource(cat,sourceStageSel_);
    } else if(sourcePv_>0) {
        const auto resolved=ResolveTarget(settings,sourcePv_,bindToSlot_?activeSlot_.slot:SlotRef{});
        if(!resolved.stage.empty()) if(const auto* st=cat->FindStageByName(resolved.stage)) activeTarget=st->index;
    }

    if(scrollToSelected_) {
        scrollToSelected_=false;
        const auto it=std::find_if(galleryItems_.begin(),galleryItems_.end(),[&](const GalleryItem& g){ return g.hit.stage==selectedStage_; });
        if(it!=galleryItems_.end()) {
            const int row=static_cast<int>(it-galleryItems_.begin())/cols;
            const float y=static_cast<float>(row)*(cardH+gapY);
            const float top=ImGui::GetScrollY(),vis=ImGui::GetWindowHeight();
            if(y<top || y+cardH>top+vis) ImGui::SetScrollY(std::max(0.0f,y-vis*0.35f));
        }
    }

    auto* dl=ImGui::GetWindowDrawList();
    int32_t toggleStar=-1;
    int32_t applyClicked=-1;
    int32_t expandPv=-1;

    ImGuiListClipper clipper;
    clipper.Begin(totalRows,cardH+gapY);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{gapX,gapY});
    while(clipper.Step()) {
        for(int row=clipper.DisplayStart;row<clipper.DisplayEnd;++row) {
            for(int c=0;c<cols;++c) {
                const size_t idx=static_cast<size_t>(row*cols+c);
                if(idx>=galleryItems_.size()) break;
                if(c>0) ImGui::SameLine(0,gapX);
                const auto& item=galleryItems_[idx];
                const auto& hit=item.hit;
                const auto* st=cat->FindStage(hit.stage);
                if(!st) { ImGui::Dummy({cardW,cardH}); continue; }

                ImGui::PushID(hit.stage);
                const ImVec2 a=ImGui::GetCursorScreenPos(),b{a.x+cardW,a.y+cardH};
                const bool hasMore=(item.groupPv>0 && item.members.size()>1);
                const bool isActive=(hit.stage==activeTarget) || (hasMore && std::find(item.members.begin(),item.members.end(),activeTarget)!=item.members.end());
                const bool isSelected=(hit.stage==selectedStage_);

                const float starBox=lineH+10.0f*S;
                const ImVec2 sMin{b.x-starBox-4.0f*S,a.y+4.0f*S},sMax{b.x-4.0f*S,a.y+4.0f*S+starBox};
                const std::string moreText=hasMore?("+"+std::to_string(item.members.size()-1)):std::string();
                const float moreW=hasMore?(ImGui::CalcTextSize(moreText.c_str()).x+12.0f*S):0.0f;
                const ImVec2 mMin{sMin.x-moreW-4.0f*S,sMin.y},mMax{sMin.x-4.0f*S,sMax.y};

                const bool overCard=ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(a,b);
                const bool overStar=overCard && ImGui::IsMouseHoveringRect(sMin,sMax);
                const bool overMore=hasMore && overCard && ImGui::IsMouseHoveringRect(mMin,mMax);

                if(ImGui::InvisibleButton("##card",{cardW,cardH}) && !overStar && !overMore) {
                    applyClicked=hit.stage;
                }
                if(ImGui::IsItemHovered()) hoveredStage_=hit.stage;
                if(hasMore && overCard && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) expandPv=item.groupPv;

                // 16:9 舞台缩略图
                DrawStageImage(cat,hit.stage,a,b,rounding);

                // 底部渐变压暗条 + 人类可读舞台名（同曲折叠时直接显示歌名更干净）
                const float barH=lineH+10.0f*S;
                dl->AddRectFilledMultiColor({a.x,b.y-barH},b,IM_COL32(0,0,0,0),IM_COL32(0,0,0,0),IM_COL32(0,0,0,210),IM_COL32(0,0,0,210));
                std::string cardTitle=StageTitle(cat,*st);
                if(hasMore) {
                    if(const auto* gSong=cat->FindSong(item.groupPv)) cardTitle=SongTitle(*gSong);
                }
                DrawClipped(dl,{a.x+7.0f*S,b.y-lineH-4.0f*S},cardW-14.0f*S,IM_COL32(246,248,250,250),cardTitle,isActive);

                // 左上角：生效中 / 暗场角标
                if(isActive)
                    DrawTag(dl,a.x+ImGui::CalcTextSize(Tr(Tx::stage_tag_active)).x+18.0f*S,a.y+lineH*0.5f+6.0f*S,
                            Tr(Tx::stage_tag_active),pal.recommendBg,pal.recommendText);
                else if(item.blank)
                    DrawTag(dl,a.x+ImGui::CalcTextSize(Tr(Tx::search_tag_dark)).x+18.0f*S,a.y+lineH*0.5f+6.0f*S,
                            Tr(Tx::search_tag_dark),IM_COL32(30,36,42,200),IM_COL32(180,192,202,220));

                // 右上角左侧：+N 同曲子场景角标（可点开查看全部子场景）
                if(hasMore) {
                    const ImVec2 ms=ImGui::CalcTextSize(moreText.c_str());
                    const ImU32 mBg=overMore?(pearl?IM_COL32(0,191,203,235):IM_COL32(72,175,155,235)):IM_COL32(0,0,0,165);
                    dl->AddRectFilled(mMin,mMax,mBg,rounding*0.6f);
                    dl->AddText({(mMin.x+mMax.x-ms.x)*0.5f,(mMin.y+mMax.y-ms.y)*0.5f},IM_COL32(255,255,255,245),moreText.c_str());
                    if(overMore && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) expandPv=item.groupPv;
                }

                // 右上角：★/☆ 收藏按钮
                {
                    const char* star=hit.favorite?"★":"☆";
                    const ImVec2 ss=ImGui::CalcTextSize(star);
                    dl->AddRectFilled(sMin,sMax,overStar?IM_COL32(0,0,0,210):IM_COL32(0,0,0,135),rounding*0.6f);
                    const ImU32 sc=hit.favorite?(pearl?IM_COL32(255,120,185,255):IM_COL32(255,210,90,255)):IM_COL32(235,240,245,220);
                    dl->AddText({(sMin.x+sMax.x-ss.x)*0.5f,(sMin.y+sMax.y-ss.y)*0.5f},sc,star);
                    if(overStar && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) toggleStar=hit.stage;
                }

                // 边框高亮（生效中 / 悬停 / 键盘选中）
                if(isActive) dl->AddRect(a,b,U32(pal.groupLabel),rounding,0,2.5f*S);
                else if(overCard || isSelected) dl->AddRect(a,b,pearl?IM_COL32(0,191,203,235):IM_COL32(107,224,194,235),rounding,0,2.0f*S);
                else dl->AddRect(a,b,ImGui::GetColorU32(ImGuiCol_Border),rounding,0,1.0f*S);

                // 悬停详情提示
                if(overCard && !overStar) {
                    ImGui::BeginTooltip();
                    ImGui::TextUnformatted(StageTitle(cat,*st).c_str());
                    ImGui::TextColored(SearchSecondaryTextColor(),"%s",StageSub(cat,*st).c_str());
                    if(hasMore)
                        ImGui::TextColored(pal.groupLabel,"%s",Trf(Tx::search_group_hint,{{"more",std::to_string(item.members.size()-1)},{"count",std::to_string(item.members.size())}}).c_str());
                    ImGui::EndTooltip();
                } else if(overStar) {
                    ImGui::BeginTooltip();
                    ImGui::TextUnformatted(Tr(Tx::favorite_star_hint));
                    ImGui::EndTooltip();
                }

                ImGui::PopID();
            }
        }
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
    // 在右侧舞台列表区任意点击或滚轮浏览（除手动切换按钮外），自动放大右侧画廊，不与搜索框聚焦绑定。
    if(!focusBtnClicked && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)
       && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)
           || ImGui::GetIO().MouseWheel!=0.0f)) {
        galleryFocus_=true;
    }
    ImGui::EndChild();

    if(expandPv>0) {
        expandedGroupPv_=expandPv;
        RefreshResults(cat);
    }
    if(toggleStar>=0) ToggleFavorite(cat,toggleStar);
    if(applyClicked>=0) Apply(cat,applyClicked);
}

void Panel::DrawConfiguredTab(const StageCatalog* cat) {
    if(!IsKeepOriginal(settings.targetStage)) {
        std::string name=settings.targetStage;
        if(cat) if(const auto* st=cat->FindStageByName(settings.targetStage)) name=StageTitle(cat,*st)+"（"+st->name+"）";
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(Palette().resultText,"%s",Trf(Tx::configured_global,{{"stage",name}}).c_str());
        ImGui::PopTextWrapPos();
        ImGui::Separator();
    }
    if(CountConfiguredOverrides(settings)==0) {
        ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(Tx::configured_empty));
        return;
    }
    struct ConfiguredRow {
        int32_t pvId=0;     // <=0 表示全局槽位（perSharedSlot）
        SlotRef slot;       // kind==None 表示单曲通用（perPv）
        PvOverride ov;
        std::string source; // 非空表示逐个映射（源舞台名）
    };
    std::vector<ConfiguredRow> rows;
    for(const auto& [idx,o]:settings.perSharedSlot) rows.push_back({0,SlotRef{SlotKind::Shared,idx},o,{}});
    for(const auto& [pv,o]:settings.perPv) rows.push_back({pv,SlotRef{},o,{}});
    for(const auto& [k,o]:settings.perPvSlot) rows.push_back({k.pvId,k.slot,o,{}});
    for(const auto& [k,dst]:settings.perSource) rows.push_back({k.pvId,SlotRef{},PvOverride{dst,std::nullopt},k.source});
    std::sort(rows.begin(),rows.end(),[](const ConfiguredRow& a,const ConfiguredRow& b){
        if(a.pvId!=b.pvId) return a.pvId<b.pvId;
        if(a.source.empty()!=b.source.empty()) return a.source.empty();
        if(a.source!=b.source) return a.source<b.source;
        return a.slot<b.slot;
    });

    const auto& pal=Palette();
    const ImU32 rowBgEven=ImGui::GetColorU32(ImGuiCol_TableRowBg);
    const ImU32 rowBgOdd=ImGui::GetColorU32(ImGuiCol_TableRowBgAlt);
    const ImU32 rowDivider=ImGui::GetColorU32(ImGuiCol_TableBorderLight);
    const float lineH=ImGui::GetTextLineHeight();
    const float rowH=lineH*2.0f+14.0f;
    int removeIdx=-1,locateIdx=-1;
    ImGui::BeginChild("###configured",{0,0},true);
    auto* dl=ImGui::GetWindowDrawList();
    for(int idx=0;idx<static_cast<int>(rows.size());++idx) {
        const auto& r=rows[idx];
        ImGui::PushID(idx);
        const ImVec2 min=ImGui::GetCursorScreenPos();
        const float width=ImGui::GetContentRegionAvail().x;
        const char* lLocate=Tr(Tx::action_locate);
        const char* lRemove=Tr(Tx::action_remove);
        const float b1=ImGui::CalcTextSize(lLocate).x+28.0f,b2=ImGui::CalcTextSize(lRemove).x+28.0f;
        const float btnH=ImGui::GetFrameHeight();
        const float textW=width-(r.pvId>0?b1+6.0f:0.0f)-b2-30.0f;
        const bool isCurrent=(r.pvId>0 && r.pvId==sourcePv_ && ((!r.slot.IsValid() && !bindToSlot_) || (r.slot.IsValid() && bindToSlot_ && r.slot==activeSlot_.slot)));
        if(isCurrent) {
            dl->AddRectFilled(min,{min.x+width,min.y+rowH},pal.songSelectedRow);
        } else {
            const ImU32 bg=(idx&1)?rowBgOdd:rowBgEven;
            if((bg>>IM_COL32_A_SHIFT)&0xFF) dl->AddRectFilled(min,{min.x+width,min.y+rowH},bg);
        }
        const auto* cs=(cat && r.pvId>0)?cat->FindSong(r.pvId):nullptr;
        std::string slotTag="["+SlotLabel(r.slot)+"]";
        if(!r.source.empty()) {
            const auto* src=cat?cat->FindStageByName(r.source):nullptr;
            slotTag="["+Trf(Tx::configured_source_row,{{"source",src?StageTitle(cat,*src):r.source}})+"]";
        }
        std::string title;
        if(r.pvId>0) title="PV"+Pad3(r.pvId)+(cs && !cs->name.empty()?"  "+SongTitle(*cs):std::string())+"  "+slotTag;
        else title=slotTag;
        DrawClipped(dl,{min.x+10.0f,min.y+6.0f},textW,U32(pal.songTitleText),title,true);
        std::string detail;
        if(IsKeepOriginal(r.ov.stage)) detail=Tr(Tx::configured_keep);
        else {
            const auto* st=cat?cat->FindStageByName(r.ov.stage):nullptr;
            detail="→ "+(st?StageTitle(cat,*st)+"  ·  "+st->name:r.ov.stage)+"  ·  "
                +(r.source.empty()?Tr(r.ov.scope.value_or(settings.scope)==SwapScope::Main?Tx::mode_main:Tx::mode_all):Tr(Tx::mode_per_source));
        }
        DrawClipped(dl,{min.x+10.0f,min.y+8.0f+lineH},textW,U32(pal.songMetaText),detail);
        if(r.pvId>0) {
            ImGui::SetCursorScreenPos({min.x+width-b1-b2-14.0f,min.y+(rowH-btnH)*0.5f});
            if(ThemedSecondaryButton(L(lLocate,"loc").c_str(),{b1,btnH})) locateIdx=idx;
            ImGui::SameLine(0,6.0f);
            if(ThemedSecondaryButton(L(lRemove,"rm").c_str(),{b2,btnH})) removeIdx=idx;
        } else {
            ImGui::SetCursorScreenPos({min.x+width-b2-8.0f,min.y+(rowH-btnH)*0.5f});
            if(ThemedSecondaryButton(L(lRemove,"rm").c_str(),{b2,btnH})) removeIdx=idx;
        }
        ImGui::SetCursorScreenPos({min.x,min.y+rowH});
        dl->AddLine({min.x,min.y+rowH-1},{min.x+width,min.y+rowH-1},rowDivider);
        ImGui::Dummy({1,0});
        ImGui::PopID();
    }
    ImGui::EndChild();
    if(locateIdx>=0) {
        const auto& r=rows[locateIdx];
        follow_=false;
        perSourceMode_=!r.source.empty();
        if(perSourceMode_ && cat) if(const auto* src=cat->FindStageByName(r.source)) sourceStageSel_=src->index;
        SetSourceSong(r.pvId);
        if(r.slot.IsValid() && activeSlot_.valid && activeSlot_.slot==r.slot) {
            bindToSlot_=true;
            SyncSelectionForTarget();
        } else if(!r.slot.IsValid()) {
            bindToSlot_=false;
            SyncSelectionForTarget();
        }
        tab_=0;
    }
    if(removeIdx>=0) {
        const auto& r=rows[removeIdx];
        if(!r.source.empty()) settings.perSource.erase(PvStageKey{r.pvId,r.source});
        else if(r.pvId<=0 && r.slot.kind==SlotKind::Shared) settings.perSharedSlot.erase(r.slot.index);
        else if(r.slot.IsValid()) settings.perPvSlot.erase(PvSlotKey{r.pvId,r.slot});
        else settings.perPv.erase(r.pvId);
        const bool ok=Save();
        SetStatus(Tr(ok?Tx::action_restored:Tx::action_save_failed),!ok);
        if(r.pvId==sourcePv_) SyncSelectionForTarget();
    }
}

void Panel::DrawOptionsTab() {
    bool changed=false;
    changed|=ImGui::Checkbox(L(Tr(Tx::options_enabled),"opt_en").c_str(),&settings.enabled);
    ImGui::Spacing();
    DrawSearchGroupLabel(Tr(Tx::options_lighting));
    ImGui::NewLine();
    int lighting=settings.lighting==LightingMode::Original?1:0;
    if(ImGui::RadioButton(L(Tr(Tx::options_lighting_target),"lt0").c_str(),lighting==0)) { settings.lighting=LightingMode::Target; changed=true; }
    if(ImGui::RadioButton(L(Tr(Tx::options_lighting_original),"lt1").c_str(),lighting==1)) { settings.lighting=LightingMode::Original; changed=true; }
    ImGui::Spacing();
    changed|=ImGui::Checkbox(L(Tr(Tx::options_hide_scene),"opt_hs").c_str(),&settings.hideSceneAuth3d);
    changed|=ImGui::Checkbox(L(Tr(Tx::options_hide_light),"opt_hl").c_str(),&settings.hideLightAuth3d);
    changed|=ImGui::Checkbox(L(Tr(Tx::options_hide_effects),"opt_he").c_str(),&settings.hideOriginalEffects);
    changed|=ImGui::Checkbox(L(Tr(Tx::options_keep_items),"opt_items").c_str(),&settings.keepOriginalItems);
    changed|=ImGui::Checkbox(L(Tr(Tx::options_badge),"opt_badge").c_str(),&settings.showBadge);
    changed|=ImGui::Checkbox(L(Tr(Tx::options_auto_open),"opt_auto").c_str(),&settings.autoOpenOnConfirm);
    ImGui::Spacing();
    DrawSearchGroupLabel(Tr(Tx::options_hot_group));
    ImGui::NewLine();
    changed|=ImGui::Checkbox(L(Tr(Tx::options_hot_switch),"opt_hot").c_str(),&settings.hotSwitch);
    ImGui::BeginDisabled(!settings.hotSwitch);
    ImGui::SetNextItemWidth(std::min(260.0f,ImGui::GetContentRegionAvail().x*0.5f));
    if(ImGui::SliderInt(L(Tr(Tx::options_hot_pool),"opt_hot_pool").c_str(),&settings.hotSwitchPool,0,8)) changed=true;
    ImGui::EndDisabled();
    {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(SearchSecondaryTextColor(),"%s",Trf(Tx::options_hot_note,{{"count",std::to_string(settings.favorites.size())},
            {"next",FormatHotkey(hotNext)},{"prev",FormatHotkey(hotPrev)},{"hotkey",FormatHotkey(hotkey)}}).c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();
    DrawSearchGroupLabel(Tr(Tx::options_thumbs));
    ImGui::NewLine();
    {
        changed|=ImGui::Checkbox(L(Tr(Tx::options_studio),"opt_studio").c_str(),&settings.thumbnailStudio);
        ImGui::BeginDisabled(!settings.thumbnailStudio);
        ImGui::SetNextItemWidth(std::min(260.0f*std::max(uiScaleEffective,0.65f),ImGui::GetContentRegionAvail().x*0.5f));
        if(ImGui::SliderInt(L(Tr(Tx::options_studio_batch),"opt_studio_batch").c_str(),&settings.thumbnailStudioBatch,1,16)) changed=true;
        ImGui::EndDisabled();
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(Tx::options_studio_note));
        ImGui::PopTextWrapPos();
        if(thumbnailCounts) {
            const auto [pack,cache]=thumbnailCounts();
            ImGui::TextColored(SearchSecondaryTextColor(),"%s",Trf(Tx::options_thumb_count,{{"pack",std::to_string(pack)},{"cache",std::to_string(cache)}}).c_str());
        }
    }
    ImGui::Spacing();
    DrawSearchGroupLabel(Tr(Tx::options_ui_scale));
    ImGui::NewLine();
    {
        const float S=std::max(uiScaleEffective,0.65f);
        if(!uiScaleEditing_) uiScaleDraft_=settings.uiScale;
        const float displayVal=uiScaleDraft_<0.40f?0.0f:std::clamp(std::round(uiScaleDraft_*20.0f)/20.0f,0.75f,2.50f);
        const char* fmt=displayVal<=0.0f?Tr(Tx::options_ui_scale_auto):"%.2fx";
        float sliderVal=displayVal;
        ImGui::SetNextItemWidth(std::min(280.0f*S,ImGui::GetContentRegionAvail().x*0.55f));
        if(ImGui::SliderFloat(L(Tr(Tx::options_ui_scale),"opt_scale").c_str(),&sliderVal,0.0f,2.50f,fmt)) {
            uiScaleDraft_=sliderVal<0.40f?0.0f:std::clamp(std::round(sliderVal*20.0f)/20.0f,0.75f,2.50f);
        }
        uiScaleEditing_=ImGui::IsItemActive();
        if(ImGui::IsItemDeactivatedAfterEdit()) {
            const float committed=uiScaleDraft_<0.40f?0.0f:std::clamp(std::round(uiScaleDraft_*20.0f)/20.0f,0.75f,2.50f);
            if(std::fabs(committed-settings.uiScale)>0.001f) {
                settings.uiScale=committed;
                fontDirty=true;
                changed=true;
            }
        }
        char bAuto[16]{},bEff[16]{};
        const float raw=std::min(ImGui::GetIO().DisplaySize.x/1920.0f,ImGui::GetIO().DisplaySize.y/1080.0f);
        const float curved=raw>=1.0f?std::pow(raw,0.78f):std::max(0.85f,std::pow(raw,0.65f));
        std::snprintf(bAuto,sizeof(bAuto),"%.2f",std::clamp(std::round(curved*20.0f)/20.0f,0.85f,2.50f));
        std::snprintf(bEff,sizeof(bEff),"%.2f",uiScaleEffective);
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(SearchSecondaryTextColor(),"%s",Trf(Tx::options_ui_scale_note,{{"auto",bAuto},{"eff",bEff}}).c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();
    DrawSearchGroupLabel(Tr(Tx::options_theme));
    ImGui::NewLine();
    const bool pearl=CurrentUiTheme()==UiTheme::Pearl;
    const float thOverhang=ThemedTabOverhang(ImGui::GetFrameHeight()+6.0f);
    if(thOverhang>0) ImGui::SetCursorPosX(ImGui::GetCursorPosX()+thOverhang);
    if(Segment(L(Tr(Tx::options_theme_pearl),"th0").c_str(),pearl,100.0f*std::max(uiScaleEffective,0.65f)) && !pearl) {
        SetUiTheme(UiTheme::Pearl); settings.uiTheme="pearl"; styleDirty=true; changed=true;
    }
    ImGui::SameLine(0,4.0f*std::max(uiScaleEffective,0.65f));
    if(Segment(L(Tr(Tx::options_theme_classic),"th1").c_str(),!pearl,100.0f*std::max(uiScaleEffective,0.65f)) && pearl) {
        SetUiTheme(UiTheme::Classic); settings.uiTheme="classic"; styleDirty=true; changed=true;
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(SearchSecondaryTextColor(),"%s",Trf(Tx::options_hotkey,{{"hotkey",FormatHotkey(hotkey)}}).c_str());
    const fs::path cloud=readCloudPath?readCloudPath():fs::path{};
    const std::string cloudText=cloud.empty()
        ?std::string(Tr(Tx::options_cloud_pending))
        :Trf(Tx::options_cloud_save,{{"path",Utf8(cloud.wstring())}});
    ImGui::TextColored(SearchSecondaryTextColor(),"%s",cloudText.c_str());
    ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(Tx::options_apply_note));
    ImGui::PopTextWrapPos();
    if(changed) {
        const bool ok=Save();
        SetStatus(Tr(ok?Tx::action_saved:Tx::action_save_failed),!ok);
    }
    if(!status_.empty()) ImGui::TextColored(statusError_?ImVec4(0.82f,0.22f,0.30f,1.0f):SearchSecondaryTextColor(),"%s",status_.c_str());
}

}
