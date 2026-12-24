// Selection feedback samples the frozen capture, never the dimmed or annotated image.
std::wstring colorFeedback;
#ifdef ZBOX_CAPTURE_PIN_TESTING
bool interceptColorCopy=false;
std::wstring copiedTestColor;
#endif
bool CopyColorValue(HWND owner,const std::wstring& value){
#ifdef ZBOX_CAPTURE_PIN_TESTING
    if(interceptColorCopy){copiedTestColor=value;return true;}
#endif
    return CopyText(owner,value);
}
int SelectionEdges(POINT p,RECT r){
    int margin=Scale(overlay,10);if(r.right<=r.left||r.bottom<=r.top||p.x<r.left-margin||p.x>r.right+margin||p.y<r.top-margin||p.y>r.bottom+margin)return 0;
    if(r.right-r.left<2*margin||r.bottom-r.top<2*margin){
        const int radius=Scale(overlay,3);
        int nearest=0;
        double distance=2.0*radius*radius+1;
        for(auto [handle,edges]:SelectionHandles(r)){
            const auto dx=p.x-handle.x,dy=p.y-handle.y;
            const double squared=double(dx)*dx+double(dy)*dy;
            if(std::abs(dx)<=radius&&std::abs(dy)<=radius&&squared<distance){distance=squared;nearest=edges;}
        }
        if(nearest)return nearest;
    }
    int edges=0;if(std::min(std::abs(p.x-r.left),std::abs(p.x-r.right))<margin)edges|=std::abs(p.x-r.left)<=std::abs(p.x-r.right)?1:2;
    if(std::min(std::abs(p.y-r.top),std::abs(p.y-r.bottom))<margin)edges|=std::abs(p.y-r.top)<=std::abs(p.y-r.bottom)?4:8;return edges;
}
LPCWSTR ResizeCursor(int edges){if((edges&3)&&(edges&12))return edges==5||edges==10?IDC_SIZENWSE:IDC_SIZENESW;return edges&3?IDC_SIZEWE:IDC_SIZENS;}
int ActiveSelectionEdges(POINT p){
    int edges=resizeEdges;
    if((edges&1)&&p.x>originalSelection.right)edges=(edges&~1)|2;
    else if((edges&2)&&p.x<originalSelection.left)edges=(edges&~2)|1;
    if((edges&4)&&p.y>originalSelection.bottom)edges=(edges&~4)|8;
    else if((edges&8)&&p.y<originalSelection.top)edges=(edges&~8)|4;
    return edges;
}
LPCWSTR CaptureCursor(POINT p){
    if(selectionDrag==2)return ResizeCursor(ActiveSelectionEdges(p));
    if(selectionDrag==1||movingMark)return IDC_SIZEALL;
    if(Inside(p,annotationBar)||Inside(p,propertyBar)||Inside(p,hintBar))return IDC_ARROW;
    if(hasSelection&&selectedMark>=0&&static_cast<size_t>(selectedMark)<applied){
        const auto& mark=annotations[selectedMark];
        int handle=markHandle>=0?markHandle:NearestMarkHandle(ImagePoint(p),mark);
        if(handle>=0){
            constexpr int directions[]={5,4,6,2,10,8,9,1};
            return mark.tool==RectTool||mark.tool==OvalTool?ResizeCursor(directions[handle]):IDC_CROSS;
        }
    }
    if(hasSelection){const auto subject=CapturePlacement().subject;int edges=SelectionEdges(p,subject);if(edges)return ResizeCursor(edges);if(tool==Select&&Inside(p,subject))return IDC_HAND;}
    return IDC_CROSS;
}
void DrawSelectionFrame(HDC dc,RECT area,RECT client){
    if(IsRectEmpty(&area))return;
    const auto accent=ui::Colors(context).accent;
    auto source=CreateCompatibleDC(dc);
    auto pixel=CreateCompatibleBitmap(dc,1,1);
    auto previous=SelectObject(source,pixel);
    Fill(source,{0,0,1,1},accent);
    auto tint=[&](RECT rect,BYTE alpha){
        if(!IsRectEmpty(&rect))AlphaBlend(dc,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,
            source,0,0,1,1,{AC_SRC_OVER,0,alpha,0});
    };
    auto frame=[&](RECT r){
        tint({r.left,r.top,r.right,r.top+1},204);
        if(r.bottom-r.top>1)tint({r.left,r.bottom-1,r.right,r.bottom},204);
        tint({r.left,r.top+1,r.left+1,r.bottom-1},204);
        if(r.right-r.left>1)tint({r.right-1,r.top+1,r.right,r.bottom-1},204);
    };
    if(selectionDrag==2&&(rawLast.x!=start.x||rawLast.y!=start.y)){
        const int edges=ActiveSelectionEdges(rawLast);
        if(edges&3){auto x=edges&1?area.left:area.right-1;tint({x,client.top,x+1,client.bottom},102);}
        if(edges&12){auto y=edges&4?area.top:area.bottom-1;tint({client.left,y,client.right,y+1},102);}
    }
    frame(area);
    if(hasSelection&&!windowPreview){
        const int radius=std::max(1,Scale(overlay,3));
        for(const auto& handle:SelectionHandles(area)){
            const auto p=handle.first;
            RECT square{p.x-radius,p.y-radius,p.x+radius,p.y+radius};
            Fill(dc,square,RGB(255,255,255));
            frame(square);
        }
    }
    SelectObject(source,previous);DeleteObject(pixel);DeleteDC(source);
}
RECT MagnifierMonitor(POINT point, RECT client){
    OffsetRect(&client,monitorRect.left,monitorRect.top);
    const POINT desktop{point.x+monitorRect.left,point.y+monitorRect.top};
    const auto display=MonitorRect(MonitorFromPoint(desktop,MONITOR_DEFAULTTONEAREST));
    RECT bounds{};
    IntersectRect(&bounds,&client,&display);
    if(IsRectEmpty(&bounds))bounds=client;
    OffsetRect(&bounds,-monitorRect.left,-monitorRect.top);
    return bounds;
}
const BYTE* CapturePixel(POINT point){
    const auto placement=CapturePlacement();
    if(placement.background&&Inside(point,placement.subject)){
        const auto p=ImagePoint(point);
        const auto& source=isolatedWindow.width?isolatedWindow:base;
        const auto x=std::clamp<LONG>(p.x,0,source.width-1),y=std::clamp<LONG>(p.y,0,source.height-1);
        return source.pixels.data()+(size_t(y)*source.width+x)*4;
    }
    if(point.x<0||point.y<0||point.x>=static_cast<LONG>(screen.width)||point.y>=static_cast<LONG>(screen.height))return nullptr;
    return &screen.pixels[(static_cast<size_t>(point.y)*screen.width+point.x)*4];
}
std::wstring SampleColor(bool hex){
    auto p=CapturePixel(hoverPoint);
    if(!p)return {};
    wchar_t value[64]{};
    if(hex)swprintf_s(value,L"#%02X%02X%02X",p[2],p[1],p[0]);
    else swprintf_s(value,L"rgb(%u, %u, %u)",p[2],p[1],p[0]);
    return value;
}
RECT CaptureBadgeBand(RECT area,RECT client){
    const auto bounds=MagnifierMonitor({area.left,area.top},client);
    const int height=Scale(overlay,30);
    const int y=std::clamp<int>(area.top-height-Scale(overlay,4),bounds.top,std::max<int>(bounds.top,bounds.bottom-height));
    return {bounds.left,y,bounds.right,y+height};
}
void InvalidateCaptureBadge(RECT area){
    if(windowMode||IsRectEmpty(&area))return;
    RECT client{};
    GetClientRect(overlay,&client);
    const auto band=CaptureBadgeBand(area,client);
    InvalidateRect(overlay,&band,FALSE);
}
void DrawCaptureBadge(HDC dc,RECT client){
    const auto placement=CapturePlacement();
    const RECT area=hasSelection?placement.canvas:dragging?Normal(start,last):hoverSelection;
    if(IsRectEmpty(&area)||windowMode)return;
    const auto size=placement.background?
        std::to_wstring(base.width+capturePadding.left+capturePadding.right)+L" × "+std::to_wstring(base.height+capturePadding.top+capturePadding.bottom)+L" px":windowPreview?
        std::to_wstring(base.width)+L" × "+std::to_wstring(base.height)+L" px":
        std::to_wstring(area.right-area.left)+L" × "+std::to_wstring(area.bottom-area.top)+L" px";
    const auto p=capturePin?nullptr:CapturePixel(hoverPoint);
    const std::array<std::wstring,4> parts{size,p?SampleColor(false):L"",p?SampleColor(true):L"",L"R/H"};
    const int pad=Scale(overlay,10),gap=Scale(overlay,12),swatch=Scale(overlay,16),height=Scale(overlay,30);
    auto font=Font(type::caption,GetDpiForWindow(overlay));
    auto old=SelectObject(dc,font);
    std::array<SIZE,4> widths{};
    for(size_t i=0;i<parts.size();++i)GetTextExtentPoint32W(dc,parts[i].c_str(),static_cast<int>(parts[i].size()),&widths[i]);
    const int details=p?5*gap+swatch+1+widths[1].cx+widths[2].cx+widths[3].cx:0;
    const auto bounds=CaptureBadgeBand(area,client);
    const int width=std::min<int>(bounds.right-bounds.left,2*pad+widths[0].cx+details);
    const int x=std::clamp<int>(area.left,bounds.left,std::max<int>(bounds.left,bounds.right-width));
    const int y=bounds.top;
    const RECT badge{x,y,x+width,y+height};
    const auto white=RGB(255,255,255);
    ui::Box(dc,badge,white,white,Scale(overlay,5));
    auto saved=SaveDC(dc);
    IntersectClipRect(dc,badge.left,badge.top,badge.right,badge.bottom);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,RGB(0,0,0));
    int left=x+pad;
    auto draw=[&](size_t i){
        RECT r{left,y,left+widths[i].cx,y+height};
        DrawTextW(dc,parts[i].c_str(),static_cast<int>(parts[i].size()),&r,DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
        left+=widths[i].cx+gap;
    };
    draw(0);
    if(p){
        const int top=y+(height-swatch)/2;
        ui::Box(dc,{left,top,left+swatch,top+swatch},RGB(p[2],p[1],p[0]),RGB(209,209,209),Scale(overlay,2));
        left+=swatch+gap;
        draw(1);
        draw(2);
        Fill(dc,{left,top,left+1,top+swatch},RGB(232,232,232));
        left+=1+gap;
        draw(3);
    }
    RestoreDC(dc,saved);
    SelectObject(dc,old);
    DeleteObject(font);
}
void DrawMagnifier(HDC dc,RECT client){
    if(!RangeFeedbackVisible())return;
    const RECT crop=hasSelection?selection:Normal(start,last);
    const int edges=hasSelection?ActiveSelectionEdges(rawLast):(last.x<start.x?1:2)|(last.y<start.y?4:8);
    const POINT pixel{edges&1?crop.left:edges&2?crop.right:std::clamp(last.x,crop.left,crop.right),
                      edges&4?crop.top:edges&8?crop.bottom:std::clamp(last.y,crop.top,crop.bottom)};
    const auto bounds=MagnifierMonitor(pixel,client);
    const int width=Scale(overlay,178),height=Scale(overlay,200),gap=Scale(overlay,24),margin=Scale(overlay,8);
    const int x=std::clamp<int>(pixel.x+gap+width<=bounds.right-margin?pixel.x+gap:pixel.x-gap-width,
                                bounds.left+margin,std::max<int>(bounds.left+margin,bounds.right-margin-width));
    const int y=std::clamp<int>(pixel.y+gap+height<=bounds.bottom-margin?pixel.y+gap:pixel.y-gap-height,
                                bounds.top+margin,std::max<int>(bounds.top+margin,bounds.bottom-margin-height));
    const auto colors=ui::Colors(context);
    ui::Box(dc,{x,y,x+width,y+height},colors.surface,colors.line,Scale(overlay,8));
    const int left=x+Scale(overlay,5),top=y+Scale(overlay,5),gridSize=Scale(overlay,168);
    const auto grid=[&](int cell){return Scale(overlay,cell*8);};
    auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    for(int row=0;row<21;++row)for(int col=0;col<21;++col){
        const POINT sample{pixel.x+col-10,pixel.y+row-10};
        const auto p=CapturePixel(sample);
        BYTE value[]{p?p[0]:GetBValue(colors.canvas),p?p[1]:GetGValue(colors.canvas),p?p[2]:GetRValue(colors.canvas)};
        if(!Inside(sample,crop))TintCapturePixel(value,CaptureMask,CaptureMaskAlpha);
        auto fill=RGB(value[2],value[1],value[0]);
        const RECT cell{left+grid(col),top+grid(row),left+grid(col+1),top+grid(row+1)};
        SetDCBrushColor(dc,fill);
        FillRect(dc,&cell,brush);
        TintCapturePixel(value,RGB(255,255,255),89);
        SetDCBrushColor(dc,RGB(value[2],value[1],value[0]));
        FrameRect(dc,&cell,brush);
    }
    const int cx=left+grid(10),cy=top+grid(10);
    for(int thickness:{3,1}){
        auto pen=CreatePen(PS_SOLID,thickness,thickness==3?RGB(0,0,0):RGB(255,255,255));
        auto oldPen=SelectObject(dc,pen),oldBrush=SelectObject(dc,GetStockObject(NULL_BRUSH));
        Rectangle(dc,cx,cy,left+grid(11)+1,top+grid(11)+1);
        if(edges&3){MoveToEx(dc,cx,top,nullptr);LineTo(dc,cx,top+gridSize);}
        if(edges&12){MoveToEx(dc,left,cy,nullptr);LineTo(dc,left+gridSize,cy);}
        SelectObject(dc,oldBrush);SelectObject(dc,oldPen);DeleteObject(pen);
    }
    const auto coordinates=std::to_wstring(pixel.x)+L", "+std::to_wstring(pixel.y)+L" px";
    const RECT label{x+margin,y+Scale(overlay,174),x+width-margin,y+height-Scale(overlay,4)};
    Text(dc,L"8×",label,type::caption,colors.ink,DT_LEFT|DT_VCENTER|DT_SINGLELINE,GetDpiForWindow(overlay));
    Text(dc,coordinates,label,type::caption,colors.ink,DT_RIGHT|DT_VCENTER|DT_SINGLELINE,GetDpiForWindow(overlay));
}
void DrawColorFeedback(HDC dc,RECT client){
    if(colorFeedback.empty())return;
    const auto area=hasSelection?selection:client;
    const auto dpi=GetDpiForWindow(overlay);
    const auto title=context.english?L"Color copied":L"颜色已复制";
    auto old=SelectObject(dc,uiFont);
    SIZE heading{},value{};
    GetTextExtentPoint32W(dc,title,lstrlenW(title),&heading);
    auto font=Font(type::detail,dpi);
    SelectObject(dc,font);
    GetTextExtentPoint32W(dc,colorFeedback.c_str(),static_cast<int>(colorFeedback.size()),&value);
    SelectObject(dc,old);DeleteObject(font);
    const int pad=Scale(overlay,14),gap=Scale(overlay,8);
    const int w=std::min<int>(heading.cx+gap+value.cx+2*pad,client.right),h=std::max(heading.cy,value.cy)+Scale(overlay,20);
    const int x=std::clamp<int>((area.left+area.right-w)/2,0,client.right-w);
    const int y=std::clamp<int>((area.top+area.bottom-h)/2,0,std::max<int>(0,client.bottom-h));
    const RECT box{x,y,x+w,y+h};
    auto colors=ui::Colors(context);
    ui::Box(dc,box,colors.surface,colors.line,Scale(overlay,8));
    const int split=x+pad+heading.cx;
    Text(dc,title,{x+pad,y,split,y+h},type::control,colors.ink,DT_LEFT|DT_VCENTER|DT_SINGLELINE,dpi);
    Text(dc,colorFeedback,{split+gap,y,x+w-pad,y+h},type::detail,colors.secondary,DT_LEFT|DT_VCENTER|DT_SINGLELINE,dpi);
}
