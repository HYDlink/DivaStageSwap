#include "settings.h"
#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <vector>

namespace diva::stageswap {
namespace {
bool KeepOriginalText(std::string_view stage);
std::string FormatPvValue(const PvOverride& o);
constexpr const char* kPvSectionMarker="; ==== 单曲设置";

std::string Trim(std::string_view sv) {
    const auto begin=sv.find_first_not_of(" \t\r\n");
    if(begin==sv.npos) return {};
    const auto end=sv.find_last_not_of(" \t\r\n");
    return std::string(sv.substr(begin,end-begin+1));
}
std::string Lower(std::string_view sv) {
    std::string out(sv);
    for(char& c:out) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
std::string Upper(std::string_view sv) {
    std::string out(sv);
    for(char& c:out) c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}
bool ParseBool(std::string_view sv,bool fallback) {
    const auto low=Lower(Trim(sv));
    if(low=="1" || low=="true" || low=="yes" || low=="on") return true;
    if(low=="0" || low=="false" || low=="no" || low=="off") return false;
    return fallback;
}
std::string StripQuotes(std::string v) {
    if(v.size()>=2 && ((v.front()=='"' && v.back()=='"') || (v.front()=='\'' && v.back()=='\'')))
        return v.substr(1,v.size()-2);
    return v;
}
const char* Bool(bool v) { return v?"true":"false"; }

// 一行的键（小写）与值，注释行或无等号行返回空键。
struct LineKv { std::string key,value; };
LineKv SplitLine(std::string line) {
    if(line.size()>=3 && static_cast<unsigned char>(line[0])==0xEF && static_cast<unsigned char>(line[1])==0xBB
       && static_cast<unsigned char>(line[2])==0xBF) line.erase(0,3);
    const auto commentPos=line.find_first_of(";#");
    if(commentPos!=std::string::npos) line.erase(commentPos);
    const auto eq=line.find('=');
    if(eq==std::string::npos) return {};
    return {Lower(Trim(std::string_view(line).substr(0,eq))),StripQuotes(Trim(std::string_view(line).substr(eq+1)))};
}

bool ParsePvKey(const std::string& key,int32_t& id) {
    if(key.rfind("pv.",0)!=0 || key.size()<=3) return false;
    char* end=nullptr;
    const long v=std::strtol(key.c_str()+3,&end,10);
    if(!end || *end!='\0' || v<=0 || v>=1000000) return false;
    id=static_cast<int32_t>(v);
    return true;
}

bool ParseSharedLetter(std::string_view token,int& outIndex) {
    if(token.size()!=1) return false;
    const char c=static_cast<char>(std::tolower(static_cast<unsigned char>(token[0])));
    if(c<'a' || c>'z') return false;
    outIndex=c-'a';
    return true;
}

bool ParseSongSlotNumber(std::string_view token,int& outIndex) {
    if(token.empty()) return false;
    char* end=nullptr;
    std::string tmp(token);
    const long v=std::strtol(tmp.c_str(),&end,10);
    if(!end || *end!='\0' || v<1 || v>10) return false;
    outIndex=static_cast<int>(v-1);
    return true;
}

// 解析 pv.<id>.song.<1..10> 或 pv.<id>.shared.<a..z>（key 已转小写）。
bool ParsePvSlotKey(const std::string& key,PvSlotKey& out) {
    if(key.rfind("pv.",0)!=0) return false;
    const size_t dot1=key.find('.',3);
    if(dot1==std::string::npos || dot1==3) return false;
    char* end=nullptr;
    const std::string idStr=key.substr(3,dot1-3);
    const long id=std::strtol(idStr.c_str(),&end,10);
    if(!end || *end!='\0' || id<=0 || id>=1000000) return false;
    const size_t dot2=key.find('.',dot1+1);
    if(dot2==std::string::npos) return false;
    const std::string_view kindStr(key.data()+dot1+1,dot2-dot1-1);
    const std::string_view idxStr(key.data()+dot2+1,key.size()-dot2-1);
    int idx=0;
    if(kindStr=="song" && ParseSongSlotNumber(idxStr,idx)) {
        out=PvSlotKey{static_cast<int32_t>(id),SlotRef{SlotKind::Song,idx}};
        return true;
    }
    if(kindStr=="shared" && ParseSharedLetter(idxStr,idx)) {
        out=PvSlotKey{static_cast<int32_t>(id),SlotRef{SlotKind::Shared,idx}};
        return true;
    }
    return false;
}

// 解析逐个映射键 pv.<id>.stage.<源舞台>（key 已转小写，源舞台名转回大写）。
bool ParsePvStageKey(const std::string& key,PvStageKey& out) {
    if(key.rfind("pv.",0)!=0) return false;
    const size_t dot1=key.find('.',3);
    if(dot1==std::string::npos || dot1==3) return false;
    const std::string idStr=key.substr(3,dot1-3);
    char* end=nullptr;
    const long id=std::strtol(idStr.c_str(),&end,10);
    if(!end || *end!='\0' || id<=0 || id>=1000000) return false;
    constexpr std::string_view kStage=".stage.";
    if(key.compare(dot1,kStage.size(),kStage)!=0) return false;
    const std::string src=Upper(Trim(std::string_view(key).substr(dot1+kStage.size())));
    if(src.empty() || src.find_first_of(" \t,")!=std::string::npos) return false;
    out=PvStageKey{static_cast<int32_t>(id),src};
    return true;
}

std::vector<std::string> ParseNameList(const std::string& value) {
    std::vector<std::string> out;
    std::string v=value;
    std::replace(v.begin(),v.end(),'|',',');
    size_t start=0;
    while(start<=v.size()) {
        const size_t comma=v.find(',',start);
        const std::string item=Upper(Trim(std::string_view(v).substr(start,comma==std::string::npos?std::string::npos:comma-start)));
        if(!item.empty() && std::find(out.begin(),out.end(),item)==out.end()) out.push_back(item);
        if(comma==std::string::npos) break;
        start=comma+1;
    }
    return out;
}

std::string JoinNames(const std::vector<std::string>& names) {
    std::string out;
    for(const auto& n:names) { if(!out.empty()) out+=","; out+=n; }
    return out;
}

// 解析全局全曲槽位键 shared.<a..z>。
bool ParseSharedSlotKey(const std::string& key,int& outIndex) {
    if(key.rfind("shared.",0)!=0) return false;
    return ParseSharedLetter(std::string_view(key).substr(7),outIndex);
}

bool IsMappingKey(const std::string& key) {
    int32_t id=0;
    PvSlotKey psk;
    int sharedIdx=0;
    PvStageKey stageKey;
    return ParsePvKey(key,id) || ParsePvSlotKey(key,psk) || ParseSharedSlotKey(key,sharedIdx) || ParsePvStageKey(key,stageKey);
}

std::vector<std::string> BuildMappingLines(const SwapSettings& s) {
    std::vector<std::string> lines;
    for(const auto& [idx,o]:s.perSharedSlot) {
        if(idx<0 || idx>=26) continue;
        lines.push_back(std::string("shared.")+static_cast<char>('A'+idx)+" = "+FormatPvValue(o));
    }
    for(const auto& [id,o]:s.perPv) {
        lines.push_back("pv."+std::to_string(id)+" = "+FormatPvValue(o));
    }
    for(const auto& [key,o]:s.perPvSlot) {
        if(key.pvId<=0 || !key.slot.IsValid()) continue;
        lines.push_back("pv."+std::to_string(key.pvId)+"."+FormatSlotKey(key.slot)+" = "+FormatPvValue(o));
    }
    for(const auto& [key,dst]:s.perSource) {
        if(key.pvId<=0 || key.source.empty()) continue;
        lines.push_back("pv."+std::to_string(key.pvId)+".stage."+key.source+" = "+(dst.empty()?std::string("none"):dst));
    }
    return lines;
}

bool WriteTextAtomic(const fs::path& path,const std::string& text) {
    std::error_code ec;
    if(path.has_parent_path()) fs::create_directories(path.parent_path(),ec);
    auto temp=path;
    temp+=L".tmp";
    {
        std::ofstream out(temp,std::ios::binary|std::ios::trunc);
        if(!out) return false;
        out.write(text.data(),static_cast<std::streamsize>(text.size()));
        out.flush();
        if(!out.good()) return false;
    }
    if(!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        fs::remove(temp,ec);
        return false;
    }
    return true;
}

PvOverride ParsePvValue(const std::string& value) {
    PvOverride out;
    std::string v=value;
    std::replace(v.begin(),v.end(),'|',',');
    const auto comma=v.find(',');
    out.stage=Upper(Trim(std::string_view(v).substr(0,comma)));
    if(KeepOriginalText(out.stage)) out.stage="none";
    if(comma!=std::string::npos) {
        const auto scope=Lower(Trim(std::string_view(v).substr(comma+1)));
        if(scope=="main") out.scope=SwapScope::Main;
        else if(scope=="all") out.scope=SwapScope::All;
    }
    return out;
}

std::string FormatPvValue(const PvOverride& o) {
    std::string out=o.stage.empty()?"none":o.stage;
    if(o.scope) out+=std::string(",")+ScopeName(*o.scope);
    return out;
}

std::string FormatFloat(float v) {
    char buf[32]{};
    std::snprintf(buf,sizeof(buf),"%g",static_cast<double>(v));
    return buf;
}

// 键 → 写回的值（不含单曲设置）。
std::vector<std::pair<std::string,std::string>> ScalarValues(const SwapSettings& s) {
    return {
        {"enabled",Bool(s.enabled)},
        {"target_stage",s.targetStage},
        {"scope",ScopeName(s.scope)},
        {"lighting",LightingName(s.lighting)},
        {"hide_scene_auth3d",Bool(s.hideSceneAuth3d)},
        {"hide_light_auth3d",Bool(s.hideLightAuth3d)},
        {"hide_original_effects",Bool(s.hideOriginalEffects)},
        {"keep_original_items",Bool(s.keepOriginalItems)},
        {"verbose_log",Bool(s.verboseLog)},
        {"hotkey",s.hotkey},
        {"ui_theme",s.uiTheme},
        {"language",s.language},
        {"ui_color_output",s.uiColorOutput},
        {"font_size",FormatFloat(s.fontSize)},
        {"ui_scale",FormatFloat(s.uiScale)},
        {"show_badge",Bool(s.showBadge)},
        {"auto_open_on_confirm",Bool(s.autoOpenOnConfirm)},
        {"favorites",JoinNames(s.favorites)},
        {"hot_switch",Bool(s.hotSwitch)},
        {"hot_switch_pool",std::to_string(s.hotSwitchPool)},
        {"hot_next_hotkey",s.hotNextHotkey},
        {"hot_prev_hotkey",s.hotPrevHotkey},
        {"thumbnail_capture",s.thumbnailCapture},
        {"thumbnail_studio",Bool(s.thumbnailStudio)},
        {"thumbnail_studio_batch",std::to_string(s.thumbnailStudioBatch)},
    };
}
}

namespace {
bool KeepOriginalText(std::string_view stage) {
    const auto low=Lower(Trim(stage));
    return low.empty() || low=="-" || low=="none" || low=="off";
}
}

bool IsKeepOriginal(std::string_view stage) { return KeepOriginalText(stage); }

size_t CountConfiguredOverrides(const SwapSettings& s) {
    return s.perPv.size()+s.perPvSlot.size()+s.perSharedSlot.size()+s.perSource.size();
}

std::vector<std::pair<std::string,std::string>> SourceMappingsFor(const SwapSettings& s,int32_t pvId) {
    std::vector<std::pair<std::string,std::string>> out;
    if(!s.enabled) return out;
    for(auto it=s.perSource.lower_bound(PvStageKey{pvId,{}});it!=s.perSource.end() && it->first.pvId==pvId;++it)
        out.emplace_back(it->first.source,it->second);
    return out;
}

bool HasSourceMappings(const SwapSettings& s,int32_t pvId) {
    const auto it=s.perSource.lower_bound(PvStageKey{pvId,{}});
    return it!=s.perSource.end() && it->first.pvId==pvId;
}

bool IsFavorite(const SwapSettings& s,std::string_view stage) {
    const auto up=Upper(Trim(stage));
    return std::find(s.favorites.begin(),s.favorites.end(),up)!=s.favorites.end();
}

bool ToggleFavorite(SwapSettings& s,std::string_view stage) {
    const auto up=Upper(Trim(stage));
    if(up.empty()) return false;
    const auto it=std::find(s.favorites.begin(),s.favorites.end(),up);
    if(it!=s.favorites.end()) { s.favorites.erase(it); return false; }
    s.favorites.push_back(up);
    return true;
}

bool HasAnyMappings(const SwapSettings& s) {
    return !IsKeepOriginal(s.targetStage) || CountConfiguredOverrides(s)>0 || !s.favorites.empty();
}

bool SettingsTextHasKey(std::string_view text,std::string_view key) {
    std::istringstream in{std::string(text)};
    std::string line;
    while(std::getline(in,line)) {
        if(!line.empty() && line.back()=='\r') line.pop_back();
        if(SplitLine(line).key==key) return true;
    }
    return false;
}

std::string FormatSlotKey(SlotRef slot) {
    if(slot.kind==SlotKind::Song && slot.index>=0 && slot.index<10)
        return "song."+std::to_string(slot.index+1);
    if(slot.kind==SlotKind::Shared && slot.index>=0 && slot.index<26)
        return std::string("shared.")+static_cast<char>('A'+slot.index);
    return {};
}

ResolvedTarget ResolveTarget(const SwapSettings& settings,int32_t pvId,SlotRef activeSlot) {
    ResolvedTarget out;
    out.scope=settings.scope;
    if(!settings.enabled) return out;
    // 1. 本曲 + 当前槽位专属绑定
    if(activeSlot.IsValid()) {
        if(const auto it=settings.perPvSlot.find(PvSlotKey{pvId,activeSlot});it!=settings.perPvSlot.end()) {
            out.fromSong=true;
            out.fromSlot=true;
            out.matchedSlot=activeSlot;
            if(IsKeepOriginal(it->second.stage)) return out;
            out.stage=it->second.stage;
            if(it->second.scope) out.scope=*it->second.scope;
            return out;
        }
    }
    // 2. 本曲通用设置
    if(const auto it=settings.perPv.find(pvId);it!=settings.perPv.end()) {
        out.fromSong=true;
        if(IsKeepOriginal(it->second.stage)) return out;
        out.stage=it->second.stage;
        if(it->second.scope) out.scope=*it->second.scope;
        return out;
    }
    // 3. 全局全曲槽位绑定（Shared A..Z）
    if(activeSlot.kind==SlotKind::Shared && activeSlot.IsValid()) {
        if(const auto it=settings.perSharedSlot.find(activeSlot.index);it!=settings.perSharedSlot.end()) {
            out.fromSlot=true;
            out.matchedSlot=activeSlot;
            if(IsKeepOriginal(it->second.stage)) return out;
            out.stage=it->second.stage;
            if(it->second.scope) out.scope=*it->second.scope;
            return out;
        }
    }
    // 4. 全局目标舞台
    if(!IsKeepOriginal(settings.targetStage)) out.stage=settings.targetStage;
    return out;
}

std::string ResolveTargetStage(const SwapSettings& settings,int32_t pvId,SlotRef activeSlot) {
    return ResolveTarget(settings,pvId,activeSlot).stage;
}

ParsedHotkey ParseHotkey(std::string_view text) {
    ParsedHotkey out;
    std::string token;
    size_t start=0;
    const std::string raw=Trim(text);
    if(raw.empty()) return out;
    while(start<=raw.size()) {
        const size_t plus=raw.find('+',start);
        const std::string part=Trim(plus==std::string::npos?std::string_view(raw).substr(start):std::string_view(raw).substr(start,plus-start));
        const std::string low=Lower(part);
        if(low=="ctrl" || low=="control") out.ctrl=true;
        else if(low=="shift") out.shift=true;
        else if(low=="alt") out.alt=true;
        else if(!part.empty()) token=low;
        if(plus==std::string::npos) break;
        start=plus+1;
    }
    if(token.size()>=2 && token[0]=='f') {
        char* end=nullptr;
        const long fn=std::strtol(token.c_str()+1,&end,10);
        if(end && *end=='\0' && fn>=1 && fn<=12) { out.vk=static_cast<unsigned>(VK_F1+fn-1); out.valid=true; }
    } else if(token.size()==1) {
        const auto ch=static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(token[0])));
        if((ch>='A' && ch<='Z') || (ch>='0' && ch<='9')) { out.vk=ch; out.valid=true; }
    }
    return out;
}

