#include "stage_policy.h"
#include <algorithm>
#include <map>

namespace diva::stageswap {
namespace {
void SortUnique(std::vector<int32_t>& v) {
    std::sort(v.begin(),v.end());
    v.erase(std::unique(v.begin(),v.end()),v.end());
}
bool StartsWith(std::string_view text,std::string_view prefix) {
    return text.size()>=prefix.size() && text.substr(0,prefix.size())==prefix;
}
char UpperAscii(char c) {
    return (c>='a' && c<='z') ? static_cast<char>(c-'a'+'A') : c;
}
bool EqualsIgnoreCase(std::string_view a,std::string_view b) {
    if(a.size()!=b.size()) return false;
    for(size_t i=0;i<a.size();++i) if(UpperAscii(a[i])!=UpperAscii(b[i])) return false;
    return true;
}
bool ContainsIgnoreCase(std::string_view text,std::string_view sub) {
    if(sub.empty() || text.size()<sub.size()) return false;
    for(size_t i=0;i+sub.size()<=text.size();++i) {
        if(EqualsIgnoreCase(text.substr(i,sub.size()),sub)) return true;
    }
    return false;
}
}

bool IsAet2dBackStage(std::string_view stageName) {
    return stageName=="STGAETBACK";
}

bool IsOriginalPropAuth3dName(std::string_view auth3dName) {
    if(!StartsWith(auth3dName,"STG")) return false;
    // 驱动 STGPVnnnHRC 对象集的骨骼道具/互动角色（F2nd 与官方曲库通用），排除灯光 _LT_。
    if(ContainsIgnoreCase(auth3dName,"_HRC_") && !ContainsIgnoreCase(auth3dName,"_LT_")) return true;
    // F2nd Edition PV028（PV711 资产）：初音双手持葱直接打包在原舞台 STGPV711S01 中，由 EFF_105 驱动。
    if(EqualsIgnoreCase(auth3dName,"STGPV711S01_EFF_105")) return true;
    return false;
}

bool StageHasEmbeddedPropObjset(std::string_view stageName) {
    // STGPV711S01 对象集内含 STGPV711S01_EFF_NEGI_L/R_000（F2nd PV028 初音双葱）。
    return EqualsIgnoreCase(stageName,"STGPV711S01");
}

bool IsSceneAuth3dName(std::string_view auth3dName,bool keepOriginalItems) {
    if(!StartsWith(auth3dName,"STG")) return false;
    if(keepOriginalItems && IsOriginalPropAuth3dName(auth3dName)) return false;
    return true;
}

int32_t FindMainStage(const std::vector<int32_t>& fieldStages,const StageNameFn& name) {
    std::map<int32_t,int> counts;
    for(const int32_t s:fieldStages) {
        if(s<0 || IsAet2dBackStage(name(s))) continue;
        ++counts[s];
    }
    int32_t best=-1;
    int bestCount=0;
    for(const auto& [stage,count]:counts) {
        if(count>bestCount) { best=stage; bestCount=count; }
    }
    return best;
}

RemapPlan PlanRemap(const RemapRequest& request,const StageNameFn& name) {
    RemapPlan plan;
    plan.fieldStages=request.fieldStages;
    plan.fieldReplaced.assign(request.fieldStages.size(),0);
    plan.loadIndices=request.loadIndices;

    auto appendPool=[&] {
        // 热切候选只追加预加载，不超过 TaskStage 槽位上限。
        for(const int32_t p:request.extraPreload) {
            if(p<0 || IsAet2dBackStage(name(p))) continue;
            if(std::find(plan.loadIndices.begin(),plan.loadIndices.end(),p)!=plan.loadIndices.end()) continue;
            if(plan.loadIndices.size()>=request.maxLoaded) break;
            plan.loadIndices.push_back(p);
            plan.poolStages.push_back(p);
        }
        SortUnique(plan.loadIndices);
        plan.changed=plan.fieldStages!=request.fieldStages || plan.loadIndices!=request.loadIndices;
    };

    const bool wholeSong=request.target>=0;
    const int32_t main=(wholeSong && request.scope==SwapScope::Main) ? FindMainStage(request.fieldStages,name) : -1;
    for(size_t i=0;i<plan.fieldStages.size();++i) {
        const int32_t s=plan.fieldStages[i];
        if(s<0 || IsAet2dBackStage(name(s))) continue;
        int32_t dst=-1;
        if(const auto it=request.perSource.find(s);it!=request.perSource.end()) {
            // 逐个映射优先；目标 <0 或与源相同表示该源舞台保持原样。
            if(it->second<0 || it->second==s) continue;
            dst=it->second;
        } else if(wholeSong) {
            if(request.scope==SwapScope::Main && s!=main) continue;
            dst=request.target;
        } else {
            continue;
        }
        plan.fieldReplaced[i]=1;
        plan.targets.push_back(dst);
        if(s!=dst) {
            plan.replacedStages.push_back(s);
            plan.fieldStages[i]=dst;
        }
    }
    SortUnique(plan.replacedStages);
    SortUnique(plan.targets);

    const bool anyField=std::find(plan.fieldReplaced.begin(),plan.fieldReplaced.end(),1)!=plan.fieldReplaced.end();
    if(!anyField) { appendPool(); return plan; }

    if(!request.keepReplacedLoaded) {
        // 被替换的原舞台若已没有任何 field 继续使用，则不再预加载；
        // 但若开启保留原曲道具且该原舞台对象集内含角色道具（如 STGPV711S01 的双葱），仍保留其对象集预加载（不切换显示原舞台）。
        std::vector<int32_t> stillUsed;
        for(size_t i=0;i<plan.fieldStages.size();++i)
            if(plan.fieldStages[i]>=0) stillUsed.push_back(plan.fieldStages[i]);
        SortUnique(stillUsed);
        std::vector<int32_t> kept;
        for(const int32_t s:plan.loadIndices) {
            const bool replaced=std::binary_search(plan.replacedStages.begin(),plan.replacedStages.end(),s);
            const bool used=std::binary_search(stillUsed.begin(),stillUsed.end(),s);
            const bool needPropObjset=replaced && !used && request.keepOriginalItems && StageHasEmbeddedPropObjset(name(s));
            if(needPropObjset) plan.propObjsetStages.push_back(s);
            if(!replaced || used || needPropObjset) kept.push_back(s);
        }
        SortUnique(plan.propObjsetStages);
        plan.loadIndices=std::move(kept);
    }
    for(const int32_t t:plan.targets) plan.loadIndices.push_back(t);
    SortUnique(plan.loadIndices);
    appendPool();
    return plan;
}

std::vector<int32_t> DistinctSourceStages(const std::vector<int32_t>& fieldStages,const StageNameFn& name) {
    std::vector<int32_t> out;
    for(const int32_t s:fieldStages) {
        if(s<0 || IsAet2dBackStage(name(s))) continue;
        if(std::find(out.begin(),out.end(),s)==out.end()) out.push_back(s);
    }
    return out;
}

HotSwitchFields PlanHotSwitch(const std::vector<int32_t>& originalStages,const std::vector<int32_t>& plannedStages,
                              const std::vector<uint8_t>& plannedReplaced,int32_t hotStage,const StageNameFn& name) {
    HotSwitchFields out;
    if(hotStage<0) {
        out.fieldStages=plannedStages;
        out.fieldReplaced=plannedReplaced;
        out.fieldReplaced.resize(out.fieldStages.size(),0);
        return out;
    }
    out.fieldStages=plannedStages;
    out.fieldStages.resize(originalStages.size(),-1);
    out.fieldReplaced.assign(originalStages.size(),0);
    for(size_t i=0;i<originalStages.size();++i) {
        const int32_t s=originalStages[i];
        if(s<0 || IsAet2dBackStage(name(s))) { out.fieldStages[i]=s; continue; }
        out.fieldStages[i]=hotStage;
        out.fieldReplaced[i]=hotStage!=s ? 1 : 0;
    }
    return out;
}

std::vector<int32_t> SelectHotPool(const std::vector<int32_t>& candidates,size_t maxCount) {
    std::vector<int32_t> out;
    for(const int32_t c:candidates) {
        if(out.size()>=maxCount) break;
        if(c<0 || std::find(out.begin(),out.end(),c)!=out.end()) continue;
        out.push_back(c);
    }
    return out;
}

TargetStageAuthPlan SelectTargetStageAuth3d(std::string_view targetStageName,
                                            const std::vector<StageFieldAuthSample>& samples,
                                            bool includeLight) {
    TargetStageAuthPlan out;
    if(targetStageName.empty() || samples.empty()) return out;
    const size_t total=samples.size();
    std::string prefix(targetStageName);
    prefix.push_back('_');
    // 变体舞台（如 STGD2PV037S01_SNOW、STGNS005_CLONE1）常复用基础舞台名的 Auth3D（STGD2PV037S01_EFF_002）。
    std::string basePrefix;
    if(const size_t us=targetStageName.find('_');us!=std::string_view::npos && us>0) {
        basePrefix.assign(targetStageName.substr(0,us));
        basePrefix.push_back('_');
    }

    auto matchesTarget=[&](std::string_view n) {
        if(n.size()>prefix.size() && EqualsIgnoreCase(n.substr(0,prefix.size()),prefix)) return true;
        if(!basePrefix.empty() && n.size()>basePrefix.size() && EqualsIgnoreCase(n.substr(0,basePrefix.size()),basePrefix)) return true;
        return false;
    };

    std::map<std::string,size_t> sceneCounts;
    std::map<std::string,size_t> lightCounts;
    size_t fieldsWithScene=0;
    size_t fieldsWithLight=0;
    for(const auto& sample:samples) {
        std::vector<std::string> seenInField;
        for(const auto& n:sample.auth3dNames) {
            if(!matchesTarget(n)) continue;
            // 不携带目标歌曲的 HRC 互动角色/道具，也不把灯光混入场景列表。
            if(ContainsIgnoreCase(n,"_HRC_") || ContainsIgnoreCase(n,"_LT_")) continue;
            if(std::find(seenInField.begin(),seenInField.end(),n)!=seenInField.end()) continue;
            seenInField.push_back(n);
            ++sceneCounts[n];
        }
        if(!seenInField.empty()) ++fieldsWithScene;
        if(includeLight && matchesTarget(sample.lightName)) {
            ++lightCounts[sample.lightName];
            ++fieldsWithLight;
        }
    }

    // 常驻场景 Auth3D：在目标舞台出现的所有场次中覆盖率 >= 60%（避免带入一次性转场/黑屏），最多 8 项；
    // 若舞台本身 >= 60% 场次都依赖场景 EFF，但分散在多个阶段（如 PV037 STGD2PV037S01），兜底取最高频的 1 项。
    std::vector<std::pair<std::string,size_t>> ranked(sceneCounts.begin(),sceneCounts.end());
    std::sort(ranked.begin(),ranked.end(),[](const auto& a,const auto& b) {
        if(a.second!=b.second) return a.second>b.second;
        return a.first<b.first;
    });
    for(const auto& [name,count]:ranked) {
        if(count*5<total*3) continue;
        out.sceneNames.push_back(name);
        if(out.sceneNames.size()>=8) break;
    }
    if(out.sceneNames.empty() && !ranked.empty() && fieldsWithScene*5>=total*3) {
        out.sceneNames.push_back(ranked.front().first);
    }

    if(includeLight && !lightCounts.empty()) {
        std::string best;
        size_t bestCount=0;
        for(const auto& [name,count]:lightCounts) {
            if(count>bestCount || (count==bestCount && name<best)) { best=name; bestCount=count; }
        }
        if(bestCount*2>=total || fieldsWithLight*2>=total) out.lightName=best;
    }
    return out;
}

}
