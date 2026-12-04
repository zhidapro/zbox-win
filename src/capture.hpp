#pragma once
#include "image.hpp"
#include <memory>
#include <optional>
namespace zbox {
Image CaptureMonitor(HMONITOR monitor);
Image CaptureMonitor(HMONITOR monitor, HANDLE cancel);
Image CaptureWindow(HWND window);
void ClipRoundedCorners(Image& image,double radius);
struct WindowCaptureFrame {RECT visible,content;int radius;HWND window{};};
WindowCaptureFrame DescribeWindowFrame(HWND window,RECT visible);
RECT MonitorRect(HMONITOR monitor);
// A rolling selection keeps its capture device, frame pool and readback texture.
class MonitorRegionCapture {
    struct State;
    std::unique_ptr<State> state_;
public:
    MonitorRegionCapture(HMONITOR,RECT);
    ~MonitorRegionCapture();
    std::optional<Image> Sample(HANDLE cancel);
};
}