std::string FormatHotkey(const ParsedHotkey& hk) {
    if(!hk.valid) return {};
    std::string out;
    if(hk.ctrl) out+="Ctrl+";
    if(hk.shift) out+="Shift+";
    if(hk.alt) out+="Alt+";
    if(hk.vk>=VK_F1 && hk.vk<=VK_F12) out+="F"+std::to_string(hk.vk-VK_F1+1);
    else out+=static_cast<char>(hk.vk);
    return out;
}

const char* ScopeName(SwapScope scope) { return scope==SwapScope::Main ? "main" : "all"; }
const char* LightingName(LightingMode mode) { return mode==LightingMode::Original ? "original" : "target"; }

SwapSettings ParseSettings(std::string_view text) {
    SwapSettings s;
    std::istringstream in{std::string(text)};
    std::string line;
    while(std::getline(in,line)) {
        const auto [key,value]=SplitLine(line);
        if(key.empty()) continue;
        int32_t id=0;
        PvSlotKey psk;
        int sharedIdx=0;
        PvStageKey stageKey;
        if(key=="enabled") s.enabled=ParseBool(value,s.enabled);
        else if(key=="target_stage") s.targetStage=Upper(value);
        else if(key=="scope") s.scope=Lower(value)=="main" ? SwapScope::Main : SwapScope::All;
        else if(key=="lighting") s.lighting=Lower(value)=="original" ? LightingMode::Original : LightingMode::Target;
        else if(key=="hide_scene_auth3d") s.hideSceneAuth3d=ParseBool(value,s.hideSceneAuth3d);
        else if(key=="hide_light_auth3d") s.hideLightAuth3d=ParseBool(value,s.hideLightAuth3d);
        else if(key=="hide_original_effects") s.hideOriginalEffects=ParseBool(value,s.hideOriginalEffects);
        else if(key=="keep_original_items") s.keepOriginalItems=ParseBool(value,s.keepOriginalItems);
        else if(key=="verbose_log") s.verboseLog=ParseBool(value,s.verboseLog);
        else if(key=="hotkey") { const auto hk=ParseHotkey(value); if(hk.valid) s.hotkey=FormatHotkey(hk); }
        else if(key=="ui_theme") { const auto low=Lower(value); if(low=="pearl" || low=="classic") s.uiTheme=low; }
        else if(key=="language") { if(!value.empty()) s.language=value; }
        else if(key=="ui_color_output") {
            const auto low=Lower(value);
            if(low=="auto" || low=="sdr" || low=="hdr10" || low=="scrgb") s.uiColorOutput=low;
        }
        else if(key=="font_size") {
            const float v=std::strtof(value.c_str(),nullptr);
            if(std::isfinite(v) && v>=12.0f && v<=40.0f) s.fontSize=v;
        }
        else if(key=="ui_scale") {
            const auto low=Lower(value);
            if(low=="auto" || low=="0") s.uiScale=0.0f;
            else {
                const float v=std::strtof(value.c_str(),nullptr);
                if(std::isfinite(v) && v>=0.75f && v<=2.50f) s.uiScale=v;
            }
        }
        else if(key=="show_badge") s.showBadge=ParseBool(value,s.showBadge);
        else if(key=="auto_open_on_confirm") s.autoOpenOnConfirm=ParseBool(value,s.autoOpenOnConfirm);
        else if(key=="favorites") s.favorites=ParseNameList(value);
        else if(key=="hot_switch") s.hotSwitch=ParseBool(value,s.hotSwitch);
        else if(key=="hot_switch_pool") {
            char* end=nullptr;
            const long v=std::strtol(value.c_str(),&end,10);
            if(end && *end=='\0' && !value.empty()) s.hotSwitchPool=static_cast<int>(std::clamp(v,0L,8L));
        }
        else if(key=="hot_next_hotkey") { const auto hk=ParseHotkey(value); s.hotNextHotkey=hk.valid?FormatHotkey(hk):std::string(); }
        else if(key=="hot_prev_hotkey") { const auto hk=ParseHotkey(value); s.hotPrevHotkey=hk.valid?FormatHotkey(hk):std::string(); }
        else if(key=="thumbnail_capture") {
            const auto low=Lower(value);
            if(low=="pv" || low=="always" || low=="off") s.thumbnailCapture=low;
        }
        else if(key=="thumbnail_studio") s.thumbnailStudio=ParseBool(value,s.thumbnailStudio);
        else if(key=="thumbnail_studio_batch") {
            char* end=nullptr;
            const long v=std::strtol(value.c_str(),&end,10);
            if(end && *end=='\0' && !value.empty()) s.thumbnailStudioBatch=static_cast<int>(std::clamp(v,1L,16L));
        }
        else if(ParsePvStageKey(key,stageKey)) {
            const auto dst=Upper(Trim(value));
            if(dst.empty()) s.perSource.erase(stageKey); // 空值 = 未设置
            else s.perSource[stageKey]=KeepOriginalText(dst)?std::string("none"):dst;
        }
        else if(ParsePvKey(key,id)) s.perPv[id]=ParsePvValue(value);
        else if(ParsePvSlotKey(key,psk)) s.perPvSlot[psk]=ParsePvValue(value);
        else if(ParseSharedSlotKey(key,sharedIdx)) s.perSharedSlot[sharedIdx]=ParsePvValue(value);
    }
    return s;
}

