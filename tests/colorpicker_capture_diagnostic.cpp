// Reads two pixels only from an explicitly opened synthetic color fixture.
// Does not write screenshots, move the cursor, or access the clipboard.
#include "capture.hpp"
#include "screen_color.hpp"
#include <dwmapi.h>
#include <cstdlib>
#include <iostream>

using namespace zbox;
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc>2||(argc==2&&std::wstring_view(argv[1])!=L"--repeat"&&std::wstring_view(argv[1])!=L"--move-away"))return 2;
        const bool moveAway=argc==2&&std::wstring_view(argv[1])==L"--move-away";
        ComApartment com;HWND fixture=FindWindowW(L"zBox.ColorFixture",L"zBox color fixture");
        if(!fixture||!IsWindowVisible(fixture))throw std::runtime_error("synthetic fixture not visible");
        RECT client{};Check(GetClientRect(fixture,&client),"Fixture bounds");POINT origin{};Check(ClientToScreen(fixture,&origin),"Fixture origin");
        POINT cursor{};Check(GetCursorPos(&cursor),"Cursor");
        const int localX=cursor.x-origin.x,localY=cursor.y-origin.y;
        if(localX<0||localY<0||localX>=client.right/2||localY>=client.bottom/2)throw std::runtime_error("cursor must be inside synthetic red quadrant");
        POINT reference{origin.x+client.right/8,origin.y+client.bottom/3};
        if(std::abs(reference.x-cursor.x)<80&&std::abs(reference.y-cursor.y)<80)throw std::runtime_error("cursor too close to reference point");
        auto monitor=MonitorFromPoint(cursor,MONITOR_DEFAULTTONULL);if(!monitor||monitor!=MonitorFromPoint(reference,MONITOR_DEFAULTTONULL))throw std::runtime_error("fixture spans monitors");
        auto rect=MonitorRect(monitor);const DWORD delays[]={0,250,1000,3000};const int iterations=moveAway?2:argc==2?4:1;const auto started=GetTickCount64();bool matched=true;
        for(int i=0;i<iterations;++i){
            if(moveAway&&i==1){
                std::cout<<"MOVE_POINTER_AWAY_WITHIN_60_SECONDS\n"<<std::flush;
                auto deadline=GetTickCount64()+60000;POINT moved{};bool movedAway=false;
                while(GetTickCount64()<deadline){Check(GetCursorPos(&moved),"Cursor");if(std::abs(moved.x-cursor.x)>120||std::abs(moved.y-cursor.y)>120){movedAway=true;break;}Sleep(50);}
                if(!movedAway)throw std::runtime_error("pointer did not move away");
                Sleep(300);
            }else if(delays[i])Sleep(delays[i]);
            POINT current{};Check(GetCursorPos(&current),"Cursor");if(!moveAway&&(current.x!=cursor.x||current.y!=cursor.y))throw std::runtime_error("cursor moved during diagnostic");
            DwmFlush();auto image=CaptureMonitor(monitor);
            auto sample=[&](POINT p){auto at=colorpicker::LocalPixel(p.x-rect.left,p.y-rect.top,rect.right-rect.left,rect.bottom-rect.top,image.width,image.height);return colorpicker::Sample(image.pixels,image.width,image.height,at.x,at.y);};
            auto under=sample(cursor),away=sample(reference);const bool same=colorpicker::Hex(under)=="#FF0000"&&colorpicker::Hex(away)=="#FF0000";matched=matched&&same;
            std::cout<<"elapsed_ms="<<(GetTickCount64()-started)<<" anchor="<<colorpicker::Hex(under)<<" reference="<<colorpicker::Hex(away)<<" expected=#FF0000\n"<<std::flush;
            std::cout<<"monitor_pixels="<<image.width<<"x"<<image.height<<" monitor_rect="<<(rect.right-rect.left)<<"x"<<(rect.bottom-rect.top)<<"\n";
        }
        return matched?0:1;
    }catch(const std::exception& error){std::cerr<<"diagnostic: "<<error.what()<<'\n';return 2;}
}
