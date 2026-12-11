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

bool KeepOriginalText(std::string_view stage) {
    const auto low=Lower(Trim(stage));
    return low.empty() || low=="-" || low=="none" || low=="off";
}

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

bool ParsePositiveInt(std::string_view token,int minVal,int maxVal,int& out) {
    if(token.empty()) return false;
    std::string tmp(token);
    char* end=nullptr;
    const long v=std::strtol(tmp.c_str(),&end,10);
    if(!end || *end!='\0' || v<minVal || v>maxVal) return false;
    out=static_cast<int>(v);
    return true;
}

bool ParsePvId(std::string_view token,int32_t& id) {
    int v=0;
    if(!ParsePositiveInt(token,1,999999,v)) return false;
    id=static_cast<int32_t>(v);
    return true;
}

void ParseStageAndScope(const std::string& value,std::string& stage,std::optional<SwapScope>& scope) {
    std::string v=value;
    std::replace(v.begin(),v.end(),'|',',');
    const auto comma=v.find(',');
    stage=Upper(Trim(std::string_view(v).substr(0,comma)));
    if(KeepOriginalText(stage)) stage.clear();
    scope.reset();
    if(comma!=std::string::npos) {
        const auto sc=Lower(Trim(std::string_view(v).substr(comma+1)));
        if(sc=="main") scope=SwapScope::Main;
        else if(sc=="all") scope=SwapScope::All;
    }
}

std::string FormatStageAndScope(const std::string& stage,const std::optional<SwapScope>& scope) {
    std::string out=stage.empty()?"none":stage;
    if(scope) out+=std::string(",")+ScopeName(*scope);
    return out;
}

std::string SanitizeSlotName(std::string_view raw) {
    std::string out=Trim(raw);
    for(char& c:out) {
        if(c==';' || c=='#' || c=='\r' || c=='\n') c=' ';
    }
    return Trim(out);
}

bool ParseLegacyPvKey(const std::string& key,int32_t& id) {
    if(key.rfind("pv.",0)!=0 || key.size()<=3) return false;
    return ParsePvId(std::string_view(key).substr(3),id);
}

bool ParseLegacyPvStageKey(const std::string& key,int32_t& id,std::string& src) {
    if(key.rfind("pv.",0)!=0) return false;
    const size_t dot1=key.find('.',3);
    if(dot1==std::string::npos || dot1==3) return false;
    if(!ParsePvId(std::string_view(key).substr(3,dot1-3),id)) return false;
    constexpr std::string_view kStage=".stage.";
    if(key.compare(dot1,kStage.size(),kStage)!=0) return false;
    src=Upper(Trim(std::string_view(key).substr(dot1+kStage.size())));
    return !src.empty() && src.find_first_of(" \t,")==std::string::npos;
}

bool IsLegacyClothingSlotKey(const std::string& key) {
    if(key.rfind("shared.",0)==0) return true;
    if(key.rfind("pv.",0)==0) {
        const size_t dot1=key.find('.',3);
        if(dot1!=std::string::npos) {
            if(key.compare(dot1,6,".song.")==0 || key.compare(dot1,8,".shared.")==0) return true;
        }
    }
    return false;
}

struct GlobalSlotKey { int index=0; std::string field; };
bool ParseGlobalSlotKey(const std::string& key,GlobalSlotKey& out) {
    constexpr std::string_view kPrefix="global.slot.";
    if(key.rfind(kPrefix,0)!=0) return false;
    const size_t dot=key.find('.',kPrefix.size());
    if(dot==std::string::npos) return false;
    int num=0;
    if(!ParsePositiveInt(std::string_view(key).substr(kPrefix.size(),dot-kPrefix.size()),1,kMaxGlobalStageSlots,num)) return false;
    out.index=num-1;
    out.field=key.substr(dot+1);
    return out.field=="name" || out.field=="stage";
}