SwapSettings LoadSettings(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    if(!in) return {};
    std::ostringstream buf;
    buf<<in.rdbuf();
    return ParseSettings(buf.str());
}

SwapSettings LoadCombinedSettings(const fs::path& localPath,const fs::path& cloudPath) {
    SwapSettings s=LoadSettings(localPath);
    if(cloudPath.empty()) return s;
    std::error_code ec;
    if(!fs::exists(cloudPath,ec)) return s;
    std::string text;
    {
        std::ifstream in(cloudPath,std::ios::binary);
        if(in) { std::ostringstream buf; buf<<in.rdbuf(); text=buf.str(); }
    }
    const SwapSettings cloud=ParseSettings(text);
    // 收藏随云存档同步；旧版云存档还没有 favorites 键时沿用本地，下次保存时写入云存档。
    if(SettingsTextHasKey(text,"favorites")) s.favorites=cloud.favorites;
    s.targetStage=cloud.targetStage;
    s.perPv=cloud.perPv;
    s.perPvSlot=cloud.perPvSlot;
    s.perSharedSlot=cloud.perSharedSlot;
    s.perSource=cloud.perSource;
    return s;
}

std::string FormatMappingsText(const SwapSettings& s) {
    std::ostringstream out;
    out<<"; DivaStageSwap 舞台映射云存档（与游戏存档同目录，支持 Steam Cloud 自动同步）\r\n";
    out<<"; DivaStageSwap stage mappings (stored in Steam save directory for Steam Cloud sync)\r\n";
    out<<"target_stage = "<<s.targetStage<<"\r\n";
    out<<"; 收藏的舞台（按收藏顺序）／Favorite stages\r\n";
    out<<"favorites = "<<JoinNames(s.favorites)<<"\r\n";
    out<<"\r\n";
    out<<kPvSectionMarker<<"（面板保存时自动重写）／Per-song & slot settings ====\r\n";
    for(const auto& line:BuildMappingLines(s)) out<<line<<"\r\n";
    return out.str();
}

