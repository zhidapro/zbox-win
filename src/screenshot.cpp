#include "capture.hpp"
#include "ipc.hpp"
#include <windowsx.h>
#include <thread>
#include <cmath>
#include <cstring>
#include <imm.h>
#include "ui.hpp"
#include "light_app_titlebar.hpp"
#include "native_endpoint.hpp"
#include "recovery_ui.hpp"
#include "capture_result.hpp"
#include "screenshot_edit.hpp"
#include "host_preferences.hpp"
#include "screenshot_ocr.hpp"
#include <winrt/base.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <mutex>
#include <commctrl.h>
#include <commdlg.h>
#include <colordlg.h>
#include <array>
#include <future>

using namespace zbox;
namespace {
constexpr UINT BeginCapture=WM_APP+1, CommitTextMessage=WM_APP+2;
constexpr UINT NativeRequest=WM_APP+3,ParentClosed=WM_APP+4;
constexpr UINT CapturePinIdle=WM_APP+5;
std::unique_ptr<NativeEndpoint> endpoint;
std::optional<ControlMessage> captureRequest;
Handle resultMapping;
HWND controller{};
ui::ReminderContext context;
bool capturePin=false,closeReminder=false,awaitingHostClose=false;
std::string usageID;
using namespace zbox::shot;
std::array<Style,10> styles=[] {std::array<Style,10> a;for(int i=0;i<10;++i)a[i]=Defaults(static_cast<Tool>(i));return a;}();
int selectedMark=-1;
std::optional<Annotation> draft;
POINT rawLast{};
bool movingMark=false;
Annotation originalMark;
void RefreshProperties();
void PositionMarkDelete();
std::filesystem::path settingsRoot;
std::string settingsID="official.screenshot";
std::map<std::string,std::string> captureSettings;
RECT originalSelection{},hoverSelection{};
int selectionDrag=0,resizeEdges=0,markHandle=-1;
POINT resizeOffset{};
constexpr COLORREF CaptureMask=RGB(0x15,0x2A,0x45);
constexpr BYTE CaptureMaskAlpha=82;
std::array<std::pair<POINT,int>,8> SelectionHandles(RECT r){
    const auto x=r.left+(r.right-r.left)/2,y=r.top+(r.bottom-r.top)/2;
    return {{{{r.left,r.top},5},{{x,r.top},4},{{r.right,r.top},6},
             {{r.left,y},1},{{r.right,y},2},
             {{r.left,r.bottom},9},{{x,r.bottom},8},{{r.right,r.bottom},10}}};
}
std::vector<POINT> MarkHandles(const Annotation& a){if(a.tool==Line||a.tool==Arrow)return {a.a,a.b};if(a.tool!=RectTool&&a.tool!=OvalTool)return {};auto r=shot::Bounds(a);return {{r.left,r.top},{(r.left+r.right)/2,r.top},{r.right,r.top},{r.right,(r.top+r.bottom)/2},{r.right,r.bottom},{(r.left+r.right)/2,r.bottom},{r.left,r.bottom},{r.left,(r.top+r.bottom)/2}};}
int NearestMarkHandle(POINT p,const Annotation& mark){
    auto handles=MarkHandles(mark);
    int nearest=-1;
    double distance=9;
    for(size_t i=0;i<handles.size();++i){
        auto current=std::hypot(double(p.x-handles[i].x),double(p.y-handles[i].y));
        if(current<distance){nearest=static_cast<int>(i);distance=current;}
    }
    return nearest;
}
POINT hoverPoint{};
void SaveStyles();
Channel channel;
HWND overlay{},editor{};
WNDPROC editorProc{};
int editingMark=-1;
RECT liveStepTextBounds{};
HFONT uiFont{},captionFont{},badgeFont{},editorFont{};
Message request;
Image screen,base,composed,draftBacking;
RECT draftBounds{};
bool draftPreview=false,composePending=false,effectsVisible=false;
Image labelBacking;
RECT labelBackingBounds{};
RECT monitorRect{},selection{};
std::vector<WindowCaptureFrame> captureWindowFrames;
std::optional<WindowCaptureFrame> hoveredWindow,compositionWindow;
Image isolatedWindow;
void ClearCompositionWindow(){
    compositionWindow.reset();
    isolatedWindow={};
}
void LoadCompositionWindow(){
    if(!compositionWindow||isolatedWindow.width)return;
    const auto& frame=*compositionWindow;
    auto image=CaptureWindow(frame.window);
    if(LONG(image.width)!=frame.content.right-frame.content.left||LONG(image.height)!=frame.content.bottom-frame.content.top)
        throw std::runtime_error(context.english?"Window size changed. Select the window again.":"窗口尺寸已改变，请重新选择窗口。");
    auto area=selection;
    OffsetRect(&area,monitorRect.left-frame.content.left,monitorRect.top-frame.content.top);
    if(area.left==0&&area.top==0&&area.right==LONG(image.width)&&area.bottom==LONG(image.height))isolatedWindow=std::move(image);
    else isolatedWindow=Crop(image,area);
}
HMONITOR currentMonitor{};
Tool tool=Select;
POINT start{},last{},textPoint{};
bool dragging=false,hasSelection=false,finishing=false,windowMode=false,windowPreview=false;
bool RangeFeedbackVisible(){
    return dragging&&(!hasSelection||selectionDrag==2)&&(last.x!=start.x||last.y!=start.y);
}
std::vector<Annotation> annotations;
size_t applied=0;
std::vector<std::vector<Annotation>> undoStates,redoStates;
void SaveUndo(){undoStates.emplace_back(annotations.begin(),annotations.begin()+applied);if(undoStates.size()>100)undoStates.erase(undoStates.begin());redoStates.clear();}
void ClearHistory(){undoStates.clear();redoStates.clear();}
Image OutputImage();
Image effectPreview;
RECT capturePadding{64,64,64,64};
std::unique_ptr<shot::Stitcher> stitcher;
bool useBackground=false,autoScroll=false;
std::vector<HWND> controls;
RECT annotationBar{};
#ifdef ZBOX_CAPTURE_PIN_TESTING
bool capturePinTestUsageFailure=false;
unsigned capturePinTestDestroyed=0;
#endif
struct CapturePinImage {
    Image image; std::string usage; bool counted=false;
    int border=0;
#ifdef ZBOX_CAPTURE_PIN_TESTING
    ~CapturePinImage(){++capturePinTestDestroyed;}
#endif
};
std::vector<HWND> capturePins;
HWND capturePinFeedback{};
constexpr UINT CapturePinFeedbackDuration=1800;
uint64_t capturePinSequence=0;
bool stopping=false;
void RestoreCapturePins() { for(auto window:capturePins) ShowWindow(window,SW_SHOWNOACTIVATE); }
LRESULT CALLBACK CapturePinFeedbackProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_PAINT:{
        PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);
        RECT rect{};GetClientRect(hwnd,&rect);
        Fill(dc,rect,ui::DialogBorder(context));
        InflateRect(&rect,-1,-1);
        Fill(dc,rect,ui::Colors(context).accent);
        Text(dc,context.english?L"Screenshot pinned":L"已生成贴图",rect,type::control,ui::PrimaryInk(context),DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        EndPaint(hwnd,&ps);return 0;}
    case WM_TIMER:DestroyWindow(hwnd);return 0;
    case WM_NCDESTROY:if(capturePinFeedback==hwnd)capturePinFeedback=nullptr;break;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void ShowCapturePinFeedback(HWND pin) {
    RECT rect{};MONITORINFO monitor{sizeof(monitor)};
    if(!GetWindowRect(pin,&rect)||!GetMonitorInfoW(MonitorFromWindow(pin,MONITOR_DEFAULTTONEAREST),&monitor))return;
    const auto work=monitor.rcWork;
    const int width=std::min<int>(Scale(pin,152),work.right-work.left),height=Scale(pin,34),gap=Scale(pin,8);
    const int x=std::clamp<int>((rect.left+rect.right-width)/2,work.left,work.right-width);
    const int above=rect.top-height-gap,below=rect.bottom+gap;
    const int y=above>=work.top?above:below+height<=work.bottom?below:work.top+gap;
    auto hwnd=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_LAYERED|WS_EX_TRANSPARENT,
        L"zBox.CapturePinFeedback",context.english?L"Screenshot pinned":L"已生成贴图",WS_POPUP,
        x,y,width,height,pin,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!hwnd)return;
    if(!SetLayeredWindowAttributes(hwnd,0,255,LWA_ALPHA)||!SetTimer(hwnd,1,CapturePinFeedbackDuration,nullptr)){
        DestroyWindow(hwnd);return;
    }
    capturePinFeedback=hwnd;
    ShowWindow(hwnd,SW_SHOWNOACTIVATE);
}
LRESULT CALLBACK CapturePinProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto pin=reinterpret_cast<CapturePinImage*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(!pin)return DefWindowProcW(hwnd,msg,wp,lp);
    switch(msg) {
    case WM_SHOWWINDOW:if(endpoint&&pin->counted!=(wp!=0)){endpoint->Usage(pin->usage,wp!=0);pin->counted=wp!=0;}break;
    case WM_SIZE:case WM_SETTINGCHANGE:InvalidateRect(hwnd,nullptr,FALSE);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);
        RECT r{};GetClientRect(hwnd,&r);auto image=r;
        InflateRect(&image,-pin->border,-pin->border);
        const auto accent=ui::Colors(context).accent;
        Fill(dc,{0,0,r.right,image.top},accent);
        Fill(dc,{0,image.bottom,r.right,r.bottom},accent);
        Fill(dc,{0,image.top,image.left,image.bottom},accent);
        Fill(dc,{image.right,image.top,r.right,image.bottom},accent);
        DrawImage(dc,pin->image,image);EndPaint(hwnd,&ps);return 0;}
    case WM_LBUTTONDOWN:ReleaseCapture();SendMessageW(hwnd,WM_NCLBUTTONDOWN,HTCAPTION,0);return 0;
    case WM_MOUSEWHEEL:{
        RECT r{};GetWindowRect(hwnd,&r);double factor=GET_WHEEL_DELTA_WPARAM(wp)>0?1.05:0.95;
        MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
        const int frame=2*pin->border;
        double scale=std::clamp((r.right-r.left-frame)*factor/pin->image.width,0.1,4.0);
        scale=std::min({scale,static_cast<double>(monitor.rcWork.right-monitor.rcWork.left-frame)/pin->image.width,static_cast<double>(monitor.rcWork.bottom-monitor.rcWork.top-frame)/pin->image.height});
        int w=std::max(1,static_cast<int>(pin->image.width*scale))+frame,h=std::max(1,static_cast<int>(pin->image.height*scale))+frame;
        int x=std::clamp(static_cast<int>((r.left+r.right-w)/2),static_cast<int>(monitor.rcWork.left),static_cast<int>(monitor.rcWork.right-w));
        int y=std::clamp(static_cast<int>((r.top+r.bottom-h)/2),static_cast<int>(monitor.rcWork.top),static_cast<int>(monitor.rcWork.bottom-h));
        SetWindowPos(hwnd,HWND_TOPMOST,x,y,w,h,SWP_NOACTIVATE);return 0;}
    case WM_KEYDOWN:if(wp==VK_ESCAPE){DestroyWindow(hwnd);return 0;}break;
    case WM_CONTEXTMENU:{auto action=ui::PopupMenu(hwnd,{{1,context.english?L"Copy image":L"复制图片"},{2,context.english?L"Close pin":L"关闭贴图"}},context);
        if(!IsWindow(hwnd)||reinterpret_cast<CapturePinImage*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA))!=pin)return 0;
        if(action==1&&!CopyImage(hwnd,pin->image))ui::ConfirmReminder(hwnd,{{L"复制失败",L"剪贴板正被占用，请重试。",L"",L"",L"返回"},{L"Copy failed",L"The clipboard is unavailable. Please try again.",L"",L"",L"Back"}},context);
        else if(action==2)DestroyWindow(hwnd);return 0;}
    case WM_CLOSE:DestroyWindow(hwnd);return 0;
    case WM_NCDESTROY:
        try{
#ifdef ZBOX_CAPTURE_PIN_TESTING
            if(capturePinTestUsageFailure)throw std::runtime_error("injected_usage_failure");
#endif
            if(endpoint&&pin->counted)endpoint->Usage(pin->usage,false);
        }catch(...){}
        capturePins.erase(std::remove(capturePins.begin(),capturePins.end(),hwnd),capturePins.end());delete pin;SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
        if(!stopping&&capturePins.empty())PostMessageW(controller,CapturePinIdle,0,0);break;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
