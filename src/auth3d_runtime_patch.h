#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

// 跨曲舞台切换 · Auth3D 运行期内存修补模块（PC 1.03 DivaMegaMix.exe）。
// 封装 Auth3dManager / Scene / Object / ModelTransform / Fcurve 的特征字节校验、SEH 安全读取与原地修补，
// 具体决策由纯逻辑模块 auth3d_adapter 提供；严禁分配或释放游戏堆内存。
namespace diva::stageswap {

using Auth3dLogFn=std::function<void(const std::string&)>;

// 启动时校验 Auth3D 结构体偏移对应的原生机器码特征字节；全部通过才允许运行期修补。
bool VerifyAuth3dPatchSites(uintptr_t base,const Auth3dLogFn& log);

// 对单个已创建的携带 Auth3D 句柄尝试执行一次性适配修补：
// - 若场景尚未加载完成（load_state != 2），返回 false（后续帧继续重试）；
// - 若已就绪并完成处理（含空对象集），返回 true（调用方标记该句柄已处理）。
bool TryPatchLoadedAuth3dScene(uintptr_t base,int32_t handle,std::string_view targetStageName,
                               std::string_view sceneName,const Auth3dLogFn& log);

}
