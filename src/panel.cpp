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
std::string StageTitle(const StageCatalog* cat,const CatalogStage& st) {
    std::string out;
    switch(st.kind) {
    case StageKind::SongStage:
    case StageKind::SongStageD2: {
        const auto song=SongTitle(cat,st.ownerPv);
        out=st.sceneNumber>0?Trf(Tx::stage_scene,{{"song",song},{"n",std::to_string(st.sceneNumber)}})
                            :Trf(Tx::stage_song_only,{{"song",song}});
        break;
    }
    case StageKind::Common: out=Trf(Tx::stage_common,{{"n",Pad3(st.sceneNumber)}}); break;
    case StageKind::CommonD2: out=Trf(Tx::stage_common_d2,{{"n",Pad3(st.sceneNumber)}}); break;
    default: out=st.name; break;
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

std::string SlotLabel(SlotRef slot) {
    if(slot.kind==SlotKind::Song && slot.index>=0 && slot.index<10)
        return Trf(Tx::slot_song,{{"index",std::to_string(slot.index+1)}});
    if(slot.kind==SlotKind::Shared && slot.index>=0 && slot.index<26)
        return Trf(Tx::slot_shared,{{"letter",std::string(1,static_cast<char>('A'+slot.index))}});
    return Tr(Tx::slot_song_all);
}
}

void SetupStyle(float size) {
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
        builder.AddText("★☆·—↑↓←→…–♪♫♡♥♦♣♠※◎○●△▲▽▼□■◇◆（）");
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
}

void Panel::ReloadSettings() {
    settings=loadSettings?loadSettings():LoadSettings(home/"settings.ini");
    hotkey=ParseHotkey(settings.hotkey);
    if(!hotkey.valid) hotkey=ParseHotkey("F7");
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

void Panel::SyncSelectionForTarget() {
    selectedStage_=-1;
    pendingScope_=settings.scope;
    if(sourcePv_<=0) return;
    const PvOverride* ov=nullptr;
    if(bindToSlot_ && activeSlot_.valid && activeSlot_.slot.IsValid()) {
        if(const auto it=settings.perPvSlot.find(PvSlotKey{sourcePv_,activeSlot_.slot});it!=settings.perPvSlot.end())
            ov=&it->second;
    } else {
        if(const auto it=settings.perPv.find(sourcePv_);it!=settings.perPv.end())
            ov=&it->second;
    }
    if(ov) {
        if(ov->scope) pendingScope_=*ov->scope;
        if(readCatalog) if(const auto cat=readCatalog()) if(const auto* st=cat->FindStageByName(ov->stage)) selectedStage_=st->index;
    }
    scrollToSelected_=true;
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
    const bool useSlot=bindToSlot_ && activeSlot_.valid && activeSlot_.slot.IsValid();
    if(useSlot) {
        settings.perPvSlot[PvSlotKey{sourcePv_,activeSlot_.slot}]=PvOverride{st->name,pendingScope_};
    } else {
        settings.perPv[sourcePv_]=PvOverride{st->name,pendingScope_};
    }
    const bool ok=Save();
    SetStatus(Tr(ok?Tx::action_saved:Tx::action_save_failed),!ok);
    if(diagnostic) {
        const std::string slotInfo=useSlot?(" ["+FormatSlotKey(activeSlot_.slot)+"]"):std::string();
        diagnostic("面板：PV"+std::to_string(sourcePv_)+slotInfo+" -> "+st->name+"（"+ScopeName(pendingScope_)+"）"+(ok?" 已保存":" 保存失败"));
    }
}

void Panel::Restore() {
    if(sourcePv_<=0) { SetStatus(Tr(Tx::action_need_song),true); return; }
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
    return !ResolveTarget(settings,sel.pvId,slot.slot).stage.empty();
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
    if(!open) {
        hdrBackgroundBounds={0,0,0,0};
        passiveTextInput=false;
        passiveMouseOver=false;
        if(ShouldDrawBadge()) DrawBadge(sel,cat);
        firstFrame_=true;
        return;
    }
    DrawWindow(cat,sel);
}

void Panel::DrawBadge(const SongSelectState& sel,const StageCatalog* cat) {
    const auto target=ResolveTarget(settings,sel.pvId,activeSlot_.slot);
    std::string stage=target.stage;
    if(cat) if(const auto* st=cat->FindStageByName(target.stage)) stage=StageTitle(cat,*st);
    if(target.fromSlot && target.matchedSlot.IsValid()) stage+=" ["+SlotLabel(target.matchedSlot)+"]";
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
    const float w=std::clamp(io.DisplaySize.x*0.42f,560.0f,std::max(560.0f,io.DisplaySize.x-40.0f));
    const float h=std::max(420.0f,io.DisplaySize.y*0.92f);
    if(firstFrame_ || io.DisplaySize.x!=lastDisplay_.x || io.DisplaySize.y!=lastDisplay_.y) {
        // 选曲界面右侧：紧贴右边缘留 2% 边距，纵向居中。
        ImGui::SetNextWindowPos({io.DisplaySize.x-w-io.DisplaySize.x*0.02f,(io.DisplaySize.y-h)*0.5f},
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
        // 页签
        const float overhang=ThemedTabOverhang(ImGui::GetFrameHeight()+6.0f);
        if(overhang>0) ImGui::SetCursorPosX(ImGui::GetCursorPosX()+overhang);
        const std::string configuredLabel=Trf(Tx::tab_configured,{{"count",std::to_string(CountConfiguredOverrides(settings))}});
        if(Segment(L(Tr(Tx::tab_stages),"tab0").c_str(),tab_==0,120.0f)) tab_=0;
        ImGui::SameLine(0,8.0f+overhang*2);
        if(Segment(L(configuredLabel.c_str(),"tab1").c_str(),tab_==1,120.0f)) tab_=1;
        ImGui::SameLine(0,8.0f+overhang*2);
        if(Segment(L(Tr(Tx::tab_options),"tab2").c_str(),tab_==2,100.0f)) tab_=2;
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
            DrawSourceHeader(cat);
            ImGui::Separator();
            const float frame=ImGui::GetFrameHeight();
            const float spacing=ImGui::GetStyle().ItemSpacing.y;
            const float rowH=ImGui::GetTextLineHeight()*2.0f+8.0f;
            // 预览下方除列表外的控件高度取上一帧实测值（首帧用估算），保证列表至少 4.5 行。
            const float estimate=frame*3.0f+30.0f+spacing*8;
            const float others=measuredBelow_>0?measuredBelow_:estimate;
            const float avail=ImGui::GetContentRegionAvail().y;
            const float width=ImGui::GetContentRegionAvail().x;
            // 预览保持 16:9 不裁切，占宽度约 64%，右侧为舞台信息栏。
            const float previewH=std::clamp(avail-others-rowH*4.5f-spacing*2,150.0f,std::max(150.0f,width*0.70f*9.0f/16.0f));
            DrawPreview(cat,previewH);
            const float y0=ImGui::GetCursorPosY();
            DrawSearchRow(cat);
            const float y1=ImGui::GetCursorPosY();
            const float footer=measuredFooter_>0?measuredFooter_:frame+8.0f+spacing*3;
            const float listH=std::max(rowH*2.0f,ImGui::GetContentRegionAvail().y-footer);
            DrawResults(cat,listH);
            const float y2=ImGui::GetCursorPosY();
            DrawFooter(cat);
            const float y3=ImGui::GetCursorPosY();
            measuredFooter_=y3-y2;
            measuredBelow_=(y1-y0)+(y3-y2)+spacing;
        } else if(tab_==1) {
            DrawConfiguredTab(cat);
        } else {
            DrawOptionsTab();
        }
    }
    ImGui::End();
    if(!keepOpen) { open=false; OnUserClosed(); }
    passiveTextInput=ImGui::GetIO().WantTextInput;
    passiveMouseOver=ImGui::GetIO().WantCaptureMouse;
}

void Panel::DrawSourceHeader(const StageCatalog* cat) {
    DrawSearchGroupLabel(Tr(Tx::source_label));
    const auto* song=(cat && sourcePv_>0)?cat->FindSong(sourcePv_):nullptr;
    const float followW=ImGui::CalcTextSize(Tr(Tx::source_follow)).x+ImGui::GetFrameHeight()+16.0f;
    const float textMax=ImGui::GetContentRegionAvail().x-followW;
    {
        const ImVec2 pos=ImGui::GetCursorScreenPos();
        std::string line;
        if(sourcePv_>0) line="PV"+Pad3(sourcePv_)+(song && !song->name.empty()?"  "+SongTitle(*song):std::string());
        else line=Tr(Tx::source_none);
        ImGui::AlignTextToFramePadding();
        DrawClipped(ImGui::GetWindowDrawList(),{pos.x,pos.y+ImGui::GetStyle().FramePadding.y},textMax,
                    U32(sourcePv_>0?Palette().songTitleText:Palette().secondaryText),line,sourcePv_>0);
        ImGui::Dummy({std::max(1.0f,textMax),ImGui::GetFrameHeight()});
    }
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x-followW+8.0f);
    ImGui::Checkbox(L(Tr(Tx::source_follow),"follow").c_str(),&follow_);

    if(!song) return;
    const auto secondary=SearchSecondaryTextColor();
    if(song->stageFields==0) {
        ImGui::TextColored({0.82f,0.45f,0.20f,1.0f},"%s",Tr(Tx::source_no_3d));
    } else {
        const auto summary=Trf(Tx::source_summary,{{"main",StageTitle(cat,song->mainStage)},
            {"fields",std::to_string(song->stageFields)},{"distinct",std::to_string(song->distinctStages)}});
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(secondary,"%s",summary.c_str());
        if(song->openingStage>=0 && song->openingStage!=song->mainStage)
            ImGui::TextColored(secondary,"%s",Trf(Tx::source_opening,{{"stage",StageTitle(cat,song->openingStage)}}).c_str());
        ImGui::PopTextWrapPos();
    }
    // 当前设置（含当前活跃服装槽位解析）
    const auto target=ResolveTarget(settings,sourcePv_,activeSlot_.slot);
    std::string setting;
    if(target.stage.empty()) setting=Tr(Tx::source_setting_keep);
    else {
        const auto* st=cat->FindStageByName(target.stage);
        const std::string name=st?StageTitle(cat,*st)+"（"+st->name+"）":target.stage;
        const char* mode=Tr(target.scope==SwapScope::Main?Tx::mode_main:Tx::mode_all);
        if(target.fromSlot && target.matchedSlot.IsValid()) {
            setting=Trf(Tx::slot_active_setting,{{"slot",SlotLabel(target.matchedSlot)},{"mode",mode},{"stage",name}});
        } else {
            setting=target.fromSong?Trf(Tx::source_setting_swap,{{"mode",mode},{"stage",name}})
                                   :Trf(Tx::source_setting_global,{{"mode",mode},{"stage",name}});
        }
    }
    ImGui::TextColored(Palette().resultText,"%s",setting.c_str());
    if(activeSlot_.valid && activeSlot_.slot.IsValid()) {
        const std::string slotChk=Trf(Tx::slot_bind_checkbox,{{"slot",SlotLabel(activeSlot_.slot)}});
        if(ImGui::Checkbox(L(slotChk.c_str(),"bind_slot").c_str(),&bindToSlot_)) {
            SyncSelectionForTarget();
        }
        if(ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize()*24.0f);
            ImGui::TextUnformatted(Tr(Tx::slot_bind_hint));
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
    if(readLastSwap) {
        const auto last=readLastSwap();
        if(last.valid && last.pvId==sourcePv_) {
            const auto text=std::string("·  ")+(last.replacedFields>0
                ?Trf(Tx::source_last_swapped,{{"replaced",std::to_string(last.replacedFields)},{"total",std::to_string(last.totalFields)}})
                :std::string(Tr(Tx::source_last_none)));
            const float need=ImGui::CalcTextSize(text.c_str()).x+16.0f;
            if(ImGui::GetItemRectMax().x+need<=ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x) {
                ImGui::SameLine(0,16.0f);
                ImGui::TextColored(secondary,"%s",text.c_str());
            } else {
                ImGui::TextColored(secondary,"%s",text.c_str()+4); // 单独成行时去掉前导“·  ”
            }
        }
    }
}

void Panel::DrawPreview(const StageCatalog* cat,float height) {
    const float fullWidth=ImGui::GetContentRegionAvail().x;
    const float imgW=std::min(fullWidth*0.70f,height*16.0f/9.0f);
    height=imgW*9.0f/16.0f;
    const ImVec2 origin=ImGui::GetCursorScreenPos();
    const ImVec2 min=origin;
    const ImVec2 max{min.x+imgW,min.y+height};
    ImGui::Dummy({fullWidth,height});
    auto* dl=ImGui::GetWindowDrawList();
    const auto& pal=Palette();
    dl->AddRectFilled(min,max,pal.cardImageBg,pal.cardImageRounding);

    // 预览对象：悬停 > 选中 > 本曲主舞台。
    int32_t stage=hoveredStage_>=0?hoveredStage_:selectedStage_;
    const auto* song=(cat && sourcePv_>0)?cat->FindSong(sourcePv_):nullptr;
    bool showingOriginal=false;
    if(stage<0 && song) { stage=song->mainStage; showingOriginal=true; }
    const auto* st=cat?cat->FindStage(stage):nullptr;

    auto drawImage=[&](int32_t pv,ImVec2 a,ImVec2 b,bool big) {
        if(!peekPreview || pv<=0) return false;
        const auto img=peekPreview(pv);
        if(img.srv && img.width>0 && img.height>0) {
            // 等比裁切填满（cover），不拉伸。
            const float boxAspect=(b.x-a.x)/(b.y-a.y);
            const float imgAspect=static_cast<float>(img.width)/static_cast<float>(img.height);
            ImVec2 uv0{0,0},uv1{1,1};
            if(imgAspect>boxAspect) { const float k=boxAspect/imgAspect; uv0.x=(1-k)*0.5f; uv1.x=1-uv0.x; }
            else { const float k=imgAspect/boxAspect; uv0.y=(1-k)*0.5f; uv1.y=1-uv0.y; }
            dl->AddImageRounded(reinterpret_cast<ImTextureID>(img.srv),a,b,uv0,uv1,IM_COL32_WHITE,big?pal.cardImageRounding:0.0f);
            return true;
        }
        if(big) {
            const char* text=Tr(img.loading?Tx::preview_loading:Tx::preview_unavailable);
            const ImVec2 ts=ImGui::CalcTextSize(text);
            dl->AddText({(a.x+b.x-ts.x)*0.5f,(a.y+b.y-ts.y)*0.5f},pal.cardPlaceholderText,text);
        }
        return false;
    };

    if(st) {
        if(st->previewPv>0) drawImage(st->previewPv,min,max,true);
        else {
            const char* text=Tr(Tx::preview_caption_none);
            const ImVec2 ts=ImGui::CalcTextSize(text);
            dl->AddText({(min.x+max.x-ts.x)*0.5f,(min.y+max.y-ts.y)*0.5f},pal.cardPlaceholderText,text);
        }
        // 底部说明条：预览来源。
        if(st->previewPv>0) {
            const std::string caption=st->previewPv==st->ownerPv
                ?Trf(Tx::preview_caption_owner,{{"song",SongTitle(cat,st->previewPv)}})
                :Trf(Tx::preview_caption_user,{{"song",SongTitle(cat,st->previewPv)}});
            const float lineH=ImGui::GetTextLineHeight();
            const ImVec2 barMin{min.x,max.y-lineH-14.0f};
            dl->AddRectFilledMultiColor(barMin,max,IM_COL32(0,0,0,0),IM_COL32(0,0,0,0),IM_COL32(0,0,0,170),IM_COL32(0,0,0,170));
            DrawClipped(dl,{barMin.x+10.0f,barMin.y+8.0f},imgW-20.0f,IM_COL32(235,240,244,240),caption);
        }
    }
    // 右上角：所选舞台尚未保存时提示。
    if(selectedStage_>=0 && sourcePv_>0 && cat) {
        const auto target=ResolveTarget(settings,sourcePv_);
        const auto* sst=cat->FindStage(selectedStage_);
        const bool dirty=sst && (!target.fromSong || _stricmp(target.stage.c_str(),sst->name.c_str())!=0);
        if(dirty) DrawTag(dl,max.x-10.0f,min.y+12.0f+ImGui::GetTextLineHeight()*0.5f,Tr(Tx::preview_pending),pal.recommendBg,pal.recommendText);
    }

    // 右侧信息栏：舞台标题、内部名、使用歌曲；底部为原舞台对照小图。
    const float infoX=max.x+14.0f;
    const float infoW=origin.x+fullWidth-infoX;
    if(infoW<80.0f) return;
    const float lineH=ImGui::GetTextLineHeight();
    float y=min.y+2.0f;
    bool insetRoom=false;
    if(st) {
        const std::string title=StageTitle(cat,*st);
        // 标题最多两行。
        const ImVec2 titleSize=ImGui::CalcTextSize(title.c_str(),nullptr,false,infoW);
        ImGui::PushClipRect({infoX,min.y},{infoX+infoW,y+std::min(titleSize.y,lineH*2.0f)+1.0f},true);
        dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{infoX,y},U32(pal.songTitleText),title.c_str(),nullptr,infoW);
        dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{infoX+0.6f,y},U32(pal.songTitleText),title.c_str(),nullptr,infoW);
        ImGui::PopClipRect();
        y+=std::min(titleSize.y,lineH*2.0f)+4.0f;
        ImGui::PushClipRect({infoX,min.y},{infoX+infoW,max.y},true);
        DrawClipped(dl,{infoX,y},infoW,U32(pal.songMetaText),st->name);
        y+=lineH+8.0f;
        const int count=static_cast<int>(st->usedBy.size());
        DrawClipped(dl,{infoX,y},infoW,U32(pal.secondaryText),count?Trf(Tx::stage_used_by,{{"count",std::to_string(count)}}):std::string(Tr(Tx::stage_unused)));
        y+=lineH+2.0f;
        // 原舞台小图只在放得下（标题区之后仍留 ≥2 行歌曲）时显示。
        const float insetH=infoW*0.7f*9.0f/16.0f;
        insetRoom=song && !showingOriginal && song->mainStage>=0 && (max.y-insetH-lineH-6.0f)-y>=lineH*2.0f;
        const float listBottom=max.y-(insetRoom?insetH+lineH+10.0f:0.0f);
        for(int i=0;i<count && y+lineH<=listBottom;++i) {
            const int32_t pv=st->usedBy[i];
            const bool more=(y+lineH*2>listBottom) && i+1<count;
            const std::string line=more?"…":"· "+SongTitle(cat,pv);
            DrawClipped(dl,{infoX+4.0f,y},infoW-4.0f,U32(pv==sourcePv_?pal.groupLabel:pal.songAliasText),line);
            y+=lineH;
            if(more) break;
        }
        ImGui::PopClipRect();
    }
    if(insetRoom) {
        const float iw=infoW*0.7f,ih=iw*9.0f/16.0f;
        const ImVec2 b{infoX+iw,max.y};
        const ImVec2 a{infoX,max.y-ih};
        DrawClipped(dl,{infoX,a.y-lineH-4.0f},infoW,U32(pal.secondaryText),std::string(Tr(Tx::preview_original))+"："+StageTitle(cat,song->mainStage));
        if(!drawImage(sourcePv_,a,b,false)) dl->AddRectFilled(a,b,pal.cardImageBg);
    }
}

