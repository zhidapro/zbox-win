// Production event/render path with synthetic pixels. --scroll-live captures a generated window.
#define ZBOX_CAPTURE_PIN_TESTING
#define wWinMain screenshot_unused_entry
#include "../src/screenshot.cpp"
#undef wWinMain
#include <iostream>
#include <chrono>
#include <shlobj.h>
unsigned paints=0,unbatchedToolbarMoves=0,toolbarShows=0;
bool watchToolbarMove=false;
LRESULT CALLBACK WatchToolbar(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){if(watchToolbarMove&&msg==WM_WINDOWPOSCHANGING){auto pos=reinterpret_cast<WINDOWPOS*>(lp);if(!(pos->flags&SWP_NOMOVE)&&!(pos->flags&SWP_NOREDRAW))++unbatchedToolbarMoves;if(pos->flags&(SWP_SHOWWINDOW|SWP_HIDEWINDOW))++toolbarShows;}if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,WatchToolbar,99);return DefSubclassProc(hwnd,msg,wp,lp);}
LRESULT CALLBACK PreviewFixtureProc(HWND window,UINT msg,WPARAM wp,LPARAM lp){if(msg==WM_PAINT)++paints;return OverlayProc(window,msg,wp,lp);}
void RequirePreview(bool value,const char* message){if(!value)throw std::runtime_error(message);}
// Opt-in real capture fixture. The selected rectangle contains only this generated document.
LRESULT CALLBACK ScrollDocumentProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_MOUSEWHEEL){
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,GetWindowLongPtrW(hwnd,GWLP_USERDATA)+48);
        if(GetWindowLongPtrW(hwnd,GWLP_USERDATA)==48){
            SetPropW(hwnd,L"repainting",reinterpret_cast<HANDLE>(1));
            SetTimer(hwnd,1,520,nullptr);
        }
        InvalidateRect(hwnd,nullptr,FALSE);
        return 0;
    }
    if(msg==WM_TIMER&&wp==1){
        KillTimer(hwnd,1);RemovePropW(hwnd,L"repainting");InvalidateRect(hwnd,nullptr,FALSE);return 0;
    }
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);
        RECT r{};GetClientRect(hwnd,&r);
        for(LONG y=0;y<r.bottom;++y){
            const unsigned row=y+static_cast<unsigned>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
            const unsigned color=(row*2654435761u)^(row*row);
            Fill(dc,{0,y,r.right,y+1},GetPropW(hwnd,L"repainting")?RGB(255,255,255):color&0xffffff);
        }
        EndPaint(hwnd,&ps);return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
