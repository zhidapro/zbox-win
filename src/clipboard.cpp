#include "clipboard_history.hpp"
#include "clipboard_pointer.hpp"
#include "native_endpoint.hpp"
#include "recovery_ui.hpp"
#include "light_app_titlebar.hpp"
#include "search_edit.hpp"
#include <commctrl.h>
#include <hidusage.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <imm.h>
#include <map>
#include <deque>
#include <future>

using namespace zbox;
namespace {
constexpr UINT Request=WM_APP+1,ParentClosed=WM_APP+2,Foreground=WM_APP+3;
constexpr int Header=ui::LightAppTitleBar::Height;
ui::LightAppTitleBar titleBar;
HWND controller{},panel{},search{},historyScroll{},preview{},previewText{},previousWindow{};HFONT searchFont{},previewFont{};HBRUSH editBrush{};
std::unique_ptr<NativeEndpoint> endpoint;std::unique_ptr<clipboard::History> history;
std::shared_ptr<const std::vector<clipboard::Record>> panelRecords;
std::deque<clipboard::Captured> captures;
std::future<void> captureJob;
DWORD clipboardSequence{};
void IgnoreClipboard(){clipboardSequence=GetClipboardSequenceNumber();}
void FlushCaptures();
PluginManifest manifest;ui::ReminderContext context;std::filesystem::path dataRoot;
std::vector<HWND> buttons;std::vector<size_t> results;std::string selected,category="all",activeSource;
struct CachedThumb {Image image;uint64_t lastUsed;};
std::map<std::string,CachedThumb> thumbnails;
clipboard::SearchIndex searchIndex;
std::future<Image> thumbJob;
std::string thumbName;
uint64_t thumbClock=0;
std::map<std::string,HICON> sourceIcons;
std::wstring query,status;int offset=0,limit=100,hoverIndex=-1,retries=0,footerHeight=38;bool modal=false,composing=false,collecting=false,pastePending=false;
const char* kinds[]={"all","text","image","files"};
std::wstring Tr(const wchar_t* zh,const wchar_t* en){return context.english?en:zh;}
RECT R(int x,int y,int right,int bottom,HWND w=nullptr){if(!w)w=panel;return {Scale(w,x),Scale(w,y),Scale(w,right),Scale(w,bottom)};}
int Width(HWND w){RECT r{};GetClientRect(w,&r);return MulDiv(r.right,96,GetDpiForWindow(w));}
int Height(HWND w){
    RECT r{};
    GetClientRect(w,&r);
    const auto dpi=GetDpiForWindow(w);
    if(w==panel&&(GetWindowLongPtrW(historyScroll,GWL_STYLE)&WS_VISIBLE))
        r.bottom-=GetSystemMetricsForDpi(SM_CYHSCROLL,dpi);
    return MulDiv(r.bottom,96,dpi);
}
COLORREF Tint(const std::string& kind){bool dark=ui::IsDark(context);if(kind=="text")return dark?RGB(37,52,73):RGB(237,244,255);if(kind=="image")return dark?RGB(37,60,50):RGB(238,248,241);if(kind=="files")return dark?RGB(66,54,39):RGB(255,244,230);return ui::Colors(context).soft;}
COLORREF Accent(){return context.skin==ui::Skin::Minimal?ui::Colors(context).accent:RGB(59,123,248);}
COLORREF Canvas(){if(context.skin==ui::Skin::Minimal)return ui::IsDark(context)?RGB(33,33,33):RGB(255,255,255);return ui::IsDark(context)?RGB(22,29,40):context.skin==ui::Skin::ClearSky?RGB(247,248,250):RGB(244,246,250);}
std::wstring Kind(const std::string& k){return k=="text"?Tr(L"文本",L"Text"):k=="image"?Tr(L"图片",L"Images"):k=="files"?Tr(L"文件",L"Files"):Tr(L"全部",L"All");}
void ClosePreview(){if(preview){DestroyWindow(preview);preview=nullptr;previewText=nullptr;}if(previewFont){DeleteObject(previewFont);previewFont=nullptr;}}
void Refresh(bool reset=false);
void Position();
void Dismiss(bool restore=false){ClosePreview();if(panel&&IsWindowVisible(panel)){ShowWindow(panel,SW_HIDE);endpoint->Usage("main",false);}pastePending=false;if(restore&&IsWindow(previousWindow))SetForegroundWindow(previousWindow);}
std::optional<clipboard::Record> Selected(){if(!panelRecords)return {};auto it=std::find_if((*panelRecords).begin(),(*panelRecords).end(),[](const auto& r){return r.id==selected;});return it==(*panelRecords).end()?std::optional<clipboard::Record>{}:*it;}
void Info(const std::wstring& zh,const std::wstring& en){modal=true;ui::ConfirmReminder(IsWindowVisible(panel)?panel:nullptr,{{L"暂时无法完成",zh,L"",L"",L"返回"},{L"Unable to complete",en,L"",L"",L"Back"}},context);modal=false;}
void Failed(const std::exception& e){auto code=std::string(e.what());std::wstring zh=L"剪贴板历史操作失败，请检查磁盘空间或稍后重试。",en=L"Clipboard history could not be updated. Check disk space or retry.";if(code.find("clipboard_busy")!=code.npos||code.find("clipboard_write")!=code.npos){zh=L"剪贴板暂不可用，未完成复制，请重试。";en=L"The clipboard is unavailable. Copy did not complete; retry.";}if(code.find("limit")!=code.npos){zh=L"内容超过可安全处理的大小，未保存本次历史。";en=L"This content exceeds the supported size. This item was not saved.";}status=context.english?en:zh;Info(zh,en);}
void FitImage(HDC dc,const Image& image,RECT box){if(!image.width)return;double scale=std::min(double(box.right-box.left)/image.width,double(box.bottom-box.top)/image.height);int w=static_cast<int>(image.width*scale),h=static_cast<int>(image.height*scale);RECT target{(box.left+box.right-w)/2,(box.top+box.bottom-h)/2,(box.left+box.right+w)/2,(box.top+box.bottom+h)/2};// The shared DIB renderer is opaque; composite only the bounded display thumbnail.
    auto display=image;auto background=GetPixel(dc,target.left,target.top);BYTE channels[]={GetBValue(background),GetGValue(background),GetRValue(background)};
    for(size_t i=0;i<display.pixels.size();i+=4){auto alpha=display.pixels[i+3];for(size_t c=0;c<3;++c)display.pixels[i+c]=static_cast<BYTE>((display.pixels[i+c]*alpha+channels[c]*(255-alpha)+127)/255);display.pixels[i+3]=255;}DrawImage(dc,display,target);}
const Image* Thumb(const std::string& name){
    if(auto found=thumbnails.find(name);found!=thumbnails.end()){
        found->second.lastUsed=++thumbClock;
        return &found->second.image;
    }
    if(!thumbJob.valid()){
        thumbName=name;
        thumbJob=std::async(std::launch::async,[storage=history.get(),name]{
            ComApartment apartment;
            return clipboard::Thumbnail(storage->ImagePath(name));
        });
        SetTimer(controller,5,30,nullptr);
    }
    return nullptr;
}
void FinishThumbnail(){
    if(!thumbJob.valid()||thumbJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    KillTimer(controller,5);
    Image image;
    try{image=thumbJob.get();}catch(...){}
    const bool retained=panelRecords&&std::any_of(panelRecords->begin(),panelRecords->end(),[](const auto& row){return row.image==thumbName;});
    if(retained){
        size_t bytes=image.pixels.size();
        for(const auto& [name,entry]:thumbnails){(void)name;bytes+=entry.image.pixels.size();}
        while(!thumbnails.empty()&&(bytes>24*1024*1024||thumbnails.size()>=128)){
            auto oldest=std::min_element(thumbnails.begin(),thumbnails.end(),[](const auto& a,const auto& b){return a.second.lastUsed<b.second.lastUsed;});
            bytes-=oldest->second.image.pixels.size();thumbnails.erase(oldest);
        }
        thumbnails.emplace(thumbName,CachedThumb{std::move(image),++thumbClock});
    }
    if(panel&&IsWindowVisible(panel))InvalidateRect(panel,nullptr,FALSE);
    if(preview)InvalidateRect(preview,nullptr,FALSE);
}
HICON FileIcon(const std::string& path,bool large=false){auto key=(large?"large:":"")+path;if(!sourceIcons.contains(key)){if(sourceIcons.size()>128){for(auto [id,icon]:sourceIcons){(void)id;if(icon)DestroyIcon(icon);}sourceIcons.clear();}SHFILEINFOW info{};SHGetFileInfoW(Wide(path).c_str(),FILE_ATTRIBUTE_NORMAL,&info,sizeof(info),SHGFI_ICON|(large?SHGFI_LARGEICON:SHGFI_SMALLICON)|(GetFileAttributesW(Wide(path).c_str())==INVALID_FILE_ATTRIBUTES?SHGFI_USEFILEATTRIBUTES:0));sourceIcons.emplace(key,info.hIcon);}return sourceIcons.at(key);}
void Scroll(bool reveal=false){
    const int width=Width(panel);
    const int maximum=std::max(0,static_cast<int>(std::min(results.size(),size_t(limit)))*264+
        (results.size()>size_t(limit)?120:0)-12-(width-32));
    offset=std::clamp(offset,0,maximum);
    const UINT page=std::max(1,width-31);
    SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS,0,maximum+int(page)-1,page,offset};
    const bool moved=GetScrollPos(historyScroll,SB_CTL)!=offset;
    SetScrollInfo(historyScroll,SB_CTL,&info,FALSE);
    const bool shown=(GetWindowLongPtrW(historyScroll,GWL_STYLE)&WS_VISIBLE)!=0;
    if(shown!=(maximum>0))ShowWindow(historyScroll,maximum>0?SW_SHOWNA:SW_HIDE);
    if(reveal&&moved&&maximum>0)ui::RevealScrollBar(historyScroll);
    RedrawWindow(panel,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
void Reveal(){for(size_t i=0;i<results.size();++i)if((*panelRecords)[results[i]].id==selected){if(i>=size_t(limit))limit=(static_cast<int>(i)/100+1)*100;int x=static_cast<int>(i)*264;if(x<offset)offset=x;else if(x+252>offset+Width(panel)-32)offset=x+252-(Width(panel)-32);break;}Scroll(true);}
void Refresh(bool reset){
    if(!history||!panel)return;
    results=searchIndex.Filter(*panelRecords,category,query);
    if(reset){offset=0;limit=100;selected.clear();ClosePreview();}
    if(!std::any_of(results.begin(),results.end(),[](size_t i){return (*panelRecords)[i].id==selected;}))
        selected=results.empty()?"":(*panelRecords)[results.front()].id;
    Scroll();
}
void Select(int index){if(results.empty())return;index=std::clamp(index,0,static_cast<int>(results.size())-1);selected=(*panelRecords)[results[index]].id;ClosePreview();Reveal();}
int Index(){for(size_t i=0;i<results.size();++i)if((*panelRecords)[results[i]].id==selected)return static_cast<int>(i);return 0;}
void SwitchCategory(int index){query.clear();SetWindowTextW(search,L"");category=kinds[(index+4)%4];SetFocus(panel);status.clear();Refresh(true);}
void Delete(bool all){const auto chosen=selected;if(!all&&!Selected())return;modal=true;bool remove=ui::ConfirmReminder(panel,{{all?L"清空所有历史？":L"删除这条历史？",all?L"历史记录和图片缓存将被清除，原文件不受影响。":L"只删除历史记录和缓存，不会删除原文件。",L"",all?L"清空":L"删除",L"保留"},{all?L"Clear all history?":L"Delete this item?",L"Only history and cached images are removed. Original files are kept.",L"",all?L"Clear":L"Delete",L"Keep"}},context);modal=false;if(remove){try{FlushCaptures();if(all)history->Clear();else history->Remove(chosen);panelRecords=history->Snapshot();thumbnails.clear();searchIndex.Clear();ClosePreview();Refresh();}catch(const std::exception& e){Failed(e);}}}
bool Repair(const clipboard::Record& r){std::vector<size_t> missing;std::wstring paths;for(size_t i=0;i<r.files.size();++i)if(GetFileAttributesW(Wide(r.files[i]).c_str())==INVALID_FILE_ATTRIBUTES){missing.push_back(i);paths+=L"\n"+clipboard::WrappedPath(r.files[i],panel,13,320);}if(missing.empty())return false;modal=true;bool repair=ui::ConfirmReminder(panel,{{L"文件引用已失效",L"请选择原文件的新位置后重试。"+paths,L"",L"重新关联",L"取消"},{L"File references unavailable",L"Choose the files' new locations and try again."+paths,L"",L"Relink",L"Cancel"}},context);if(repair){auto replacements=r.files;bool complete=true;for(auto i:missing){auto type=ui::PopupMenu(panel,{{1,Tr(L"重新关联文件",L"Relink file")},{2,Tr(L"重新关联文件夹",L"Relink folder")}},context);if(!type){complete=false;break;}Microsoft::WRL::ComPtr<IFileOpenDialog> picker;Check(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&picker))),"clipboard_picker");picker->SetTitle((Tr(L"重新关联：",L"Relink: ")+Wide(r.files[i])).c_str());picker->SetOptions(FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NODEREFERENCELINKS|(type==2?FOS_PICKFOLDERS:0));COMDLG_FILTERSPEC filters[]={{L"All files",L"*.*"}};picker->SetFileTypes(1,filters);if(picker->Show(panel)!=S_OK){complete=false;break;}Microsoft::WRL::ComPtr<IShellItem> item;PWSTR path{};Check(SUCCEEDED(picker->GetResult(&item))&&SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path)),"clipboard_selection");replacements[i]=Utf8(path);CoTaskMemFree(path);}if(complete){FlushCaptures();history->Relink(r.id,replacements);panelRecords=history->Snapshot();Refresh();status=Tr(L"已更新引用，请再次点击复制或填入。",L"References updated. Click Copy or Paste again.");}}modal=false;InvalidateRect(panel,nullptr,FALSE);return true;}
void Copy(bool paste){if(pastePending)return;auto r=Selected();if(!r)return;try{if(r->kind=="files"&&Repair(*r))return;history->Copy(panel,*r);IgnoreClipboard();if(paste){FlushCaptures();history->Used(r->id);panelRecords=history->Snapshot();Refresh();pastePending=true;endpoint->RequestPaste();ClosePreview();ShowWindow(panel,SW_HIDE);endpoint->Usage("main",false);}else{status=Tr(L"已复制到剪贴板。",L"Copied to clipboard.");InvalidateRect(panel,nullptr,FALSE);}}catch(const std::exception& e){modal=false;Failed(e);}}
LRESULT CALLBACK PreviewProc(HWND w,UINT m,WPARAM wp,LPARAM lp){if(m==WM_CLOSE){ClosePreview();SetForegroundWindow(panel);return 0;}if(m==WM_ERASEBKGND)return 1;if(m==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);ui::PaintDialogBackground(w,dc,context);if(auto record=Selected();record&&record->kind=="image")try{if(auto image=Thumb(record->image))FitImage(dc,*image,R(16,16,Width(w)-16,Height(w)-16,w));}catch(...){}EndPaint(w,&ps);return 0;}if(m==WM_CTLCOLOREDIT||m==WM_CTLCOLORSTATIC){auto dc=reinterpret_cast<HDC>(wp);auto colors=ui::Colors(context);SetTextColor(dc,colors.ink);SetBkColor(dc,colors.surface);return reinterpret_cast<LRESULT>(editBrush);}return DefWindowProcW(w,m,wp,lp);}
void Preview(){if(preview){ClosePreview();SetForegroundWindow(panel);return;}auto r=Selected();if(!r)return;Reveal();RECT owner{};GetWindowRect(panel,&owner);MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(panel,MONITOR_DEFAULTTONEAREST),&monitor);int width=std::min<int>(Scale(panel,560),monitor.rcWork.right-monitor.rcWork.left-24),height=std::min<int>(Scale(panel,340),monitor.rcWork.bottom-monitor.rcWork.top-24);int x=std::clamp<int>(owner.left+Scale(panel,16+Index()*264-offset),monitor.rcWork.left+12,monitor.rcWork.right-width-12),y=owner.top-height-4;if(y<monitor.rcWork.top)y=monitor.rcWork.top+12;preview=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,L"ZBox.Clipboard.Preview",Tr(L"预览",L"Preview").c_str(),WS_POPUP|WS_CLIPCHILDREN,x,y,width,height,panel,nullptr,GetModuleHandleW(nullptr),nullptr);ui::ThemeWindow(preview,context);if(r->kind!="image"){previewText=CreateWindowExW(0,L"EDIT",Content(*r,true).c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|WS_VSCROLL,Scale(preview,16),Scale(preview,16),width-Scale(preview,32),height-Scale(preview,32),preview,nullptr,GetModuleHandleW(nullptr),nullptr);ui::ThemeNativeScrollControl(previewText,context);previewFont=Font(type::reading,GetDpiForWindow(preview));SendMessageW(previewText,WM_SETFONT,reinterpret_cast<WPARAM>(previewFont),TRUE);}ShowWindow(preview,SW_SHOW);SetForegroundWindow(preview);SetFocus(previewText?previewText:preview);}
void Theme(){auto colors=ui::Colors(context);if(editBrush)DeleteObject(editBrush);editBrush=CreateSolidBrush(colors.surface);if(!panel)return;ui::ThemeWindow(panel,context);ui::ThemeScrollBar(historyScroll,Canvas(),colors.secondary);ui::UseLightAppIcon(ExeDirectory()/ui::ManifestIcon(manifest,context));ui::ApplyLightAppIcon(panel,context);SetWindowTextW(panel,Tr(L"多剪切板",L"Clipboard").c_str());if(preview){ui::ThemeWindow(preview,context);InvalidateRect(preview,nullptr,TRUE);if(previewText)ui::ThemeNativeScrollControl(previewText,context);}for(size_t i=0;i<4;++i)SetWindowTextW(buttons[i],Kind(kinds[i]).c_str());SetWindowTextW(buttons[4],Tr(L"清空",L"Clear").c_str());titleBar.SetAppearance(context);ui::SetSearchHint(search,Tr(L"搜索剪贴板历史",L"Search clipboard history").c_str(),context);auto reminder=FindWindowW(ui::RecoveryWindowClass,nullptr);if(reminder&&GetWindow(reminder,GW_OWNER)==panel)SendMessageW(reminder,ui::ReminderContextChanged,0,reinterpret_cast<LPARAM>(&context));Refresh();InvalidateRect(search,nullptr,TRUE);}
void Position(){if(!panel||!history)return;POINT point{};GetCursorPos(&point);MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(IsWindowVisible(panel)?MonitorFromWindow(panel,MONITOR_DEFAULTTONEAREST):MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&monitor);int available=monitor.rcWork.right-monitor.rcWork.left-Scale(panel,24),percent=clipboard::Option(history->settings,"panelWidth",100,{60,75,90,100}),height=Scale(panel,Header+clipboard::Option(history->settings,"panelHeight",356,{300,356,440,520})),width=std::min(available,std::max(Scale(panel,1040),available*percent/100));height=std::min<int>(height,monitor.rcWork.bottom-monitor.rcWork.top-Scale(panel,24));SetWindowPos(panel,HWND_TOPMOST,monitor.rcWork.left+(monitor.rcWork.right-monitor.rcWork.left-width)/2,monitor.rcWork.bottom-height-Scale(panel,12),width,height,SWP_NOACTIVATE);}
RECT SearchBounds(int width){
    const int searchWidth=std::min(264,std::max(120,width-650));
    const int x=std::max(150,(width-(searchWidth+4*62+40))/2);
    return {x,16,x+searchWidth,52};
}
void Layout(){
    const auto bounds=SearchBounds(Width(panel));
    const int top=Scale(panel,Header+bounds.top);
    const int height=Scale(panel,bounds.bottom-bounds.top),editHeight=ui::SearchEditHeight(search);
    SetWindowPos(search,nullptr,Scale(panel,bounds.left+34),top+(height-editHeight)/2,
        Scale(panel,bounds.right-bounds.left-90),editHeight,SWP_NOZORDER|SWP_NOACTIVATE);
    for(int i=0;i<4;++i)SetWindowPos(buttons[i],nullptr,Scale(panel,bounds.right+8+i*62),Scale(panel,Header+16),Scale(panel,54),Scale(panel,36),SWP_NOZORDER|SWP_NOACTIVATE);
    SetWindowPos(buttons[4],nullptr,Scale(panel,bounds.right+8+4*62),Scale(panel,Header+18),Scale(panel,30),Scale(panel,32),SWP_NOZORDER|SWP_NOACTIVATE);
    RECT client{};
    GetClientRect(panel,&client);
    const int barHeight=GetSystemMetricsForDpi(SM_CYHSCROLL,GetDpiForWindow(panel));
    SetWindowPos(historyScroll,nullptr,0,client.bottom-barHeight,client.right,barHeight,
        SWP_NOZORDER|SWP_NOACTIVATE);
    Scroll();
}
void Open(){if(IsWindowVisible(panel)){Dismiss(true);return;}previousWindow=GetForegroundWindow();query.clear();category="all";selected.clear();limit=100;offset=0;status.clear();pastePending=false;SetWindowTextW(search,L"");Position();Refresh(true);ShowWindow(panel,SW_SHOW);SetForegroundWindow(panel);SetFocus(panel);endpoint->Usage("main",true);}
int Hit(LPARAM lp){int x=MulDiv(GET_X_LPARAM(lp),96,GetDpiForWindow(panel)),y=MulDiv(GET_Y_LPARAM(lp),96,GetDpiForWindow(panel));if(y<Header+66||y>Height(panel)-footerHeight||x<16||x>Width(panel)-16)return -1;int i=(x-16+offset)/264;if((x-16+offset)%264>252)return -1;return i<int(std::min(results.size(),size_t(limit)))?i:-1;}
LRESULT CALLBACK SearchProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(m==WM_IME_STARTCOMPOSITION)composing=true;
    if(m==WM_IME_ENDCOMPOSITION||m==WM_KILLFOCUS)composing=false;
    if(m==WM_SETFOCUS||m==WM_KILLFOCUS)InvalidateRect(panel,nullptr,FALSE);
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,SearchProc,id);
    return DefSubclassProc(w,m,wp,lp);
}
bool OutsideClick(HRAWINPUT input){
    RAWINPUT event{};
    UINT size=sizeof(event);
    if(GetRawInputData(input,RID_INPUT,&event,&size,sizeof(RAWINPUTHEADER))==UINT(-1))return false;
    return clipboard::OutsidePress(event,GetCurrentProcessId(),[]{
        const auto pos=GetMessagePos();
        DWORD pid{};
        GetWindowThreadProcessId(WindowFromPoint({GET_X_LPARAM(pos),GET_Y_LPARAM(pos)}),&pid);
        return pid;
    });
}
LRESULT CALLBACK PanelProc(HWND w,UINT m,WPARAM wp,LPARAM lp){try{
    if(auto result=titleBar.Message(m,wp,lp))return *result;
    // A click on a non-activating window need not change the foreground window.
    if(m==WM_SHOWWINDOW||m==WM_DESTROY){
        const bool shown=m==WM_SHOWWINDOW&&wp;
        RAWINPUTDEVICE mouse{HID_USAGE_PAGE_GENERIC,HID_USAGE_GENERIC_MOUSE,
            DWORD(shown?RIDEV_INPUTSINK:RIDEV_REMOVE),shown?w:nullptr};
        RegisterRawInputDevices(&mouse,1,sizeof(mouse));
    }
    // Dialogs disable their owner, menus do not. IME candidates can belong to another process.
    if(m==WM_INPUT&&!composing&&OutsideClick(reinterpret_cast<HRAWINPUT>(lp))&&IsWindowVisible(w)&&IsWindowEnabled(w))
        Dismiss();
    if(m==WM_CREATE){
        panel=w;
        historyScroll=CreateWindowExW(0,L"SCROLLBAR",nullptr,WS_CHILD|SBS_HORZ,
            0,0,0,0,w,nullptr,GetModuleHandleW(nullptr),nullptr);
        Check(historyScroll!=nullptr,"Clipboard history scrollbar");
        search=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,0,0,100,24,w,reinterpret_cast<HMENU>(1),GetModuleHandleW(nullptr),nullptr);SendMessageW(search,EM_SETLIMITTEXT,4096,0);searchFont=Font(type::body,GetDpiForWindow(w));SendMessageW(search,WM_SETFONT,reinterpret_cast<WPARAM>(searchFont),TRUE);SetWindowSubclass(search,SearchProc,1,0);for(int i=0;i<5;++i)buttons.push_back(Button(w,10+i,L"",0,0,40,32,BS_OWNERDRAW|WS_TABSTOP));return 0;}
    if(m==WM_SIZE&&buttons.size()==5){RECT bounds{};GetWindowRect(w,&bounds);auto region=CreateRoundRectRgn(0,0,bounds.right-bounds.left+1,bounds.bottom-bounds.top+1,Scale(w,24),Scale(w,24));if(region&&!SetWindowRgn(w,region,TRUE))DeleteObject(region);Layout();return 0;}if(m==WM_DPICHANGED){DeleteObject(searchFont);searchFont=Font(type::body,HIWORD(wp));SendMessageW(search,WM_SETFONT,reinterpret_cast<WPARAM>(searchFont),TRUE);Position();Layout();ClosePreview();return 0;}
    if(m==WM_CLOSE){Dismiss(true);return 0;}if(m==WM_ERASEBKGND)return 1;
    if(m==WM_SETTINGCHANGE){Theme();Position();return 0;}
    if(m==WM_CTLCOLOREDIT){auto dc=reinterpret_cast<HDC>(wp);auto colors=ui::Colors(context);SetTextColor(dc,colors.ink);SetBkColor(dc,colors.surface);return reinterpret_cast<LRESULT>(editBrush);}
    if(m==WM_PAINT){PAINTSTRUCT ps{};auto output=BeginPaint(w,&ps);RECT client{};GetClientRect(w,&client);auto dc=CreateCompatibleDC(output);auto bitmap=CreateCompatibleBitmap(output,client.right,client.bottom);auto old=SelectObject(dc,bitmap);auto colors=ui::Colors(context);Fill(dc,client,Canvas());const int body=SaveDC(dc);SetViewportOrgEx(dc,0,Scale(w,Header),nullptr);int width=Width(w),height=Height(w)-Header;
        const auto dpi=GetDpiForWindow(w);
        const auto hint=status.empty()?Tr(L"←→ 选择   ↑↓ 分类   空格 预览   ↵ / 双击 粘贴   1–9 直达   Ctrl+C 复制   Esc 收起",L"←→ Select   ↑↓ Categories   Space Preview   Enter / Double-click Paste   1–9 Quick paste   Ctrl+C Copy   Esc Close"):status;
        auto caption=Font(type::caption,dpi);
        auto previous=SelectObject(dc,caption);
        auto footer=R(16,0,width-16,0);
        constexpr UINT footerFlags=DT_LEFT|DT_WORDBREAK|DT_NOPREFIX;
        DrawTextW(dc,hint.c_str(),-1,&footer,footerFlags|DT_CALCRECT);
        TEXTMETRICW metrics{};
        GetTextMetricsW(dc,&metrics);
        // Keep the chosen panel height and reserve at most two lines for the hint.
        const int hintHeight=std::min(footer.bottom,2*metrics.tmHeight);
        footerHeight=std::max(38,(hintHeight*96+int(dpi)-1)/int(dpi)+12);
        footer=R(16,height-footerHeight+6,width-16,height-4);
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,colors.secondary);
        DrawTextW(dc,hint.c_str(),-1,&footer,footerFlags|DT_END_ELLIPSIS);
        SelectObject(dc,previous);DeleteObject(caption);
        Text(dc,std::to_wstring(results.size())+Tr(L" 条",L" items"),R(16,16,144,52),type::caption,colors.secondary,DT_LEFT|DT_VCENTER|DT_SINGLELINE,dpi);const auto searchBounds=SearchBounds(width);ui::Box(dc,R(searchBounds.left,searchBounds.top,searchBounds.right,searchBounds.bottom),colors.surface,GetFocus()==search?Accent():colors.line,Scale(w,10));ui::Icon(dc,L"search",R(searchBounds.left+10,26,searchBounds.left+26,42),false,false,colors.secondary);Text(dc,L"Ctrl F",R(searchBounds.right-48,18,searchBounds.right-8,50),type::badge,colors.secondary,DT_CENTER|DT_VCENTER|DT_SINGLELINE,dpi);
        int saved=SaveDC(dc);IntersectClipRect(dc,Scale(w,16),Scale(w,66),Scale(w,width-16),Scale(w,height-footerHeight+2));int start=std::max(0,offset/264-1),end=std::min(static_cast<int>(std::min(results.size(),size_t(limit))),start+width/264+3);
        for(int i=start;i<end;++i){const auto& r=(*panelRecords)[results[i]];int left=16+i*264-offset,right=left+252,bottom=height-footerHeight;ui::Box(dc,R(left,66,right,bottom),Tint(r.kind),selected==r.id?Accent():i==hoverIndex?colors.secondary:colors.line,Scale(w,12));if(selected==r.id){auto pen=CreatePen(PS_SOLID,Scale(w,2),Accent());auto p=SelectObject(dc,pen),b=SelectObject(dc,GetStockObject(NULL_BRUSH));auto rr=R(left+1,67,right-1,bottom-1);RoundRect(dc,rr.left,rr.top,rr.right,rr.bottom,Scale(w,22),Scale(w,22));SelectObject(dc,b);SelectObject(dc,p);DeleteObject(pen);}Text(dc,Kind(r.kind),R(left+14,78,left+65,102),type::badge,Accent(),DT_LEFT|DT_VCENTER|DT_SINGLELINE,dpi);if(i<9)Text(dc,std::to_wstring(i+1),R(left+67,78,left+90,102),type::badge,colors.secondary,DT_LEFT|DT_VCENTER|DT_SINGLELINE,dpi);if(auto icon=FileIcon(r.source))DrawIconEx(dc,Scale(w,right-38),Scale(w,78),icon,Scale(w,24),Scale(w,24),0,nullptr,DI_NORMAL);
            if(r.kind=="image"){try{if(auto image=Thumb(r.image)){if(!image->width)throw std::runtime_error("thumbnail_unavailable");FitImage(dc,*image,R(left+14,112,right-14,bottom-66));}}catch(...){Text(dc,Tr(L"图片不可用",L"Image unavailable"),R(left+14,112,right-14,bottom-66),type::subtitle,colors.secondary,DT_LEFT|DT_VCENTER|DT_SINGLELINE,dpi);}}
            else{
                int top=112;
                if(r.kind=="files"&&!r.files.empty()){
                    const bool compact=bottom-66-top<44+18+20; // Leave room for a filename below the icon.
                    const int size=compact?28:44;
                    if(auto icon=FileIcon(r.files.front(),true))DrawIconEx(dc,Scale(w,left+(252-size)/2),Scale(w,top),icon,Scale(w,size),Scale(w,size),0,nullptr,DI_NORMAL);
                    top+=size+(compact?8:18);
                }
                Text(dc,Content(r).substr(0,1800),R(left+14,top,right-14,bottom-66),type::reading,colors.ink,DT_LEFT|DT_WORDBREAK|DT_END_ELLIPSIS|DT_NOPREFIX,dpi);
            }
            auto meta=r.kind=="text"?std::to_wstring(Wide(r.text).size())+Tr(L" 个字符",L" characters"):r.kind=="files"?std::to_wstring(r.files.size())+Tr(L" 个文件",L" files"):Wide(r.text);Text(dc,meta,R(left+14,bottom-60,right-14,bottom-30),type::caption,colors.secondary,DT_LEFT|DT_VCENTER|DT_SINGLELINE,dpi);auto seconds=(clipboard::Now()>r.date?clipboard::Now()-r.date:0)/1000;auto age=seconds<60?Tr(L"刚刚",L"just now"):seconds<3600?std::to_wstring(seconds/60)+Tr(L" 分钟前",L" min ago"):seconds<86400?std::to_wstring(seconds/3600)+Tr(L" 小时前",L" hr ago"):std::to_wstring(seconds/86400)+Tr(L" 天前",L" days ago");Text(dc,clipboard::SourceName(r.source)+L" · "+age,R(left+14,bottom-30,right-14,bottom-9),type::caption,colors.secondary,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_PATH_ELLIPSIS|DT_NOPREFIX,dpi);
        }if(results.empty()){Text(dc,query.empty()?Tr(L"还没有这类内容",L"No items yet"):Tr(L"没有找到匹配内容",L"No matching items"),R(20,105,width-20,height-110),type::sectionTitle,colors.ink,DT_CENTER|DT_VCENTER|DT_SINGLELINE,dpi);Text(dc,query.empty()?Tr(L"复制文本、图片或文件后，会自动出现在这里。",L"Copy text, images or files to see them here."):Tr(L"试试其他关键词，或清除搜索。",L"Try another keyword or clear your search."),R(20,180,width-20,height-60),type::detail,colors.secondary,DT_CENTER|DT_VCENTER|DT_SINGLELINE,dpi);}if(results.size()>size_t(limit)){int left=16+limit*264-offset;Text(dc,Tr(L"显示更多",L"Show more"),R(left,100,left+120,height-60),type::control,Accent(),DT_LEFT|DT_VCENTER|DT_SINGLELINE,dpi);}RestoreDC(dc,saved);RestoreDC(dc,body);titleBar.Paint(dc);BitBlt(output,0,0,client.right,client.bottom,dc,0,0,SRCCOPY);SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);EndPaint(w,&ps);return 0;}
    if(m==WM_DRAWITEM){auto item=reinterpret_cast<DRAWITEMSTRUCT*>(lp);if(item->CtlType==ODT_MENU)return ui::DrawMenu(w,*item,context);auto colors=ui::Colors(context);int i=item->CtlID-10;Fill(item->hDC,item->rcItem,ui::ButtonFill(*item,Canvas(),colors.ink));if(i<4){auto fill=ui::ButtonFill(*item,category==kinds[i]?colors.soft:Tint(kinds[i]),colors.ink);ui::Box(item->hDC,item->rcItem,fill,fill,Scale(w,7));Text(item->hDC,Kind(kinds[i]),item->rcItem,type::control,category==kinds[i]?Accent():colors.ink,DT_CENTER|DT_VCENTER|DT_SINGLELINE);}else{auto r=item->rcItem;InflateRect(&r,-Scale(w,7),-Scale(w,7));ui::Icon(item->hDC,L"trash",r,false,false,colors.secondary);}return TRUE;}
    if(m==WM_MEASUREITEM)return ui::MeasureMenu(w,*reinterpret_cast<MEASUREITEMSTRUCT*>(lp));
    if(m==WM_COMMAND){int id=LOWORD(wp);if(id==1&&HIWORD(wp)==EN_CHANGE){int n=GetWindowTextLengthW(search);query.resize(size_t(n)+1);GetWindowTextW(search,query.data(),n+1);query.resize(n);category="all";status.clear();Refresh(true);}if(id>=10&&id<14)SwitchCategory(id-10);if(id==14)Delete(true);return 0;}
    if(m==WM_LBUTTONDOWN||m==WM_LBUTTONDBLCLK){int i=Hit(lp);SetFocus(w);if(i>=0){Select(i);if(m==WM_LBUTTONDBLCLK)Copy(true);}else if(results.size()>size_t(limit)&&MulDiv(GET_X_LPARAM(lp),96,GetDpiForWindow(w))+offset>=16+limit*264){limit+=100;Refresh();}return 0;}
    if(m==WM_MOUSEMOVE){int i=Hit(lp);if(i!=hoverIndex){hoverIndex=i;InvalidateRect(w,nullptr,FALSE);}TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};TrackMouseEvent(&track);return 0;}if(m==WM_MOUSELEAVE){hoverIndex=-1;InvalidateRect(w,nullptr,FALSE);return 0;}
    if(m==WM_CONTEXTMENU){if(GET_X_LPARAM(lp)!=-1){POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(w,&p);int i=Hit(MAKELPARAM(p.x,p.y));if(i<0)return 0;Select(i);}modal=true;auto action=ui::PopupMenu(w,{{1,Tr(L"粘贴",L"Paste")},{2,Tr(L"复制",L"Copy")},{3,Tr(L"预览",L"Preview")},{4,Tr(L"删除",L"Delete")}},context);modal=false;if(action==1)Copy(true);if(action==2)Copy(false);if(action==3)Preview();if(action==4)Delete(false);return 0;}
    if(m==WM_MOUSEWHEEL||m==WM_MOUSEHWHEEL){offset+=(m==WM_MOUSEWHEEL?-1:1)*GET_WHEEL_DELTA_WPARAM(wp);Scroll(true);return 0;}if(m==WM_HSCROLL&&reinterpret_cast<HWND>(lp)==historyScroll){switch(LOWORD(wp)){case SB_LINELEFT:offset-=40;break;case SB_LINERIGHT:offset+=40;break;case SB_PAGELEFT:offset-=Width(w)-32;break;case SB_PAGERIGHT:offset+=Width(w)-32;break;case SB_THUMBTRACK:offset=GetScrollPos(historyScroll,SB_CTL);break;default:return 0;}Scroll(true);return 0;}
}catch(const std::exception& e){Failed(e);}return DefWindowProcW(w,m,wp,lp);}
bool Key(MSG& msg){if(msg.message!=WM_KEYDOWN||modal||!IsWindowVisible(panel)&&!preview)return false;if(composing)return false;auto key=msg.wParam;bool ctrl=GetKeyState(VK_CONTROL)<0,alt=GetKeyState(VK_MENU)<0,shift=GetKeyState(VK_SHIFT)<0,repeat=(msg.lParam&(1<<30))!=0;if(key==VK_ESCAPE){if(preview){ClosePreview();SetForegroundWindow(panel);SetFocus(panel);}else Dismiss(true);return true;}if(ctrl&&key=='F'){SetForegroundWindow(panel);SetFocus(search);return true;}if(key==VK_RETURN&&!alt&&!ctrl){if(!repeat)Copy(true);return true;}if(GetFocus()==search||GetFocus()==previewText)return false;if(ctrl&&key=='C'){Copy(false);return true;}if(ctrl||alt||shift)return false;if(key==VK_LEFT||key==VK_RIGHT){Select(Index()+(key==VK_LEFT?-1:1));return true;}if(key==VK_UP||key==VK_DOWN||key==VK_TAB){int index=0;for(int i=0;i<4;++i)if(category==kinds[i])index=i;SwitchCategory(index+(key==VK_UP?-1:1));return true;}if(key==VK_SPACE){if(!repeat)Preview();return true;}if(key==VK_DELETE||key==VK_BACK){if(!repeat)Delete(false);return true;}if(key>='1'&&key<='9'&&!repeat&&size_t(key-'1')<results.size()){Select(int(key-'1'));Copy(true);return true;}return false;}
void CALLBACK ForegroundChanged(HWINEVENTHOOK,DWORD,HWND w,LONG,LONG,DWORD,DWORD){PostMessageW(controller,Foreground,reinterpret_cast<WPARAM>(w),0);}
void StartCapture(){
    if(captureJob.valid()||captures.empty())return;
    captureJob=std::async(std::launch::async, [storage=history.get(),sample=&captures.front()]{
        ComApartment apartment;
        for(int attempt=0;;++attempt){
            try{storage->Insert(*sample);return;}
            catch(...){if(attempt==2)throw;Sleep(80);}
        }
    });
    SetTimer(controller,4,30,nullptr);
}
void CompleteCapture(bool wait){
    if(!captureJob.valid()||(!wait&&captureJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready))return;
    try{
        captureJob.get();
        auto updated=history->Snapshot();
        if(panelRecords!=updated){panelRecords=std::move(updated);if(panel&&IsWindowVisible(panel))Refresh();}
        status.clear();
    }catch(const std::exception&){
        status=Tr(L"历史保存失败，请检查磁盘空间后重新复制。",L"History could not be saved. Check disk space and copy again.");
        InvalidateRect(panel,nullptr,FALSE);
    }
    captures.pop_front();
    if(captures.empty())KillTimer(controller,4);
    else StartCapture();
}
void FlushCaptures(){while(captureJob.valid())CompleteCapture(true);}
size_t SampleSize(const clipboard::Captured& sample){
    size_t bytes=sample.image.pixels.size()+sample.record.text.size();
    for(const auto& path:sample.record.files)bytes+=path.size();
    return bytes;
}
void Capture(){
    if(!history||!collecting)return;
    try{
        auto sample=clipboard::ReadClipboard(controller,activeSource,clipboard::Excluded(history->settings),clipboardSequence);
        retries=0;
        if(!sample)return;
        size_t pending=SampleSize(*sample);
        for(const auto& queued:captures)pending+=SampleSize(queued);
        if(!captures.empty()&&(pending>128*1024*1024||captures.size()>=8))
            throw std::runtime_error("clipboard_queue_limit");
        captures.push_back(std::move(*sample));
        StartCapture();
    }catch(const std::exception& error){
        if(std::string_view(error.what())=="clipboard_busy"&&++retries<5){SetTimer(controller,2,80,nullptr);return;}
        IgnoreClipboard();retries=0;
        status=Tr(L"剪贴板内容未保存，请重新复制。",L"The clipboard item was not saved. Copy it again.");
        InvalidateRect(panel,nullptr,FALSE);
    }
}
LRESULT CALLBACK ControllerProc(HWND w,UINT m,WPARAM wp,LPARAM lp){if(m==ParentClosed){PostQuitMessage(0);return 0;}if(m==Foreground){DWORD pid{};auto target=reinterpret_cast<HWND>(wp);GetWindowThreadProcessId(target,&pid);if(pid==GetCurrentProcessId())return 0;if(history){auto next=clipboard::Source(target);auto excluded=clipboard::Excluded(history->settings);if(clipboard::Blocked(activeSource,excluded)||clipboard::Blocked(next,excluded))IgnoreClipboard();activeSource=next;}if(IsWindowVisible(panel)&&!modal&&GetForegroundWindow()==target){Dismiss();}return 0;}if(m==WM_CLIPBOARDUPDATE){auto foreground=GetForegroundWindow();DWORD pid{};GetWindowThreadProcessId(foreground,&pid);if(pid!=GetCurrentProcessId()){auto next=clipboard::Source(foreground);if(history&&(clipboard::Blocked(activeSource,clipboard::Excluded(history->settings))||clipboard::Blocked(next,clipboard::Excluded(history->settings)))&&next!=activeSource){IgnoreClipboard();activeSource=next;return 0;}activeSource=next;}Capture();return 0;}if(m==WM_TIMER){if(wp==2){KillTimer(w,2);Capture();}else if(wp==4){CompleteCapture(false);}else if(wp==5){FinishThumbnail();}else if(history)try{FlushCaptures();history->Prune();panelRecords=history->Snapshot();Refresh();}catch(...){status=Tr(L"历史清理失败，请检查磁盘空间。",L"History cleanup failed. Check disk space.");}return 0;}
    if(m==Request){auto request=endpoint->Take(lp);try{if(request->action=="context"){context=ui::ContextFromValues(request->values);dataRoot=Wide(request->values.at("dataRoot"));Theme();}
    else if(request->action=="prepareClose")endpoint->PreparedClose(*request,!modal);
    else if(request->action=="stop"){RemoveClipboardFormatListener(w);collecting=false;FlushCaptures();if(endpoint->Reply(*request))PostQuitMessage(0);}
    else if(request->action=="listen"){if(!history){history=std::make_unique<clipboard::History>(dataRoot);panelRecords=history->Snapshot();activeSource=clipboard::Source(GetForegroundWindow());}if(!collecting){Check(AddClipboardFormatListener(w),"clipboard_listener");collecting=true;IgnoreClipboard();SetTimer(w,1,3600000,nullptr);}endpoint->Reply(*request,{{"status","listening"}});}
    else if(request->action=="open"){if(!history||!collecting)throw std::runtime_error("clipboard_not_enabled");Open();endpoint->Reply(*request,{{"status",IsWindowVisible(panel)?"opened":"hidden"}});}
    else if(request->action=="settings"){if(history){FlushCaptures();history->Reload();panelRecords=history->Snapshot();IgnoreClipboard();Position();Refresh();}endpoint->Reply(*request,{{"status","updated"}});}
    else if(request->action=="paste.result"){pastePending=false;bool failed=request->values.at("failed")=="true";status=Wide(request->values.at("message"));if(failed&&!IsWindowVisible(panel)){Position();ShowWindow(panel,SW_SHOW);SetForegroundWindow(panel);endpoint->Usage("main",true);}InvalidateRect(panel,nullptr,FALSE);endpoint->Reply(*request,{{"status","received"}});}
    else endpoint->Reject(*request,"unknown_action","Unknown action");}catch(const std::exception& e){endpoint->Reject(*request,"clipboard_failed",e.what());}return 0;}
    return DefWindowProcW(w,m,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){try{if(!NativeEndpoint::Requested())return 1;ComApartment com;SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);manifest=ReadOwnNativeManifest();WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=ControllerProc;cls.lpszClassName=L"ZBox.Clipboard.Controller";RegisterClassW(&cls);controller=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,nullptr);cls.lpfnWndProc=PanelProc;cls.lpszClassName=L"ZBox.Clipboard.Panel";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.style=CS_DBLCLKS;RegisterClassW(&cls);cls.lpfnWndProc=PreviewProc;cls.lpszClassName=L"ZBox.Clipboard.Preview";RegisterClassW(&cls);panel=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST|WS_EX_COMPOSITED,L"ZBox.Clipboard.Panel",L"多剪切板",WS_POPUP|WS_BORDER|WS_CLIPCHILDREN,0,0,1100,356,nullptr,nullptr,instance,nullptr);Check(panel!=nullptr,"Clipboard panel");titleBar.Attach(panel,[]{endpoint->OpenSettings();Dismiss();});endpoint=std::make_unique<NativeEndpoint>(controller,Request,ParentClosed,manifest);Theme();auto hook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,ForegroundChanged,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){try{if(Key(msg))continue;}catch(const std::exception& e){Failed(e);}TranslateMessage(&msg);DispatchMessageW(&msg);}if(hook)UnhookWinEvent(hook);RemoveClipboardFormatListener(controller);FlushCaptures();ClosePreview();history.reset();endpoint.reset();DestroyWindow(panel);DestroyWindow(controller);if(searchFont)DeleteObject(searchFont);if(editBrush)DeleteObject(editBrush);for(auto [id,icon]:sourceIcons){(void)id;if(icon)DestroyIcon(icon);}ui::ClearImages();return 0;}catch(...){return 1;}}