bool ParsePvActiveKey(const std::string& key,int32_t& id) {
    if(key.rfind("pv.",0)!=0) return false;
    constexpr std::string_view kSuffix=".active";
    if(key.size()<=3+kSuffix.size()) return false;
    if(key.compare(key.size()-kSuffix.size(),kSuffix.size(),kSuffix)!=0) return false;
    return ParsePvId(std::string_view(key).substr(3,key.size()-3-kSuffix.size()),id);
}

struct PvStageSlotKey { int32_t pvId=0; int index=0; std::string field; std::string source; };
bool ParsePvStageSlotKey(const std::string& key,PvStageSlotKey& out) {
    if(key.rfind("pv.",0)!=0) return false;
    const size_t dot1=key.find('.',3);
    if(dot1==std::string::npos || dot1==3) return false;
    if(!ParsePvId(std::string_view(key).substr(3,dot1-3),out.pvId)) return false;
    constexpr std::string_view kSlot=".slot.";
    if(key.compare(dot1,kSlot.size(),kSlot)!=0) return false;
    const size_t idxStart=dot1+kSlot.size();
    const size_t dot2=key.find('.',idxStart);
    if(dot2==std::string::npos) return false;
    int num=0;
    if(!ParsePositiveInt(std::string_view(key).substr(idxStart,dot2-idxStart),1,kMaxSongStageSlots,num)) return false;
    out.index=num-1;
    const std::string_view rest=std::string_view(key).substr(dot2+1);
    if(rest=="name" || rest=="stage") {
        out.field=std::string(rest);
        out.source.clear();
        return true;
    }
    constexpr std::string_view kSrc="source.";
    if(rest.rfind(kSrc,0)==0) {
        const std::string src=Upper(Trim(rest.substr(kSrc.size())));
        if(src.empty() || src.find_first_of(" \t,")!=std::string::npos) return false;
        out.field="source";
        out.source=src;
        return true;
    }
    return false;
}

StageSlotRef ParseActiveValue(std::string_view value) {
    const std::string low=Lower(Trim(value));
    if(low=="orig" || low=="original" || low=="none" || low.empty()) return {StageSlotKind::Orig,0};
    if(low.rfind("slot.",0)==0) {
        int num=0;
        if(ParsePositiveInt(std::string_view(low).substr(5),1,kMaxSongStageSlots,num))
            return {StageSlotKind::Song,num-1};
    }
    if(low.rfind("global.",0)==0) {
        int num=0;
        if(ParsePositiveInt(std::string_view(low).substr(7),1,kMaxGlobalStageSlots,num))
            return {StageSlotKind::Global,num-1};
    }
    return {StageSlotKind::Orig,0};
}

