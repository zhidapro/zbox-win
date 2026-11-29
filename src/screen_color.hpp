#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace zbox::colorpicker {
inline constexpr char ID[]="official.colorpicker";
struct Color { std::uint8_t red, green, blue; };
struct Pixel { std::uint32_t x, y; };
struct Settings {
    std::string format = "hex";
    bool uppercase = true, prefix = true;
};
Settings ParseSettings(std::string_view format, std::string_view uppercase, std::string_view prefix);
std::string Hex(Color value);
std::string Rgb(Color value);
std::string Hsl(Color value);
std::string Format(Color value, const Settings& settings);
// Top-left-origin display-local coordinates and dimensions; clamps to this display.
Pixel LocalPixel(double x, double y, double logicalWidth, double logicalHeight, std::uint32_t pixelWidth, std::uint32_t pixelHeight);
// Returns the integer local display position nearest the center of a backing pixel.
Pixel PixelCenter(Pixel value, std::uint32_t pixelWidth, std::uint32_t pixelHeight, std::uint32_t displayWidth, std::uint32_t displayHeight);
// Tightly packed, top-down BGRA bytes already converted by the backend to 8-bit sRGB.
// Alpha is ignored. This function does not perform color management or screen capture.
Color Sample(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height, std::int64_t x, std::int64_t y);
}
