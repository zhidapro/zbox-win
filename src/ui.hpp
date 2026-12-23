#pragma once
#include "common.hpp"
#include "localization.hpp"
#include <map>
#include "plugin_manifest.hpp"

namespace zbox::ui {
enum class Skin { Classic, ClearSky, Warm, Rose, Lavender, Minimal };
enum class Appearance { System, Light, Dark };
struct ReminderContext {Skin skin=Skin::Classic;Appearance appearance=Appearance::System;bool english=false;};
struct ThemePalette {COLORREF accent,ink,secondary,line,surface,canvas,soft;};
bool IsDark(const ReminderContext&);
ThemePalette Colors(const ReminderContext&);
COLORREF PrimaryInk(const ReminderContext&);
ReminderContext ContextFromValues(const std::map<std::string,std::string>&);
COLORREF DialogBorder(const ReminderContext&);
void PaintDialogBackground(HWND,HDC,const ReminderContext&);
COLORREF ButtonFill(const DRAWITEMSTRUCT&,COLORREF fill,COLORREF ink);
void ThemeWindow(HWND,const ReminderContext&);
constexpr COLORREF White=RGB(255,255,255), Line=RGB(231,235,241), Soft=RGB(237,243,255), Link=RGB(34,91,195);
// Coordinates are physical pixels; resources are decoded lazily on first paint.
void Image(HDC dc,const std::wstring& name,RECT rect,COLORREF tint=CLR_INVALID);
// For verified market previews only. Keep at most one high resolution bitmap.
void PreviewFile(HDC dc,const std::filesystem::path&,RECT rect);
void ImageFile(HDC dc,const std::filesystem::path&,RECT rect,COLORREF ink=CLR_INVALID,COLORREF background=CLR_INVALID);
void Icon(HDC dc,const wchar_t* name,RECT rect,bool blue=false,bool white=false,COLORREF tint=CLR_INVALID);
void ClearImages();
void Box(HDC dc,RECT rect,COLORREF fill=White,COLORREF border=Line,int radius=10);
void ThemeScrollBar(HWND,COLORREF background,COLORREF thumb,void (*paintBackground)(HWND,HDC)=nullptr);
void RevealScrollBar(HWND);
void ThemeNativeScrollControl(HWND,const ReminderContext&);
void Switch(HDC dc,RECT rect,bool on,bool enabled=true,COLORREF accent=Blue,COLORREF line=Line,COLORREF thumb=White);
HICON AppIcon();
void UseLightAppIcon(const std::filesystem::path&);
std::string IconSkin(const ReminderContext&);
std::filesystem::path ManifestIcon(const PluginManifest&,const ReminderContext&,bool hovered=false);
void ApplyLightAppIcon(HWND,const ReminderContext&);
struct MenuItem {UINT id;std::wstring text;bool checked=false;bool enabled=true;bool plain=false;};
UINT PopupMenu(HWND,const std::vector<MenuItem>&,const ReminderContext&);
bool MeasureMenu(HWND,MEASUREITEMSTRUCT&);
bool DrawMenu(HWND,const DRAWITEMSTRUCT&,const ReminderContext&);
void DrawButton(HWND,const DRAWITEMSTRUCT&,const ReminderContext&);
}
