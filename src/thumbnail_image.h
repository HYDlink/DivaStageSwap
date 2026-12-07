#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// 舞台缩略图的纯 CPU 像素处理（不依赖 D3D / WIC，便于单元测试）。
namespace diva::stageswap {

// 缩略图统一尺寸：16:9，480×270（WebP 质量 85，直接从原始像素编码）。
constexpr int kThumbWidth=480;
constexpr int kThumbHeight=270;
constexpr float kThumbWebpQuality=85.0f;

// 后缓冲像素格式（采集时由 DXGI 格式与界面色彩输出模式决定）。
enum class CapturePixelFormat { Rgba8, Bgra8, Rgb10A2, Rgb10A2Pq, Rgba16F };

// 源图中参与缩略图的区域（像素）。
struct CaptureRect { int x=0,y=0,w=0,h=0; };

// 采集区域：普通 PV 补抓取画面中上部（横向 10%–90%、纵向 3%–83%），避开底部歌词并保持 16:9。
CaptureRect ThumbnailCropRect(int width,int height);
// 全幅采集区域：摄影棚固定空舞台镜头使用，按 16:9 居中取最大范围，不裁掉边缘。
CaptureRect ThumbnailFullRect(int width,int height);

// 把一行行排布的后缓冲像素（rowPitch 字节/行）转换为 RGBA8（sRGB，alpha 置 255）。
// Rgb10A2Pq 按 HDR10（PQ + BT.2020）解码后转 BT.709、以 203 尼特为白点裁切；Rgba16F 按 scRGB 线性（1.0=80 尼特）。
std::vector<uint8_t> ConvertToRgba8(const uint8_t* data,int rowPitch,int width,int height,CapturePixelFormat format);

// 从 RGBA8 源图的 rect 区域盒式缩放到 outW×outH（不拉伸：rect 应与输出同比例）。
std::vector<uint8_t> ResizeBox(const std::vector<uint8_t>& rgba,int width,int height,CaptureRect rect,int outW,int outH);

// 缩略图文件名：舞台名转大写 + ".webp"；含路径分隔符等非法字符时返回空。
std::string ThumbnailFileName(std::string_view stageName);

}
