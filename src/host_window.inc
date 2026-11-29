// Normal bounds use screen coordinates, including negative offsets on secondary monitors.
RECT hostNormalBounds{};
bool hostMaximized=false,trackHostWindow=false;
std::string savedHostWindow;

RECT InitialHostBounds(){
    savedHostWindow=ReadHostState(dataRoot,HostStateFile::Window);
    LONG x{},y{},width{},height{};
    bool maximized=false;
    std::istringstream input(savedHostWindow);
    const bool saved=(input>>x>>y>>width>>height>>maximized)&&width>0&&height>0&&
        x<=LONG_MAX-width&&y<=LONG_MAX-height;
    RECT bounds{};
    HMONITOR monitor=nullptr;
    if(saved){
        bounds={x,y,x+width,y+height};
        monitor=MonitorFromRect(&bounds,MONITOR_DEFAULTTONULL);
    }
    const bool center=!monitor;
    if(center)monitor=MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};Check(GetMonitorInfoW(monitor,&info),"Host monitor");
    const RECT work=info.rcWork;
    if(!saved){
        auto dpi=GetDpiForSystem();RECT initial{0,0,MulDiv(1040,dpi,96),MulDiv(700,dpi,96)};
        AdjustWindowRectExForDpi(&initial,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,FALSE,WS_EX_COMPOSITED,dpi);
        width=initial.right-initial.left;height=initial.bottom;
    }
    width=std::min(width,work.right-work.left);height=std::min(height,work.bottom-work.top);
    x=center?work.left+(work.right-work.left-width)/2:std::clamp(x,work.left,work.right-width);
    y=center?work.top+(work.bottom-work.top-height)/2:std::clamp(y,work.top,work.bottom-height);
    hostMaximized=saved&&maximized;
    return {x,y,x+width,y+height};
}
void TrackHostBounds(HWND hwnd){
    if(!trackHostWindow||IsIconic(hwnd))return;
    hostMaximized=IsZoomed(hwnd)!=FALSE;
    if(!hostMaximized)GetWindowRect(hwnd,&hostNormalBounds);
}
void SaveHostWindow(){
    if(!trackHostWindow)return;
    const auto& r=hostNormalBounds;
    std::ostringstream out;
    out<<r.left<<' '<<r.top<<' '<<r.right-r.left<<' '<<r.bottom-r.top<<' '<<hostMaximized;
    if(out.str()!=savedHostWindow){
        SaveHostState(dataRoot,HostStateFile::Window,out.str());
        savedHostWindow=out.str();
    }
}