std::string UpdateSettingsText(std::string_view original,const SwapSettings& s) {
    const auto scalars=ScalarValues(s);
    std::set<std::string> written;
    std::vector<std::string> lines;
    {
        std::istringstream in{std::string(original)};
        std::string line;
        while(std::getline(in,line)) {
            if(!line.empty() && line.back()=='\r') line.pop_back();
            lines.push_back(line);
        }
    }
    std::vector<std::string> out;
    bool markerSeen=false;
    for(const auto& line:lines) {
        const auto kv=SplitLine(line);
        if(!kv.key.empty() && IsMappingKey(kv.key)) continue; // 单曲与槽位设置统一重写
        if(line.rfind(kPvSectionMarker,0)==0) { markerSeen=true; out.push_back(line); continue; }
        const auto it=std::find_if(scalars.begin(),scalars.end(),[&](const auto& p){ return p.first==kv.key; });
        if(!kv.key.empty() && it!=scalars.end() && !written.contains(kv.key)) {
            // 保留行尾注释。
            std::string comment;
            const auto eq=line.find('=');
            const auto c=line.find_first_of(";#",eq);
            if(c!=std::string::npos) comment="   "+line.substr(c);
            out.push_back(it->first+" = "+it->second+comment);
            written.insert(kv.key);
            continue;
        }
        out.push_back(line);
    }
    // 去掉末尾空行，便于追加。
    while(!out.empty() && Trim(out.back()).empty()) out.pop_back();
    for(const auto& [key,value]:scalars) {
        if(written.contains(key)) continue;
        out.push_back("");
        out.push_back(key+" = "+value);
    }
    const auto pvLines=BuildMappingLines(s);
    if(!markerSeen) {
        out.push_back("");
        out.push_back(std::string(kPvSectionMarker)+"（面板保存时重写本标记之后的 pv.* 行）／Per-song settings (rewritten by the panel) ====");
        out.insert(out.end(),pvLines.begin(),pvLines.end());
    } else {
        const auto marker=std::find_if(out.begin(),out.end(),[](const std::string& l){ return l.rfind(kPvSectionMarker,0)==0; });
        out.insert(marker+1,pvLines.begin(),pvLines.end());
    }
    std::string text;
    for(const auto& l:out) { text+=l; text+="\r\n"; }
    return text;
}

