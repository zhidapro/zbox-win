HWND scrollToolbar{},scrollPreview{},scrollFrame{},scrollTooltip{};
struct ScrollRegion {HMONITOR monitor;RECT region;POINT offset;};
struct ScrollDisplay {
    ScrollRegion target;
    std::unique_ptr<MonitorRegionCapture> capture;
    Image latest;
};
struct ScrollSource {
    Handle cancel{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::vector<ScrollDisplay> displays;
    LONG width,height;
};
struct ScrollWork {
    Image frame;
    shot::Stitcher::Match match{shot::Stitcher::Unchanged};
    std::wstring error;
    std::atomic_bool done=false;
    bool baseline=false,output=false;
};
std::shared_ptr<ScrollSource> scrollSource;
std::shared_ptr<ScrollWork> scrollWork;
UINT_PTR scrollGeneration=0;
constexpr UINT ScrollSampleDone=WM_APP+8;
bool scrollOutputReady=false;
std::vector<ScrollRegion> scrollRegions;
bool scrollSampling=false,scrollHasLiveFrame=false,scrollSuspended=false;
int stillFrames=0,unmatchedFrames=0,scrollOffset=0,pendingScrollAction=0;
constexpr UINT_PTR ScrollSampleTimer=1,ScrollOutputTimer=3;
constexpr UINT ScrollSampleInterval=300,ScrollWheelSettleInterval=750,ScrollSettleInterval=180;
HHOOK scrollEscape{};
std::wstring scrollStatus;
const int scrollActions[]={130,119,131,108,107};
const wchar_t* ScrollTitle(int id){switch(id){case 130:return autoScroll?(context.english?L"Pause auto scroll":L"暂停自动滚轮"):(context.english?L"Auto scroll":L"自动滚轮");case 119:return context.english?L"Recognize text":L"文字识别";case 131:return context.english?L"Back to annotation":L"返回标注";case 108:return context.english?L"Save capture":L"保存截图";default:return context.english?L"Copy and finish":L"完成并复制";}}
void UpdateScrollControls(){if(!scrollToolbar)return;for(int id:scrollActions){auto button=GetDlgItem(scrollToolbar,id);SetWindowTextW(button,ScrollTitle(id));TOOLINFOW tip{sizeof(tip)};tip.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tip.hwnd=scrollToolbar;tip.uId=reinterpret_cast<UINT_PTR>(button);tip.lpszText=const_cast<wchar_t*>(ScrollTitle(id));if(scrollTooltip)SendMessageW(scrollTooltip,TTM_UPDATETIPTEXTW,0,reinterpret_cast<LPARAM>(&tip));}RedrawWindow(scrollToolbar,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);}
void CreateScrollButtons(){
    scrollTooltip=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP,0,0,0,0,scrollToolbar,nullptr,GetModuleHandleW(nullptr),nullptr);
    SendMessageW(scrollTooltip,WM_SETFONT,reinterpret_cast<WPARAM>(captionFont),FALSE);
    SendMessageW(scrollTooltip,TTM_SETMAXTIPWIDTH,0,Scale(scrollToolbar,300));
    int x=7;for(int id:scrollActions){auto button=Button(scrollToolbar,id,ScrollTitle(id),x,7,34,34,BS_OWNERDRAW);SendMessageW(button,WM_SETFONT,reinterpret_cast<WPARAM>(uiFont),TRUE);TOOLINFOW tip{sizeof(tip)};tip.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tip.hwnd=scrollToolbar;tip.uId=reinterpret_cast<UINT_PTR>(button);tip.lpszText=const_cast<wchar_t*>(ScrollTitle(id));SendMessageW(scrollTooltip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tip));x+=39;if(id==130||id==119)x+=6;}
    UpdateScrollControls();
}
void CancelScrollSample(){
    ++scrollGeneration;
    if(scrollSource)SetEvent(scrollSource->cancel.get());
    scrollSource.reset();scrollWork.reset();scrollSampling=false;
}
void SetScrollVisible(bool visible){
    if(!scrollToolbar)return;
    scrollSuspended=!visible;
    if(!visible){KillTimer(scrollToolbar,ScrollSampleTimer);CancelScrollSample();}
    ShowWindow(scrollFrame,visible?SW_SHOWNOACTIVATE:SW_HIDE);
    ShowWindow(scrollPreview,visible?SW_SHOWNOACTIVATE:SW_HIDE);
    ShowWindow(scrollToolbar,visible?SW_SHOW:SW_HIDE);
    if(visible&&!pendingScrollAction)SetTimer(scrollToolbar,ScrollSampleTimer,scrollHasLiveFrame?ScrollSampleInterval:25,nullptr);
}
void StopScroll(){
    autoScroll=false;
    scrollHasLiveFrame=false;
    scrollSuspended=scrollOutputReady=false;
    CancelScrollSample();
    stillFrames=unmatchedFrames=scrollOffset=pendingScrollAction=0;
    if(scrollTooltip)DestroyWindow(scrollTooltip);
    if(scrollToolbar)DestroyWindow(scrollToolbar);
    if(scrollPreview)DestroyWindow(scrollPreview);
    if(scrollFrame)DestroyWindow(scrollFrame);
    scrollTooltip=scrollToolbar=scrollPreview=scrollFrame=nullptr;
    if(scrollEscape){UnhookWindowsHookEx(scrollEscape);scrollEscape=nullptr;}
    effectPreview={};
    stitcher.reset();
    scrollRegions.clear();
}
LRESULT CALLBACK ScrollEscape(int code,WPARAM wp,LPARAM lp){
    if(!scrollSuspended&&code==HC_ACTION&&(wp==WM_KEYDOWN||wp==WM_SYSKEYDOWN)&&
        reinterpret_cast<KBDLLHOOKSTRUCT*>(lp)->vkCode==VK_ESCAPE){
        PostMessageW(overlay,WM_CLOSE,0,0);
        return 1;
    }
    return CallNextHookEx(scrollEscape,code,wp,lp);
}
std::optional<Image> ScrollFrame(ScrollSource& source){
    for(auto& display:source.displays){
        if(WaitForSingleObject(source.cancel.get(),0)==WAIT_OBJECT_0)return std::nullopt;
        if(!display.capture)display.capture=std::make_unique<MonitorRegionCapture>(display.target.monitor,display.target.region);
    }
    if(source.displays.size()==1){
        auto& display=source.displays.front();
        if(display.target.region.right-display.target.region.left==source.width&&display.target.region.bottom-display.target.region.top==source.height)
            return display.capture->Sample(source.cancel.get());
    }
    bool changed=false;
    for(auto& display:source.displays){
        if(auto part=display.capture->Sample(source.cancel.get())){display.latest=std::move(*part);changed=true;}
    }
    if(!changed||WaitForSingleObject(source.cancel.get(),0)==WAIT_OBJECT_0)return std::nullopt;
    Image frame(source.width,source.height);
    for(const auto& display:source.displays){
        const auto& part=display.latest;
        for(uint32_t y=0;y<part.height;++y)
            memcpy(frame.pixels.data()+((size_t(display.target.offset.y)+y)*frame.width+display.target.offset.x)*4,
                   part.pixels.data()+size_t(y)*part.width*4,part.width*4);
    }
    return frame;
}
RECT ScrollPreviewViewport(HWND hwnd){
    RECT r{};
    GetClientRect(hwnd,&r);
    const int inset=Scale(hwnd,14);
    auto dc=GetDC(hwnd);
    auto font=Font(type::caption,GetDpiForWindow(hwnd));
    auto old=SelectObject(dc,font);
    RECT status{inset,0,r.right-inset,0};
    DrawTextW(dc,scrollStatus.c_str(),-1,&status,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
    SelectObject(dc,old);DeleteObject(font);ReleaseDC(hwnd,dc);
    const auto top=std::max<LONG>(Scale(hwnd,87),Scale(hwnd,48)+status.bottom);
    return {inset,top,r.right-inset,r.bottom-inset};
}
int ScrollPreviewLimit(HWND hwnd){
    if(!stitcher)return 0;
    const auto r=ScrollPreviewViewport(hwnd);
    const auto& image=stitcher->ImageResult();
    return std::max<LONG>(0,MulDiv(image.height,r.right-r.left,image.width)-(r.bottom-r.top));
}
void PostScrollWheel(bool fullNotch=false){
    autoScroll=false;
    POINT point{monitorRect.left+(selection.left+selection.right)/2,monitorRect.top+(selection.top+selection.bottom)/2};
    auto target=WindowFromPoint(point);
    if(target){
        const auto root=GetAncestor(target,GA_ROOT);
        if(root!=scrollToolbar&&root!=scrollPreview&&root!=scrollFrame&&root!=overlay){
            SetForegroundWindow(root);
            SetCursorPos(point.x,point.y);
            INPUT input{};
            input.type=INPUT_MOUSE;
            input.mi.dwFlags=MOUSEEVENTF_WHEEL;
            input.mi.mouseData=static_cast<DWORD>(fullNotch?-WHEEL_DELTA:-WHEEL_DELTA/2);
            autoScroll=SendInput(1,&input,sizeof(input))==1;
        }
    }
    // Let smooth scrolling and entry animations finish before sampling the next overlap.
    if(autoScroll)SetTimer(scrollToolbar,ScrollSampleTimer,ScrollWheelSettleInterval,nullptr);
    else scrollStatus=context.english?L"Auto scroll is unavailable here. Scroll manually.":L"此处无法自动滚动，请手动滚动。";
}
void ScrollSample(bool output=false){
    if(!stitcher||scrollRegions.empty()||scrollSampling||scrollSuspended)return;
    if(!scrollSource){
        auto source=std::make_shared<ScrollSource>();
        if(!source->cancel)throw std::runtime_error("Cannot start scrolling capture");
        for(const auto& region:scrollRegions)source->displays.push_back({region});
        source->width=selection.right-selection.left;source->height=selection.bottom-selection.top;
        scrollSource=std::move(source);
    }
    auto work=std::make_shared<ScrollWork>();
    work->baseline=!scrollHasLiveFrame;work->output=output;
    auto previous=stitcher->Previous();
    const auto owner=scrollToolbar;const auto generation=scrollGeneration;
    std::thread([source=scrollSource,work,previous,owner,generation]{
        try{
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            struct ApartmentExit {~ApartmentExit(){winrt::uninit_apartment();}} apartment;
            if(auto frame=ScrollFrame(*source)){
                work->match=shot::Stitcher::FindOverlap(*previous,*frame,source->cancel.get());
                work->frame=std::move(*frame);
            }
        }catch(const std::exception& error){work->error=Wide(error.what());}
        work->done.store(true,std::memory_order_release);
        if(WaitForSingleObject(source->cancel.get(),0)!=WAIT_OBJECT_0)PostMessageW(owner,ScrollSampleDone,generation,0);
    }).detach();
    scrollWork=std::move(work);scrollSampling=true;
}
void CompleteScrollSample(){
    if(!scrollWork||!scrollWork->done.load(std::memory_order_acquire))return;
    auto work=std::move(scrollWork);
    scrollSampling=false;
    if(!stitcher||scrollSuspended)return;
    const bool wasAutomatic=autoScroll;
    try{
        if(!work->error.empty())throw std::runtime_error(Utf8(work->error));
        const bool followEnd=scrollOffset>=ScrollPreviewLimit(scrollPreview);
        const bool needsBaseline=work->baseline&&work->frame.width;
        auto result=unmatchedFrames?shot::Stitcher::Unmatched:shot::Stitcher::Unchanged;
        if(needsBaseline)scrollHasLiveFrame=true;
        if(needsBaseline&&work->match.result!=shot::Stitcher::Added){
            stitcher=std::make_unique<shot::Stitcher>(std::move(work->frame));
        }else if(work->frame.width)result=stitcher->Append(std::move(work->frame),work->match);
        const auto& image=stitcher->ImageResult();
        scrollStatus=std::to_wstring(image.width)+L" × "+std::to_wstring(image.height)+L" px";
        // A browser can deliver an intermediate repaint after a wheel event.
        // Wait for a stable overlap before either scrolling again or pausing.
        const bool settling=autoScroll&&result==shot::Stitcher::Unmatched&&++unmatchedFrames<=3;
        if(result!=shot::Stitcher::Unmatched)unmatchedFrames=0;
        if(needsBaseline||result==shot::Stitcher::Added)stillFrames=0;
        else if(result==shot::Stitcher::Unchanged){
            if(autoScroll&&++stillFrames==3)PostScrollWheel(true); // Some targets accumulate partial wheel deltas.
            if(autoScroll&&stillFrames>=7){
                autoScroll=false;
                scrollStatus+=context.english?L" · Auto scroll paused":L" · 自动滚动已暂停";
            }
        }else if(!settling){
            stillFrames=0;
            autoScroll=false;
            if(result==shot::Stitcher::Limit)scrollStatus+=context.english?L" · Image limit reached; save or copy":L" · 已达图像上限，请保存或复制";
            else scrollStatus+=context.english?L" · Scroll back slowly to restore overlap":L" · 请缓慢向上滚动，恢复重叠";
        }
        const int limit=ScrollPreviewLimit(scrollPreview);
        scrollOffset=followEnd?limit:std::min(scrollOffset,limit);
        // A wheel event can precede the next compositor frame by several samples.
        // Sending another on a stale frame can scroll past the overlap entirely.
        if(autoScroll&&(needsBaseline||result==shot::Stitcher::Added))PostScrollWheel();
    }catch(const std::exception& error){
        autoScroll=false;
        scrollStatus=Wide(error.what());
    }
    InvalidateRect(scrollPreview,nullptr,FALSE);
    if(autoScroll!=wasAutomatic)UpdateScrollControls();
    if(work->output&&pendingScrollAction){
        const int action=std::exchange(pendingScrollAction,0);
        scrollOutputReady=false;
        effectPreview={};
        composed=stitcher->ImageResult();
        SendMessageW(overlay,WM_COMMAND,action,1);
        if(scrollToolbar&&!scrollSuspended)SetTimer(scrollToolbar,ScrollSampleTimer,ScrollSampleInterval,nullptr);
    }else if(scrollOutputReady)ScrollSample(true);
}
void PaintScrollPreview(HWND hwnd,HDC dc,RECT client){
    const auto colors=ui::Colors(context);
    const int inset=Scale(hwnd,14);
    ui::Box(dc,client,colors.surface,ui::DialogBorder(context),Scale(hwnd,10));
    Text(dc,context.english?L"Scrolling capture":L"长截图",{inset,Scale(hwnd,10),client.right-inset,Scale(hwnd,38)},type::sectionTitle,colors.ink);
    const auto viewport=ScrollPreviewViewport(hwnd);
    Text(dc,scrollStatus,{inset,Scale(hwnd,43),client.right-inset,viewport.top-Scale(hwnd,5)},type::caption,colors.secondary,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX);
    if(IsRectEmpty(&viewport))return;
    Fill(dc,viewport,colors.canvas);
    auto saved=SaveDC(dc);
    IntersectClipRect(dc,viewport.left+1,viewport.top+1,viewport.right-1,viewport.bottom-1);
    const auto& image=stitcher->ImageResult();
    const int width=viewport.right-viewport.left,top=viewport.top-scrollOffset;
    DrawImage(dc,image,{viewport.left,top,viewport.right,top+MulDiv(image.height,width,image.width)});
    RestoreDC(dc,saved);
    auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc,colors.line);
    FrameRect(dc,&viewport,brush);
}
LRESULT CALLBACK ScrollProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_NCHITTEST&&hwnd==scrollFrame)return HTTRANSPARENT;
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(hwnd,&ps);
        RECT r{};
        GetClientRect(hwnd,&r);
        const auto colors=ui::Colors(context);
        if(hwnd==scrollFrame)Fill(dc,r,CaptureMask);
        else if(hwnd==scrollToolbar){
            ui::Box(dc,r,colors.surface,ui::DialogBorder(context),Scale(hwnd,9));
            for(int x:{46,130})Fill(dc,{Scale(hwnd,x),Scale(hwnd,13),Scale(hwnd,x+1),Scale(hwnd,35)},colors.line);
        }else if(hwnd==scrollPreview&&stitcher)PaintScrollPreview(hwnd,dc,r);
        EndPaint(hwnd,&ps);
        return 0;
    }
    if(msg==WM_DRAWITEM){DrawControl(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}
    if(msg==WM_MOUSEWHEEL&&hwnd==scrollPreview){
        scrollOffset=std::clamp(scrollOffset-MulDiv(GET_WHEEL_DELTA_WPARAM(wp),Scale(hwnd,72),WHEEL_DELTA),0,ScrollPreviewLimit(hwnd));
        InvalidateRect(hwnd,nullptr,FALSE);
        return 0;
    }
    if(msg==WM_TIMER&&wp==ScrollSampleTimer){
        SetTimer(hwnd,ScrollSampleTimer,ScrollSampleInterval,nullptr);
        ScrollSample();
        return 0;
    }
    if(msg==ScrollSampleDone){if(wp==scrollGeneration)CompleteScrollSample();return 0;}
    if(msg==WM_TIMER&&wp==ScrollOutputTimer){
        KillTimer(hwnd,ScrollOutputTimer);
        scrollOutputReady=true;ScrollSample(true);
        return 0;
    }
    if(msg==WM_KEYDOWN&&wp==VK_ESCAPE){PostMessageW(overlay,WM_CLOSE,0,0);return 0;}
    if(msg==WM_COMMAND){
        const int id=LOWORD(wp);
        if(pendingScrollAction)return 0;
        if(id==130){
            autoScroll=!autoScroll;
            stillFrames=unmatchedFrames=0;
            scrollStatus=autoScroll?(context.english?L"Auto scrolling. Click again to pause.":L"正在自动向下滚动，再次点击暂停。"):
                (context.english?L"Paused. You can scroll manually.":L"已暂停，可继续手动滚动。");
            if(autoScroll&&scrollHasLiveFrame)PostScrollWheel();
            UpdateScrollControls();
            if(scrollPreview)InvalidateRect(scrollPreview,nullptr,FALSE);
            return 0;
        }
        if(id==131){StopScroll();Compose();ShowWindow(overlay,SW_SHOW);SetForegroundWindow(overlay);return 0;}
        if(id==107||id==108||id==119){
            autoScroll=false;
            pendingScrollAction=id;
            KillTimer(hwnd,ScrollSampleTimer);
            UpdateScrollControls();
            if(!SetTimer(hwnd,ScrollOutputTimer,ScrollSettleInterval,nullptr))SendMessageW(hwnd,WM_TIMER,ScrollOutputTimer,0);
            return 0;
        }
    }
    if(msg==WM_CLOSE){PostMessageW(overlay,WM_CLOSE,0,0);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void StartScroll(){
    if(!hasSelection||applied||windowPreview||editor||dragging||capturePin||scrollToolbar||
        selection.right-selection.left<Scale(overlay,40)||selection.bottom-selection.top<Scale(overlay,80))return;
    stitcher=std::make_unique<shot::Stitcher>(base);
    scrollStatus=context.english?L"Scroll down within the selection.\nAvoid fixed bars, video and animation.":
        L"在选区内向下滚动。\n请避开固定栏、视频和动图。";
    WNDCLASSW cls{};
    cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpfnWndProc=ScrollProc;
    cls.lpszClassName=L"zBox.ScrollCapture";
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    RegisterClassW(&cls);

    const POINT center{monitorRect.left+(selection.left+selection.right)/2,monitorRect.top+(selection.top+selection.bottom)/2};
    const auto display=MonitorRect(MonitorFromPoint(center,MONITOR_DEFAULTTONEAREST));
    const int width=Scale(overlay,216),height=Scale(overlay,48),gap=Scale(overlay,10),margin=Scale(overlay,8);
    const int x=std::clamp<int>(center.x-width/2,display.left+margin,std::max<int>(display.left+margin,display.right-width-margin));
    int y=monitorRect.top+selection.bottom+gap;
    if(y+height>display.bottom-margin)y=std::clamp<int>(monitorRect.top+selection.top-height-gap,display.top+margin,
        std::max<int>(display.top+margin,display.bottom-height-margin));
    scrollToolbar=CreateWindowExW(WS_EX_TOPMOST,cls.lpszClassName,context.english?L"Scrolling capture toolbar":L"长截图工具栏",
        WS_POPUP|WS_CLIPCHILDREN,x,y,width,height,overlay,nullptr,cls.hInstance,nullptr);
    if(!scrollToolbar){StopScroll();throw std::runtime_error("Cannot open scrolling controls");}
    SetWindowRgn(scrollToolbar,CreateRoundRectRgn(0,0,width+1,height+1,Scale(overlay,18),Scale(overlay,18)),FALSE);
    CreateScrollButtons();

    const int gutter=Scale(overlay,12),pw=Scale(overlay,280);
    const int ph=std::min<int>(Scale(overlay,620),display.bottom-display.top-2*gutter);
    const int right=monitorRect.left+selection.right+gutter;
    const int px=right+pw<=display.right-gutter?right:std::max<int>(display.left+gutter,monitorRect.left+selection.left-pw-gutter);
    const int py=std::clamp<int>(monitorRect.top+selection.top,display.top+gutter,display.bottom-ph-gutter);
    scrollPreview=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,cls.lpszClassName,context.english?L"Scrolling preview":L"长截图预览",
        WS_POPUP,px,py,pw,ph,overlay,nullptr,cls.hInstance,nullptr);
    if(scrollPreview)SetWindowRgn(scrollPreview,CreateRoundRectRgn(0,0,pw+1,ph+1,Scale(overlay,20),Scale(overlay,20)),FALSE);
    auto desktopSelection=selection;OffsetRect(&desktopSelection,monitorRect.left,monitorRect.top);
    EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT bounds,LPARAM value)->BOOL{
        const auto target=*reinterpret_cast<RECT*>(value);
        RECT part{};
        if(IntersectRect(&part,bounds,&target)){
            const POINT offset{part.left-target.left,part.top-target.top};
            OffsetRect(&part,-bounds->left,-bounds->top);
            scrollRegions.push_back({monitor,part,offset});
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&desktopSelection));
    const int mw=monitorRect.right-monitorRect.left,mh=monitorRect.bottom-monitorRect.top;
    scrollFrame=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_LAYERED,cls.lpszClassName,L"",WS_POPUP,monitorRect.left,monitorRect.top,mw,mh,overlay,nullptr,cls.hInstance,nullptr);
    auto outer=CreateRectRgn(0,0,mw,mh);
    auto inner=CreateRectRgnIndirect(&selection);
    bool shaped=scrollFrame&&outer&&inner&&CombineRgn(outer,outer,inner,RGN_DIFF)!=ERROR&&SetWindowRgn(scrollFrame,outer,FALSE);
    if(inner)DeleteObject(inner);
    if(outer&&!shaped)DeleteObject(outer);
    if(!scrollPreview||!shaped||scrollRegions.empty()||!SetLayeredWindowAttributes(scrollFrame,0,CaptureMaskAlpha,LWA_ALPHA)){
        StopScroll();throw std::runtime_error("Cannot open scrolling controls");
    }
    if(!SetWindowDisplayAffinity(scrollToolbar,WDA_EXCLUDEFROMCAPTURE)||
        !SetWindowDisplayAffinity(scrollPreview,WDA_EXCLUDEFROMCAPTURE)||
        !SetWindowDisplayAffinity(scrollFrame,WDA_EXCLUDEFROMCAPTURE)){
        StopScroll();
        throw std::runtime_error("Windows cannot exclude the scrolling controls from capture.");
    }
    scrollEscape=SetWindowsHookExW(WH_KEYBOARD_LL,ScrollEscape,GetModuleHandleW(nullptr),0);
    if(!scrollEscape){StopScroll();throw std::runtime_error("Cannot register scrolling cancellation");}
    ShowWindow(overlay,SW_HIDE);
    SetScrollVisible(true);
}
