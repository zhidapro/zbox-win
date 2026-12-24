#pragma once
#include "habit_core.hpp"
#include "native_endpoint.hpp"
#include "host_preferences.hpp"
#include "recovery_ui.hpp"
#include <commctrl.h>
#include <windowsx.h>
#include <fstream>
#include <sstream>
#include <mmsystem.h>
#include <wtsapi32.h>
namespace zbox::habitapp {
using namespace zbox::habit;
extern HWND mainWindow,controller,reminder;extern std::unique_ptr<NativeEndpoint> endpoint;extern std::unique_ptr<Store> store;extern ui::ReminderContext context;extern PluginManifest manifest;extern std::filesystem::path root;extern Preferences preferences;extern std::map<std::string,std::string> settings;
std::wstring Tr(const wchar_t*,const wchar_t*);void Refresh();void ScheduleNext();void Configure();void PlaySoundChoice();
bool Confirm(HWND,const wchar_t*,const wchar_t*,const wchar_t*,const wchar_t*,const wchar_t*,const wchar_t*);void ErrorMessage(HWND,const std::exception&);
SIZE MeasureText(HWND,const std::wstring&,TextStyle style,int wrapWidth=0);
COLORREF Mix(COLORREF base,COLORREF tint,int percent);
struct Draw {RECT rect;std::wstring text;TextStyle style=type::body;COLORREF color=CLR_INVALID;UINT flags=DT_LEFT|DT_VCENTER|DT_SINGLELINE;std::string glyph;bool card=false;COLORREF fill=CLR_INVALID;int radius=0;};
struct Control {HWND window{};RECT rect{};bool footer=false;std::wstring zh,en;bool reading=false;};
enum class ButtonLook { Regular, Soft, Link, Tab, Date, Template, Filter };
struct ButtonAppearance {
    ButtonLook look=ButtonLook::Regular;
    bool selected=false,iconOnly=false;
    const wchar_t* icon=nullptr;
    std::string glyph;
    COLORREF ink=CLR_INVALID,fill=CLR_INVALID,background=CLR_INVALID;
    unsigned dateDots=0;
    TextStyle style=type::control;
};
struct Surface {
    HWND window{},lastFocus{};int width=720,height=700,contentHeight=700,scroll=0,bodyTop=0,topInset=0,footer=0,splitX=0,leftScroll=0,leftHeight=0;bool dirty=false,accepted=false,closing=false,loading=false,english=false,plain=false;
    HWND bodyViewport{},contentScroll{};int cornerRadius=0;ui::Skin skin=ui::Skin::Classic;bool dark=false;
    HFONT font{},readingFont{};HBRUSH brush{};std::vector<Draw> draw;std::map<int,Control> controls;std::set<int> primary,invalid;std::wstring footerError,titleZh,titleEn;std::map<int,ButtonAppearance> buttons;std::function<void(int,int)> command;std::function<bool()> canClose;std::function<void()> layout,retranslate;
    Surface();~Surface();RECT R(RECT)const;void Label(std::wstring,int,int,int,int,TextStyle=type::body,COLORREF=CLR_INVALID,UINT=DT_LEFT|DT_VCENTER|DT_SINGLELINE);void Card(int,int,int,int);void Glyph(const std::string&,int,int,int);
    void Block(int,int,int,int,COLORREF,int radius=0);
    void CreateScrollingBody();
    HWND ControlParent(int y,bool foot=false)const{return bodyViewport&&!foot&&y>=bodyTop?bodyViewport:window;}
    void PaintItems(HDC,bool fixed);
    void PaintBody(HDC);
    HWND Btn(int,const wchar_t*,const wchar_t*,int,int,int,int=32,bool=false,bool=false);HWND Edit(int,const std::string&,int,int,int,int=32,bool=false,int=4000,int=0);HWND Choice(int,const std::vector<std::wstring>&,int,int,int,int,int);void Set(int,const std::string&);std::string Get(int)const;int Selected(int)const;void Clear();void Arrange(bool scrolling=false);void ScrollTo(int value,bool left);void Theme();void Paint(HDC);bool Close();
};
LRESULT CALLBACK SurfaceProc(HWND,UINT,WPARAM,LPARAM);void RegisterSurface(HINSTANCE);bool RunModal(Surface&,const wchar_t*,const wchar_t*,int,int);bool CloseModals();void ThemeModals();
void EditHabit(Habit,bool);void EditRecord(Occurrence );void HabitDetails(Habit );void ManageGroups();void StatisticsDetails(std::vector<Occurrence>,std::wstring);std::filesystem::path PickFile(HWND,bool,bool);void Backup();void Restore();
}
