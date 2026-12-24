HWND resultWindow{},resultText{},resultStatus{};
ui::LightAppTitleBar resultTitleBar;
constexpr int ResultHeader=ui::LightAppTitleBar::Height;
Image resultImage;
HFONT resultFont{};
constexpr int ocrActions[]={400,401,402,404,403};
struct ResultWork {std::mutex mutex;std::stop_source stop;bool done=false;std::wstring original,error;};
std::shared_ptr<ResultWork> resultWork;
void ThemeResults(){
    ui::ThemeWindow(resultWindow,context);
    ui::ApplyLightAppIcon(resultWindow,context);
    SetWindowTextW(resultWindow,context.english?L"Recognize text":L"OCR 文字识别");
    resultTitleBar.SetAppearance(context);
    if(resultText)ui::ThemeNativeScrollControl(resultText,context);
}
std::wstring WindowText(HWND hwnd){int length=GetWindowTextLengthW(hwnd);std::wstring value(length+1,L'\0');GetWindowTextW(hwnd,value.data(),length+1);value.resize(length);return value;}
bool CopyText(HWND owner,const std::wstring& value){if(value.empty()||!OpenClipboard(owner))return false;auto memory=GlobalAlloc(GMEM_MOVEABLE,(value.size()+1)*sizeof(wchar_t));if(!memory){CloseClipboard();return false;}auto p=GlobalLock(memory);if(!p){GlobalFree(memory);CloseClipboard();return false;}memcpy(p,value.c_str(),(value.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);bool ok=EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,memory);if(!ok)GlobalFree(memory);CloseClipboard();return ok;}
void CloseResults(){
    if(resultWork)resultWork->stop.request_stop();
    resultWork.reset();
    if(resultWindow)DestroyWindow(resultWindow);
    resultWindow=resultText=resultStatus=nullptr;
    if(resultFont)DeleteObject(resultFont);
    resultFont=nullptr;
    resultImage={};
}
std::wstring MergeRecognizedLines(std::wstring_view text){
    const std::wstring_view breaks=L"\r\n\v\f\x85\u2028\u2029";
    auto whitespace=[](wchar_t c){return iswspace(c)||c==0x3000||c==0xa0;};
    std::wstring merged;
    while(!text.empty()){
        const auto end=text.find_first_of(breaks);
        auto line=text.substr(0,end);
        while(!line.empty()&&whitespace(line.front()))line.remove_prefix(1);
        while(!line.empty()&&whitespace(line.back()))line.remove_suffix(1);
        if(!line.empty()){
            if(!merged.empty()&&merged.back()<128&&line.front()<128)merged+=L' ';
            merged+=line;
        }
        if(end==text.npos)break;
        text.remove_prefix(end+1);
    }
    return merged;
}
std::wstring ResultEditText(std::wstring_view text){
    std::wstring edit;
    for(size_t i=0;i<text.size();++i){
        if(text[i]==L'\n'&&(i==0||text[i-1]!=L'\r'))edit+=L'\r';
        edit+=text[i];
    }
    return edit;
}
void SetResultsBusy(bool busy){
    SendMessageW(resultText,EM_SETREADONLY,busy,0);
    for(int id:{400,401,402,403})if(auto button=GetDlgItem(resultWindow,id))EnableWindow(button,!busy);
}
void StartRecognition(){
    if(resultWork)return;
    auto work=std::make_shared<ResultWork>();
    std::thread([work,image=resultImage]{
        std::wstring original,error;
        try{original=shot::Recognize(image,work->stop.get_token());}
        catch(const winrt::hresult_error& e){error=std::wstring(e.message());}
        catch(const std::exception& e){error=Wide(e.what());}
        std::lock_guard lock(work->mutex);
        work->original=std::move(original);
        work->error=std::move(error);
        work->done=true;
    }).detach();
    resultWork=work;
    SetWindowTextW(resultText,L"");
    SetResultsBusy(true);
    SetWindowTextW(resultStatus,context.english?L"Recognizing Chinese and English locally…":L"正在本地识别中文和英文…");
}
LRESULT CALLBACK ResultEditProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){if(msg==WM_KEYDOWN&&wp==VK_ESCAPE){PostMessageW(GetParent(hwnd),WM_CLOSE,0,0);return 0;}if(msg==WM_KEYDOWN&&wp=='A'&&GetKeyState(VK_CONTROL)<0){SendMessageW(hwnd,EM_SETSEL,0,-1);return 0;}if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,ResultEditProc,1);return DefSubclassProc(hwnd,msg,wp,lp);}
void LayoutResults(){
    RECT r{};
    GetClientRect(resultWindow,&r);
    const int dpi=GetDpiForWindow(resultWindow),w=MulDiv(r.right,96,dpi),h=MulDiv(r.bottom,96,dpi)-ResultHeader;
    const int padding=18,gap=16,previewWidth=260;
    auto move=[&](HWND window,int x,int y,int width,int height){
        SetWindowPos(window,nullptr,Scale(resultWindow,x),Scale(resultWindow,ResultHeader+y),
                     Scale(resultWindow,width),Scale(resultWindow,height),SWP_NOZORDER);
    };
    auto edit=[&](HWND window,int x,int width){
        move(window,x,52,width,h-116);
        RECT content{};
        GetClientRect(window,&content);
        InflateRect(&content,-Scale(resultWindow,12),-Scale(resultWindow,10));
        if(!IsRectEmpty(&content))SendMessageW(window,EM_SETRECT,0,reinterpret_cast<LPARAM>(&content));
    };
    move(resultStatus,padding,12,w-2*padding,32);
    edit(resultText,padding+previewWidth+gap,w-2*padding-previewWidth-gap);
    auto dc=GetDC(resultWindow);
    auto old=SelectObject(dc,uiFont);
    int right=w-padding;
    for(auto it=std::rbegin(ocrActions);it!=std::rend(ocrActions);++it){
        auto button=GetDlgItem(resultWindow,*it);
        auto title=WindowText(button);
        SIZE size{};
        GetTextExtentPoint32W(dc,title.c_str(),static_cast<int>(title.size()),&size);
        const int width=std::max(64,MulDiv(size.cx,96,dpi)+24);
        move(button,right-width,h-50,width,32);
        right-=width+8;
    }
    SelectObject(dc,old);
    ReleaseDC(resultWindow,dc);
    InvalidateRect(resultWindow,nullptr,FALSE);
}
void PaintResultButton(HWND hwnd,const DRAWITEMSTRUCT& item){
    if(item.CtlID!=403&&!(item.itemState&ODS_DISABLED)){ui::DrawButton(hwnd,item,context);return;}
    const auto colors=ui::Colors(context);
    const bool enabled=!(item.itemState&ODS_DISABLED);
    const auto background=ui::ButtonFill(item,enabled?colors.accent:colors.canvas,ui::PrimaryInk(context));
    ui::Box(item.hDC,item.rcItem,background,background,Scale(hwnd,6));
    Text(item.hDC,WindowText(item.hwndItem),item.rcItem,type::control,
         enabled?ui::PrimaryInk(context):colors.secondary,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
}
void CompleteRecognition(){
    auto work=resultWork;
    if(!work)return;
    std::lock_guard lock(work->mutex);
    if(!work->done)return;
    SetWindowTextW(resultText,ResultEditText(work->original).c_str());
    SetWindowTextW(resultStatus,work->error.empty()?
        (work->original.empty()?(context.english?L"No text found. You can edit the result.":L"未识别到文字，可直接编辑结果。"):
        (context.english?L"Complete":L"已完成")):work->error.c_str());
    SetResultsBusy(false);
    resultWork.reset();
}
void CopyResultText(HWND hwnd,HWND source){
    DWORD begin{},end{};
    SendMessageW(source,EM_GETSEL,reinterpret_cast<WPARAM>(&begin),reinterpret_cast<LPARAM>(&end));
    auto text=WindowText(source);
    const bool selectedRange=end>begin&&end<=text.size();
    if(selectedRange)text=text.substr(begin,end-begin);
    const auto status=text.empty()?(context.english?L"There is no text to copy.":L"没有可复制的文字。"):
        !CopyText(hwnd,text)?(context.english?L"Clipboard unavailable":L"剪贴板不可用，请重试"):
        selectedRange?(context.english?L"Copied selected text":L"已复制所选文字"):(context.english?L"Copied all text":L"已复制全部文字");
    SetWindowTextW(resultStatus,status);
}
LRESULT CALLBACK ResultsProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(auto result=resultTitleBar.Message(msg,wp,lp))return *result;
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_GETMINMAXINFO){
        auto info=reinterpret_cast<MINMAXINFO*>(lp);
        info->ptMinTrackSize={Scale(hwnd,680),Scale(hwnd,420)};
        return 0;
    }
    if(msg==WM_SIZE&&resultText){LayoutResults();return 0;}
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(hwnd,&ps);
        RECT r{};
        GetClientRect(hwnd,&r);
        Fill(dc,r,ui::Colors(context).surface);
        if(resultImage.width){
            const int left=Scale(hwnd,18),top=Scale(hwnd,ResultHeader+52),w=Scale(hwnd,260),h=r.bottom-top-Scale(hwnd,64);
            if(h>0){
                const double ratio=std::min(double(w)/resultImage.width,double(h)/resultImage.height);
                const int iw=std::max(1,static_cast<int>(resultImage.width*ratio)),ih=std::max(1,static_cast<int>(resultImage.height*ratio));
                const int x=left+(w-iw)/2,y=top+(h-ih)/2;
                DrawImage(dc,resultImage,{x,y,x+iw,y+ih});
            }
        }
        resultTitleBar.Paint(dc);
        EndPaint(hwnd,&ps);
        return 0;
    }
    if(msg==WM_CTLCOLORSTATIC||msg==WM_CTLCOLOREDIT){
        auto colors=ui::Colors(context);
        auto dc=reinterpret_cast<HDC>(wp);
        auto background=reinterpret_cast<HWND>(lp)==resultStatus?colors.surface:colors.canvas;
        SetTextColor(dc,reinterpret_cast<HWND>(lp)==resultStatus?colors.secondary:colors.ink);
        SetBkColor(dc,background);
        SetDCBrushColor(dc,background);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    if(msg==WM_DRAWITEM){PaintResultButton(hwnd,*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}
    if(msg==WM_TIMER){CompleteRecognition();return 0;}
    if(msg==WM_COMMAND){
        const int id=LOWORD(wp);
        if(id==404){PostMessageW(hwnd,WM_CLOSE,0,0);return 0;}
        if(resultWork)return 0;
        if(id==400){SetFocus(resultText);SendMessageW(resultText,EM_SETSEL,0,-1);}
        if(id==401){const auto text=MergeRecognizedLines(WindowText(resultText));SetWindowTextW(resultText,text.c_str());}
        if(id==402){
            try{StartRecognition();}
            catch(const std::exception& error){SetWindowTextW(resultStatus,Wide(error.what()).c_str());}
        }
        if(id==403)CopyResultText(hwnd,resultText);
        return 0;
    }
    if(msg==WM_KEYDOWN&&wp==VK_ESCAPE){PostMessageW(hwnd,WM_CLOSE,0,0);return 0;}
    if(msg==WM_CLOSE){CloseResults();Finish(Op::Cancel);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void OpenResults(){
    if(resultWindow){SetForegroundWindow(resultWindow);return;}
    if(!hasSelection||capturePin||editor||dragging)return;
    resultImage=composed;
    WNDCLASSW cls{};
    cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpfnWndProc=ResultsProc;
    cls.lpszClassName=L"zBox.ScreenshotResult";
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hIcon=ui::AppIcon();
    RegisterClassW(&cls);
    const auto monitor=MonitorFromPoint({monitorRect.left+(selection.left+selection.right)/2,
        monitorRect.top+(selection.top+selection.bottom)/2},MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    Check(GetMonitorInfoW(monitor,&info),"OCR result monitor");
    const auto work=info.rcWork;
    const int w=std::min<int>(Scale(overlay,900),work.right-work.left-Scale(overlay,40));
    const int h=std::min<int>(Scale(overlay,620),work.bottom-work.top-Scale(overlay,40));
    const auto title=(context.english?L"Recognize text":L"OCR 文字识别");
    resultWindow=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,cls.lpszClassName,title,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        work.left+(work.right-work.left-w)/2,work.top+(work.bottom-work.top-h)/2,w,h,nullptr,nullptr,cls.hInstance,nullptr);
    Check(resultWindow!=nullptr,"OCR result window");
    try{
        resultTitleBar.Attach(resultWindow,{});
        resultFont=Font(type::reading,GetDpiForWindow(resultWindow));
        auto edit=[&]{
            auto control=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",
                WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,
                0,0,1,1,resultWindow,nullptr,cls.hInstance,nullptr);
            Check(control!=nullptr,"OCR result editor");
            SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(resultFont),TRUE);
            SendMessageW(control,EM_SETLIMITTEXT,1000000,0);
            SetWindowSubclass(control,ResultEditProc,1,0);
            return control;
        };
        resultText=edit();
        resultStatus=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE,0,0,1,1,resultWindow,nullptr,cls.hInstance,nullptr);
        Check(resultStatus!=nullptr,"OCR result status");
        SendMessageW(resultStatus,WM_SETFONT,reinterpret_cast<WPARAM>(captionFont),TRUE);
        const wchar_t* zh[]={L"全选",L"合并换行",L"重新识别",L"复制文字",L"关闭"};
        const wchar_t* en[]={L"Select all",L"Merge lines",L"Recognize again",L"Copy text",L"Close"};
        auto addAction=[&](int id,const wchar_t* title){
            auto button=Button(resultWindow,id,title,0,0,110,32,BS_OWNERDRAW);
            SendMessageW(button,WM_SETFONT,reinterpret_cast<WPARAM>(uiFont),TRUE);
            SetWindowSubclass(button,ResultEditProc,1,0);
        };
        auto addResultAction=[&](int id){addAction(id,context.english?en[id-400]:zh[id-400]);};
        for(int id:ocrActions)addResultAction(id);
        ThemeResults();
        LayoutResults();
        Check(SetTimer(resultWindow,1,100,nullptr)!=0,"OCR results timer");
        StartRecognition();
    }catch(...){CloseResults();throw;}
    StopScroll();
    ShowWindow(overlay,SW_HIDE);
    ShowWindow(resultWindow,SW_SHOW);
    SetForegroundWindow(resultWindow);
}
