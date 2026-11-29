#include "image.hpp"
#include <wincodec.h>
#include <wrl/client.h>
#include <shlobj.h>
#include <commdlg.h>
#include <cstring>

namespace zbox {
using Microsoft::WRL::ComPtr;
static void Hr(HRESULT hr) { if (FAILED(hr)) throw std::runtime_error("Image codec failed (" + std::to_string(static_cast<uint32_t>(hr)) + ")"); }
uint32_t ImageBytes(uint32_t w, uint32_t h) {
    uint64_t bytes = static_cast<uint64_t>(w) * h * 4;
    if (!w || !h || w > 32768 || h > 32768 || bytes > MaxImageBytes) throw std::runtime_error("图片为空或超过原型 256 MiB 解码上限");
    return static_cast<uint32_t>(bytes);
}
Image Crop(const Image& source, RECT r) {
    if (r.left < 0 || r.top < 0 || r.right > static_cast<LONG>(source.width) || r.bottom > static_cast<LONG>(source.height) || r.right <= r.left || r.bottom <= r.top) throw std::runtime_error("Invalid image crop");
    Image result(r.right-r.left, r.bottom-r.top);
    for (uint32_t y = 0; y < result.height; ++y) memcpy(result.pixels.data() + static_cast<size_t>(y)*result.width*4,
        source.pixels.data() + (static_cast<size_t>(r.top+y)*source.width+r.left)*4, result.width*4);
    return result;
}
void DrawImage(HDC dc, const BYTE* pixels, uint32_t width, uint32_t height, RECT destination) {
    BITMAPINFO info{}; info.bmiHeader = {sizeof(BITMAPINFOHEADER), static_cast<LONG>(width), -static_cast<LONG>(height), 1, 32, BI_RGB};
    SetStretchBltMode(dc, HALFTONE); SetBrushOrgEx(dc, 0, 0, nullptr);
    StretchDIBits(dc, destination.left, destination.top, destination.right-destination.left, destination.bottom-destination.top,
        0, 0, width, height, pixels, &info, DIB_RGB_COLORS, SRCCOPY);
}
void DrawImage(HDC dc, const Image& image, RECT destination) { DrawImage(dc, image.pixels.data(), image.width, image.height, destination); }
Handle ShareImage(const Image& image) {
    DWORD bytes = ImageBytes(image.width, image.height);
    Handle handle(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, bytes, nullptr));
    Check(static_cast<bool>(handle), "Create image mapping");
    auto view = MapViewOfFile(handle.get(), FILE_MAP_WRITE, 0, 0, bytes); Check(view != nullptr, "Map image");
    memcpy(view, image.pixels.data(), bytes); UnmapViewOfFile(view); return handle;
}
Image ReadImageHandle(HANDLE handle, uint32_t w, uint32_t h) {
    Image image(w,h); auto view = MapViewOfFile(handle, FILE_MAP_READ, 0, 0, image.pixels.size());
    Check(view != nullptr, "Read image mapping"); memcpy(image.pixels.data(), view, image.pixels.size()); UnmapViewOfFile(view); return image;
}
static ComPtr<IWICImagingFactory> Factory() {
    ComPtr<IWICImagingFactory> factory;
    Hr(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))); return factory;
}
Image LoadImageFile(const std::filesystem::path& path) {
    auto factory = Factory(); ComPtr<IWICBitmapDecoder> decoder;
    Hr(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder));
    ComPtr<IWICBitmapFrameDecode> frame; Hr(decoder->GetFrame(0, &frame));
    UINT w{},h{}; Hr(frame->GetSize(&w,&h)); Image image(w,h);
    ComPtr<IWICFormatConverter> converter; Hr(factory->CreateFormatConverter(&converter));
    Hr(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    Hr(converter->CopyPixels(nullptr, w*4, static_cast<UINT>(image.pixels.size()), image.pixels.data())); return image;
}
void SavePng(const Image& image, const std::filesystem::path& path) {
    auto factory = Factory(); ComPtr<IWICStream> stream;
    Hr(factory->CreateStream(&stream)); Hr(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder; Hr(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    Hr(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame; Hr(encoder->CreateNewFrame(&frame, nullptr)); Hr(frame->Initialize(nullptr));
    Hr(frame->SetSize(image.width,image.height)); auto format = GUID_WICPixelFormat32bppBGRA; Hr(frame->SetPixelFormat(&format));
    Hr(frame->WritePixels(image.height, image.width*4, static_cast<UINT>(image.pixels.size()), const_cast<BYTE*>(image.pixels.data())));
    Hr(frame->Commit()); Hr(encoder->Commit());
}
bool CopyImage(HWND owner, const Image& image) {
    if (!OpenClipboard(owner)) return false;
    DWORD bytes = ImageBytes(image.width,image.height);
    auto memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPV5HEADER)+bytes);
    if (!memory) { CloseClipboard(); return false; }
    auto header = static_cast<BITMAPV5HEADER*>(GlobalLock(memory));
    if (!header) { GlobalFree(memory); CloseClipboard(); return false; }
    *header = {}; header->bV5Size = sizeof(*header); header->bV5Width = image.width; header->bV5Height = -static_cast<LONG>(image.height);
    header->bV5Planes = 1; header->bV5BitCount = 32; header->bV5Compression = BI_BITFIELDS;
    header->bV5RedMask = 0x00ff0000; header->bV5GreenMask = 0x0000ff00; header->bV5BlueMask = 0x000000ff; header->bV5AlphaMask = 0xff000000;
    header->bV5CSType = LCS_sRGB; header->bV5SizeImage = bytes;
    memcpy(header+1, image.pixels.data(), bytes); GlobalUnlock(memory);
    bool ok = EmptyClipboard() && SetClipboardData(CF_DIBV5, memory);
    if (!ok) GlobalFree(memory); CloseClipboard(); return ok;
}
Image ClipboardImage(HWND owner) {
    Check(OpenClipboard(owner), "OpenClipboard");
    struct Guard { ~Guard() { CloseClipboard(); } } guard;
    auto bitmap = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
    if (!bitmap) throw std::runtime_error("剪贴板中没有可读取的图片");
    BITMAP object{}; Check(GetObjectW(bitmap,sizeof(object),&object), "Clipboard bitmap");
    Image image(object.bmWidth, object.bmHeight);
    BITMAPINFO info{}; info.bmiHeader = {sizeof(BITMAPINFOHEADER), object.bmWidth, -object.bmHeight, 1, 32, BI_RGB};
    auto dc = GetDC(nullptr); auto rows = GetDIBits(dc,bitmap,0,image.height,image.pixels.data(),&info,DIB_RGB_COLORS); ReleaseDC(nullptr,dc);
    Check(rows == static_cast<int>(image.height), "Clipboard pixels");
    for (size_t i = 3; i < image.pixels.size(); i += 4) image.pixels[i] = 255;
    return image;
}
std::filesystem::path PickImage(HWND owner) {
    wchar_t path[32768]{}; OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = owner; dialog.lpstrFile = path; dialog.nMaxFile = ARRAYSIZE(path);
    dialog.lpstrFilter = L"图片 (PNG/JPEG/BMP/GIF/TIFF)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff\0\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? std::filesystem::path(path) : std::filesystem::path();
}
std::filesystem::path PickSavePath(HWND owner,const std::filesystem::path& directory) {
    std::error_code folderError;
    auto initial=directory;
    if(!std::filesystem::is_directory(initial,folderError)){
        PWSTR downloads{}; Hr(SHGetKnownFolderPath(FOLDERID_Downloads,KF_FLAG_CREATE,nullptr,&downloads));
        initial=downloads;
        CoTaskMemFree(downloads);
    }
    SYSTEMTIME time{}; GetLocalTime(&time); wchar_t name[100]{};
    swprintf_s(name,L"zbox-%04u%02u%02u%02u%02u%02u%03u.png",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);
    const auto suggested=initial/name;
    wchar_t path[32768]{};
    Check(suggested.native().size()<ARRAYSIZE(path),"Screenshot save path");
    wcscpy_s(path,suggested.c_str());
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=owner; dialog.lpstrFile=path; dialog.nMaxFile=ARRAYSIZE(path); dialog.lpstrInitialDir=initial.c_str();
    dialog.lpstrFilter = L"PNG 图片\0*.png\0\0"; dialog.lpstrDefExt = L"png"; dialog.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    return GetSaveFileNameW(&dialog) ? std::filesystem::path(path) : std::filesystem::path();
}
}
