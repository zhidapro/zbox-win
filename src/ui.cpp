#include "ui.hpp"
#include "image.hpp"
#include <wincodec.h>
#include <wrl/client.h>
#include <map>

namespace zbox::ui {
using Microsoft::WRL::ComPtr;
bool IsDark(const ReminderContext& context){if(context.appearance!=Appearance::System)return context.appearance==Appearance::Dark;DWORD light=1,size=sizeof(light);RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&size);return !light;}
ThemePalette Colors(const ReminderContext& c){
    if(c.skin==Skin::Minimal){if(IsDark(c))return {RGB(236,236,236),RGB(236,236,236),RGB(180,180,180),RGB(66,66,66),RGB(47,47,47),RGB(33,33,33),RGB(56,56,56)};return {RGB(33,33,33),RGB(33,33,33),RGB(98,98,98),RGB(222,222,222),RGB(255,255,255),RGB(255,255,255),RGB(241,241,241)};}
    if(IsDark(c))return {RGB(59,123,248),RGB(228,234,243),RGB(169,181,198),RGB(48,61,80),RGB(30,39,51),RGB(24,33,46),RGB(40,59,96)};
    switch(c.skin){
    case Skin::ClearSky:return {RGB(59,123,248),RGB(36,48,71),RGB(102,112,133),RGB(231,235,241),RGB(255,255,255),RGB(247,248,250),RGB(237,243,255)};
    case Skin::Warm:return {RGB(146,118,88),RGB(57,56,49),RGB(115,109,99),RGB(226,222,212),RGB(250,249,246),RGB(246,244,239),RGB(237,233,223)};
    case Skin::Rose:return {RGB(168,16,61),RGB(23,25,35),RGB(129,122,125),RGB(232,223,225),RGB(255,255,255),RGB(248,245,245),RGB(249,236,239)};
    case Skin::Lavender:return {RGB(104,40,255),RGB(43,16,75),RGB(130,116,165),RGB(228,221,246),RGB(255,255,255),RGB(244,241,255),RGB(241,235,255)};
    default:return {RGB(59,123,248),RGB(32,41,56),RGB(89,102,121),RGB(231,235,241),RGB(255,255,255),RGB(247,249,252),RGB(237,243,255)};
    }
}
COLORREF PrimaryInk(const ReminderContext& c){return c.skin==Skin::Minimal&&IsDark(c)?RGB(33,33,33):White;}
ReminderContext ContextFromValues(const std::map<std::string,std::string>& values){auto get=[&](const char* key){auto it=values.find(key);return it==values.end()?std::string{}:it->second;};ReminderContext c;auto skin=get("skin"),theme=get("theme");c.skin=skin=="clear-sky"?Skin::ClearSky:skin=="warm-workbench"?Skin::Warm:skin=="rose-white"?Skin::Rose:skin=="lavender"?Skin::Lavender:skin=="minimal"?Skin::Minimal:Skin::Classic;c.appearance=theme=="dark"?Appearance::Dark:theme=="light"?Appearance::Light:Appearance::System;c.english=get("language")=="en";return c;}
COLORREF DialogBorder(const ReminderContext& context){
    return IsDark(context)?RGB(108,108,108):RGB(166,166,166);
}
void PaintDialogBackground(HWND window,HDC dc,const ReminderContext& context){
    RECT bounds{};GetClientRect(window,&bounds);
    Fill(dc,bounds,Colors(context).surface);
    auto old=SetDCBrushColor(dc,DialogBorder(context));
    FrameRect(dc,&bounds,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetDCBrushColor(dc,old);
}
COLORREF ButtonFill(const DRAWITEMSTRUCT& item,COLORREF fill,COLORREF ink){
    if(!(item.itemState&ODS_FOCUS)||(item.itemState&ODS_DISABLED))return fill;
    const auto mix=[](int a,int b){return (a*7+b)/8;};
    return RGB(mix(GetRValue(fill),GetRValue(ink)),mix(GetGValue(fill),GetGValue(ink)),mix(GetBValue(fill),GetBValue(ink)));
}
void ThemeWindow(HWND window,const ReminderContext& context){auto palette=Colors(context);BOOL dark=IsDark(context);if(GetWindow(window,GW_OWNER)&&(GetWindowLongW(window,GWL_STYLE)&WS_CAPTION)==WS_CAPTION){auto edge=DialogBorder(context);DwmSetWindowAttribute(window,DWMWA_BORDER_COLOR,&edge,sizeof(edge));}DwmSetWindowAttribute(window,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));DwmSetWindowAttribute(window,DWMWA_CAPTION_COLOR,&palette.surface,sizeof(palette.surface));DwmSetWindowAttribute(window,DWMWA_TEXT_COLOR,&palette.ink,sizeof(palette.ink));InvalidateRect(window,nullptr,TRUE);}
struct Bitmap {
    HBITMAP value{}; UINT width{},height{};
    ~Bitmap() { if(value) DeleteObject(value); }
};
static std::map<std::wstring,std::unique_ptr<Bitmap>> images;
static HICON lightAppIcon=nullptr;
static std::map<std::filesystem::path,HICON> appIcons;
static void Hr(HRESULT hr) { if(FAILED(hr)) throw std::runtime_error("Embedded UI image decode failed"); }
static std::map<std::wstring,std::unique_ptr<Bitmap>> preview;
static void DrawImageFile(HDC dc,const std::filesystem::path& path,RECT rect,COLORREF ink,COLORREF background,bool large){
    auto& cache=large?preview:images;
    auto key=path.wstring()+L":"+std::to_wstring(ink)+L":"+std::to_wstring(background);
    if(cache.size()>=(large?1u:128u)&&!cache.contains(key))cache.erase(cache.begin());
    auto& bitmap=cache[key];if(!bitmap){
        if(std::filesystem::file_size(path)>8*1024*1024)throw std::runtime_error("icon_file_too_large");ComPtr<IWICImagingFactory> factory;Hr(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));ComPtr<IWICBitmapDecoder> decoder;Hr(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder));ComPtr<IWICBitmapFrameDecode> frame;Hr(decoder->GetFrame(0,&frame));auto result=std::make_unique<Bitmap>();Hr(frame->GetSize(&result->width,&result->height));if(!result->width||!result->height||result->width>2048||result->height>2048)throw std::runtime_error("icon_dimensions");ComPtr<IWICFormatConverter> convert;Hr(factory->CreateFormatConverter(&convert));ComPtr<IWICBitmapScaler> scaled;Hr(factory->CreateBitmapScaler(&scaled));double factor=std::min(1.0,(large?1280.0:256.0)/std::max(result->width,result->height));result->width=std::max(1u,static_cast<UINT>(result->width*factor));result->height=std::max(1u,static_cast<UINT>(result->height*factor));Hr(scaled->Initialize(frame.Get(),result->width,result->height,WICBitmapInterpolationModeFant));Hr(convert->Initialize(scaled.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(result->width),-static_cast<LONG>(result->height),1,32,BI_RGB};void* pixels{};result->value=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);Check(result->value!=nullptr,"Icon bitmap");Hr(convert->CopyPixels(nullptr,result->width*4,result->width*result->height*4,static_cast<BYTE*>(pixels)));if(ink!=CLR_INVALID&&background!=CLR_INVALID){auto p=static_cast<BYTE*>(pixels);for(size_t i=0;i<static_cast<size_t>(result->width)*result->height*4;i+=4){auto alpha=p[i+3];if(!alpha)continue;double light=std::clamp((p[i]*255.0/alpha-33.0)/222.0,0.0,1.0);for(int c=0;c<3;++c){int shift=(2-c)*8;double dark=(ink>>shift)&255,bright=(background>>shift)&255;p[i+c]=static_cast<BYTE>((dark+(bright-dark)*light)*alpha/255.0);}}}bitmap=std::move(result);
    }auto source=CreateCompatibleDC(dc);auto old=SelectObject(source,bitmap->value);AlphaBlend(dc,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,source,0,0,bitmap->width,bitmap->height,{AC_SRC_OVER,0,255,AC_SRC_ALPHA});SelectObject(source,old);DeleteDC(source);
}
void ImageFile(HDC dc,const std::filesystem::path& path,RECT rect,COLORREF ink,COLORREF background){
    DrawImageFile(dc,path,rect,ink,background,false);
}
void PreviewFile(HDC dc,const std::filesystem::path& path,RECT rect){
    DrawImageFile(dc,path,rect,CLR_INVALID,CLR_INVALID,true);
}
void Image(HDC dc,const std::wstring& name,RECT rect,COLORREF tint) {
    auto key=name+L":"+std::to_wstring(tint);if(images.size()>=128&&!images.contains(key))images.erase(images.begin());auto& bitmap=images[key];
    if(!bitmap) {
        auto resourceName=L"UI_"+name; for(auto& c:resourceName) { if(c>=L'a'&&c<=L'z') c-=L'a'-L'A'; if(c==L'-') c=L'_'; }
        auto module=GetModuleHandleW(nullptr); auto resource=FindResourceW(module,resourceName.c_str(),RT_RCDATA);
        Check(resource!=nullptr,("Embedded icon resource: "+Utf8(resourceName)).c_str()); auto data=LoadResource(module,resource);
        ComPtr<IWICImagingFactory> factory; Hr(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
        ComPtr<IWICStream> stream; Hr(factory->CreateStream(&stream));
        Hr(stream->InitializeFromMemory(static_cast<BYTE*>(LockResource(data)),SizeofResource(module,resource)));
        ComPtr<IWICBitmapDecoder> decoder; Hr(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder));
        ComPtr<IWICBitmapFrameDecode> frame; Hr(decoder->GetFrame(0,&frame));
        auto result=std::make_unique<Bitmap>(); Hr(frame->GetSize(&result->width,&result->height));
        ComPtr<IWICFormatConverter> convert; Hr(factory->CreateFormatConverter(&convert));
        Hr(convert->Initialize(frame.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
        BITMAPINFO info{}; info.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(result->width),-static_cast<LONG>(result->height),1,32,BI_RGB};
        void* pixels{}; result->value=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0); Check(result->value!=nullptr,"UI bitmap");
        Hr(convert->CopyPixels(nullptr,result->width*4,result->width*result->height*4,static_cast<BYTE*>(pixels)));if(tint!=CLR_INVALID){auto p=static_cast<BYTE*>(pixels);for(size_t i=0;i<static_cast<size_t>(result->width)*result->height*4;i+=4){auto alpha=p[i+3];p[i]=GetBValue(tint)*alpha/255;p[i+1]=GetGValue(tint)*alpha/255;p[i+2]=GetRValue(tint)*alpha/255;}} bitmap=std::move(result);
    }
    auto source=CreateCompatibleDC(dc); auto old=SelectObject(source,bitmap->value);
    AlphaBlend(dc,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,source,0,0,bitmap->width,bitmap->height,{AC_SRC_OVER,0,255,AC_SRC_ALPHA});
    SelectObject(source,old); DeleteDC(source);
}
void Icon(HDC dc,const wchar_t* name,RECT rect,bool blue,bool white,COLORREF tint) { Image(dc,std::wstring(name)+(white?L"-white":blue?L"-blue":L"-muted"),rect,tint); }
void ClearImages() {preview.clear();images.clear();for(auto [path,icon]:appIcons){(void)path;DestroyIcon(icon);}appIcons.clear();lightAppIcon=nullptr;}
void Box(HDC dc,RECT rect,COLORREF fill,COLORREF border,int radius) { RoundBox(dc,rect,fill,border,radius*2); }
void Switch(HDC dc,RECT rect,bool on,bool enabled,COLORREF accent,COLORREF line,COLORREF thumb) {
    auto color=enabled?(on?accent:line):line;
    int height=rect.bottom-rect.top; RoundBox(dc,rect,color,color,height);
    int inset=std::max(2,height/8),diameter=height-inset*2;
    int left=on?rect.right-inset-diameter:rect.left+inset;
    auto brush=CreateSolidBrush(thumb); auto old=SelectObject(dc,brush); auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
    Ellipse(dc,left,rect.top+inset,left+diameter,rect.top+inset+diameter);
    SelectObject(dc,pen); SelectObject(dc,old); DeleteObject(brush);
}
HICON AppIcon() {return lightAppIcon?lightAppIcon:LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101));}
void UseLightAppIcon(const std::filesystem::path& path){
    if(auto found=appIcons.find(path);found!=appIcons.end()){lightAppIcon=found->second;return;}
    if(appIcons.size()>=9)throw std::runtime_error("icon_variant_budget");
    auto image=LoadImageFile(path);BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(image.width),-static_cast<LONG>(image.height),1,32,BI_RGB};void* pixels{};auto color=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&pixels,nullptr,0);Check(color!=nullptr,"Icon bitmap");memcpy(pixels,image.pixels.data(),image.pixels.size());auto mask=CreateBitmap(static_cast<int>(image.width),static_cast<int>(image.height),1,1,nullptr);ICONINFO icon{TRUE,0,0,mask,color};auto value=mask?CreateIconIndirect(&icon):nullptr;if(mask)DeleteObject(mask);DeleteObject(color);Check(value!=nullptr,"Light app icon");auto scaled=static_cast<HICON>(CopyImage(value,IMAGE_ICON,64,64,0));DestroyIcon(value);Check(scaled!=nullptr,"Scaled app icon");appIcons.emplace(path,scaled);lightAppIcon=scaled;
}
std::string IconSkin(const ReminderContext& c){if(c.skin==Skin::Minimal)return IsDark(c)?"minimal-dark":"minimal";if(IsDark(c))return "classic";return c.skin==Skin::ClearSky||c.skin==Skin::Warm?"clear-sky":c.skin==Skin::Rose?"rose-white":c.skin==Skin::Lavender?"lavender":"classic";}
std::filesystem::path ManifestIcon(const PluginManifest& manifest,const ReminderContext& c,bool hovered){auto found=manifest.appearanceIcons.find(IconSkin(c));if(found!=manifest.appearanceIcons.end())return Wide(hovered?found->second.second:found->second.first);return Wide((hovered&&manifest.hoverIcon?manifest.hoverIcon:manifest.icon).value_or(""));}
void ApplyLightAppIcon(HWND window,const ReminderContext&){SendMessageW(window,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(AppIcon()));SendMessageW(window,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(AppIcon()));}
UINT PopupMenu(HWND owner,const std::vector<MenuItem>& items,const ReminderContext& context){auto menu=CreatePopupMenu();Check(menu!=nullptr,"Popup menu");auto color=Colors(context);auto brush=CreateSolidBrush(color.surface);MENUINFO info{sizeof(info),MIM_BACKGROUND};info.hbrBack=brush;SetMenuInfo(menu,&info);for(const auto& item:items)AppendMenuW(menu,MF_OWNERDRAW|(item.checked?MF_CHECKED:0)|(!item.enabled||!item.id?MF_GRAYED:0),item.id,reinterpret_cast<LPCWSTR>(&item));POINT point{};GetCursorPos(&point);SetForegroundWindow(owner);auto action=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,owner,nullptr);DestroyMenu(menu);DeleteObject(brush);return action;}
bool MeasureMenu(HWND window,MEASUREITEMSTRUCT& item){
    if(item.CtlType!=ODT_MENU)return false;auto value=reinterpret_cast<const MenuItem*>(item.itemData);if(!value->id){item.itemWidth=Scale(window,140);item.itemHeight=Scale(window,17);return true;}
    auto dc=GetDC(window);auto font=Font(type::body,GetDpiForWindow(window));auto old=SelectObject(dc,font);auto tab=value->text.find(L'\t');auto title=value->text.substr(0,tab),shortcut=tab==std::wstring::npos?L"":value->text.substr(tab+1);SIZE size{},key{};GetTextExtentPoint32W(dc,title.c_str(),static_cast<int>(title.size()),&size);GetTextExtentPoint32W(dc,shortcut.c_str(),static_cast<int>(shortcut.size()),&key);SelectObject(dc,old);DeleteObject(font);ReleaseDC(window,dc);item.itemWidth=std::max<LONG>(Scale(window,140),size.cx+key.cx+Scale(window,(value->plain?24:52)+(shortcut.empty()?0:32)));item.itemHeight=Scale(window,value->plain?28:34);return true;
}
bool DrawMenu(HWND window,const DRAWITEMSTRUCT& item,const ReminderContext& context){
    if(item.CtlType!=ODT_MENU)return false;auto value=reinterpret_cast<const MenuItem*>(item.itemData);auto color=Colors(context);bool enabled=value->enabled&&value->id;Fill(item.hDC,item.rcItem,enabled&&(item.itemState&ODS_SELECTED)?color.soft:color.surface);auto rect=item.rcItem;
    if(!value->id){rect.left+=Scale(window,10);rect.right-=Scale(window,10);rect.top=(rect.top+rect.bottom)/2;rect.bottom=rect.top+1;Fill(item.hDC,rect,color.line);return true;}
    rect.left+=Scale(window,value->plain?12:30);rect.right-=Scale(window,12);auto tab=value->text.find(L'\t');auto title=value->text.substr(0,tab);Text(item.hDC,title,rect,type::body,enabled?color.ink:color.secondary);if(tab!=std::wstring::npos)Text(item.hDC,value->text.substr(tab+1),rect,type::detail,color.secondary,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
    if(value->checked&&!value->plain){rect=item.rcItem;rect.right=rect.left+Scale(window,28);Text(item.hDC,L"✓",rect,type::control,color.accent,DT_CENTER|DT_VCENTER|DT_SINGLELINE);}return true;
}
void DrawButton(HWND window,const DRAWITEMSTRUCT& item,const ReminderContext& context){auto color=Colors(context);auto fill=ButtonFill(item,item.itemState&ODS_SELECTED?color.soft:color.canvas,color.ink);Box(item.hDC,item.rcItem,fill,fill,Scale(window,6));wchar_t text[256]{};GetWindowTextW(item.hwndItem,text,256);Text(item.hDC,text,item.rcItem,type::control,color.ink,DT_CENTER|DT_VCENTER|DT_SINGLELINE);}
}