HWND OpenCapturePin() {
    if(!windowPreview&&(screen.width!=static_cast<uint32_t>(monitorRect.right-monitorRect.left)||screen.height!=static_cast<uint32_t>(monitorRect.bottom-monitorRect.top)))throw std::runtime_error("capture_display_size_mismatch");
    if(capturePins.size()>=63)throw std::runtime_error("pin_window_limit");
    uint64_t bytes=composed.pixels.size();for(auto window:capturePins){auto pin=reinterpret_cast<CapturePinImage*>(GetWindowLongPtrW(window,GWLP_USERDATA));bytes+=pin->image.pixels.size();}
    if(bytes>MaxImageBytes)throw std::runtime_error("pin_image_budget");
    capturePins.reserve(capturePins.size()+1);
    auto pin=std::make_unique<CapturePinImage>();pin->image=composed;pin->usage="capture-pin-"+std::to_string(++capturePinSequence);
    auto hwnd=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,L"zBox.CapturePin",L"",WS_POPUP,monitorRect.left+selection.left,monitorRect.top+selection.top,selection.right-selection.left,selection.bottom-selection.top,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(hwnd!=nullptr,"Capture pin window");SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(pin.release()));capturePins.push_back(hwnd);
    auto owned=reinterpret_cast<CapturePinImage*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    RECT bounds{};GetWindowRect(hwnd,&bounds);
    owned->border=Scale(hwnd,2);
    InflateRect(&bounds,owned->border,owned->border);
    SetWindowPos(hwnd,nullptr,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOACTIVATE|SWP_NOZORDER);
    try{
#ifdef ZBOX_CAPTURE_PIN_TESTING
        if(capturePinTestUsageFailure)throw std::runtime_error("injected_usage_failure");
#endif
        endpoint->Usage(owned->usage,true);owned->counted=true;
    }catch(...){DestroyWindow(hwnd);throw;}
    return hwnd;
}
void PositionControls();
bool Inside(POINT p,RECT r) { return p.x>=r.left&&p.x<r.right&&p.y>=r.top&&p.y<r.bottom; }
RECT Normal(POINT a,POINT b) { return {std::min(a.x,b.x),std::min(a.y,b.y),std::max(a.x,b.x),std::max(a.y,b.y)}; }
struct PreviewPlacement {RECT subject,canvas;bool background;};
PreviewPlacement CapturePlacement(){
    RECT available{};
    if(!hasSelection||!useBackground||capturePin||stitcher||selectionDrag||!base.width||
       !GetClientRect(overlay,&available)||IsRectEmpty(&available))return {selection,selection,false};
    const LONG headroom=std::min<LONG>(Scale(overlay,36),available.bottom/8);
    available.bottom-=std::min<LONG>(Scale(overlay,150),available.bottom/3);
    const LONG width=base.width+capturePadding.left+capturePadding.right;
    const LONG height=base.height+capturePadding.top+capturePadding.bottom;
    const double scale=std::min({double(selection.right-selection.left)/base.width,double(selection.bottom-selection.top)/base.height,
                                 double(available.right)/width,double(available.bottom-headroom)/height});
    auto scaled=[&](LONG size){return static_cast<LONG>(std::lround(size*scale));};
    const LONG w=std::max(1L,scaled(width)),h=std::max(1L,scaled(height));
    const LONG x=std::clamp((selection.left+selection.right-scaled(base.width))/2-scaled(capturePadding.left),0L,available.right-w);
    const LONG y=std::clamp((selection.top+selection.bottom-scaled(base.height))/2-scaled(capturePadding.top),headroom,available.bottom-h);
    const LONG left=std::min(w-1,scaled(capturePadding.left)),top=std::min(h-1,scaled(capturePadding.top));
    return {{x+left,y+top,x+std::max(left+1,scaled(capturePadding.left+base.width)),y+std::max(top+1,scaled(capturePadding.top+base.height))},
            {x,y,x+w,y+h},true};
}
POINT ImagePoint(POINT p) {
    const auto subject=CapturePlacement().subject;
    return {MulDiv(p.x-subject.left,base.width,subject.right-subject.left),MulDiv(p.y-subject.top,base.height,subject.bottom-subject.top)};
}
POINT OverlayPoint(POINT p) {
    const auto subject=CapturePlacement().subject;
    return {subject.left+MulDiv(p.x,subject.right-subject.left,base.width),
            subject.top+MulDiv(p.y,subject.bottom-subject.top,base.height)};
}
bool EditingStep(){return editingMark>=0&&static_cast<size_t>(editingMark)<annotations.size()&&annotations[editingMark].tool==Step;}
RECT ResizeMarkBounds(RECT bounds,int handle,POINT p,bool proportional){
    const bool left=handle==0||handle>=6,right=handle>=2&&handle<=4;
    const bool top=handle<=2,bottom=handle>=4&&handle<=6;
    const double width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
    if(proportional&&(left||right)&&(top||bottom)&&width>0&&height>0){
        const POINT anchor{left?bounds.right:bounds.left,top?bounds.bottom:bounds.top};
        const double dx=left?-width:width,dy=top?-height:height;
        const double maxScale=std::min((left?anchor.x:double(base.width)-anchor.x)/width,
                                       (top?anchor.y:double(base.height)-anchor.y)/height);
        if(maxScale>0){
            const double scale=std::clamp(((p.x-anchor.x)*dx+(p.y-anchor.y)*dy)/(dx*dx+dy*dy),
                                          std::min(maxScale,1/std::min(width,height)),maxScale);
            p={anchor.x+std::lround(dx*scale),anchor.y+std::lround(dy*scale)};
        }
    }
    if(left)bounds.left=std::min(p.x,bounds.right-1);
    if(right)bounds.right=std::max(p.x,bounds.left+1);
    if(top)bounds.top=std::min(p.y,bounds.bottom-1);
    if(bottom)bounds.bottom=std::max(p.y,bounds.top+1);
    return bounds;
}
void ExtendBrush(Annotation& mark,POINT point){
    const auto previous=mark.points.back();
    if(point.x!=previous.x||point.y!=previous.y)mark.points.push_back(point);
}
Annotation TextAnnotation(const wchar_t* value){Annotation a{Label,textPoint,{static_cast<LONG>(base.width),static_cast<LONG>(base.height)},value};a.style=styles[Label];return a;}
void ConfigureTextEditor(){const auto subject=CapturePlacement().subject;auto previousFont=editorFont;const auto& style=editingMark>=0?annotations[editingMark].style:styles[Label];editorFont=CreateFontW(-std::max(1,MulDiv(style.size,subject.right-subject.left,base.width)),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,style.font.c_str());SendMessageW(editor,WM_SETFONT,reinterpret_cast<WPARAM>(editorFont),TRUE);if(previousFont)DeleteObject(previousFont);}
RECT AnnotationEditorBounds(){
    RECT bounds{};
    GetWindowRect(editor,&bounds);
    MapWindowPoints(nullptr,overlay,reinterpret_cast<POINT*>(&bounds),2);
    return bounds;
}
RECT FitAnnotationEditor(std::wstring_view value,bool placeNewLabel=false,bool composing=false){
    const auto subject=CapturePlacement().subject;
    const auto old=AnnotationEditorBounds();
    auto dc=GetDC(editor);
    auto oldFont=SelectObject(dc,editorFont);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc,&metrics);
    RECT measured{0,0,value.empty()?0:subject.right-subject.left,0};
    if(!value.empty())DrawTextW(dc,value.data(),static_cast<int>(value.size()),&measured,DT_CALCRECT|DT_NOPREFIX|DT_EXPANDTABS);
    const bool step=EditingStep();
    RECT rendered{};
    if(step){
        auto mark=annotations[editingMark];
        mark.text=value;
        auto bounds=StepTextBounds(mark,base.width,base.height);
        const auto a=OverlayPoint({bounds.left,bounds.top}),b=OverlayPoint({bounds.right,bounds.bottom});
        rendered={a.x,a.y,b.x,b.y};
    }
    const auto dpi=GetDpiForWindow(editor);
    const int horizontal=step?Scale(editor,3):2*(GetSystemMetricsForDpi(SM_CXEDGE,dpi)+Scale(editor,3))+Scale(editor,3);
    const int vertical=step?Scale(editor,2):2*GetSystemMetricsForDpi(SM_CYEDGE,dpi)+Scale(editor,3);
    const int minimumWidth=std::min<int>(subject.right-subject.left,horizontal+std::max<int>(metrics.tmAveCharWidth,Scale(editor,16)));
    const int minimumHeight=std::min<int>(subject.bottom-subject.top,vertical+metrics.tmHeight);
    const auto anchor=step?POINT{rendered.left,rendered.top}:OverlayPoint(editingMark>=0?annotations[editingMark].a:textPoint);
    const int x=step?anchor.x:std::clamp<int>(anchor.x,subject.left,subject.right-minimumWidth);
    const int y=std::clamp<int>(anchor.y,subject.top,subject.bottom-minimumHeight);
    if(placeNewLabel)textPoint=ImagePoint({x,y});
    const int width=std::min<int>(subject.right-x,std::max<int>({measured.right+horizontal,minimumWidth,rendered.right-rendered.left}));
    RECT wrapped{0,0,std::max(1,width-horizontal),0};
    if(composing&&!value.empty())DrawTextW(dc,value.data(),static_cast<int>(value.size()),&wrapped,
        DT_CALCRECT|DT_NOPREFIX|DT_EXPANDTABS|DT_WORDBREAK|DT_EDITCONTROL);
    SelectObject(dc,oldFont);ReleaseDC(editor,dc);
    const int formerHeight=std::clamp<int>(old.bottom-old.top,minimumHeight,subject.bottom-y);
    const UINT flags=SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW;
    if(x!=old.left||y!=old.top||width!=old.right-old.left||formerHeight!=old.bottom-old.top)
        SetWindowPos(editor,nullptr,x,y,width,formerHeight,flags);
    const auto lines=std::max<LRESULT>(1,SendMessageW(editor,EM_GETLINECOUNT,0,0));
    const int contentHeight=std::max<int>({static_cast<int>(lines)*metrics.tmHeight,wrapped.bottom,rendered.bottom-rendered.top});
    const int height=std::clamp(contentHeight+vertical,minimumHeight,static_cast<int>(subject.bottom-y));
    if(height!=formerHeight)SetWindowPos(editor,nullptr,x,y,width,height,flags);
    SendMessageW(editor,EM_SCROLLCARET,0,0);
    RECT current{x,y,x+width,y+height},dirty{};
    if(step)liveStepTextBounds=value.empty()?RECT{}:current;
    UnionRect(&dirty,&old,&current);
    return dirty;
}
bool CanPreviewLabelIncrementally(){
    // A suffix annotation could cover or filter this text. Recompose those edits in order.
    return editor&&!draft&&!EditingStep()&&(editingMark<0||static_cast<size_t>(editingMark)+1==applied);
}
RECT PaintLiveLabel(const Annotation& label){
    effectPreview={};
    const auto old=labelBackingBounds;
    if(labelBacking.width){
        const size_t rowBytes=static_cast<size_t>(labelBacking.width)*4;
        for(uint32_t row=0;row<labelBacking.height;++row){
            auto target=(static_cast<size_t>(old.top+row)*composed.width+old.left)*4;
            memcpy(composed.pixels.data()+target,labelBacking.pixels.data()+row*rowBytes,rowBytes);
        }
    }
    labelBacking={};
    labelBackingBounds={};
    if(!label.text.empty()){
        const RECT canvas{0,0,static_cast<LONG>(composed.width),static_cast<LONG>(composed.height)};
        const auto bounds=shot::Bounds(label);
        auto padded=bounds;
        InflateRect(&padded,4,4);
        if(IntersectRect(&labelBackingBounds,&padded,&canvas)){
            labelBacking=Crop(composed,labelBackingBounds);
            shot::PaintLabel(composed,label,bounds,labelBackingBounds);
        }
    }
    RECT changed{};
    UnionRect(&changed,&old,&labelBackingBounds);
    if(IsRectEmpty(&changed))return {};
    const auto a=OverlayPoint({changed.left,changed.top}),b=OverlayPoint({changed.right,changed.bottom});
    return {a.x,a.y,b.x,b.y};
}
Annotation LiveLabel(const wchar_t* value){
    auto label=editingMark>=0?annotations[editingMark]:TextAnnotation(value);
    label.text=value;
    return label;
}
void PaintDraft(bool present=true){
    effectPreview={};
    const auto old=draftBounds;
    const size_t rowBytes=static_cast<size_t>(draftBacking.width)*4;
    for(uint32_t row=0;row<draftBacking.height;++row){
        const auto target=(static_cast<size_t>(old.top+row)*composed.width+old.left)*4;
        memcpy(composed.pixels.data()+target,draftBacking.pixels.data()+row*rowBytes,rowBytes);
    }
    const RECT canvas{0,0,static_cast<LONG>(composed.width),static_cast<LONG>(composed.height)};
    const auto bounds=shot::MarkPaintBounds(*draft);
    if(IntersectRect(&draftBounds,&canvas,&bounds)){
        draftBacking=Crop(composed,draftBounds);
        shot::PaintMark(composed,*draft);
    }else draftBacking={};
    RECT changed{};UnionRect(&changed,&old,&draftBounds);
    if(!IsRectEmpty(&changed)){
        const auto a=OverlayPoint({changed.left,changed.top}),b=OverlayPoint({changed.right,changed.bottom});
        RECT dirty{a.x,a.y,b.x,b.y};InvalidateRect(overlay,&dirty,FALSE);if(present)UpdateWindow(overlay);
    }
}
Image CropCaptureSelection(RECT area){
    auto image=Crop(screen,area);
    if(!windowPreview){
        OffsetRect(&area,monitorRect.left,monitorRect.top);
        for(const auto& frame:captureWindowFrames)if(EqualRect(&area,&frame.content)){
            ClipRoundedCorners(image,frame.radius);
            break;
        }
    }
    return image;
}
void Compose(bool fitEditor=true) {
    effectPreview={};
    if(composePending){KillTimer(overlay,3);composePending=false;}
    if(selectionDrag)base=CropCaptureSelection(selection);
    const bool incremental=CanPreviewLabelIncrementally();
    const size_t prefix=applied-(incremental&&editingMark>=0?1:0);
    std::vector<Annotation> visible(annotations.begin(),annotations.begin()+prefix);
    draftPreview=draft&&draft->tool!=Highlight&&!effectsVisible&&!editor;
    draftBacking={};draftBounds={};
    if(draft&&!draftPreview)visible.push_back(*draft);
    wchar_t value[2048]{};
    if(editor){
        GetWindowTextW(editor,value,ARRAYSIZE(value));
        if(!incremental){
            if(editingMark>=0&&static_cast<size_t>(editingMark)<visible.size())visible[editingMark].text=value;
            else if(value[0])visible.push_back(TextAnnotation(value));
        }
    }
    labelBacking={};
    labelBackingBounds={};
    composed=shot::Render(base,visible);
    if(draftPreview)PaintDraft(false);
    if(incremental)PaintLiveLabel(LiveLabel(value));
    if(editor){
        if(fitEditor)FitAnnotationEditor(value);
        InvalidateRect(editor,nullptr,FALSE);
    }
    // Present the current input frame now; WM_PAINT otherwise waits behind mouse traffic.
    if(overlay){PositionMarkDelete();InvalidateRect(overlay,nullptr,FALSE);UpdateWindow(overlay);}
    if(editor)UpdateWindow(editor);
}
void ScheduleCompose(){
    if(!composePending){composePending=SetTimer(overlay,3,16,nullptr)!=0;if(!composePending)Compose();}
}
void UpdateAnnotationText(){
    if(!CanPreviewLabelIncrementally()){Compose();return;}
    wchar_t value[2048]{};
    GetWindowTextW(editor,value,ARRAYSIZE(value));
    const auto pixels=PaintLiveLabel(LiveLabel(value));
    const auto input=FitAnnotationEditor(value);
    RECT dirty{};
    UnionRect(&dirty,&pixels,&input);
    InvalidateRect(overlay,&dirty,FALSE);
    InvalidateRect(editor,nullptr,FALSE);
    UpdateWindow(overlay);
    UpdateWindow(editor);
}
void Add(Annotation a) { SaveUndo();annotations.resize(applied); annotations.push_back(std::move(a)); ++applied; selectedMark=static_cast<int>(applied)-1;PositionControls(); Compose(); }
void CommitText(bool cancel=false) {
    if(!editor) return;
    wchar_t value[2048]{}; GetWindowTextW(editor,value,ARRAYSIZE(value)); DestroyWindow(editor); editor=nullptr;
    if(editingMark>=0&&static_cast<size_t>(editingMark)<applied){if(!cancel&&(value[0]||EditingStep())&&annotations[editingMark].text!=value){SaveUndo();annotations[editingMark].text=value;}editingMark=-1;PositionControls();Compose();return;}
    if(!cancel&&value[0])Add(TextAnnotation(value));
    else{PositionControls();Compose();}
}
void FitAnnotationComposition(HWND hwnd){
    wchar_t value[2048]{};
    GetWindowTextW(hwnd,value,ARRAYSIZE(value));
    std::wstring text=value;
    std::wstring composition;
    if(auto imc=ImmGetContext(hwnd)){
        const LONG bytes=ImmGetCompositionStringW(imc,GCS_COMPSTR,nullptr,0);
        if(bytes>0&&bytes<=2048*sizeof(wchar_t)){
            composition.resize(bytes/sizeof(wchar_t));
            const LONG copied=ImmGetCompositionStringW(imc,GCS_COMPSTR,composition.data(),bytes);
            if(copied!=bytes)composition.clear();
        }
        ImmReleaseContext(hwnd,imc);
    }
    if(!composition.empty()){
        DWORD begin{},end{};
        SendMessageW(hwnd,EM_GETSEL,reinterpret_cast<WPARAM>(&begin),reinterpret_cast<WPARAM>(&end));
        const size_t index=std::min<size_t>(begin,text.size());
        text.replace(index,std::min<size_t>(end,text.size())-index,composition);
    }
    const auto dirty=FitAnnotationEditor(text,false,!composition.empty());
    if(EditingStep()){
        PositionMarkDelete();
        InvalidateRect(overlay,nullptr,FALSE);
    }else InvalidateRect(overlay,&dirty,FALSE);
    InvalidateRect(hwnd,nullptr,FALSE);
}
void PositionStepIME(HWND hwnd){
    POINT caret{};
    if(GetFocus()!=hwnd||!GetCaretPos(&caret))return;
    if(auto imc=ImmGetContext(hwnd)){
        TEXTMETRICW metrics{};
        auto dc=GetDC(hwnd);auto old=SelectObject(dc,editorFont);
        GetTextMetricsW(dc,&metrics);SelectObject(dc,old);ReleaseDC(hwnd,dc);
        COMPOSITIONFORM composition{CFS_POINT,caret};
        ImmSetCompositionWindow(imc,&composition);
        CANDIDATEFORM candidate{0,CFS_EXCLUDE,caret,{caret.x,caret.y,caret.x+1,caret.y+metrics.tmHeight}};
        ImmSetCandidateWindow(imc,&candidate);
        ImmReleaseContext(hwnd,imc);
    }
}
LRESULT CALLBACK EditProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    const bool step=EditingStep();
    if(msg==WM_KEYDOWN&&(wp==VK_RETURN||wp==VK_ESCAPE)){
        auto imc=ImmGetContext(hwnd);
        bool composing=imc&&ImmGetCompositionStringW(imc,GCS_COMPSTR,nullptr,0)>0;
        if(imc)ImmReleaseContext(hwnd,imc);
        if(composing)return CallWindowProcW(editorProc,hwnd,msg,wp,lp);
    }
    if(msg==WM_KEYDOWN&&wp=='A'&&GetKeyState(VK_CONTROL)<0){SendMessageW(hwnd,EM_SETSEL,0,-1);return 0;}
    if(msg==WM_KEYDOWN&&wp==VK_RETURN&&(GetKeyState(VK_CONTROL)<0||step)) { PostMessageW(overlay,CommitTextMessage,0,0); return 0; }
    if(msg==WM_KEYDOWN&&wp==VK_ESCAPE) { PostMessageW(overlay,CommitTextMessage,1,0); return 0; }
    if(msg==WM_CHAR&&(wp==VK_ESCAPE||(wp==VK_RETURN&&(step||GetKeyState(VK_CONTROL)<0))))return 0;
    auto result=CallWindowProcW(editorProc,hwnd,msg,wp,lp);
    if(msg==WM_IME_COMPOSITION||msg==WM_IME_ENDCOMPOSITION)FitAnnotationComposition(hwnd);
    if(step&&(msg==WM_SETFOCUS||msg==EM_SETSEL||msg==WM_KEYDOWN||msg==WM_CHAR||msg==WM_LBUTTONDOWN||msg==WM_LBUTTONUP||
              (msg==WM_MOUSEMOVE&&(wp&MK_LBUTTON))||msg==WM_IME_STARTCOMPOSITION||msg==WM_IME_COMPOSITION||msg==WM_IME_ENDCOMPOSITION)){
        PositionStepIME(hwnd);
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    return result;
}
void OpenAnnotationEditor(int index){
    const auto* mark=index>=0?&annotations[index]:nullptr;
    const auto point=OverlayPoint(mark?mark->a:textPoint);
    const bool step=mark&&mark->tool==Step;
    if(step){
        const auto bounds=StepTextBounds(*mark,base.width,base.height);
        if(IsRectEmpty(&bounds))return;
    }
    editor=CreateWindowExW(step?0:WS_EX_CLIENTEDGE,L"EDIT",mark?mark->text.c_str():L"",
        WS_CHILD|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,point.x,point.y,
        1,1,overlay,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(editor!=nullptr,"Text annotation input");
    editingMark=selectedMark=index;
    ImmAssociateContextEx(editor,nullptr,IACE_DEFAULT);
    SendMessageW(editor,EM_SETLIMITTEXT,2047,0);
    editorProc=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(editor,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(EditProc)));
    ConfigureTextEditor();
    const int margin=step?0:Scale(editor,3);
    SendMessageW(editor,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(margin,margin));
    if(!step)PositionControls();
    if(mark)Compose();
    else{
        FitAnnotationEditor(L"",true);
        InvalidateRect(overlay,nullptr,FALSE);
        UpdateWindow(overlay);
    }
    ShowWindow(editor,SW_SHOWNA);
    SetFocus(editor);
    if(mark)SendMessageW(editor,EM_SETSEL,0,-1);
}
void SelectArea(RECT r,bool fromHover=false) {
    if(r.right-r.left<3||r.bottom-r.top<3) return;
    ClearCompositionWindow();
    selection=r;
    if(fromHover&&!capturePin&&hoveredWindow&&hoveredWindow->window){
        compositionWindow=hoveredWindow;
        if(useBackground){
            try{LoadCompositionWindow();}
            catch(...){ClearCompositionWindow();throw;}
        }
    }
    base=CropCaptureSelection(r); hasSelection=true; annotations.clear(); applied=0; ClearHistory(); tool=Select; selectedMark=-1; RefreshProperties();PositionControls(); Compose();
}
void Finish(Op op) {
    if(finishing) return;
    CommitText();
    if(endpoint){
        if(!captureRequest)return;
        if(op==Op::Image){
            if(!hasSelection)return;
            auto pin=OpenCapturePin();
            try{endpoint->Reply(*captureRequest,{{"status","pinned"}});}catch(...){DestroyWindow(pin);throw;}
            captureRequest.reset();finishing=true;DestroyWindow(overlay);
            ShowCapturePinFeedback(pin);return;
        }
        std::map<std::string,std::string> values{{"status",CaptureResultStatus(op==Op::Copy?"copied":op==Op::Saved?"saved":"cancelled",!capturePins.empty())}};
        awaitingHostClose=capturePins.empty();
        endpoint->Reply(*captureRequest,std::move(values));captureRequest.reset();finishing=true;DestroyWindow(overlay);return;
    }
    Message result; result.op=op; result.request=request.request;
    Handle shared;
    if(op==Op::Image) {
        if(!hasSelection) return;
        shared=ShareImage(composed); result.width=composed.width; result.height=composed.height; result.handle=reinterpret_cast<uint64_t>(shared.get());
        // Keep the selection and mapping alive until the broker has taken ownership.
        channel.Send(result); auto ack=channel.Receive(15000);
        if(ack.op!=Op::Ack||ack.request!=result.request) throw std::runtime_error("Image handoff was not acknowledged");
    } else channel.Send(result);
    finishing=true; DestroyWindow(overlay);
}
using DisplayBounds=std::vector<std::pair<HMONITOR,RECT>>;
DisplayBounds CaptureDisplays(RECT& full){
    DisplayBounds monitors;
    EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT bounds,LPARAM data)->BOOL{
        reinterpret_cast<DisplayBounds*>(data)->emplace_back(monitor,*bounds);return TRUE;
    },reinterpret_cast<LPARAM>(&monitors));
    Check(!monitors.empty(),"No display available");
    full={};
    for(const auto& display:monitors)UnionRect(&full,&full,&display.second);
    return monitors;
}
Image CaptureDesktop(const DisplayBounds& monitors,RECT full){
    auto checkSize=[](const Image& image,RECT bounds){
        Check(image.width==static_cast<uint32_t>(bounds.right-bounds.left)&&
              image.height==static_cast<uint32_t>(bounds.bottom-bounds.top),"Display scale changed during capture");
    };
    if(monitors.size()==1){
        auto image=CaptureMonitor(monitors.front().first);
        checkSize(image,full);
        return image;
    }
    std::vector<std::future<Image>> captures;
    for(const auto& display:monitors){
        captures.push_back(std::async(std::launch::async,[monitor=display.first]{ComApartment apartment;return CaptureMonitor(monitor);}));
    }
    Image image(full.right-full.left,full.bottom-full.top);
    for(size_t i=0;i<captures.size();++i){
        const auto r=monitors[i].second;
        auto part=captures[i].get();
        checkSize(part,r);
        for(uint32_t y=0;y<part.height;++y)
            memcpy(image.pixels.data()+((static_cast<size_t>(r.top-full.top)+y)*image.width+r.left-full.left)*4,
                   part.pixels.data()+static_cast<size_t>(y)*part.width*4,part.width*4);
    }
    return image;
}
void TintCapturePixel(BYTE* pixel,COLORREF tint,BYTE alpha){
    const BYTE bgr[]={GetBValue(tint),GetGValue(tint),GetRValue(tint)};
    for(int c=0;c<3;++c)pixel[c]=static_cast<BYTE>((pixel[c]*(255-alpha)+bgr[c]*alpha+127)/255);
}
struct WindowHit { POINT point; HWND target; };
std::optional<RECT> CaptureWindowBounds(HWND window){
    DWORD pid{};GetWindowThreadProcessId(window,&pid);
    if(pid==GetCurrentProcessId()||!IsWindowVisible(window)||IsIconic(window))return {};
    if(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TRANSPARENT)return {};
    BOOL cloaked=FALSE;DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));if(cloaked)return {};
    RECT bounds{};
    // The capture image uses physical pixels. DWM also excludes invisible resize borders.
    if(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&bounds,sizeof(bounds)))&&
        !IsRectEmpty(&bounds))return bounds;
    if(GetWindowRect(window,&bounds)&&!IsRectEmpty(&bounds))return bounds;
    return {};
}
void UpdateHoverSelection(){
    const POINT point{hoverPoint.x+monitorRect.left,hoverPoint.y+monitorRect.top};
    const auto found=std::find_if(captureWindowFrames.begin(),captureWindowFrames.end(),[point](const auto& frame){return Inside(point,frame.visible);});
    hoveredWindow=found==captureWindowFrames.end()?std::nullopt:std::optional(*found);
    const auto bounds=found==captureWindowFrames.end()?MonitorRect(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST)):found->content;
    IntersectRect(&hoverSelection,&bounds,&monitorRect);
    OffsetRect(&hoverSelection,-monitorRect.left,-monitorRect.top);
}
void RefreshCaptureFrames(){
    captureWindowFrames.clear();
    EnumWindows([](HWND window,LPARAM)->BOOL{
        if(auto bounds=CaptureWindowBounds(window))captureWindowFrames.push_back(DescribeWindowFrame(window,*bounds));
        return TRUE;
    },0);
}
void ResetSnapshot(HMONITOR monitor) {
    ClearCompositionWindow();
    hoveredWindow.reset();
    currentMonitor=monitor;
    hasSelection=false; windowPreview=false; annotations.clear(); applied=0; ClearHistory(); base={}; composed={};effectPreview={};
}
void Snapshot(HMONITOR monitor) {
    RECT bounds{};
    auto displays=CaptureDisplays(bounds);
    screen=CaptureDesktop(displays,bounds);
    monitorRect=bounds;
    RefreshCaptureFrames();
    ResetSnapshot(monitor);
}
BOOL CALLBACK FindWindowAt(HWND window,LPARAM value) {
    auto hit=reinterpret_cast<WindowHit*>(value);
    auto bounds=CaptureWindowBounds(window);
    if(!bounds)return TRUE;
    auto r=*bounds;
    if(Inside(hit->point,r)) { hit->target=window; return FALSE; } return TRUE;
}
void ChooseWindow(POINT point) {
    WindowHit hit{point,nullptr};
    ClientToScreen(overlay,&hit.point); EnumWindows(FindWindowAt,reinterpret_cast<LPARAM>(&hit));
    auto target=hit.target;
    if(!target) throw std::runtime_error("当前位置没有可捕获的窗口");
    ClearCompositionWindow();
    auto image=CaptureWindow(target);
    ShowWindow(overlay,SW_HIDE);
    // Keep original pixels for output; scale only the on-screen preview.
    screen=std::move(image); monitorRect=MonitorRect(currentMonitor);
    int availableW=monitorRect.right-monitorRect.left-64,availableH=monitorRect.bottom-monitorRect.top-Scale(overlay,120);
    double ratio=std::min({1.0,static_cast<double>(availableW)/screen.width,static_cast<double>(availableH)/screen.height});
    selection={32,Scale(overlay,100),32+static_cast<LONG>(screen.width*ratio),Scale(overlay,100)+static_cast<LONG>(screen.height*ratio)};
    SetWindowPos(overlay,HWND_TOPMOST,monitorRect.left,monitorRect.top,monitorRect.right-monitorRect.left,monitorRect.bottom-monitorRect.top,SWP_NOACTIVATE);base=screen; hasSelection=true; windowPreview=true; annotations.clear(); applied=0; ClearHistory(); tool=RectTool; windowMode=false;RefreshProperties();PositionControls(); Compose(); ShowWindow(overlay,SW_SHOW);
}
#include "screenshot_toolbar.inc"
#include "screenshot_scroll.inc"
#include "screenshot_results.inc"
#include "screenshot_preferences.inc"
#include "screenshot_feedback.inc"
#include "screenshot_export.inc"
void DrawCapturePixels(HDC dc,const Image& image,RECT destination,RECT dirty){
    RECT area{};
    if(!image.width||!IntersectRect(&area,&destination,&dirty))return;
    if(destination.right-destination.left!=static_cast<LONG>(image.width)||
        destination.bottom-destination.top!=static_cast<LONG>(image.height)){
        DrawImage(dc,image,destination);
        return;
    }
    // At native pixel size, send only the changed rows to GDI.
    const auto rows=area.bottom-area.top;
    const auto pixels=image.pixels.data()+static_cast<size_t>(area.top-destination.top)*image.width*4;
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(image.width),-rows,1,32,BI_RGB};
    SetStretchBltMode(dc,COLORONCOLOR);
    StretchDIBits(dc,area.left,area.top,area.right-area.left,rows,area.left-destination.left,0,area.right-area.left,rows,
        pixels,&info,DIB_RGB_COLORS,SRCCOPY);
}
LRESULT CALLBACK OverlayProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    try {
        switch(msg) {
        case WM_CREATE: {
            SetWindowLongPtrW(hwnd,GWL_EXSTYLE,GetWindowLongPtrW(hwnd,GWL_EXSTYLE)|WS_EX_COMPOSITED);
            SetWindowLongPtrW(hwnd,GWL_STYLE,GetWindowLongPtrW(hwnd,GWL_STYLE)|WS_CLIPCHILDREN);
            overlay=hwnd;ImmAssociateContext(hwnd,nullptr);
            const auto dpi=GetDpiForWindow(hwnd);
            uiFont=Font(type::control,dpi);
            captionFont=Font(type::caption,dpi);
            badgeFont=Font(type::badge,dpi);
            LayoutControls();
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MEASUREITEM:{auto item=reinterpret_cast<MEASUREITEMSTRUCT*>(lp);if(item->CtlType==ODT_COMBOBOX){item->itemHeight=Scale(hwnd,24);return TRUE;}break;}
        case WM_DRAWITEM: DrawControl(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            auto dc=BeginPaint(hwnd,&ps);
            RECT client{};
            GetClientRect(hwnd,&client);
            const auto dirty=ps.rcPaint;
            if(IsRectEmpty(&dirty)){EndPaint(hwnd,&ps);return 0;}
            const int width=dirty.right-dirty.left,height=dirty.bottom-dirty.top;
            const bool desktopPreview=!hasSelection&&!windowPreview;
            // Compose the captured pixels, mask and feedback before presenting the frame.
            auto buffer=CreateCompatibleDC(dc);
            auto bitmap=CreateCompatibleBitmap(dc,width,height);
            auto old=SelectObject(buffer,bitmap);
            SetViewportOrgEx(buffer,-dirty.left,-dirty.top,nullptr);
            RECT full{0,0,static_cast<LONG>(screen.width),static_cast<LONG>(screen.height)};
            RECT dirtySelection{};
            const auto [subject,canvas,previewBackground]=CapturePlacement();
            const bool drawsSelection=hasSelection&&IntersectRect(&dirtySelection,&canvas,&dirty);
            const bool coversDirty=drawsSelection&&!effectsVisible&&composed.width&&EqualRect(&dirtySelection,&dirty);
            RECT covered{};
            if(windowPreview||(!coversDirty&&(!IntersectRect(&covered,&full,&dirty)||!EqualRect(&covered,&dirty))))
                Fill(buffer,dirty,RGB(19,27,40));
            if(!windowPreview&&!coversDirty){
                DrawCapturePixels(buffer,screen,full,dirty);
                RECT clearArea{};
                if(desktopPreview){
                    auto highlight=dragging?Normal(start,last):hoverSelection;
                    IntersectRect(&clearArea,&highlight,&covered);
                }
                if(!EqualRect(&clearArea,&dirty)){
                    const auto saved=SaveDC(buffer);
                    if(!IsRectEmpty(&clearArea))ExcludeClipRect(buffer,clearArea.left,clearArea.top,clearArea.right,clearArea.bottom);
                    auto tint=CreateCompatibleDC(buffer);auto pixel=CreateCompatibleBitmap(dc,1,1);
                    auto prior=SelectObject(tint,pixel);SetPixelV(tint,0,0,CaptureMask);
                    AlphaBlend(buffer,dirty.left,dirty.top,width,height,tint,0,0,1,1,{AC_SRC_OVER,0,CaptureMaskAlpha,0});
                    SelectObject(tint,prior);DeleteObject(pixel);DeleteDC(tint);
                    RestoreDC(buffer,saved);
                }
            }
            if(drawsSelection) {
                const bool showAlpha=windowPreview||(composed.width&&composed.pixels[3]!=255);
                const bool effects=previewBackground||(effectsVisible&&!selectionDrag);
                DrawCapturePixels(buffer,effects||showAlpha?EffectPreview(effects):composed,canvas,dirtySelection);
            }
            if(hasSelection&&selectedMark>=0&&static_cast<size_t>(selectedMark)<applied&&
                (!editor||EditingStep()||editingMark!=selectedMark)){
                const auto& mark=annotations[selectedMark];
                const auto handles=MarkHandles(mark);
                const auto accent=context.skin==ui::Skin::Minimal?ui::Colors(context).accent:RGB(59,123,248);
                const auto saved=SaveDC(buffer);
                IntersectClipRect(buffer,subject.left,subject.top,subject.right,subject.bottom);
                if(handles.empty()){
                    auto r=MarkSelectionFrame(mark);
                    auto pen=CreatePen(PS_DASH,1,accent);
                    auto oldPen=SelectObject(buffer,pen),oldBrush=SelectObject(buffer,GetStockObject(NULL_BRUSH));
                    SetBkMode(buffer,TRANSPARENT);
                    Rectangle(buffer,r.left,r.top,r.right,r.bottom);
                    SelectObject(buffer,oldBrush);SelectObject(buffer,oldPen);DeleteObject(pen);
                }else for(auto handle:handles){
                    auto p=OverlayPoint(handle);
                    const int half=Scale(overlay,3);
                    RECT grip{p.x-half,p.y-half,p.x+half,p.y+half};
                    Fill(buffer,grip,RGB(255,255,255));
                    auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
                    SetDCBrushColor(buffer,accent);FrameRect(buffer,&grip,brush);
                }
                RestoreDC(buffer,saved);
            }
            DrawSelectionFrame(buffer,hasSelection?subject:dragging?Normal(start,last):hoverSelection,client);
            if(!RangeFeedbackVisible()){
                const auto colors=ui::Colors(context);
                if(!IsRectEmpty(&annotationBar)&&!windowMode){
                    ui::Box(buffer,annotationBar,colors.surface,colors.line,Scale(hwnd,9));
                    if(!IsRectEmpty(&propertyBar))ui::Box(buffer,propertyBar,colors.surface,colors.line,Scale(hwnd,9));
                }
                if(hintVisible||capturePin){
                    ui::Box(buffer,hintBar,HintSurface,HintSurface,Scale(hwnd,7));
                    Text(buffer,CaptureHint(),HintTextBounds(hintBar),type::caption,RGB(255,255,255),HintTextFlags,GetDpiForWindow(hwnd));
                }
            }
            DrawCaptureBadge(buffer,client);
            DrawMagnifier(buffer,client);
            DrawColorFeedback(buffer,client);
            BitBlt(dc,dirty.left,dirty.top,width,height,buffer,dirty.left,dirty.top,SRCCOPY);
            SelectObject(buffer,old);DeleteObject(bitmap);DeleteDC(buffer);
            EndPaint(hwnd,&ps);
            return 0;
        }
        case WM_TIMER:
            if(wp==2){colorFeedback.clear();KillTimer(hwnd,2);InvalidateRect(hwnd,nullptr,FALSE);return 0;}
            if(wp==3&&composePending){
                if(draftPreview&&draft&&draft->tool==Pencil){
                    KillTimer(hwnd,3);composePending=false;PaintDraft();
                }else Compose();
                return 0;
            }
            break;
        case WM_SETCURSOR:if(reinterpret_cast<HWND>(wp)==hwnd&&LOWORD(lp)==HTCLIENT){POINT p{};GetCursorPos(&p);ScreenToClient(hwnd,&p);SetCursor(LoadCursorW(nullptr,CaptureCursor(p)));return TRUE;}break;
        case WM_LBUTTONDBLCLK:{
            if(!hasSelection)return 0;
            CommitText();
            auto p=ImagePoint({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
            for(size_t n=applied;n>0;--n){
                const auto& mark=annotations[n-1];
                if((mark.tool==Step||mark.tool==Label)&&shot::Hit(mark,p,base.width,base.height)){
                    OpenAnnotationEditor(static_cast<int>(n-1));
                    break;
                }
            }
            return 0;
        }
        case WM_LBUTTONDOWN:
            SetFocus(hwnd); CommitText();
            start={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}; rawLast=last=start;
            if(hasSelection&&(Inside(start,annotationBar)||Inside(start,propertyBar))) return 0;
            if(windowMode) { currentMonitor=MonitorFromPoint({start.x+monitorRect.left,start.y+monitorRect.top},MONITOR_DEFAULTTONEAREST);ChooseWindow(start);if(capturePin&&hasSelection)Finish(Op::Image);return 0; }
            if(hasSelection&&selectedMark>=0){auto handle=NearestMarkHandle(ImagePoint(start),annotations[selectedMark]);if(handle>=0){SaveUndo();originalMark=annotations[selectedMark];markHandle=handle;dragging=true;SetCapture(hwnd);return 0;}}
            if(hasSelection&&(resizeEdges=SelectionEdges(start,CapturePlacement().subject))!=0){
                const auto subject=CapturePlacement().subject;
                resizeOffset=EqualRect(&subject,&selection)?POINT{}:POINT{
                    (resizeEdges&1?selection.left:selection.right)-start.x,(resizeEdges&4?selection.top:selection.bottom)-start.y};
                originalSelection=selection;selectionDrag=2;dragging=true;SetCapture(hwnd);SetCursor(LoadCursorW(nullptr,CaptureCursor(start)));return 0;}
            if(hasSelection&&Inside(start,CapturePlacement().subject)) {auto p=ImagePoint(start);for(size_t n=applied;n>0;--n)if(shot::Hit(annotations[n-1],p,base.width,base.height)){selectedMark=static_cast<int>(n-1);tool=annotations[n-1].tool;styles[tool]=annotations[n-1].style;SaveUndo();originalMark=annotations[n-1];movingMark=true;dragging=true;SetCapture(hwnd);RefreshProperties();PositionControls();Compose();return 0;}}
            selectedMark=-1;
            if(hasSelection&&tool==Label&&Inside(start,CapturePlacement().subject)) {
                textPoint=ImagePoint(start);
                OpenAnnotationEditor(-1);
                return 0;
            }
            if(hasSelection&&tool==Select){originalSelection=selection;selectionDrag=Inside(start,CapturePlacement().subject)?1:0;resizeEdges=SelectionEdges(start,CapturePlacement().subject);if(resizeEdges)selectionDrag=2;if(!selectionDrag){hasSelection=false;annotations.clear();applied=0;}}
            if(!hasSelection||Inside(start,CapturePlacement().subject)||selectionDrag==2) { dragging=true; SetCapture(hwnd);if(hasSelection&&tool!=Select){draft=Annotation{tool,ImagePoint(start),ImagePoint(start),{}};draft->style=styles[tool];if(tool==Pencil||tool==Mosaic)draft->points.push_back(draft->a);if(tool==Step){int number=0;for(size_t i=0;i<applied;++i)if(annotations[i].tool==Step)number=std::max(number,annotations[i].number);draft->number=number+1;
                    auto badge=shot::Bounds(*draft);
                    LONG textRoom=8+draft->style.size+2;
                    LONG shift=std::max(0L,badge.right+textRoom-static_cast<LONG>(base.width));
                    shot::Move(*draft,-std::min(shift,draft->a.x),0);
                }Compose();} } return 0;
        case WM_MOUSEMOVE:
            hoverPoint={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            SetCursor(LoadCursorW(nullptr,CaptureCursor(hoverPoint)));
            if(!editor&&GetFocus()!=hwnd)SetFocus(hwnd);
            if(!dragging){
                const auto before=hoverSelection;
                if(!hasSelection&&!windowPreview)UpdateHoverSelection();
                if(!EqualRect(&before,&hoverSelection)){
                    InvalidateRect(hwnd,&before,FALSE);
                    InvalidateRect(hwnd,&hoverSelection,FALSE);
                    InvalidateCaptureBadge(before);
                    InvalidateCaptureBadge(hoverSelection);
                }else if(!capturePin)InvalidateCaptureBadge(hasSelection?CapturePlacement().canvas:hoverSelection);
            }
            if(dragging) {
                const bool hadRangeFeedback=RangeFeedbackVisible();
                auto bounds=hasSelection&&!selectionDrag?CapturePlacement().subject:RECT{0,0,static_cast<LONG>(screen.width),static_cast<LONG>(screen.height)};
                last={std::clamp<LONG>(hoverPoint.x,bounds.left,bounds.right),std::clamp<LONG>(hoverPoint.y,bounds.top,bounds.bottom)};
                rawLast=last;
                if(hadRangeFeedback!=RangeFeedbackVisible())PositionControls();
                if(markHandle>=0&&selectedMark>=0){
                    auto p=ImagePoint(last);
                    auto& a=annotations[selectedMark];
                    a=originalMark;
                    if(a.tool==Line||a.tool==Arrow){
                        const POINT anchor=markHandle==0?a.b:a.a;
                        if(p.x!=anchor.x||p.y!=anchor.y){if(markHandle==0)a.a=p;else a.b=p;}
                    }
                    else{
                        auto r=ResizeMarkBounds(shot::Bounds(originalMark),markHandle,p,(wp&MK_SHIFT)!=0);
                        a.a={r.left,r.top};a.b={r.right,r.bottom};
                    }
                    annotations.resize(applied);ScheduleCompose();return 0;
                }
                if(selectionDrag){auto r=originalSelection;if(selectionDrag==1){LONG dx=std::clamp<LONG>(last.x-start.x,-r.left,screen.width-r.right),dy=std::clamp<LONG>(last.y-start.y,-r.top,screen.height-r.bottom);OffsetRect(&r,dx,dy);}else{if(resizeEdges&1)r.left=last.x+resizeOffset.x;if(resizeEdges&2)r.right=last.x+resizeOffset.x;if(resizeEdges&4)r.top=last.y+resizeOffset.y;if(resizeEdges&8)r.bottom=last.y+resizeOffset.y;r=Normal({r.left,r.top},{r.right,r.bottom});}if(r.right-r.left>=2&&r.bottom-r.top>=2){if(!EqualRect(&r,&selection))ClearCompositionWindow();selection=r;PositionControls();ScheduleCompose();}return 0;}
                if(movingMark&&selectedMark>=0){auto from=ImagePoint(start),to=ImagePoint(last);auto r=shot::Bounds(originalMark);if(originalMark.tool==Step)r.right+=8+originalMark.style.size+2;LONG dx=std::clamp<LONG>(to.x-from.x,-r.left,std::max<LONG>(-r.left,base.width-r.right)),dy=std::clamp<LONG>(to.y-from.y,-r.top,std::max<LONG>(-r.top,base.height-r.bottom));annotations[selectedMark]=originalMark;shot::Move(annotations[selectedMark],dx,dy);annotations.resize(applied);ScheduleCompose();}
                else if(draft){if((tool==RectTool||tool==OvalTool||tool==Highlight)&&(wp&MK_SHIFT)){LONG size=std::min(std::abs(last.x-start.x),std::abs(last.y-start.y));last={start.x+(last.x<start.x?-size:size),start.y+(last.y<start.y?-size:size)};}draft->b=ImagePoint(last);if(tool==Pencil||tool==Mosaic)ExtendBrush(*draft,draft->b);
                    // Keep every input sample, but paint a growing pencil stroke at most once per frame.
                    if(draftPreview&&tool==Pencil&&draft->points.size()>3)ScheduleCompose();
                    else if(draftPreview)PaintDraft();else Compose();
                }else InvalidateRect(hwnd,nullptr,FALSE);
            }return 0;
        case WM_LBUTTONUP:
            if(dragging){dragging=false;ReleaseCapture();if(markHandle>=0){markHandle=-1;Compose();return 0;}if(selectionDrag){base=CropCaptureSelection(selection);selectionDrag=0;PositionControls();Compose();return 0;}if(!hasSelection&&std::hypot(double(last.x-start.x),double(last.y-start.y))<3){SelectArea(hoverSelection,true);}if(movingMark){movingMark=false;Compose();return 0;}if(draft){if(draft->tool==Pencil){const auto subject=CapturePlacement().subject;draft->b=ImagePoint({std::clamp<LONG>(GET_X_LPARAM(lp),subject.left,subject.right),std::clamp<LONG>(GET_Y_LPARAM(lp),subject.top,subject.bottom)});ExtendBrush(*draft,draft->b);}auto a=std::move(*draft);draft.reset();bool step=a.tool==Step;Add(std::move(a));if(step)OpenAnnotationEditor(selectedMark);}else if(!hasSelection){SelectArea(Normal(start,last));if(!hasSelection)PositionControls();}if(capturePin&&hasSelection){Finish(Op::Image);return 0;}InvalidateRect(hwnd,nullptr,FALSE);}return 0;
        case WM_RBUTTONDOWN: CommitText();SendMessageW(hwnd,WM_COMMAND,100,0);return 0;
        case WM_HSCROLL:{auto c=reinterpret_cast<HWND>(lp);int id=GetDlgCtrlID(c),v=static_cast<int>(SendMessageW(c,TBM_GETPOS,0,0));if(id==220){cornerRadius=v;effectPreview={};SetDlgItemInt(hwnd,320,v,FALSE);SaveStyles();InvalidateRect(hwnd,nullptr,FALSE);return 0;}if(id==200)styles[tool].size=v;if(id==201)styles[tool].opacity=v;if(id==206)styles[tool].strength=v;SetDlgItemInt(hwnd,id+100,v,FALSE);ApplyStyle();return 0;}
        case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:case WM_CTLCOLORBTN:{
            auto dc=reinterpret_cast<HDC>(wp);auto colors=ui::Colors(context);
            if(editor&&reinterpret_cast<HWND>(lp)==editor){
                const auto& style=editingMark>=0?annotations[editingMark].style:styles[Label];
                colors.ink=style.color;
                if(!EditingStep()&&style.textStyle==1)colors.surface=style.effectColor;
            }
            if(msg==WM_CTLCOLORSTATIC&&GetDlgCtrlID(reinterpret_cast<HWND>(lp))>=300)colors.ink=colors.secondary;
            SetTextColor(dc,colors.ink);SetBkColor(dc,colors.surface);SetDCBrushColor(dc,colors.surface);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_COMMAND: {
            if(editor&&reinterpret_cast<HWND>(lp)==editor&&HIWORD(wp)==EN_CHANGE){UpdateAnnotationText();return 0;}
            if(HIWORD(wp)!=BN_CLICKED&&HIWORD(wp)!=CBN_SELCHANGE) return 0;
            int propertyID=LOWORD(wp);
            if(propertyID==202||propertyID==211){ChooseAnnotationColor(hwnd,propertyID);return 0;}
            if(propertyID==222){
                const bool enabled=IsDlgButtonChecked(hwnd,222)==BST_CHECKED;
                try{
                    if(enabled){
                        if(!captureBackground.width&&!captureColor)
                            throw std::runtime_error(context.english?"Choose an image or a solid color in screenshot settings first.":"请先在截图设置中选择背景图片或纯色。");
                        LoadCompositionWindow();
                    }
                    useBackground=enabled;
                    SaveStyles();
                }catch(...){
                    useBackground=!enabled;
                    CheckDlgButton(hwnd,222,useBackground?BST_CHECKED:BST_UNCHECKED);
                    throw;
                }
                effectPreview={};PositionControls();InvalidateRect(hwnd,nullptr,FALSE);SetFocus(hwnd);return 0;
            }
            if(propertyID>=200){auto& style=styles[tool];if(propertyID==203)style.filled=IsDlgButtonChecked(hwnd,203)==BST_CHECKED;if(propertyID==204)style.rounded=IsDlgButtonChecked(hwnd,204)==BST_CHECKED;if(propertyID==207)style.region=IsDlgButtonChecked(hwnd,207)==BST_CHECKED;if(propertyID==205)style.effect=static_cast<int>(SendDlgItemMessageW(hwnd,205,CB_GETCURSEL,0,0))+(tool==Mosaic?1:0);if(propertyID==208)style.ellipse=SendDlgItemMessageW(hwnd,208,CB_GETCURSEL,0,0)==1;if(propertyID==209){int i=static_cast<int>(SendDlgItemMessageW(hwnd,209,CB_GETCURSEL,0,0));style.font=i==2?L"Consolas":i==1?L"Microsoft YaHei":L"Segoe UI";}if(propertyID==210)style.textStyle=static_cast<int>(SendDlgItemMessageW(hwnd,210,CB_GETCURSEL,0,0));if(propertyID==221){cornerRadius=SettingInt(captureSettings,"cornerRadius",0,0,200);RefreshProperties();PositionControls();}ApplyStyle();SetFocus(hwnd);return 0;}
            CommitText(); int id=LOWORD(wp);
            if(id==100) {ClearCompositionWindow();selectedMark=-1;draft.reset();selectionDrag=0; if(windowPreview) { ShowWindow(hwnd,SW_HIDE); DwmFlush(); Snapshot(currentMonitor); ShowWindow(hwnd,SW_SHOW); } hasSelection=false; base={}; composed={};effectPreview={}; tool=Select; windowMode=false;RefreshProperties(); }
            for(auto& button:toolButtons)if(id==button.id)ChooseTool(button.tool);
            if(id==119)OpenResults();
            if(id==121)StartScroll();
            if(id==125){hintVisible=false;SaveStyles();}
            if(id==122){effectsVisible=!effectsVisible;effectPreview={};RefreshProperties();}
            if(id==123&&selectedMark>=0){SaveUndo();annotations.erase(annotations.begin()+selectedMark);--applied;annotations.resize(applied);selectedMark=-1;Compose();}
            if(id==105&&!undoStates.empty()){redoStates.emplace_back(annotations.begin(),annotations.begin()+applied);annotations=std::move(undoStates.back());undoStates.pop_back();applied=annotations.size();selectedMark=-1;Compose();}
            if(id==106&&!redoStates.empty()){undoStates.emplace_back(annotations.begin(),annotations.begin()+applied);annotations=std::move(redoStates.back());redoStates.pop_back();applied=annotations.size();selectedMark=-1;Compose();}
            if(id==107&&hasSelection) {
                if(!CopyCapturePng(hwnd,OutputImage()))
                    throw std::runtime_error(context.english?"The clipboard is unavailable. Please try again.":"剪贴板不可用，请重试。");
                Finish(Op::Copy);
            }
            if(id==108&&hasSelection){
                auto path=ChooseCaptureDestination(hwnd);
                if(!path.empty()){
                    SaveCapturePng(OutputImage(),path);
                    if(!settingsRoot.empty()){
                        try{
                            auto values=ReadLightAppSettings(settingsRoot,settingsID);
                            values["lastSaveDirectory"]=Utf8(path.parent_path().wstring());
                            SaveLightAppSettings(settingsRoot,settingsID,values);
                        }catch(const std::exception& error){
                            ui::ConfirmReminder(scrollToolbar?scrollToolbar:hwnd,
                                {{L"截图已保存",L"图片已保存，但无法记住此次保存目录。",Wide(error.what()),L"",L"完成"},
                                 {L"Screenshot saved",L"The image was saved, but its folder could not be remembered.",Wide(error.what()),L"",L"Done"}},context);
                        }
                    }
                    Finish(Op::Saved);
                }
            }
            if(id==109&&hasSelection) Finish(Op::Image);
            if(id==110) Finish(Op::Cancel);
            if(!finishing&&!resultWindow&&!scrollToolbar) { PositionControls(); for(auto control:controls) InvalidateRect(control,nullptr,FALSE); SetFocus(hwnd); InvalidateRect(hwnd,nullptr,FALSE); } return 0;
        }
        case CommitTextMessage: CommitText(wp!=0); SetFocus(hwnd); return 0;
        case WM_KEYUP:if(wp==VK_SHIFT&&(draft||markHandle>=0)){SendMessageW(hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(rawLast.x,rawLast.y));return 0;}break;
        case WM_KEYDOWN:
            if(wp==VK_SHIFT&&(draft||markHandle>=0)){SendMessageW(hwnd,WM_MOUSEMOVE,MK_LBUTTON|MK_SHIFT,MAKELPARAM(rawLast.x,rawLast.y));return 0;}
            if((wp=='R'||wp=='H')&&!capturePin&&!editor&&GetKeyState(VK_CONTROL)>=0&&GetKeyState(VK_MENU)>=0&&GetKeyState(VK_LWIN)>=0&&GetKeyState(VK_RWIN)>=0){auto value=SampleColor(wp=='H');if(!value.empty()){if(!CopyColorValue(hwnd,value))throw std::runtime_error("Clipboard unavailable");colorFeedback=value;SetTimer(hwnd,2,2000,nullptr);InvalidateRect(hwnd,nullptr,FALSE);UpdateWindow(hwnd);}return 0;}
            if(wp==VK_DELETE)SendMessageW(hwnd,WM_COMMAND,123,0);
            if(wp=='O'&&!capturePin&&!editor&&!dragging&&GetKeyState(VK_MENU)>=0&&GetKeyState(VK_LWIN)>=0&&GetKeyState(VK_RWIN)>=0){OpenResults();return 0;}
            if(wp=='9')ChooseTool(Highlight);
            if(wp=='S'&&!capturePin&&!editor&&!dragging&&GetKeyState(VK_MENU)>=0&&GetKeyState(VK_LWIN)>=0&&GetKeyState(VK_RWIN)>=0){StartScroll();return 0;}
            if(wp==VK_ESCAPE) {if(selectionDrag){selection=originalSelection;base=CropCaptureSelection(selection);selectionDrag=0;dragging=false;ReleaseCapture();PositionControls();Compose();}else if(effectsVisible){effectsVisible=false;effectPreview={};RefreshProperties();PositionControls();InvalidateRect(hwnd,nullptr,FALSE);}else Finish(Op::Cancel);}
            if(wp==VK_RETURN) SendMessageW(hwnd,WM_COMMAND,capturePin?109:107,0);
            if(wp=='P') SendMessageW(hwnd,WM_COMMAND,109,0);
            if(wp=='Z'&&GetKeyState(VK_CONTROL)<0) SendMessageW(hwnd,WM_COMMAND,GetKeyState(VK_SHIFT)<0?106:105,0);
            if(wp=='Y'&&GetKeyState(VK_CONTROL)<0) SendMessageW(hwnd,WM_COMMAND,106,0);
            if(wp=='F') { if(windowPreview) { ShowWindow(hwnd,SW_HIDE); DwmFlush(); Snapshot(currentMonitor); ShowWindow(hwnd,SW_SHOW); } windowMode=false; {auto area=MonitorRect(currentMonitor);OffsetRect(&area,-monitorRect.left,-monitorRect.top);SelectArea(area);} }
            if(wp=='W') { windowMode=true; PositionControls(); InvalidateRect(hwnd,nullptr,FALSE); }
            if(wp==VK_TAB) {
                std::vector<HMONITOR> monitors;
                EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR m,HDC,LPRECT,LPARAM data)->BOOL { reinterpret_cast<std::vector<HMONITOR>*>(data)->push_back(m); return TRUE; },reinterpret_cast<LPARAM>(&monitors));
                auto found=std::find(monitors.begin(),monitors.end(),currentMonitor); auto index=static_cast<size_t>(found-monitors.begin());
                ShowWindow(hwnd,SW_HIDE); DwmFlush(); Snapshot(monitors[(index+1)%monitors.size()]);auto area=MonitorRect(currentMonitor);POINT center{(area.left+area.right)/2,(area.top+area.bottom)/2};SetCursorPos(center.x,center.y);hoverSelection=area;OffsetRect(&hoverSelection,-monitorRect.left,-monitorRect.top);
                SetWindowPos(hwnd,HWND_TOPMOST,monitorRect.left,monitorRect.top,monitorRect.right-monitorRect.left,monitorRect.bottom-monitorRect.top,0); PositionControls(); ShowWindow(hwnd,SW_SHOW); SetFocus(hwnd); InvalidateRect(hwnd,nullptr,FALSE);
            } return 0;
        case WM_CLOSE: Finish(Op::Cancel); return 0;
        case WM_DESTROY:
            ClearCompositionWindow();CloseResults();StopScroll();
            if(endpoint&&!usageID.empty()){try{endpoint->Usage(usageID,false);}catch(...){}usageID.clear();}
            for(auto font:{&uiFont,&captionFont,&badgeFont})if(*font)DeleteObject(std::exchange(*font,nullptr));
            overlay=nullptr;editor=nullptr;editingMark=-1;if(editorFont){DeleteObject(editorFont);editorFont=nullptr;}controls.clear();propertyControls.clear();tooltip=nullptr;draft.reset();selectedMark=-1;screen={};base={};composed={};effectPreview={};draftBacking={};draftBounds={};composePending=draftPreview=false;labelBacking={};labelBackingBounds={};annotations.clear();
            if(!stopping){RestoreCapturePins();if(!capturePins.empty())SetForegroundWindow(capturePins.back());}
            if(!endpoint)PostQuitMessage(0);return 0;
        }
    } catch(const std::exception& error) {
        if(scrollToolbar)scrollSuspended=true;
        ui::ConfirmReminder(scrollToolbar?scrollToolbar:hwnd,
            {{L"截图未完成",Wide(error.what()),L"选区仍保留，可重试或取消。",L"",L"返回"},
             {L"Capture incomplete",Wide(error.what()),L"The selection is kept. Retry or cancel.",L"",L"Back"}},context);
        scrollSuspended=false;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void StartOverlay(uint32_t mode){
    const bool hideCaptureWindows=capturePinFeedback||!capturePins.empty();
    if(capturePinFeedback)DestroyWindow(capturePinFeedback);
    for(auto window:capturePins)ShowWindow(window,SW_HIDE);
    if(hideCaptureWindows)DwmFlush();
    POINT point{};
    GetCursorPos(&point);
    auto displays=CaptureDisplays(monitorRect);
    auto capture=std::async(std::launch::async,[displays=std::move(displays),bounds=monitorRect]{
        ComApartment apartment;
        return CaptureDesktop(displays,bounds);
    });
    LoadCaptureSettings();
    toolbarOrigin={-1,-1};effectsVisible=false;selectionDrag=0;selectedMark=-1;hoverSelection={};colorFeedback.clear();awaitingHostClose=false;finishing=false;dragging=false;
    ResetSnapshot(MonitorFromPoint(point,MONITOR_DEFAULTTOPRIMARY));
    auto hwnd=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,L"ZboxScreenshot",context.english?L"Screenshot · ZBox":L"屏幕截图 · ZBox",WS_POPUP,monitorRect.left,monitorRect.top,monitorRect.right-monitorRect.left,monitorRect.bottom-monitorRect.top,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);Check(hwnd!=nullptr,"Screenshot overlay");
    screen=capture.get();
    RefreshCaptureFrames();
    hoverPoint={point.x-monitorRect.left,point.y-monitorRect.top};
    UpdateHoverSelection();
    if(mode==static_cast<uint32_t>(CaptureMode::Monitor)){auto area=MonitorRect(currentMonitor);OffsetRect(&area,-monitorRect.left,-monitorRect.top);SelectArea(area);}
    windowMode=mode==static_cast<uint32_t>(CaptureMode::Window);PositionControls();ShowWindow(hwnd,SW_SHOW);SetForegroundWindow(hwnd);UpdateWindow(hwnd);DwmFlush();usageID=captureRequest->id;endpoint->Usage(usageID,true);endpoint->Event(*captureRequest,"overlay.ready");
}
LRESULT CALLBACK ControllerProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==NativeRequest){auto message=endpoint->Take(lp);try{
        if(message->action=="context"){context=ui::ContextFromValues(message->values);auto root=message->values.find("dataRoot");if(root!=message->values.end()){settingsRoot=Wide(root->second);settingsID=capturePin?"official.capture-pin":"official.screenshot";LoadCaptureSettings();}auto reminder=message->values.find("closeReminder");closeReminder=reminder!=message->values.end()&&reminder->second=="true";auto icon=ui::ManifestIcon(ReadOwnNativeManifest(),context);if(!icon.empty())ui::UseLightAppIcon(ExeDirectory()/icon);if(resultWindow)ThemeResults();if(overlay){ui::ThemeWindow(overlay,context);RefreshProperties();PositionControls();ui::ApplyLightAppIcon(overlay,context);for(auto control:controls)InvalidateRect(control,nullptr,TRUE);InvalidateRect(overlay,nullptr,FALSE);}UpdateScrollControls();if(scrollPreview)RedrawWindow(scrollPreview,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
            for(auto pin:capturePins)InvalidateRect(pin,nullptr,FALSE);
            if(capturePinFeedback)InvalidateRect(capturePinFeedback,nullptr,FALSE);
            return 0;}
        if(message->action=="prepareClose"){
            bool allowed=!overlay&&!captureRequest&&!resultMapping;
            if(allowed&&!capturePins.empty()&&closeReminder)allowed=ui::ConfirmReminder(capturePins.back(),{{L"关闭提醒",L"关闭后将移除当前贴图。",L"原始图片不会被删除。",L"关闭贴图",L"保留贴图"},{L"Close reminder",L"Closing removes the displayed images.",L"Original files will be kept.",L"Close images",L"Keep images"}},context);
            endpoint->PreparedClose(*message,allowed);return 0;
        }
        if(message->action=="stop"){if(endpoint->Reply(*message))DestroyWindow(hwnd);return 0;}
        if(message->action=="image.ack"){if(!resultMapping)throw std::runtime_error("no_image_pending");resultMapping.reset();endpoint->Reply(*message);return 0;}
        if(overlay||captureRequest||resultMapping)throw std::runtime_error("capture_busy");
        uint32_t mode=static_cast<uint32_t>(CaptureMode::Region);auto field=message->values.find("mode");if(field!=message->values.end()){if(field->second=="window")mode=static_cast<uint32_t>(CaptureMode::Window);else if(field->second=="monitor")mode=static_cast<uint32_t>(CaptureMode::Monitor);else if(field->second!="region")throw std::runtime_error("invalid_capture_mode");}
        if(message->action!="open"&&message->action!="capture")throw std::runtime_error("unsupported_capture_action");
        captureRequest=*message;StartOverlay(mode);
    }catch(const std::exception& error){if(captureRequest&&captureRequest->id==message->id){captureRequest.reset();if(overlay)DestroyWindow(overlay);else RestoreCapturePins();awaitingHostClose=capturePins.empty();}endpoint->Reject(*message,"capture_failed",error.what());}return 0;}
    if(msg==CapturePinIdle){if(!awaitingHostClose&&!overlay&&!captureRequest&&capturePins.empty())DestroyWindow(hwnd);return 0;}
    if(msg==ParentClosed){DestroyWindow(hwnd);return 0;}
    if(msg==WM_DESTROY){stopping=true;if(overlay)DestroyWindow(overlay);while(!capturePins.empty())DestroyWindow(capturePins.back());resultMapping.reset();PostQuitMessage(0);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    try {
        ComApartment com;
        INITCOMMONCONTROLSEX common{sizeof(common),ICC_BAR_CLASSES|ICC_WIN95_CLASSES};InitCommonControlsEx(&common);
        if(NativeEndpoint::Requested()){
            auto iconManifest=ReadOwnNativeManifest();if(iconManifest.icon)ui::UseLightAppIcon(ExeDirectory()/Wide(*iconManifest.icon));
            WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=OverlayProc;cls.lpszClassName=L"ZboxScreenshot";cls.style=CS_DBLCLKS;cls.hCursor=LoadCursorW(nullptr,IDC_CROSS);cls.hIcon=ui::AppIcon();RegisterClassW(&cls);
            cls.lpfnWndProc=ControllerProc;cls.lpszClassName=L"zBox.ScreenshotController";RegisterClassW(&cls);controller=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,nullptr);Check(controller!=nullptr,"Screenshot controller");
            cls.lpfnWndProc=CapturePinProc;cls.lpszClassName=L"zBox.CapturePin";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
            cls.lpfnWndProc=CapturePinFeedbackProc;cls.lpszClassName=L"zBox.CapturePinFeedback";RegisterClassW(&cls);
            auto manifest=ReadOwnNativeManifest();capturePin=manifest.id=="official.capture-pin";endpoint=std::make_unique<NativeEndpoint>(controller,NativeRequest,ParentClosed,manifest);auto result=MessageLoop();endpoint.reset();ui::ClearImages();return result;
        }
        channel=ConnectPipe(Argument(L"--pipe")); Message ready; ready.code=GetCurrentProcessId(); channel.Send(ready);
        request=channel.Receive();
        if(request.op==Op::Exit) { Message ack; ack.op=Op::Ack; ack.request=request.request; channel.Send(ack); return 0; }
        if(request.op==Op::TestCapture) {
            POINT point{request.x,request.y}; auto monitor=MonitorFromPoint(point,MONITOR_DEFAULTTOPRIMARY); auto rect=MonitorRect(monitor);
            Image crop;
            if(request.mode==static_cast<uint32_t>(CaptureMode::Window)) {
                WindowHit hit{point,nullptr}; EnumWindows(FindWindowAt,reinterpret_cast<LPARAM>(&hit));
                if(!hit.target) throw std::runtime_error("No window at fixture point");
                crop=CaptureWindow(hit.target);
            } else {
                auto image=CaptureMonitor(monitor); crop=Crop(image,{request.x-rect.left,request.y-rect.top,request.x-rect.left+static_cast<LONG>(request.width),request.y-rect.top+static_cast<LONG>(request.height)});
            }
            auto shared=ShareImage(crop); Message result; result.op=Op::Image; result.request=request.request; result.width=crop.width; result.height=crop.height; result.handle=reinterpret_cast<uint64_t>(shared.get());
            channel.Send(result); auto ack=channel.Receive(15000); if(ack.op!=Op::Ack||ack.request!=result.request) return 2; return 0;
        }
        if(request.op!=Op::Capture) throw std::runtime_error("Unsupported screenshot action");
        POINT point{}; GetCursorPos(&point); Snapshot(MonitorFromPoint(point,MONITOR_DEFAULTTOPRIMARY));hoverPoint={point.x-monitorRect.left,point.y-monitorRect.top};UpdateHoverSelection();
        WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=OverlayProc; cls.lpszClassName=L"ZboxScreenshot";cls.style=CS_DBLCLKS; cls.hCursor=LoadCursorW(nullptr,IDC_CROSS); cls.hIcon=ui::AppIcon(); RegisterClassW(&cls);
        auto hwnd=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,cls.lpszClassName,L"截图 · ZBox",WS_POPUP,monitorRect.left,monitorRect.top,monitorRect.right-monitorRect.left,monitorRect.bottom-monitorRect.top,nullptr,nullptr,instance,nullptr);
        Check(hwnd!=nullptr,"Screenshot overlay");
        if(request.mode==static_cast<uint32_t>(CaptureMode::Monitor)) {auto area=MonitorRect(currentMonitor);OffsetRect(&area,-monitorRect.left,-monitorRect.top);SelectArea(area);}
        windowMode=request.mode==static_cast<uint32_t>(CaptureMode::Window);
        PositionControls();
        ShowWindow(hwnd,SW_SHOW); SetForegroundWindow(hwnd); auto exit=MessageLoop(); ui::ClearImages(); return exit;
    } catch(const std::exception& error) {
        if(channel) { try { channel.Send(Failure(request.request,error)); } catch(...) {} }
        else ui::ConfirmReminder(nullptr,{{L"截图未能启动",Wide(error.what()),L"",L"",L"返回"},{L"Capture could not start",Wide(error.what()),L"",L"",L"Back"}},context);return 1;
    }
}
