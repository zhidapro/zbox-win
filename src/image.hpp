#pragma once
#include "common.hpp"

namespace zbox {
constexpr uint64_t MaxImageBytes = 256ull * 1024 * 1024;
uint32_t ImageBytes(uint32_t width, uint32_t height);
struct Image {
    uint32_t width = 0, height = 0;
    std::vector<BYTE> pixels;
    Image() = default;
    Image(uint32_t w, uint32_t h) : width(w), height(h), pixels(ImageBytes(w,h)) {}
};
Image Crop(const Image& source, RECT area);
void DrawImage(HDC dc, const BYTE* pixels, uint32_t width, uint32_t height, RECT destination);
void DrawImage(HDC dc, const Image& image, RECT destination);
Handle ShareImage(const Image& image);
Image ReadImageHandle(HANDLE mapping, uint32_t width, uint32_t height);
Image LoadImageFile(const std::filesystem::path& path);
void SavePng(const Image& image, const std::filesystem::path& path);
bool CopyImage(HWND owner, const Image& image);
Image ClipboardImage(HWND owner);
std::filesystem::path PickImage(HWND owner);
std::filesystem::path PickSavePath(HWND owner,const std::filesystem::path& directory={});
}