bool SaveSettings(const fs::path& path,const SwapSettings& settings) {
    std::string original;
    {
        std::ifstream in(path,std::ios::binary);
        if(in) { std::ostringstream buf; buf<<in.rdbuf(); original=buf.str(); }
    }
    return WriteTextAtomic(path,UpdateSettingsText(original,settings));
}

LegacyCloudMigration MigrateLegacyCloudFile(const fs::path& localPath,const fs::path& legacyPath,const fs::path& cloudPath) {
    std::error_code ec;
    if(legacyPath.empty() || cloudPath.empty() || !fs::exists(legacyPath,ec)) return LegacyCloudMigration::None;
    LegacyCloudMigration result=LegacyCloudMigration::Superseded;
    if(!fs::exists(cloudPath,ec)) {
        if(!SaveCloudMappings(cloudPath,LoadCombinedSettings(localPath,legacyPath))) return LegacyCloudMigration::Failed;
        result=LegacyCloudMigration::Migrated;
    }
    fs::path backup=legacyPath;
    backup+=L".migrated";
    fs::remove(backup,ec);
    fs::rename(legacyPath,backup,ec); // 改名失败也无妨：下次启动按 Superseded 再试
    return result;
}

bool SaveCloudMappings(const fs::path& cloudPath,const SwapSettings& settings) {
    if(cloudPath.empty()) return false;
    return WriteTextAtomic(cloudPath,FormatMappingsText(settings));
}

std::string FormatSettings(const SwapSettings& s) {
    std::ostringstream out;
    out<<"enabled="<<Bool(s.enabled)
       <<" target_stage="<<(s.targetStage.empty()?"(空)":s.targetStage)
       <<" 单曲设置="<<s.perPv.size()
       <<" 槽位绑定="<<s.perPvSlot.size()
       <<" 全局槽位="<<s.perSharedSlot.size()
       <<" 逐个映射="<<s.perSource.size()
       <<" 收藏="<<s.favorites.size()
       <<" 热切="<<Bool(s.hotSwitch)<<"/"<<s.hotSwitchPool
       <<" 缩略图="<<s.thumbnailCapture<<(s.thumbnailStudio?"+摄影棚/每批"+std::to_string(s.thumbnailStudioBatch):std::string())
       <<" scope="<<ScopeName(s.scope)
       <<" lighting="<<LightingName(s.lighting)
       <<" hide_scene_auth3d="<<Bool(s.hideSceneAuth3d)
       <<" hide_light_auth3d="<<Bool(s.hideLightAuth3d)
       <<" hide_original_effects="<<Bool(s.hideOriginalEffects)
       <<" hotkey="<<s.hotkey;
    return out.str();
}
}