void Panel::DrawModeRow(const StageCatalog* cat) {
    const auto* song=(cat && sourcePv_>0)?cat->FindSong(sourcePv_):nullptr;
    const SwapScope before=pendingScope_;
    const float overhang=ThemedTabOverhang(ImGui::GetFrameHeight()+8.0f);
    if(overhang>0) ImGui::SetCursorPosX(ImGui::GetCursorPosX()+overhang);
    auto hintFor=[&](SwapScope scope) {
        if(song && song->distinctStages<=1 && song->stageFields>0) return std::string(Tr(Tx::mode_single_stage));
        if(scope==SwapScope::Main) return Trf(Tx::mode_main_hint,{{"stage",song?StageTitle(cat,song->mainStage):std::string("-")}});
        return std::string(Tr(Tx::mode_all_hint));
    };
    auto segment=[&](const char* label,const char* id,SwapScope scope) {
        const bool pressed=ThemedTabButton(L(label,id).c_str(),pendingScope_==scope,
            {ImGui::CalcTextSize(label).x+30.0f,ImGui::GetFrameHeight()+8.0f});
        if(ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize()*24.0f);
            ImGui::TextUnformatted(hintFor(scope).c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        if(pressed) pendingScope_=scope;
    };
    segment(Tr(Tx::mode_all),"mode_all",SwapScope::All);
    ImGui::SameLine(0,6.0f+overhang*2);
    segment(Tr(Tx::mode_main),"mode_main",SwapScope::Main);
    if(before!=pendingScope_ && sourcePv_>0) {
        // 已为当前目标设置舞台时，切换范围立即保存。
        PvOverride* ov=nullptr;
        if(bindToSlot_ && activeSlot_.valid && activeSlot_.slot.IsValid()) {
            if(auto it=settings.perPvSlot.find(PvSlotKey{sourcePv_,activeSlot_.slot});it!=settings.perPvSlot.end()) ov=&it->second;
        } else {
            if(auto it=settings.perPv.find(sourcePv_);it!=settings.perPv.end()) ov=&it->second;
        }
        if(ov && !IsKeepOriginal(ov->stage)) {
            ov->scope=pendingScope_;
            const bool ok=Save();
            SetStatus(Tr(ok?Tx::action_mode_saved:Tx::action_save_failed),!ok);
        }
    }
}

void Panel::RefreshResults(const StageCatalog* cat) {
    if(!cat || !cat->ready) { results_.clear(); return; }
    if(lastQuery_==search_ && lastFilter_==filter_ && lastGeneration_==cat->generation) return;
    lastQuery_=search_;
    lastFilter_=filter_;
    lastGeneration_=cat->generation;
    const StageFilter f=filter_==1?StageFilter::SongStages:filter_==2?StageFilter::Common:StageFilter::All;
    results_=SearchStages(*cat,search_,f);
    scrollToSelected_=true;
}

void Panel::DrawSearchRow(const StageCatalog* cat) {
    const float searchW=ImGui::GetContentRegionAvail().x;
    if(focusSearch_) { ImGui::SetKeyboardFocusHere(); focusSearch_=false; }
    ImGui::SetNextItemWidth(searchW);
    const bool enter=ImGui::InputTextWithHint("###search",Tr(Tx::search_hint),search_,sizeof(search_),ImGuiInputTextFlags_EnterReturnsTrue);
    RefreshResults(cat);
    // 键盘：列表上下定位由宿主在 WndProc 直接拦截并入队，光标始终留在搜索框内，不触发 ImGui 控件焦点跳转。
    if(pendingMove_!=0) {
        const int delta=pendingMove_;
        pendingMove_=0;
        if(!results_.empty()) {
            auto it=std::find_if(results_.begin(),results_.end(),[&](const StageHit& h){ return h.stage==selectedStage_; });
            long pos=it==results_.end()?(delta>0?-1L:static_cast<long>(results_.size())):static_cast<long>(it-results_.begin());
            const long n=static_cast<long>(results_.size());
            pos=std::clamp(pos+delta,0L,n-1);
            selectedStage_=results_[pos].stage;
            scrollToSelected_=true;
        }
    }
    if(enter) {
        if(selectedStage_<0 && !results_.empty()) selectedStage_=results_.front().stage;
        Apply(cat,selectedStage_);
        // 回车应用后立刻释放搜索框焦点并退回旁观态，避免 passiveTextInput 持续为 true 锁死游戏输入。
        ImGui::ClearActiveID();
        DemoteToPassive();
    }
    const float overhang=ThemedTabOverhang(ImGui::GetFrameHeight()+6.0f);
    if(overhang>0) ImGui::SetCursorPosX(ImGui::GetCursorPosX()+overhang);
    if(Segment(L(Tr(Tx::search_filter_all),"f0").c_str(),filter_==0,0)) filter_=0;
    ImGui::SameLine(0,6.0f+overhang*2);
    if(Segment(L(Tr(Tx::search_filter_song),"f1").c_str(),filter_==1,0)) filter_=1;
    ImGui::SameLine(0,6.0f+overhang*2);
    if(Segment(L(Tr(Tx::search_filter_common),"f2").c_str(),filter_==2,0)) filter_=2;
    {
        // 右侧：有操作结果时显示结果，否则显示舞台数。
        std::string text=status_;
        if(text.empty() && cat && cat->ready) text=Trf(Tx::search_count,{{"count",std::to_string(results_.size())}});
        if(text.empty() && sourcePv_<=0) text=Tr(Tx::source_none);
        ImGui::SameLine(0,16.0f);
        const float left=ImGui::GetCursorScreenPos().x;
        const float right=ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x;
        const float w=std::min(ImGui::CalcTextSize(text.c_str()).x,right-left);
        ImGui::SetCursorScreenPos({right-w,ImGui::GetCursorScreenPos().y});
        ImGui::AlignTextToFramePadding();
        const ImVec2 pos=ImGui::GetCursorScreenPos();
        DrawClipped(ImGui::GetWindowDrawList(),pos,w+1.0f,
                    U32(statusError_?ImVec4(0.82f,0.22f,0.30f,1.0f):(status_.empty()?SearchSecondaryTextColor():Palette().groupLabel)),text);
        ImGui::Dummy({w,ImGui::GetFrameHeight()});
    }
}

void Panel::DrawResults(const StageCatalog* cat,float height) {
    hoveredStage_=-1;
    ImGui::BeginChild("###results",{0,height},true);
    if(!cat || !cat->ready) {
        const bool unsupported=readStatus && !readStatus().buildSupported;
        ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(unsupported?Tx::catalog_unsupported:
            (cat && !cat->reason.empty() && cat->reason.find("尚未就绪")==std::string::npos)?Tx::catalog_unavailable:Tx::catalog_loading));
        ImGui::EndChild();
        return;
    }
    if(results_.empty()) {
        ImGui::TextColored(SearchSecondaryTextColor(),"%s",Tr(Tx::search_empty));
        ImGui::EndChild();
        return;
    }
    const auto* song=sourcePv_>0?cat->FindSong(sourcePv_):nullptr;
    const auto target=sourcePv_>0?ResolveTarget(settings,sourcePv_,activeSlot_.slot):ResolvedTarget{};
    const auto& pal=Palette();
    const bool pearl=CurrentUiTheme()==UiTheme::Pearl;
    const ImU32 rowBgEven=ImGui::GetColorU32(ImGuiCol_TableRowBg);
    const ImU32 rowBgOdd=ImGui::GetColorU32(ImGuiCol_TableRowBgAlt);
    const ImU32 rowHover=pearl?IM_COL32(217,247,248,145):IM_COL32(48,66,72,145);
    const ImU32 rowDivider=ImGui::GetColorU32(ImGuiCol_TableBorderLight);
    const float lineH=ImGui::GetTextLineHeight();
    const float rowH=lineH*2.0f+8.0f;
    auto* dl=ImGui::GetWindowDrawList();

    if(scrollToSelected_) {
        scrollToSelected_=false;
        const auto it=std::find_if(results_.begin(),results_.end(),[&](const StageHit& h){ return h.stage==selectedStage_; });
        if(it!=results_.end()) {
            const float y=static_cast<float>(it-results_.begin())*rowH;
            const float top=ImGui::GetScrollY(),visible=ImGui::GetWindowHeight();
            if(y<top || y+rowH>top+visible) ImGui::SetScrollY(std::max(0.0f,y-visible*0.4f));
        } else {
            ImGui::SetScrollY(0);
        }
    }

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(results_.size()),rowH);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{0,0});
    while(clipper.Step()) {
        for(int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
            const auto& hit=results_[i];
            const auto* st=cat->FindStage(hit.stage);
            if(!st) { ImGui::Dummy({1,rowH}); continue; }
            ImGui::PushID(hit.stage);
            const ImVec2 min=ImGui::GetCursorScreenPos();
            const bool selected=hit.stage==selectedStage_;
            const float width=ImGui::GetContentRegionAvail().x;
            const bool mouseOverRow=ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)
                && ImGui::IsMouseHoveringRect(min,{min.x+width,min.y+rowH});
            if(selected) {
                dl->AddRectFilled(min,{min.x+width,min.y+rowH},pal.songSelectedRow);
                if((pal.songSelectedIndicator>>IM_COL32_A_SHIFT)&0xFF) dl->AddRectFilled(min,{min.x+4.0f,min.y+rowH},pal.songSelectedIndicator);
            } else if(mouseOverRow) {
                dl->AddRectFilled(min,{min.x+width,min.y+rowH},rowHover);
            } else {
                const ImU32 bg=(i&1)?rowBgOdd:rowBgEven;
                if((bg>>IM_COL32_A_SHIFT)&0xFF) dl->AddRectFilled(min,{min.x+width,min.y+rowH},bg);
            }
            dl->AddLine({min.x,min.y+rowH-1.0f},{min.x+width,min.y+rowH-1.0f},rowDivider);
            if(ImGui::Selectable("##row",false,ImGuiSelectableFlags_AllowDoubleClick,{width,rowH})) {
                selectedStage_=hit.stage;
                if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) Apply(cat,hit.stage);
            }
            if(ImGui::IsItemHovered()) hoveredStage_=hit.stage;
            // 右侧标签
            float right=min.x+width-10.0f;
            const float cy=min.y+rowH*0.5f;
            const bool isTarget=target.fromSong && !target.stage.empty() && _stricmp(target.stage.c_str(),st->name.c_str())==0;
            if(isTarget) right=DrawTag(dl,right,cy,Tr(Tx::stage_tag_target),pal.recommendBg,pal.recommendText)-6.0f;
            if(song) {
                if(hit.stage==song->mainStage) right=DrawTag(dl,right,cy,Tr(Tx::stage_tag_main),pal.browseBg,pal.browseText)-6.0f;
                else if(std::find(song->fieldStages.begin(),song->fieldStages.end(),hit.stage)!=song->fieldStages.end())
                    right=DrawTag(dl,right,cy,Tr(Tx::stage_tag_this),pal.browseBg,pal.browseText)-6.0f;
            }
            const float textX=min.x+12.0f;
            const float textW=right-textX-8.0f;
            DrawClipped(dl,{textX,min.y+3.0f},textW,U32(pal.songTitleText),StageTitle(cat,*st),selected);
            DrawClipped(dl,{textX,min.y+5.0f+lineH},textW,U32(pal.songMetaText),StageSub(cat,*st));
            ImGui::PopID();
        }
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