bool WaitForScroll(auto ready,ULONGLONG timeout=10000){
    const auto end=GetTickCount64()+timeout;
    while(!ready()&&GetTickCount64()<end){
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        MsgWaitForMultipleObjects(0,nullptr,FALSE,20,QS_ALLINPUT);
    }
    if(!ready())std::cerr<<"Scroll status: "<<Utf8(scrollStatus)<<"\n";
    return ready();
}
void ExerciseLiveScroll(HWND window){
    const auto display=MonitorRect(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST));
    monitorRect=display;
    SetWindowPos(window,HWND_TOPMOST,display.left,display.top,0,0,SWP_NOSIZE);
    SelectArea({80,100,400,324});
    WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=ScrollDocumentProc;cls.lpszClassName=L"zbox.TestScrollDocument";
    RegisterClassW(&cls);
    auto document=CreateWindowExW(WS_EX_TOPMOST,cls.lpszClassName,L"",WS_POPUP|WS_VISIBLE,
        display.left+80,display.top+100,320,224,nullptr,nullptr,cls.hInstance,nullptr);
    RequirePreview(document!=nullptr,"create scroll document");
    UpdateWindow(document);
    StartScroll();
    RequirePreview(WaitForScroll([]{return scrollHasLiveFrame;}),"receive the first real selection frame");
    POINT cursor{};GetCursorPos(&cursor);
    SendMessageW(scrollToolbar,WM_COMMAND,130,0);
    const bool stitched=WaitForScroll([]{return !autoScroll||stitcher->ImageResult().height>=224+96;})&&stitcher->ImageResult().height>=224+96;
    if(!stitched)std::cerr<<"Offset="<<GetWindowLongPtrW(document,GWLP_USERDATA)<<" height="<<stitcher->ImageResult().height
                         <<" auto="<<autoScroll<<" pending="<<scrollSampling<<" still="<<stillFrames<<" "<<Utf8(scrollStatus)<<'\n';
    autoScroll=false;
    SetCursorPos(cursor.x,cursor.y);
    RequirePreview(stitched,"automatic wheel and repeated real capture extend the preview");
    const auto& image=stitcher->ImageResult();
    for(unsigned y=0;y<image.height;++y){
        const unsigned color=(y*2654435761u)^(y*y);
        const auto pixel=&image.pixels[(size_t(y)*image.width+10)*4];
        RequirePreview(RGB(pixel[2],pixel[1],pixel[0])==(color&0xffffff),"real scrolling output has exact rows at every seam");
    }
    std::cout<<"PASS real auto-scroll and exact "<<image.width<<" x "<<image.height<<" output\n";
    StopScroll();DestroyWindow(document);
}
// The caller supplies a browser content HWND and the document height in physical pixels.
void ExerciseScrollWindow(HWND window,HWND content,unsigned height,const std::filesystem::path& png){
    RECT area{};RequirePreview(GetClientRect(content,&area)&&!IsRectEmpty(&area),"visible browser content");
    MapWindowPoints(content,nullptr,reinterpret_cast<POINT*>(&area),2);
    auto monitor=MonitorFromWindow(content,MONITOR_DEFAULTTONEAREST);
    monitorRect=MonitorRect(monitor);
    OffsetRect(&area,-monitorRect.left,-monitorRect.top);
    ShowWindow(window,SW_HIDE);
    const auto browser=GetAncestor(content,GA_ROOT);
    struct RestoreTopmost{
        HWND window;
        bool wasTopmost;
        ~RestoreTopmost(){if(!wasTopmost)SetWindowPos(window,HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);}
    } restore{browser,(GetWindowLongPtrW(browser,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0};
    SetWindowPos(browser,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
    SetForegroundWindow(browser);DwmFlush();
    screen=CaptureMonitor(monitor);
    SetWindowPos(window,HWND_TOPMOST,monitorRect.left,monitorRect.top,screen.width,screen.height,SWP_SHOWWINDOW);
    SelectArea(area);
    StartScroll();
    SetWindowPos(browser,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
    SetForegroundWindow(browser);
    for(auto surface:{scrollFrame,scrollPreview,scrollToolbar})
        SetWindowPos(surface,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    POINT center{monitorRect.left+(area.left+area.right)/2,monitorRect.top+(area.top+area.bottom)/2};
    RequirePreview(GetAncestor(WindowFromPoint(center),GA_ROOT)==browser,"browser test window is unobstructed");
    RequirePreview(WaitForScroll([]{return scrollHasLiveFrame;}),"browser capture starts");
    POINT cursor{};GetCursorPos(&cursor);
    SendMessageW(scrollToolbar,WM_COMMAND,130,0);
    const bool stopped=WaitForScroll([]{return !autoScroll;},120000);
    SetCursorPos(cursor.x,cursor.y);
    composed=stitcher->ImageResult();
    std::cout<<"Browser capture "<<composed.width<<" x "<<composed.height<<" expected height "<<height<<" "<<Utf8(scrollStatus)<<std::endl;
    RequirePreview(stopped&&composed.height==height,"capture reaches the documented page bottom");
    SaveCapturePng(OutputImage(),png);
    StopScroll();
}
void ExerciseSaveSuggestion(HWND window){
    PWSTR downloads{};
    RequirePreview(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads,0,nullptr,&downloads)),"resolve Downloads");
    const std::filesystem::path expected(downloads);
    CoTaskMemFree(downloads);
    for(const auto& directory:{std::filesystem::path{},ExeDirectory()}){
        // Accept the suggested path. PickSavePath itself does not write a file.
        auto timer=SetTimer(window,48,100,[](HWND owner,UINT,UINT_PTR,DWORD){
            auto dialog=GetLastActivePopup(owner);
            if(dialog!=owner&&GetDlgItem(dialog,IDOK))PostMessageW(dialog,WM_COMMAND,IDOK,0);
        });
        auto path=PickSavePath(window,directory);
        KillTimer(window,timer);
        auto name=path.filename().wstring();
        RequirePreview(path.parent_path()==(directory.empty()?expected:directory)&&name.size()==26&&name.starts_with(L"zbox-")&&
            name.ends_with(L".png")&&name.find_first_not_of(L"0123456789",5)==22,"PNG suggestion uses the selected folder and 17 timestamp digits");
    }
    std::cout<<"PASS native save dialog uses Downloads or configured folder and millisecond PNG names\n";
}
void ExerciseWindowBounds(HWND target){
    RECT raw{},visible{};
    RequirePreview(IsWindowVisible(target)&&GetWindowRect(target,&raw),"visible target window");
    RequirePreview(SUCCEEDED(DwmGetWindowAttribute(target,DWMWA_EXTENDED_FRAME_BOUNDS,&visible,sizeof(visible)))&&
        !IsRectEmpty(&visible),"target has a visible DWM frame");
    const auto bounds=CaptureWindowBounds(target);
    std::cout<<"Window rect "<<raw.right-raw.left<<" x "<<raw.bottom-raw.top
        <<"; visible frame "<<visible.right-visible.left<<" x "<<visible.bottom-visible.top<<'\n';
    RequirePreview(bounds&&EqualRect(&*bounds,&visible),"automatic window bounds must match the visible frame");
    monitorRect=MonitorRect(MonitorFromWindow(target,MONITOR_DEFAULTTONEAREST));
    const auto frame=DescribeWindowFrame(target,visible);
    captureWindowFrames={frame};
    RECT expected{};
    RequirePreview(IntersectRect(&expected,&frame.content,&monitorRect),"content intersects the capture monitor");
    OffsetRect(&expected,-monitorRect.left,-monitorRect.top);
    hoverPoint={expected.left+(expected.right-expected.left)/2,expected.top+(expected.bottom-expected.top)/2};
    UpdateHoverSelection();
    RequirePreview(EqualRect(&hoverSelection,&expected),"hover selection uses visible frame pixels");
    WindowHit hit{{hoverPoint.x+monitorRect.left,hoverPoint.y+monitorRect.top},nullptr};
    RequirePreview(!FindWindowAt(target,reinterpret_cast<LPARAM>(&hit))&&hit.target==target,"window mode selects the same frame");
    if(raw.left<visible.left){
        WindowHit border{{visible.left-1,hit.point.y},nullptr};
        RequirePreview(FindWindowAt(target,reinterpret_cast<LPARAM>(&border))&&!border.target,"invisible border does not intercept the pointer");
    }
    const auto image=CaptureWindow(target);
    RequirePreview(LONG(image.width)==frame.content.right-frame.content.left&&LONG(image.height)==frame.content.bottom-frame.content.top,
                   "window capture and automatic selection use the same borderless content size");
    if(frame.radius>2){
        RequirePreview(image.pixels[3]==0,"window corner exports transparent");
        bool smooth=false;
        for(int y=0;y<frame.radius;++y)for(int x=0;x<frame.radius;++x){
            const auto alpha=image.pixels[(size_t(y)*image.width+x)*4+3];
            smooth|=alpha>0&&alpha<255;
        }
        RequirePreview(smooth,"window capture preserves antialiased corner coverage");
        screen=Image(visible.right-visible.left,visible.bottom-visible.top);
        std::fill(screen.pixels.begin(),screen.pixels.end(),BYTE{255});
        monitorRect=visible;
        auto area=frame.content;
        OffsetRect(&area,-visible.left,-visible.top);
        const auto selected=CropCaptureSelection(area);
        RequirePreview(selected.pixels[3]==0&&selected.pixels[(selected.width/2)*4+3]==255,
                       "automatic window selection clips corners and preserves the straight edge");
        OffsetRect(&area,1,0);
        RequirePreview(CropCaptureSelection(area).pixels[3]==255,"manual selection retains its original corners");
    }
    monitorRect=visible;
    screen=Image(visible.right-visible.left,visible.bottom-visible.top);
    hoverPoint={(visible.right-visible.left)/2,(visible.bottom-visible.top)/2};
    UpdateHoverSelection();
    captureColor=RGB(38,56,88);
    capturePadding={4,4,4,4};
    useBackground=true;
    SelectArea(hoverSelection,true);
    auto output=OutputImage();
    const auto center=(size_t(image.height/2)*image.width+image.width/2)*4;
    const auto destination=(size_t(image.height/2+4)*output.width+image.width/2+4)*4;
    RequirePreview(!memcmp(image.pixels.data()+center,output.pixels.data()+destination,4),
                   "automatic window composition uses isolated window pixels");
    RequirePreview(output.pixels[0]==88&&output.pixels[1]==56&&output.pixels[2]==38,"solid canvas surrounds the isolated window");
    std::cout<<"PASS automatic selection, isolated composition and window bounds\n";
}
void SavePreview(HWND window,const wchar_t* name){RECT r{};GetClientRect(window,&r);Image image(r.right,r.bottom);auto dc=GetDC(window),memory=CreateCompatibleDC(dc);BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),r.right,-r.bottom,1,32,BI_RGB};void* pixels{};auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);auto old=SelectObject(memory,bitmap);BitBlt(memory,0,0,r.right,r.bottom,dc,0,0,SRCCOPY);GdiFlush();memcpy(image.pixels.data(),pixels,image.pixels.size());for(size_t i=3;i<image.pixels.size();i+=4)image.pixels[i]=255;SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,dc);auto folder=ExeDirectory()/L"preview-fixtures";std::filesystem::create_directory(folder);SavePng(image,folder/name);}
std::vector<COLORREF> ButtonPixels(HWND button){GdiFlush();DwmFlush();auto dc=GetDC(button);RECT r{};GetClientRect(button,&r);int w=r.right-16,h=r.bottom-16;auto memory=CreateCompatibleDC(dc);BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};void* data{};auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);auto old=SelectObject(memory,bitmap);BitBlt(memory,0,0,w,h,dc,8,8,SRCCOPY);GdiFlush();std::vector<COLORREF> pixels(static_cast<DWORD*>(data),static_cast<DWORD*>(data)+w*h);for(auto& pixel:pixels)pixel&=0xffffff;SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(button,dc);return pixels;}
void ExerciseSelectionMask(HWND window){
    auto checkPixel=[&](POINT point,bool dimmed){
        auto source=CapturePixel(point);
        std::array<BYTE,3> expected{source[0],source[1],source[2]};
        if(dimmed)TintCapturePixel(expected.data(),CaptureMask,CaptureMaskAlpha);
        auto dc=GetDC(window);
        const auto actual=GetPixel(dc,point.x,point.y);
        ReleaseDC(window,dc);
        RequirePreview(actual!=CLR_INVALID&&std::abs(GetRValue(actual)-expected[2])<=1&&
            std::abs(GetGValue(actual)-expected[1])<=1&&std::abs(GetBValue(actual)-expected[0])<=1,
            "selection mask preserves the original pixels inside and dims the surrounding desktop");
    };
    const POINT inside{270,250},outside{720,250};
    hoverSelection={120,120,600,390};
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
    checkPixel(inside,false);
    checkPixel(outside,true);

    const RECT left=hoverSelection,right{630,120,890,390};
    captureWindowFrames={{left,left,0},{right,right,0}};
    for(int i=0;i<8;++i){
        const bool overRight=i%2==0;
        const auto point=overRight?outside:inside;
        SendMessageW(window,WM_MOUSEMOVE,0,MAKELPARAM(point.x,point.y));
        RECT dirty{};
        RequirePreview(GetUpdateRect(window,&dirty,FALSE)&&dirty.bottom<=left.bottom,
            "moving between hovered windows redraws only the highlights and badges");
        UpdateWindow(window);
        checkPixel(inside,overRight);
        checkPixel(outside,!overRight);
    }
    captureWindowFrames.clear();

    for(int id:{100,111,112,113})RequirePreview(!GetDlgItem(window,id),"selection mode toolbar is absent");
    const POINT topCenter{550,Scale(window,42)};
    RequirePreview(CaptureCursor(topCenter)==IDC_CROSS,"the former toolbar area permits selection");
    SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(topCenter.x,topCenter.y));
    SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(200,390));
    UpdateWindow(window);
    checkPixel(inside,false);
    SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(320,340));
    UpdateWindow(window);
    checkPixel(inside,true);
    SendMessageW(window,WM_LBUTTONUP,0,MAKELPARAM(320,340));
    RequirePreview(hasSelection&&selection.left==320&&selection.top==topCenter.y&&selection.right==topCenter.x&&selection.bottom==340,
        "confirm the selection dragged from the former toolbar area");
    SendMessageW(window,WM_KEYDOWN,'W',0);
    RequirePreview(windowMode,"window capture remains available from the keyboard");
    SendMessageW(window,WM_RBUTTONDOWN,0,MAKELPARAM(320,340));
    RequirePreview(!hasSelection&&!windowMode,"right-click returns to region selection");
}
void CheckCaptureHint(HWND window){
    RECT client{},close{};
    GetClientRect(window,&client);
    GetWindowRect(GetDlgItem(window,125),&close);
    MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&close),2);
    const auto text=HintTextBounds(hintBar);
    auto measured=text;
    auto dc=GetDC(window);
    auto old=SelectObject(dc,captionFont);
    DrawTextW(dc,CaptureHint(),-1,&measured,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
    SelectObject(dc,old);ReleaseDC(window,dc);
    RequirePreview(!IsRectEmpty(&text)&&measured.right<=text.right&&measured.bottom<=text.bottom,"capture hint fits without truncation");
    RequirePreview(hintBar.left>=0&&hintBar.right<=client.right&&hintBar.top>=propertyBar.bottom&&hintBar.bottom<=client.bottom,
        "capture hint fits below toolbar");
    RequirePreview(text.right<=close.left&&close.right<=hintBar.right&&close.top>=hintBar.top&&close.bottom<=hintBar.bottom,
        "capture hint close button has separate space");
}
void ExerciseFeedback(HWND window){
    context.english=false;SetWindowPos(window,nullptr,0,0,1100,760,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);SelectArea({100,100,800,430});ChooseTool(RectTool);
    for(auto [point,cursor]:std::initializer_list<std::pair<POINT,LPCWSTR>>{{{100,100},IDC_SIZENWSE},{{450,100},IDC_SIZENS},{{800,100},IDC_SIZENESW},{{800,250},IDC_SIZEWE},{{800,430},IDC_SIZENWSE},{{450,430},IDC_SIZENS},{{100,430},IDC_SIZENESW},{{100,250},IDC_SIZEWE}}){SendMessageW(window,WM_MOUSEMOVE,0,MAKELPARAM(point.x,point.y));RequirePreview(GetCursor()==LoadCursorW(nullptr,cursor),"selection edge cursor");}
    RequirePreview(SelectionEdges({100,700},selection)==0,"edge hit restricted to rectangle");
    SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(100,100));RequirePreview(selectionDrag==2&&!draft&&!RangeFeedbackVisible(),"resize click does not open magnifier");SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(120,125));RequirePreview(selection.left==120&&selection.top==125,"resize follows cursor");
    RequirePreview(RangeFeedbackVisible()&&!(GetWindowLongPtrW(GetDlgItem(window,124),GWL_STYLE)&WS_VISIBLE),"range drag hides editor toolbar");
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);SavePreview(window,L"range-magnifier.png");SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);RequirePreview(selection.left==100&&selection.top==100&&!RangeFeedbackVisible()&&(GetWindowLongPtrW(GetDlgItem(window,124),GWL_STYLE)&WS_VISIBLE),"cancel restores selection and toolbar");
    ChooseTool(RectTool);RequirePreview(CaptureCursor({450,250})==IDC_HAND,"move selection cursor");
    interceptColorCopy=true;auto original=base.pixels;hoverPoint={12,34};SendMessageW(window,WM_KEYDOWN,'R',0);RequirePreview(copiedTestColor==L"rgb(46, 34, 12)"&&!colorFeedback.empty(),"R copies frozen RGB and shows feedback");SendMessageW(window,WM_KEYDOWN,'H',0);RequirePreview(copiedTestColor==L"#2E220C"&&applied==0&&base.pixels==original,"H copies HEX without changing capture");SendMessageW(window,WM_TIMER,2,0);RequirePreview(colorFeedback.empty(),"color feedback expires");interceptColorCopy=false;
    ChooseTool(RectTool);RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);SavePreview(window,L"toolbar-before-drag.png");auto expected=ButtonPixels(GetDlgItem(window,101));RequirePreview(std::adjacent_find(expected.begin(),expected.end(),std::not_equal_to<COLORREF>())!=expected.end(),"button icon is visible");
    for(POINT origin: {POINT{30,470},POINT{210,520},POINT{80,460}}){MoveToolbar(origin);auto drawn=ButtonPixels(GetDlgItem(window,101));RequirePreview(drawn.front()==expected.front()&&std::equal(expected.begin(),expected.end(),drawn.begin(),[background=expected.front()](COLORREF a,COLORREF b){return (a==background)==(b==background);}),"toolbar icon shape remains painted during drag");InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);auto repainted=ButtonPixels(GetDlgItem(window,101));RequirePreview(repainted.front()==drawn.front()&&std::equal(drawn.begin(),drawn.end(),repainted.begin(),[background=drawn.front()](COLORREF a,COLORREF b){return (a==background)==(b==background);}),"parent repaint must preserve button icon shape");}
    auto beforeDrag=annotationBar;auto grip=GetDlgItem(window,124);SendMessageW(grip,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(8,8));SendMessageW(grip,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(48,38));RequirePreview(annotationBar.left==beforeDrag.left+40&&annotationBar.top==beforeDrag.top+30,"grip uses queued mouse event coordinates");SendMessageW(grip,WM_LBUTTONUP,0,MAKELPARAM(8,8));
    RequirePreview(!(GetWindowLongPtrW(GetDlgItem(window,110),GWL_STYLE)&WS_VISIBLE),"cancel removed from annotation toolbar");
    RequirePreview(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_COMPOSITED,"parent and children present as one buffered frame");
    for(auto c:controls)SetWindowSubclass(c,WatchToolbar,99,0);for(auto c:propertyControls)SetWindowSubclass(c,WatchToolbar,99,0);
    auto selectionBefore=selection;auto historyBefore=applied;watchToolbarMove=true;
    for(int i=0;i<40;++i){MoveToolbar({60+i*2,460+i%20});auto frames=paints;MoveToolbar(toolbarOrigin);RequirePreview(paints==frames,"stationary drag must not repaint");}
    watchToolbarMove=false;RequirePreview(unbatchedToolbarMoves==0&&toolbarShows==0,"drag must not repaint/show individual intermediate controls");RequirePreview(EqualRect(&selection,&selectionBefore)&&applied==historyBefore,"toolbar motion preserves capture");
    SavePreview(window,L"toolbar-drag-color-badge.png");
    WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=ScrollProc;cls.lpszClassName=L"zBox.ScrollToolbar.Test";RegisterClassW(&cls);
    scrollToolbar=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,cls.lpszClassName,L"",WS_POPUP|WS_CLIPCHILDREN,60,600,Scale(window,216),Scale(window,48),window,nullptr,cls.hInstance,nullptr);RequirePreview(scrollToolbar!=nullptr,"scroll toolbar fixture");CreateScrollButtons();ShowWindow(scrollToolbar,SW_SHOWNOACTIVATE);
    for(auto skin:{ui::Skin::Classic,ui::Skin::ClearSky,ui::Skin::Warm,ui::Skin::Rose,ui::Skin::Lavender,ui::Skin::Minimal})for(auto appearance:{ui::Appearance::Light,ui::Appearance::Dark})for(bool english:{false,true}){
        context.skin=skin;context.appearance=appearance;context.english=english;UpdateScrollControls();RECT client{};GetClientRect(scrollToolbar,&client);LONG right=0;int count=0;for(HWND c=GetWindow(scrollToolbar,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT))++count;RequirePreview(count==5&&!GetDlgItem(scrollToolbar,110)&&!GetDlgItem(scrollToolbar,120),"community scroll toolbar shows five local actions");
        for(int id:scrollActions){auto c=GetDlgItem(scrollToolbar,id);RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,scrollToolbar,reinterpret_cast<POINT*>(&r),2);RequirePreview(r.left>=right&&r.right<=client.right&&r.bottom<=client.bottom&&r.top==Scale(window,7),"scroll buttons fit one row");right=r.right;RequirePreview(WindowText(c)==ScrollTitle(id),"localized action label");auto pixels=ButtonPixels(c);RequirePreview(std::adjacent_find(pixels.begin(),pixels.end(),std::not_equal_to<COLORREF>())!=pixels.end(),"scroll icon is visible");InvalidateRect(scrollToolbar,nullptr,FALSE);UpdateWindow(scrollToolbar);RequirePreview(ButtonPixels(c)==pixels,"scroll parent preserves icon");}
        if(skin==ui::Skin::Classic&&!english)SavePreview(scrollToolbar,appearance==ui::Appearance::Light?L"scroll-toolbar-light.png":L"scroll-toolbar-dark.png");
    }
    SendMessageW(scrollToolbar,WM_COMMAND,130,0);RequirePreview(autoScroll&&WindowText(GetDlgItem(scrollToolbar,130))==L"Pause auto scroll","auto button selected state");SendMessageW(scrollToolbar,WM_COMMAND,130,0);RequirePreview(!autoScroll&&WindowText(GetDlgItem(scrollToolbar,130))==L"Auto scroll","pause restores button state");SendMessageW(scrollToolbar,WM_COMMAND,131,0);RequirePreview(!scrollToolbar&&IsWindowVisible(window)&&hasSelection,"back returns to annotation");
    SelectArea({100,100,800,430});SendMessageW(window,WM_KEYDOWN,'S',0);RequirePreview(scrollToolbar&&scrollPreview&&scrollFrame&&IsWindowVisible(scrollToolbar),"real scrolling windows start");KillTimer(scrollToolbar,1);
    BYTE alpha{};DWORD flags{},affinity{};
    RequirePreview(GetLayeredWindowAttributes(scrollFrame,nullptr,&alpha,&flags)&&alpha==CaptureMaskAlpha&&(flags&LWA_ALPHA),"scrolling mask shares selection opacity");
    auto mask=CreateRectRgn(0,0,0,0);
    const bool cutout=mask&&GetWindowRgn(scrollFrame,mask)!=ERROR&&PtInRegion(mask,0,0)&&!PtInRegion(mask,selection.left+1,selection.top+1);
    if(mask)DeleteObject(mask);
    RequirePreview(cutout&&(GetWindowLongPtrW(scrollFrame,GWL_EXSTYLE)&WS_EX_TRANSPARENT)&&GetWindowDisplayAffinity(scrollFrame,&affinity)&&affinity==WDA_EXCLUDEFROMCAPTURE,"scrolling mask leaves selection open and does not intercept input or capture");
    Image tall(90,1000);
    for(uint32_t y=0;y<tall.height;++y)for(uint32_t x=0;x<tall.width;++x){
        auto pixel=&tall.pixels[(static_cast<size_t>(y)*tall.width+x)*4];
        pixel[0]=BYTE(x+73);pixel[1]=BYTE(y);pixel[2]=BYTE(y/3);pixel[3]=255;
    }
    scrollStatus=L"90 × 1000 px";
    stitcher=std::make_unique<shot::Stitcher>(std::move(tall));
    RequirePreview(ScrollPreviewLimit(scrollPreview)>0,"long preview overflows vertically at fit width");
    SendMessageW(scrollPreview,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);
    RequirePreview(scrollOffset==Scale(scrollPreview,72),"long preview scrolls by wheel");
    RedrawWindow(scrollPreview,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
    SavePreview(scrollPreview,L"scroll-preview-panel.png");
    SetScrollVisible(false);
    RequirePreview(!IsWindowVisible(scrollToolbar)&&!IsWindowVisible(scrollPreview)&&!IsWindowVisible(scrollFrame)&&stitcher,"save hides all scrolling surfaces and keeps the image");
    SetScrollVisible(true);KillTimer(scrollToolbar,ScrollSampleTimer);
    RequirePreview(IsWindowVisible(scrollToolbar)&&IsWindowVisible(scrollPreview),"cancel restores scrolling surfaces");
    StopScroll();ShowWindow(window,SW_SHOWNOACTIVATE);
    std::cout<<"PASS toolbar drag pixels; six Mac scroll buttons, themes/languages, auto/pause/back; RGB/HEX keys; eight resize cursors\n";
}
void ExerciseOCRLayout(HWND window){
    currentMonitor=MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST);
    for(bool english:{false,true}){
        context.english=english;
        SelectArea({80,80,900,460});
        SendMessageW(window,WM_KEYDOWN,'O',0);
        RequirePreview(resultWindow&&resultWork,"O opens OCR");
        RequirePreview((GetWindowLongPtrW(resultText,GWL_STYLE)&ES_READONLY)&&!IsWindowEnabled(GetDlgItem(resultWindow,403))&&IsWindowEnabled(GetDlgItem(resultWindow,404)),
            "OCR start locks the editor and copy with close available");
        for(int width:{680,820,1050}){
            SetWindowPos(resultWindow,nullptr,0,0,Scale(resultWindow,width),Scale(resultWindow,480),SWP_NOMOVE|SWP_NOZORDER);
            RECT client{};
            GetClientRect(resultWindow,&client);
            LONG previousRight=0;
            for(int id:{400,401,402,404,403}){
                RECT bounds{};
                GetWindowRect(GetDlgItem(resultWindow,id),&bounds);
                MapWindowPoints(nullptr,resultWindow,reinterpret_cast<POINT*>(&bounds),2);
                RequirePreview(bounds.left>=previousRight&&bounds.top>=0&&bounds.bottom<=client.bottom,"OCR action order and bounds");
                previousRight=bounds.right;
            }
            RequirePreview(abs(previousRight-(client.right-Scale(resultWindow,18)))<=1,"OCR copy button right alignment");
            RECT edit{};GetWindowRect(resultText,&edit);MapWindowPoints(nullptr,resultWindow,reinterpret_cast<POINT*>(&edit),2);
            RequirePreview(abs(edit.left-Scale(resultWindow,294))<=1,"OCR uses a fixed-width preview");
        }
        CloseResults();
        ShowWindow(window,SW_SHOWNOACTIVATE);
    }
    RequirePreview(MergeRecognizedLines(L"  Hello  \r\nworld\n\n中文\n换行　")==L"Hello world中文换行","merge ASCII and CJK line boundaries");
    std::cout<<"PASS OCR shortcut, busy state, fixed preview, merge and right-aligned actions\n";
}
void ExerciseAnnotationEditing(HWND window){
    auto mouse=[&](UINT message,POINT p,WPARAM keys=0){SendMessageW(window,message,keys,MAKELPARAM(p.x,p.y));};
    SelectArea({80,80,900,460});
    ChooseTool(RectTool);
    Annotation rect{RectTool,{120,100},{240,160}};
    rect.style=Defaults(RectTool);
    Add(rect);
    auto dc=GetDC(window);
    auto handle=GetPixel(dc,200,180);
    auto outside=GetPixel(dc,220,176);
    ReleaseDC(window,dc);
    RequirePreview(handle==RGB(255,255,255),"selected mark handle has a white center");
    RequirePreview(outside==RGB((220+176)%241,176%239,220%251),"selected mark has no dashed border");
    auto corners=MarkHandles(rect);
    for(int index:{0,2,4,6}){
        annotations[0]=rect;
        const auto corner=OverlayPoint(corners[index]),anchor=OverlayPoint(corners[(index+4)%8]);
        POINT target{corner.x+(corner.x-anchor.x)/2,corner.y+(corner.y-anchor.y)/3};
        mouse(WM_LBUTTONDOWN,corner,MK_LBUTTON);
        RequirePreview(markHandle==index,"corner starts annotation resize");
        mouse(WM_MOUSEMOVE,target,MK_LBUTTON|MK_SHIFT);
        auto scaled=Bounds(annotations[0]);
        auto fixed=MarkHandles(annotations[0])[(index+4)%8];
        auto expected=ImagePoint(anchor);
        RequirePreview(abs((scaled.right-scaled.left)-2*(scaled.bottom-scaled.top))<=1&&fixed.x==expected.x&&fixed.y==expected.y,"Shift preserves aspect ratio and opposite corner");
        mouse(WM_MOUSEMOVE,target,MK_LBUTTON);
        auto free=Bounds(annotations[0]);
        RequirePreview((free.right-free.left)==abs(target.x-anchor.x)&&(free.bottom-free.top)==abs(target.y-anchor.y),"unmodified drag remains free");
        mouse(WM_LBUTTONUP,target);
    }
    SelectArea({80,80,900,460});
    ChooseTool(Step);
    auto expectedColor=ButtonPixels(GetDlgItem(window,202));
    mouse(WM_LBUTTONDOWN,{760,190},MK_LBUTTON);
    mouse(WM_LBUTTONUP,{760,190});
    RequirePreview(editor&&EditingStep(),"step opens a text editor");
    auto editorBounds=[&]{
        RECT bounds{};
        GetWindowRect(editor,&bounds);
        MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&bounds),2);
        return bounds;
    };
    auto replaceStepText=[&](const wchar_t* value){
        SendMessageW(editor,EM_SETSEL,0,-1);
        SendMessageW(editor,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(value));
    };
    auto empty=editorBounds();
    const auto emptyFrame=MarkSelectionFrame(annotations[selectedMark]);
    replaceStepText(L"说明 Step");
    auto shortText=editorBounds();
    RequirePreview(shortText.left>760&&shortText.right>empty.right&&shortText.right<selection.right,"step editor fits text beside number");
    const auto shortFrame=MarkSelectionFrame(annotations[selectedMark]);
    const auto pad=Scale(window,4);
    RequirePreview(shortFrame.left==emptyFrame.left&&shortFrame.right==shortText.right+pad&&shortFrame.right>emptyFrame.right,
                   "step frame grows from the badge to the live caption");
    SendMessageW(editor,EM_SETSEL,static_cast<WPARAM>(-1),-1);
    POINT caret{};
    RequirePreview(GetFocus()==editor&&GetCaretPos(&caret)&&caret.x>0&&caret.x<shortText.right-shortText.left&&
                   caret.y>=0&&caret.y<shortText.bottom-shortText.top,"step caret follows the text inside the editor");
    if(auto imc=ImmGetContext(editor)){
        CANDIDATEFORM candidate{};
        const bool anchored=ImmGetCandidateWindow(imc,0,&candidate)&&candidate.dwStyle==CFS_EXCLUDE&&
            candidate.ptCurrentPos.x==caret.x&&candidate.ptCurrentPos.y==caret.y;
        ImmReleaseContext(editor,imc);
        RequirePreview(anchored,"IME candidates follow the step caret");
    }
    replaceStepText(L"步骤说明包含中文和 English text so the label must wrap at the right edge of the capture.");
    auto wrapped=editorBounds();
    if(wrapped.right!=selection.right||wrapped.bottom-wrapped.top<=shortText.bottom-shortText.top)
        std::cerr<<"Step text width/height "<<shortText.right-shortText.left<<'/'<<shortText.bottom-shortText.top<<" -> "<<wrapped.right-wrapped.left<<'/'<<wrapped.bottom-wrapped.top<<", right="<<wrapped.right<<", capture right="<<selection.right<<'\n';
    RequirePreview(wrapped.right==selection.right&&wrapped.bottom-wrapped.top>shortText.bottom-shortText.top,"step editor wraps and grows within capture");
    const auto wrappedFrame=MarkSelectionFrame(annotations[selectedMark]);
    RequirePreview(wrappedFrame.bottom==wrapped.bottom+pad&&wrappedFrame.bottom>shortFrame.bottom,
                   "step frame encloses the last wrapped line while typing");
    RequirePreview(SendMessageW(editor,EM_GETLINECOUNT,0,0)>1,"native input wraps at the right edge");
    auto wrappedRows=RECT{wrapped.left-selection.left,wrapped.top-selection.top+shortText.bottom-shortText.top,
                          wrapped.right-selection.left,wrapped.bottom-selection.top};
    RequirePreview(Crop(composed,wrappedRows).pixels!=Crop(base,wrappedRows).pixels,"wrapped lines render onto the capture");
    UpdateWindow(editor);
    dc=GetDC(editor);
    // Compare displayed wrapped glyphs with the EDIT layout that supplies caret and mouse hit testing.
    RECT client{};GetClientRect(editor,&client);
    auto nativeDC=CreateCompatibleDC(dc);
    auto bitmap=CreateCompatibleBitmap(dc,client.right,client.bottom);
    auto previousBitmap=SelectObject(nativeDC,bitmap);
    CallWindowProcW(editorProc,editor,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(nativeDC),PRF_CLIENT);
    // Screen and memory DCs may use different subpixel antialiasing.
    // Compare the position of the ink on each wrapped line instead of its RGB values.
    const auto surface=ui::Colors(context).surface;
    auto inkBounds=[&](HDC target,int top,int bottom){
        RECT ink{client.right,bottom,0,top};
        for(int y=top;y<bottom;++y)for(int x=0;x<client.right;++x){
            const auto pixel=GetPixel(target,x,y),bg=surface;
            if(std::abs(GetRValue(pixel)-GetRValue(bg))+std::abs(GetGValue(pixel)-GetGValue(bg))+std::abs(GetBValue(pixel)-GetBValue(bg))<120)continue;
            ink.left=std::min<LONG>(ink.left,x);ink.top=std::min<LONG>(ink.top,y);
            ink.right=std::max<LONG>(ink.right,x+1);ink.bottom=std::max<LONG>(ink.bottom,y+1);
        }
        return ink;
    };
    bool aligned=true;
    const int lines=static_cast<int>(SendMessageW(editor,EM_GETLINECOUNT,0,0));
    for(int line=0;line<lines;++line){
        auto lineY=[&](int n){return GET_Y_LPARAM(SendMessageW(editor,EM_POSFROMCHAR,SendMessageW(editor,EM_LINEINDEX,n,0),0));};
        int top=std::max<int>(0,lineY(line)),bottom=line+1<lines?std::min<int>(client.bottom,lineY(line+1)):client.bottom;
        if(top>=bottom)continue;
        auto visible=inkBounds(dc,top,bottom),expected=inkBounds(nativeDC,top,bottom);
        if(IsRectEmpty(&expected)||std::abs(visible.left-expected.left)>2||std::abs(visible.right-expected.right)>2||
           std::abs(visible.top-expected.top)>2||std::abs(visible.bottom-expected.bottom)>2){
            std::cerr<<"step line "<<line<<" screen "<<visible.left<<','<<visible.top<<','<<visible.right<<','<<visible.bottom
                     <<" expected "<<expected.left<<','<<expected.top<<','<<expected.right<<','<<expected.bottom<<'\n';
            aligned=false;
        }
    }
    SelectObject(nativeDC,previousBitmap);DeleteObject(bitmap);DeleteDC(nativeDC);ReleaseDC(editor,dc);
    RequirePreview(aligned,"visible step glyphs follow native caret layout on every line");
    auto secondLine=SendMessageW(editor,EM_LINEINDEX,1,0);
    RequirePreview(secondLine>0,"second wrapped line has text");
    auto index=static_cast<WPARAM>(secondLine+1);
    SendMessageW(editor,EM_SETSEL,index,index);
    auto position=SendMessageW(editor,EM_POSFROMCHAR,index,0);
    RequirePreview(GetCaretPos(&caret)&&caret.x==GET_X_LPARAM(position)&&caret.y==GET_Y_LPARAM(position),
                   "moving the insertion point into a wrapped line follows its glyphs");
    auto live=composed.pixels;
    CommitText();
    RequirePreview(live==composed.pixels,"step preview pixels match committed output");
    mouse(WM_LBUTTONDOWN,{760,190},MK_LBUTTON);
    mouse(WM_LBUTTONUP,{760,190});
    RequirePreview(ButtonPixels(GetDlgItem(window,202))==expectedColor,"properties are painted immediately after selecting a step");
    mouse(WM_LBUTTONDBLCLK,{shortText.left+2,shortText.top+3});
    RequirePreview(editor&&EditingStep(),"wrapped step text is editable by double-click");
    replaceStepText(L"说明 Step");
    auto reduced=MarkSelectionFrame(annotations[selectedMark]);
    RequirePreview(EqualRect(&reduced,&shortFrame),"deleting wrapped text shrinks the live step frame");
    replaceStepText(L"");
    reduced=MarkSelectionFrame(annotations[selectedMark]);
    RequirePreview(EqualRect(&reduced,&emptyFrame),"clearing a saved caption returns the live frame to the badge");
    CommitText();
    RequirePreview(annotations[0].text.empty(),"step text can be cleared");
    std::cout<<"PASS annotation selection, four Shift corners, step layout, and immediate property paint\n";
}
void ExerciseLabelEditor(HWND window){
    SelectArea({80,80,900,460});
    ChooseTool(Label);
    const auto savedStyle=styles[Label];
    styles[Label].textStyle=2;
    styles[Label].opacity=70;
    SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(160,160));
    RequirePreview(editor&&!EditingStep(),"label opens native text input");
    const auto empty=AnnotationEditorBounds();
    auto replace=[&](const wchar_t* text){
        SendMessageW(editor,EM_SETSEL,0,-1);
        SendMessageW(editor,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(text));
        return AnnotationEditorBounds();
    };
    const auto shortLine=replace(L"截图 Screenshot");
    if(shortLine.left!=empty.left||shortLine.top!=empty.top||shortLine.right<=empty.right||shortLine.bottom!=empty.bottom)
        std::cerr<<"empty "<<empty.left<<','<<empty.top<<','<<empty.right<<','<<empty.bottom
                 <<"; short "<<shortLine.left<<','<<shortLine.top<<','<<shortLine.right<<','<<shortLine.bottom
                 <<"; lines "<<SendMessageW(editor,EM_GETLINECOUNT,0,0)<<'\n';
    RequirePreview(shortLine.left==empty.left&&shortLine.top==empty.top&&shortLine.right>empty.right&&
        shortLine.bottom==empty.bottom,"short mixed-script label grows horizontally");
    const auto twoLines=replace(L"截图 Screenshot\r\n第二行");
    RequirePreview(twoLines.bottom>shortLine.bottom&&twoLines.right==shortLine.right,"new line increases only height");
    const auto shorter=replace(L"A");
    RequirePreview(shorter.right<twoLines.right&&shorter.bottom<twoLines.bottom,"deletion shrinks both dimensions");
    const auto noText=replace(L"");
    RequirePreview(EqualRect(&empty,&noText)&&composed.pixels==base.pixels,"empty input restores minimum box and clears draft pixels");
    replace(L"文字输入 Test\r\n第二行");
    const auto expected=TextAnnotation(L"文字输入 Test\r\n第二行");
    RequirePreview(composed.pixels==shot::Render(base,std::span(&expected,1)).pixels,"incremental outlined preview matches full render");
    SavePreview(window,L"text-editor-fit.png");
    CommitText();
    RequirePreview(applied==1&&composed.pixels==shot::Render(base,std::span(annotations)).pixels,"commit preserves rendered label");

    Annotation cover{RectTool,{95,85},{130,120}};
    cover.style=Defaults(RectTool);
    cover.style.filled=true;
    Add(cover);
    const auto committed=composed.pixels;
    OpenAnnotationEditor(0);
    replace(L"被上层标注覆盖");
    auto edited=annotations;
    edited[0].text=L"被上层标注覆盖";
    RequirePreview(composed.pixels==shot::Render(base,std::span(edited)).pixels,"editing older text preserves annotations above it");
    CommitText(true);
    RequirePreview(composed.pixels==committed,"escaping an existing label restores the committed output");

    SelectArea({80,80,900,460});
    ChooseTool(Label);
    textPoint=ImagePoint({selection.right-1,selection.bottom-1});
    OpenAnnotationEditor(-1);
    const auto edge=replace(L"Long single word near the right and bottom edges 0123456789");
    const auto lineCount=SendMessageW(editor,EM_GETLINECOUNT,0,0);
    RequirePreview(edge.left>=selection.left&&edge.top>=selection.top&&edge.right==selection.right&&
        edge.bottom<=selection.bottom&&lineCount>1,"edge input wraps within the selection");
    CommitText(true);
    styles[Label]=savedStyle;
    std::cout<<"PASS text editor grows and shrinks; edge wrapping, cancellation, composition order, and preview pixels\n";
}
void ExerciseColorDialog(HWND window){
    SelectArea({120,150,830,500});
    ChooseTool(Label);
    textPoint={15,15};
    OpenAnnotationEditor(-1);
    SendMessageW(editor,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"颜色预览"));
    const auto original=composed.pixels;
    static constexpr COLORREF color=RGB(223,34,77);
    static bool accept,centered,previewed;
    static unsigned ticks;
    for(bool confirm:{false,true}){
        accept=confirm;centered=previewed=false;ticks=0;
        auto timer=SetTimer(window,47,60,[](HWND owner,UINT,UINT_PTR,DWORD){
            auto dialog=GetLastActivePopup(owner);
            if(dialog==owner||!GetDlgItem(dialog,COLOR_RED))return;
            if(++ticks==1){
                RECT r{};GetWindowRect(dialog,&r);
                POINT center{(selection.left+selection.right)/2,(selection.top+selection.bottom)/2};
                ClientToScreen(owner,&center);
                centered=abs((r.left+r.right)/2-center.x)<=1&&abs((r.top+r.bottom)/2-center.y)<=1;
                SendMessageW(dialog,RegisterWindowMessageW(SETRGBSTRINGW),0,color);
            }else if(styles[Label].color==color||ticks>=25){
                auto expected=TextAnnotation(L"颜色预览");
                previewed=styles[Label].color==color&&!IsWindowVisible(editor)&&
                    composed.pixels==shot::Render(base,std::span(&expected,1)).pixels;
                PostMessageW(dialog,WM_COMMAND,accept?IDOK:IDCANCEL,0);
            }
        });
        SendMessageW(window,WM_COMMAND,202,0);
        KillTimer(window,timer);
        RequirePreview(centered&&previewed,"native colour dialog centres on selection and previews before confirmation");
        RequirePreview(GetFocus()==editor&&IsWindowVisible(editor),"colour dialog restores the active editor");
        RequirePreview((composed.pixels==original)!=confirm,"cancel restores the draft, confirm keeps the colour");
    }
    CommitText();
    RequirePreview(annotations.back().style.color==color,"confirmed colour survives commit");
}
void ExerciseStepColor(HWND window){
    SelectArea({120,150,830,500});ChooseTool(Step);
    Annotation mark{Step,{570,60},{570,60}};
    mark.number=12;mark.style=styles[Step];Add(mark);
    OpenAnnotationEditor(selectedMark);
    static bool confirm,visibleDuringPick;
    const auto previousStyle=styles[Step];
    for(const auto text:{L"第 12 步 Test",L"第 12 步 Test 接下来验证自动换行后的文字位置"}){
        SetWindowTextW(editor,text);
        SendMessageW(editor,EM_SETSEL,2,4);
        auto lineStarts=[]{
            std::vector<LRESULT> indices;
            const auto count=SendMessageW(editor,EM_GETLINECOUNT,0,0);
            for(int i=0;i<count;++i)indices.push_back(SendMessageW(editor,EM_LINEINDEX,i,0));
            return indices;
        };
        const auto before=lineStarts();
        const auto bounds=AnnotationEditorBounds();
        const auto font=SendMessageW(editor,WM_GETFONT,0,0);
        for(bool accept:{false,true}){
            confirm=accept;visibleDuringPick=false;
            const auto original=annotations[selectedMark].style.color;
            const auto timer=SetTimer(window,48,50,[](HWND owner,UINT,UINT_PTR id,DWORD){
                auto dialog=GetLastActivePopup(owner);
                if(dialog==owner||!GetDlgItem(dialog,COLOR_RED))return;
                KillTimer(owner,id);
                visibleDuringPick=IsWindowVisible(editor)!=FALSE;
                SendMessageW(dialog,RegisterWindowMessageW(SETRGBSTRINGW),0,annotations[selectedMark].style.color^0xffffff);
                PostMessageW(dialog,WM_COMMAND,confirm?IDOK:IDCANCEL,0);
            });
            SendMessageW(window,WM_COMMAND,202,0);KillTimer(window,timer);
            const auto after=AnnotationEditorBounds();
            RequirePreview(visibleDuringPick&&font==SendMessageW(editor,WM_GETFONT,0,0)&&
                EqualRect(&bounds,&after)&&before==lineStarts(),"changing step colour must preserve the visible editor and its line breaks");
            RequirePreview(GetFocus()==editor&&SendMessageW(editor,EM_GETSEL,0,0)==MAKELONG(2,4)&&
                annotations[selectedMark].style.color==(accept?(original^0xffffff):original),"step colour and text selection after closing picker");
        }
    }
    CommitText();styles[Step]=previousStyle;
}
void ExerciseCapturePng(){
    Image image(16,16);
    for(size_t i=0;i<image.pixels.size();i+=4){
        image.pixels[i]=24;image.pixels[i+1]=64;image.pixels[i+2]=117;image.pixels[i+3]=static_cast<BYTE>(i%3?255:145);
    }
    auto rounded=shot::Effects(image,5);
    auto stream=EncodeCapturePng(rounded);
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    RequirePreview(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))),"create PNG decoder");
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    RequirePreview(SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder)),"decode clipboard PNG");
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    RequirePreview(SUCCEEDED(decoder->GetFrame(0,&frame)),"PNG frame");
    UINT width{},height{};
    RequirePreview(SUCCEEDED(frame->GetSize(&width,&height))&&width==rounded.width&&height==rounded.height,"PNG image dimensions");
    Image actual(width,height);
    RequirePreview(SUCCEEDED(frame->CopyPixels(nullptr,width*4,static_cast<UINT>(actual.pixels.size()),actual.pixels.data()))&&actual.pixels==rounded.pixels,
        "PNG exact color and alpha match the composed image");
    const auto file=ExeDirectory()/L"preview-fixtures"/L"alpha-output.png";
    SaveCapturePng(rounded,file);
    const auto saved=LoadImageFile(file);
    RequirePreview(saved.width==actual.width&&saved.height==actual.height&&saved.pixels==actual.pixels,"saved and clipboard image match");
    useBackground=true;
    captureBackground=Image(51,43);
    std::fill(captureBackground.pixels.begin(),captureBackground.pixels.end(),BYTE{255});
    capturePadding={3,5,7,9};
    cornerRadius=0;
    composed=image;
    for(size_t i=0;i<composed.pixels.size();i+=4){
        composed.pixels[i]=BYTE(i/4);
        composed.pixels[i+3]=255;
    }
    effectPreview={};
    const auto composite=OutputImage();
    const auto capture=Crop(composite,{3,5,19,21});
    RequirePreview(capture.pixels==composed.pixels,"native-size composition preserves every capture pixel");
    SaveCapturePng(composite,file.parent_path()/L"background-output.png");
    RequirePreview(LoadImageFile(file.parent_path()/L"background-output.png").pixels==EffectPreview().pixels,
                   "opaque background preview matches exported PNG pixels");
    std::cout<<"PASS clipboard PNG preserves dimensions, exact colors and alpha\n";
}
void MeasureTextInput(HWND window){
    using Clock=std::chrono::steady_clock;
    screen=Image(3840,2160);
    std::fill(screen.pixels.begin(),screen.pixels.end(),BYTE{255});
    monitorRect={0,0,3840,2160};
    SetWindowPos(window,nullptr,0,0,3840,2160,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    SelectArea({0,0,3840,2160});
    Annotation highlight{Highlight,{80,80},{900,500}};
    highlight.style=Defaults(Highlight);
    Add(highlight);
    ChooseTool(Label);
    SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(1050,200));
    RequirePreview(editor!=nullptr,"benchmark input control");
    std::vector<double> timings;
    for(int i=0;i<24;++i){
        const auto started=Clock::now();
        SendMessageW(editor,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"文a"));
        timings.push_back(std::chrono::duration<double,std::milli>(Clock::now()-started).count());
    }
    std::sort(timings.begin(),timings.end());
    std::cout<<"3840x2160 capture with highlight, 24 input events: median "<<timings[timings.size()/2]
             <<" ms, p90 "<<timings[timings.size()*9/10]<<" ms\n";
    CommitText(true);
}
int main(int argc,char** argv){HWND window{};try{
    if(argc>=2&&(std::string_view(argv[1])=="--scroll-live"||std::string_view(argv[1])=="--scroll-window"))SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ComApartment com;INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_BAR_CLASSES|ICC_WIN95_CLASSES};InitCommonControlsEx(&cc);
    if(argc==3&&std::string_view(argv[1])=="--window-bounds"){
        RequirePreview(SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)!=nullptr,"per-monitor DPI coordinates");
        ExerciseWindowBounds(reinterpret_cast<HWND>(std::stoull(argv[2])));
        return 0;
    }
    WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=PreviewFixtureProc;cls.lpszClassName=L"zBox.Screenshot.PreviewTest";RegisterClassW(&cls);
    stopping=true;screen=Image(1100,760);for(uint32_t y=0;y<screen.height;++y)for(uint32_t x=0;x<screen.width;++x){auto p=&screen.pixels[(y*screen.width+x)*4];p[0]=BYTE(x%251);p[1]=BYTE(y%239);p[2]=BYTE((x+y)%241);p[3]=255;}monitorRect={0,0,1100,760};
    window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,cls.lpszClassName,L"zBox synthetic annotation regression",WS_POPUP,40,40,1100,760,nullptr,nullptr,cls.hInstance,nullptr);RequirePreview(window!=nullptr,"create preview fixture");ShowWindow(window,SW_SHOWNOACTIVATE);RequirePreview(!(GetWindowLongPtrW(GetDlgItem(window,110),GWL_STYLE)&WS_VISIBLE),"cancel removed from mode toolbar");
    if(argc==5&&std::string_view(argv[1])=="--scroll-window"){
        ExerciseScrollWindow(window,reinterpret_cast<HWND>(std::stoull(argv[2])),std::stoul(argv[3]),argv[4]);
        DestroyWindow(window);return 0;
    }
    if(argc==2&&std::string_view(argv[1])=="--text-perf"){MeasureTextInput(window);DestroyWindow(window);return 0;}
    if(argc==2&&std::string_view(argv[1])=="--scroll-live"){ExerciseLiveScroll(window);DestroyWindow(window);return 0;}
    if(argc==2&&std::string_view(argv[1])=="--save-dialog"){ExerciseSaveSuggestion(window);DestroyWindow(window);return 0;}
    ExerciseSelectionMask(window);
    SelectArea({0,0,1100,760});
    useBackground=true;captureColor=RGB(38,56,88);
    const auto placement=CapturePlacement();
    RECT client{};GetClientRect(window,&client);
    RequirePreview(placement.background&&placement.canvas.left>=0&&placement.canvas.top>=0&&
        placement.canvas.right<=client.right&&placement.canvas.bottom<=client.bottom&&
        placement.subject.left>placement.canvas.left,"full-display preview fits its padding on screen");
    const POINT center{550,380};
    const auto mapped=ImagePoint(OverlayPoint(center));
    RequirePreview(std::abs(mapped.x-center.x)<=1&&std::abs(mapped.y-center.y)<=1,"editing coordinates follow the preview scale");
    useBackground=false;captureColor.reset();
    SelectArea({80,80,500,400});cornerRadius=20;
    const auto firstPreview=EffectPreview().pixels;
    RequirePreview(firstPreview.front()==245,"rounded corner uses the checkerboard");
    Annotation highlight{Highlight,{40,40},{180,120}};highlight.style=Defaults(Highlight);
    Add(highlight);
    RequirePreview(EffectPreview().pixels!=firstPreview,"annotations invalidate the cached effect preview");
    cornerRadius=0;effectsVisible=false;
    for(auto value:{RectTool,OvalTool,Line,Arrow,Pencil,Mosaic,Step,Highlight}){
        SelectArea({80,80,900,460});ChooseTool(value);UpdateWindow(window);
        SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(160,160));auto count=paints;
        SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(330,280));
        RequirePreview(draft.has_value()&&applied==0,"draft must remain uncommitted");RequirePreview(composed.pixels!=base.pixels,"draft must render before release");if(paints<=count)std::cerr<<"visible="<<IsWindowVisible(window)<<" overlay="<<(overlay==window)<<" paints="<<paints<<" pending="<<GetUpdateRect(window,nullptr,FALSE)<<"\n";RequirePreview(paints>count,"canvas was not painted before mouse-up");
        auto first=composed.pixels;count=paints;SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(460,340));
        if(value!=Step)RequirePreview(composed.pixels!=first,"drag endpoint must update preview");RequirePreview(paints>count,"subsequent move must paint immediately");if(value==RectTool)SavePreview(window,L"rectangle-before-mouse-up.png");
        SendMessageW(window,WM_LBUTTONUP,0,MAKELPARAM(460,340));RequirePreview(applied==1&&!draft,"commit once on release");CommitText();std::cout<<"PASS live tool "<<int(value)<<'\n';
    }
    SelectArea({80,80,900,460});ChooseTool(Pencil);
    SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(160,160));
    for(int x=162;x<200;x+=2)SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x,160+x%4));
    RequirePreview(composePending&&draft->points.size()==20,"dense pencil input retains the samples until the next frame");
    SendMessageW(window,WM_TIMER,3,0);
    RequirePreview(!composePending&&composed.pixels==shot::Render(base,std::span(&*draft,1)).pixels,"paced pencil preview matches export");
    SendMessageW(window,WM_LBUTTONUP,0,MAKELPARAM(201,161));
    RequirePreview(annotations.back().points.back().x==121,"release keeps the final pencil point");
    for(auto value:{Pencil,Mosaic})for(int effect:{1,2})for(bool region:{false,true}){
        SelectArea({80,80,900,460});styles[value]=Defaults(value);styles[value].effect=effect;styles[value].region=region;ChooseTool(value);UpdateWindow(window);SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(160,160));auto count=paints;SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(330,280));RequirePreview(applied==0&&draft&&composed.pixels!=base.pixels&&paints>count,"blur/mosaic brush and region preview");SendMessageW(window,WM_LBUTTONUP,0,MAKELPARAM(330,280));
    }
    SelectArea({80,80,900,460});ChooseTool(Label);SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(160,160));RequirePreview(editor!=nullptr,"text editor");auto count=paints;SendMessageW(editor,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"实时预览 Live preview"));RequirePreview(applied==0&&composed.pixels!=base.pixels&&paints>count,"text must render while editing");CommitText();RequirePreview(applied==1,"text committed once");
    ExerciseLabelEditor(window);
    ExerciseColorDialog(window);
    ExerciseStepColor(window);
    for(bool english:{false,true})for(int logicalWidth:{640,800,1024,1440}){
        context.english=english;SetWindowPos(window,nullptr,0,0,Scale(window,logicalWidth),Scale(window,760),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        for(auto value:{RectTool,OvalTool,Line,Arrow,Pencil,Mosaic,Label,Step,Highlight}){tool=Select;ChooseTool(value);LONG top=-1,right=propertyBar.left;for(auto control:propertyControls){RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&r),2);if(top<0)top=r.top;RequirePreview(r.top==top,"property row wrapped");RequirePreview(r.left>=right&&r.right<=propertyBar.right,"property clipped or overlaps");right=r.right;} if(value==Label&&logicalWidth==1024){UpdateWindow(window);SavePreview(window,english?L"text-options-en.png":L"text-options-zh.png");}}
        CheckCaptureHint(window);
    }
    ExerciseAnnotationEditing(window);ExerciseFeedback(window);ExerciseOCRLayout(window);ExerciseCapturePng();DestroyWindow(window);std::cout<<"PASS all tools paint during input; Chinese/English single-row options at 640/800/1024/1440 DIP\n";return 0;
}catch(const std::exception& e){if(window)DestroyWindow(window);std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
