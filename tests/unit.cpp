#include "image.hpp"
#include "ipc.hpp"
#include "ui.hpp"
#include <iostream>
#include <functional>
#include <thread>
using namespace zbox;
int main() {
    int passed=0,failed=0;
    auto test=[&](const char* name,std::function<bool()> action) { try { if(!action()) throw std::runtime_error("assertion failed"); std::cout<<"PASS "<<name<<'\n'; ++passed; } catch(const std::exception& error) { std::cerr<<"FAIL "<<name<<": "<<error.what()<<'\n'; ++failed; } };
    auto rejects=[](auto action) { try { action(); return false; } catch(const std::exception&) { return true; } };
    test("minimal light and dark colors, icon variants, context and fallback",[]{
        auto c=ui::ContextFromValues({{"skin","minimal"},{"theme","light"}});if(c.skin!=ui::Skin::Minimal||ui::IconSkin(c)!="minimal"||ui::Colors(c).accent!=RGB(33,33,33)||ui::PrimaryInk(c)!=RGB(255,255,255))return false;
        PluginManifest m;m.icon="icon.png";m.appearanceIcons["minimal"]={"minimal/icon.png","minimal/hover.png"};m.appearanceIcons["minimal-dark"]={"minimal-dark/icon.png","minimal-dark/hover.png"};if(ui::ManifestIcon(m,c,true)!=L"minimal/hover.png")return false;
        c.appearance=ui::Appearance::Dark;if(ui::IconSkin(c)!="minimal-dark"||ui::Colors(c).accent!=RGB(236,236,236)||ui::PrimaryInk(c)!=RGB(33,33,33)||ui::ManifestIcon(m,c)!=L"minimal-dark/icon.png")return false;
        m.appearanceIcons.clear();return ui::ManifestIcon(m,c)==L"icon.png";
    });
    test("Mac skin icon selection and hover artwork",[]{
        PluginManifest manifest;manifest.icon="icon.png";manifest.hoverIcon="icon-hover.png";
        for(auto skin:{"clear-sky","rose-white","lavender"})manifest.appearanceIcons[skin]={std::string(skin)+"/icon.png",std::string(skin)+"/icon-hover.png"};
        std::pair<ui::Skin,const char*> skins[]={{ui::Skin::Classic,"classic"},{ui::Skin::ClearSky,"clear-sky"},{ui::Skin::Warm,"clear-sky"},{ui::Skin::Rose,"rose-white"},{ui::Skin::Lavender,"lavender"}};
        for(auto [skin,name]:skins)for(auto appearance:{ui::Appearance::Light,ui::Appearance::Dark})for(bool hover:{false,true}){
            ui::ReminderContext context;context.skin=skin;context.appearance=appearance;
            std::string expected=appearance==ui::Appearance::Dark?"classic":name;
            if(ui::IconSkin(context)!=expected)return false;
            auto path=(expected=="classic"?"":expected+"/")+(hover?std::string("icon-hover.png"):std::string("icon.png"));
            if(ui::ManifestIcon(manifest,context,hover)!=Wide(path))return false;
        }return true;
    });
    test("valid protocol header",[]{ return ValidMessage(Message{}); });
    test("reject protocol mismatch",[]{ Message m; m.version=2; return !ValidMessage(m); });
    test("reject wire size mismatch",[]{ Message m; ++m.bytes; return !ValidMessage(m); });
    test("reject unknown operation",[]{ Message m; m.op=Op::Count; return !ValidMessage(m); });
    test("reject unterminated error",[]{ Message m; m.error[255]='x'; return !ValidMessage(m); });
    test("reject zero image",[&]{ return rejects([]{ ImageBytes(0,1); }); });
    test("reject dimension overflow",[&]{ return rejects([]{ ImageBytes(UINT32_MAX,UINT32_MAX); }); });
    test("reject decode budget overflow",[&]{ return rejects([]{ ImageBytes(20000,20000); }); });
    test("exact image byte count",[]{ return ImageBytes(640,360)==921600; });
    test("crop preserves pixels",[]{ Image image(4,3); for(size_t i=0;i<image.pixels.size();++i) image.pixels[i]=static_cast<BYTE>(i); auto crop=Crop(image,{1,1,3,3}); return crop.width==2&&crop.height==2&&crop.pixels[0]==20&&crop.pixels[8]==36; });
    test("reject outside crop",[&]{ return rejects([]{ Crop(Image(4,3),{-1,0,3,3}); }); });
    test("shared image roundtrip",[]{ Image image(3,2); image.pixels[7]=145; auto mapping=ShareImage(image); auto copy=ReadImageHandle(mapping.get(),3,2); return copy.pixels==image.pixels; });
    test("short mapping rejected",[&]{ auto mapping=ShareImage(Image(2,2)); return rejects([&]{ ReadImageHandle(mapping.get(),100,100); }); });
    test("random endpoint uniqueness",[]{ return RandomPipeName()!=RandomPipeName(); });
    test("server rejects mismatched PID",[]{
        auto name=RandomPipeName(); auto server=CreateServerPipe(name); Handle done(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        std::thread client([&]{ auto connection=ConnectPipe(name); WaitForSingleObject(done.get(),5000); });
        bool rejected=false; try { AcceptPipe(server.get(),GetCurrentProcessId()+1); } catch(const std::exception&) { rejected=true; }
        SetEvent(done.get()); client.join(); return rejected;
    });
    test("WIC PNG preserves exact BGRA pixels",[]{
        ComApartment com; auto path=std::filesystem::temp_directory_path()/(L"zbox-unit-"+std::to_wstring(GetCurrentProcessId())+L".png");
        struct Cleanup { std::filesystem::path path; ~Cleanup() { std::error_code error; std::filesystem::remove(path,error); } } cleanup{path};
        Image image(4,3); for(size_t i=0;i<image.pixels.size();++i) image.pixels[i]=static_cast<BYTE>((i*7)%256);
        SavePng(image,path); auto result=LoadImageFile(path); return image.width==result.width&&image.height==result.height&&image.pixels==result.pixels;
    });
    test("all embedded UI images decode and alpha blend",[]{
        ComApartment com; std::vector<std::wstring> names;
        EnumResourceNamesW(GetModuleHandleW(nullptr),RT_RCDATA,[](HMODULE,LPCWSTR,LPWSTR name,LONG_PTR data)->BOOL {
            if(!IS_INTRESOURCE(name)) reinterpret_cast<std::vector<std::wstring>*>(data)->emplace_back(name); return TRUE;
        },reinterpret_cast<LONG_PTR>(&names));
        auto dc=CreateCompatibleDC(nullptr); auto bitmap=CreateBitmap(128,128,1,32,nullptr); auto old=SelectObject(dc,bitmap);
        struct Cleanup { HDC dc; HBITMAP bitmap; HGDIOBJ old; ~Cleanup() { ui::ClearImages(); SelectObject(dc,old); DeleteObject(bitmap); DeleteDC(dc); } } cleanup{dc,bitmap,old};
        for(auto name:names) { name=name.substr(3); for(auto& c:name) { if(c>=L'A'&&c<=L'Z') c+=L'a'-L'A'; if(c==L'_') c=L'-'; } ui::Image(dc,name,{0,0,72,72}); }
        Fill(dc,{0,0,128,128},RGB(247,249,252)); ui::Image(dc,L"brand",{0,0,128,128});
        GdiFlush(); return names.size()==175&&std::find(names.begin(),names.end(),L"UI_TOOL_PIN_DISPLAY")!=names.end()&&GetPixel(dc,0,0)==RGB(247,249,252)&&GetPixel(dc,64,16)!=RGB(247,249,252);
    });
    std::cout<<passed<<" passed, "<<failed<<" failed\n"; return failed?1:0;
}