void Panel::DrawFooter(const StageCatalog* cat) {
    const float btnH=ImGui::GetFrameHeight()+8.0f;
    const std::string lApply=std::string(Tr(Tx::action_apply))+" (Ctrl+E)";
    const std::string lRestore=std::string(Tr(Tx::action_restore))+" (Ctrl+P)";
    const float w1=ImGui::CalcTextSize(lApply.c_str()).x+28.0f,w2=ImGui::CalcTextSize(lRestore.c_str()).x+24.0f;
    const float buttonsW=w1+w2+ImGui::GetStyle().ItemSpacing.x;
    const float startX=ImGui::GetWindowContentRegionMax().x-buttonsW;
    ImGui::Spacing();
    const float y=ImGui::GetCursorPosY();
    DrawModeRow(cat);
    ImGui::SameLine();
    ImGui::SetCursorPos({std::max(startX,ImGui::GetCursorPosX()+8.0f),y});
    const bool canApply=sourcePv_>0 && selectedStage_>=0;
    ImGui::BeginDisabled(!canApply);
    if(ThemedPrimaryButton(L(lApply.c_str(),"apply").c_str(),{w1,btnH})) Apply(cat,selectedStage_);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(sourcePv_<=0);
    if(ThemedSecondaryButton(L(lRestore.c_str(),"restore").c_str(),{w2,btnH})) Restore();
    ImGui::EndDisabled();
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
    };
    std::vector<ConfiguredRow> rows;
    for(const auto& [idx,o]:settings.perSharedSlot) rows.push_back({0,SlotRef{SlotKind::Shared,idx},o});
    for(const auto& [pv,o]:settings.perPv) rows.push_back({pv,SlotRef{},o});
    for(const auto& [k,o]:settings.perPvSlot) rows.push_back({k.pvId,k.slot,o});
    std::sort(rows.begin(),rows.end(),[](const ConfiguredRow& a,const ConfiguredRow& b){
        if(a.pvId!=b.pvId) return a.pvId<b.pvId;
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
        const std::string slotTag="["+SlotLabel(r.slot)+"]";
        std::string title;
        if(r.pvId>0) title="PV"+Pad3(r.pvId)+(cs && !cs->name.empty()?"  "+SongTitle(*cs):std::string())+"  "+slotTag;
        else title=slotTag;
        DrawClipped(dl,{min.x+10.0f,min.y+6.0f},textW,U32(pal.songTitleText),title,true);
        std::string detail;
        if(IsKeepOriginal(r.ov.stage)) detail=Tr(Tx::configured_keep);
        else {
            const auto* st=cat?cat->FindStageByName(r.ov.stage):nullptr;
            detail="→ "+(st?StageTitle(cat,*st)+"  ·  "+st->name:r.ov.stage)+"  ·  "
                +Tr(r.ov.scope.value_or(settings.scope)==SwapScope::Main?Tx::mode_main:Tx::mode_all);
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
        if(r.pvId<=0 && r.slot.kind==SlotKind::Shared) settings.perSharedSlot.erase(r.slot.index);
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
    changed|=ImGui::Checkbox(L(Tr(Tx::options_keep_items),"opt_items").c_str(),&settings.keepOriginalItems);
    changed|=ImGui::Checkbox(L(Tr(Tx::options_badge),"opt_badge").c_str(),&settings.showBadge);
    changed|=ImGui::Checkbox(L(Tr(Tx::options_auto_open),"opt_auto").c_str(),&settings.autoOpenOnConfirm);
    ImGui::Spacing();
    DrawSearchGroupLabel(Tr(Tx::options_theme));
    ImGui::NewLine();
    const bool pearl=CurrentUiTheme()==UiTheme::Pearl;
    if(Segment(L(Tr(Tx::options_theme_pearl),"th0").c_str(),pearl,120.0f) && !pearl) {
        SetUiTheme(UiTheme::Pearl); settings.uiTheme="pearl"; styleDirty=true; changed=true;
    }
    ImGui::SameLine(0,8.0f+ThemedTabOverhang(ImGui::GetFrameHeight()+6.0f)*2);
    if(Segment(L(Tr(Tx::options_theme_classic),"th1").c_str(),!pearl,120.0f) && pearl) {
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