bool IsMappingKey(const std::string& key) {
    int32_t id=0;
    std::string src;
    GlobalSlotKey gk;
    PvStageSlotKey pk;
    return ParseGlobalSlotKey(key,gk) || ParsePvActiveKey(key,id) || ParsePvStageSlotKey(key,pk)
        || ParseLegacyPvKey(key,id) || ParseLegacyPvStageKey(key,id,src) || IsLegacyClothingSlotKey(key);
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

std::vector<std::string> BuildMappingLines(const SwapSettings& s) {
    std::vector<std::string> lines;
    if(s.activeGlobalSlot>=0 && s.activeGlobalSlot<kMaxGlobalStageSlots)
        lines.push_back("global.active = "+FormatStageSlotRef({StageSlotKind::Global,s.activeGlobalSlot}));
    for(size_t i=0;i<s.globalSlots.size() && i<static_cast<size_t>(kMaxGlobalStageSlots);++i) {
        const auto& g=s.globalSlots[i];
        const std::string prefix="global.slot."+std::to_string(i+1);
        const std::string nm=SanitizeSlotName(g.name);
        if(!nm.empty()) lines.push_back(prefix+".name = "+nm);
        lines.push_back(prefix+".stage = "+FormatStageAndScope(g.stage,g.scope));
    }
    for(const auto& [pvId,cfg]:s.songSlots) {
        if(pvId<=0) continue;
        // 保留显式停在 [原] 的曲目记录（例如用于屏蔽全局 target_stage 或往返一致）
        const std::string pvPrefix="pv."+std::to_string(pvId);
        lines.push_back(pvPrefix+".active = "+FormatStageSlotRef(cfg.active));
        for(size_t i=0;i<cfg.slots.size() && i<static_cast<size_t>(kMaxSongStageSlots);++i) {
            const auto& sl=cfg.slots[i];
            const std::string sp=pvPrefix+".slot."+std::to_string(i+1);
            const std::string nm=SanitizeSlotName(sl.name);
            if(!nm.empty()) lines.push_back(sp+".name = "+nm);
            if(!sl.stage.empty() || sl.perSource.empty())
                lines.push_back(sp+".stage = "+FormatStageAndScope(sl.stage,sl.scope));
            for(const auto& [src,dst]:sl.perSource) {
                if(src.empty()) continue;
                lines.push_back(sp+".source."+src+" = "+(dst.empty()?std::string("none"):dst));
            }
        }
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

std::string FormatFloat(float v) {
    char buf[32]{};
    std::snprintf(buf,sizeof(buf),"%g",static_cast<double>(v));
    return buf;
}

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

bool IsKeepOriginal(std::string_view stage) { return KeepOriginalText(stage); }

std::string FormatStageSlotRef(StageSlotRef slot) {
    if(slot.kind==StageSlotKind::Song && slot.index>=0 && slot.index<kMaxSongStageSlots)
        return "slot."+std::to_string(slot.index+1);
    if(slot.kind==StageSlotKind::Global && slot.index>=0 && slot.index<kMaxGlobalStageSlots)
        return "global."+std::to_string(slot.index+1);
    return "orig";
}

size_t CountConfiguredOverrides(const SwapSettings& s) {
    size_t count=0;
    for(const auto& [pvId,cfg]:s.songSlots) {
        if(pvId<=0) continue;
        if(!cfg.slots.empty() || cfg.active.kind==StageSlotKind::Global) ++count;
    }
    return count;
}

StageSlotRef ActiveStageSlotFor(const SwapSettings& settings,int32_t pvId) {
    if(settings.activeGlobalSlot>=0 && settings.activeGlobalSlot<kMaxGlobalStageSlots)
        return {StageSlotKind::Global,settings.activeGlobalSlot};
    if(const auto it=settings.songSlots.find(pvId);it!=settings.songSlots.end())
        return it->second.active;
    return {StageSlotKind::Orig,0};
}

std::vector<StageSlotRef> BuildSlotStepOrder(const SwapSettings& settings,int32_t pvId) {
    std::vector<StageSlotRef> order;
    order.reserve(1+static_cast<size_t>(kMaxSongStageSlots)+static_cast<size_t>(kMaxGlobalStageSlots));
    order.push_back(StageSlotRef{StageSlotKind::Orig,0});
    if(pvId>0) {
        if(const auto it=settings.songSlots.find(pvId);it!=settings.songSlots.end()) {
            const size_t n=std::min(it->second.slots.size(),static_cast<size_t>(kMaxSongStageSlots));
            for(size_t i=0;i<n;++i)
                order.push_back(StageSlotRef{StageSlotKind::Song,static_cast<int>(i)});
        }
    }
    for(int g=0;g<kMaxGlobalStageSlots;++g)
        order.push_back(StageSlotRef{StageSlotKind::Global,g});
    return order;
}

StageSlotRef StepStageSlot(const SwapSettings& settings,int32_t pvId,StageSlotRef current,int delta) {
    const auto order=BuildSlotStepOrder(settings,pvId);
    if(order.size()<=1 || delta==0) return current;
    auto it=std::find(order.begin(),order.end(),current);
    int pos=(it!=order.end())?static_cast<int>(it-order.begin()):0;
    const int n=static_cast<int>(order.size());
    pos=(pos+delta%n+n)%n;
    return order[static_cast<size_t>(pos)];
}

std::vector<std::pair<std::string,std::string>> SourceMappingsFor(const SwapSettings& s,int32_t pvId) {
    std::vector<std::pair<std::string,std::string>> out;
    if(!s.enabled) return out;
    if(s.activeGlobalSlot>=0 && s.activeGlobalSlot<kMaxGlobalStageSlots) return out;
    const auto it=s.songSlots.find(pvId);
    if(it==s.songSlots.end()) return out;
    const auto& cfg=it->second;
    if(cfg.active.kind!=StageSlotKind::Song) return out;
    if(cfg.active.index<0 || cfg.active.index>=static_cast<int>(cfg.slots.size())) return out;
    for(const auto& [src,dst]:cfg.slots[cfg.active.index].perSource)
        out.emplace_back(src,dst);
    return out;
}

bool HasSourceMappings(const SwapSettings& s,int32_t pvId) {
    return !SourceMappingsFor(s,pvId).empty();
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
    return !IsKeepOriginal(s.targetStage) || s.activeGlobalSlot>=0 || CountConfiguredOverrides(s)>0 || !s.globalSlots.empty() || !s.favorites.empty();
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

ResolvedTarget ResolveTarget(const SwapSettings& settings,int32_t pvId) {
    ResolvedTarget out;
    out.scope=settings.scope;
    if(!settings.enabled) return out;
    if(settings.activeGlobalSlot>=0 && settings.activeGlobalSlot<kMaxGlobalStageSlots) {
        out.matchedSlot={StageSlotKind::Global,settings.activeGlobalSlot};
        out.fromSlot=true;
        if(settings.activeGlobalSlot<static_cast<int>(settings.globalSlots.size())) {
            const auto& g=settings.globalSlots[settings.activeGlobalSlot];
            out.slotName=g.name;
            if(!IsKeepOriginal(g.stage)) {
                out.stage=g.stage;
                if(g.scope) out.scope=*g.scope;
            }
        }
        return out;
    }
    if(const auto it=settings.songSlots.find(pvId);it!=settings.songSlots.end()) {
        const auto& cfg=it->second;
        out.matchedSlot=cfg.active;
        if(cfg.active.kind==StageSlotKind::Orig) {
            out.fromSong=true;
            return out;
        }
        if(cfg.active.kind==StageSlotKind::Song) {
            out.fromSong=true;
            out.fromSlot=true;
            if(cfg.active.index>=0 && cfg.active.index<static_cast<int>(cfg.slots.size())) {
                const auto& sl=cfg.slots[cfg.active.index];
                out.slotName=sl.name;
                if(!IsKeepOriginal(sl.stage)) {
                    out.stage=sl.stage;
                    if(sl.scope) out.scope=*sl.scope;
                }
            }
            return out;
        }
        if(cfg.active.kind==StageSlotKind::Global) {
            out.fromSlot=true;
            if(cfg.active.index>=0 && cfg.active.index<static_cast<int>(settings.globalSlots.size())) {
                const auto& g=settings.globalSlots[cfg.active.index];
                out.slotName=g.name;
                if(!IsKeepOriginal(g.stage)) {
                    out.stage=g.stage;
                    if(g.scope) out.scope=*g.scope;
                }
            }
            return out;
        }
    }
    if(!IsKeepOriginal(settings.targetStage)) out.stage=settings.targetStage;
    return out;
}

std::string ResolveTargetStage(const SwapSettings& settings,int32_t pvId) {
    return ResolveTarget(settings,pvId).stage;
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
    std::set<int32_t> explicitActivePvs;
    std::istringstream in{std::string(text)};
    std::string line;
    while(std::getline(in,line)) {
        const auto [key,value]=SplitLine(line);
        if(key.empty()) continue;
        int32_t id=0;
        std::string src;
        GlobalSlotKey gk;
        PvStageSlotKey pk;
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
            if(end!=value.c_str()) s.hotSwitchPool=std::clamp(static_cast<int>(v),0,8);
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
            if(end!=value.c_str()) s.thumbnailStudioBatch=std::clamp(static_cast<int>(v),1,16);
        }
        else if(key=="global.active") {
            const auto ref=ParseActiveValue(value);
            s.activeGlobalSlot=(ref.kind==StageSlotKind::Global && ref.IsValid())?ref.index:-1;
        }
        else if(ParseGlobalSlotKey(key,gk)) {
            if(static_cast<int>(s.globalSlots.size())<=gk.index) s.globalSlots.resize(static_cast<size_t>(gk.index+1));
            if(gk.field=="name") s.globalSlots[gk.index].name=SanitizeSlotName(value);
            else if(gk.field=="stage") ParseStageAndScope(value,s.globalSlots[gk.index].stage,s.globalSlots[gk.index].scope);
        }
        else if(ParsePvActiveKey(key,id)) {
            s.songSlots[id].active=ParseActiveValue(value);
            explicitActivePvs.insert(id);
        }
        else if(ParsePvStageSlotKey(key,pk)) {
            auto& cfg=s.songSlots[pk.pvId];
            if(static_cast<int>(cfg.slots.size())<=pk.index) cfg.slots.resize(static_cast<size_t>(pk.index+1));
            auto& sl=cfg.slots[pk.index];
            if(pk.field=="name") sl.name=SanitizeSlotName(value);
            else if(pk.field=="stage") ParseStageAndScope(value,sl.stage,sl.scope);
            else if(pk.field=="source") {
                const auto dst=Upper(Trim(value));
                if(dst.empty()) sl.perSource.erase(pk.source);
                else sl.perSource[pk.source]=KeepOriginalText(dst)?std::string("none"):dst;
            }
            if(!explicitActivePvs.contains(pk.pvId) && cfg.active.kind==StageSlotKind::Orig)
                cfg.active={StageSlotKind::Song,0};
        }
        else if(ParseLegacyPvStageKey(key,id,src)) {
            auto& cfg=s.songSlots[id];
            if(cfg.slots.empty()) cfg.slots.resize(1);
            const auto dst=Upper(Trim(value));
            if(!dst.empty()) cfg.slots[0].perSource[src]=KeepOriginalText(dst)?std::string("none"):dst;
            if(!explicitActivePvs.contains(id)) cfg.active={StageSlotKind::Song,0};
        }
        else if(ParseLegacyPvKey(key,id)) {
            auto& cfg=s.songSlots[id];
            if(cfg.slots.empty()) cfg.slots.resize(1);
            std::string st;
            std::optional<SwapScope> sc;
            ParseStageAndScope(value,st,sc);
            if(st.empty()) {
                if(!explicitActivePvs.contains(id)) cfg.active={StageSlotKind::Orig,0};
            } else {
                cfg.slots[0].stage=st;
                cfg.slots[0].scope=sc;
                if(!explicitActivePvs.contains(id)) cfg.active={StageSlotKind::Song,0};
            }
        }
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
    if(SettingsTextHasKey(text,"favorites")) s.favorites=cloud.favorites;
    s.targetStage=cloud.targetStage;
    s.activeGlobalSlot=cloud.activeGlobalSlot;
    s.globalSlots=cloud.globalSlots;
    s.songSlots=cloud.songSlots;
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
    out<<kPvSectionMarker<<"（面板保存时自动重写）／Per-song & independent stage slots ====\r\n";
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
        if(!kv.key.empty() && IsMappingKey(kv.key)) continue;
        if(line.rfind(kPvSectionMarker,0)==0) { markerSeen=true; out.push_back(line); continue; }
        const auto it=std::find_if(scalars.begin(),scalars.end(),[&](const auto& p){ return p.first==kv.key; });
        if(!kv.key.empty() && it!=scalars.end() && !written.contains(kv.key)) {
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
    while(!out.empty() && Trim(out.back()).empty()) out.pop_back();
    for(const auto& [key,value]:scalars) {
        if(written.contains(key)) continue;
        out.push_back("");
        out.push_back(key+" = "+value);
    }
    const auto pvLines=BuildMappingLines(s);
    if(!markerSeen) {
        out.push_back("");
        out.push_back(std::string(kPvSectionMarker)+"（面板保存时重写本标记之后的槽位与映射行）／Per-song & independent stage slots ====");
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
    fs::rename(legacyPath,backup,ec);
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
       <<" 单曲槽位曲目="<<s.songSlots.size()
       <<" 全局舞台槽位="<<s.globalSlots.size()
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
