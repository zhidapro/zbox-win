#include "runtime.hpp"
#include "image.hpp"
#include <psapi.h>
#include <fstream>
#include <thread>
#include <iomanip>
#include <functional>
#include <atomic>
#include <chrono>
using namespace zbox;
namespace {
HWND fixture{};
std::atomic<bool> finished=false;
int exitCode=0;
std::string Metrics(HANDLE process) {
    PROCESS_MEMORY_COUNTERS_EX2 m{}; m.cb=sizeof(m);
    Check(GetProcessMemoryInfo(process,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m)),"Process memory metrics");
    DWORD handles{}; Check(GetProcessHandleCount(process,&handles),"Handle metrics");
    return "{\"private_bytes\":"+std::to_string(m.PrivateUsage)+",\"private_working_set_bytes\":"+std::to_string(m.PrivateWorkingSetSize)+",\"working_set_bytes\":"+std::to_string(m.WorkingSetSize)+",\"peak_working_set_bytes\":"+std::to_string(m.PeakWorkingSetSize)+",\"shared_commit_bytes\":"+std::to_string(m.SharedCommitUsage)+",\"handles\":"+std::to_string(handles)+",\"gdi_objects\":"+std::to_string(GetGuiResources(process,GR_GDIOBJECTS))+",\"user_objects\":"+std::to_string(GetGuiResources(process,GR_USEROBJECTS))+"}";
}
LRESULT CALLBACK FixtureProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_PAINT) { PAINTSTRUCT ps; auto dc=BeginPaint(hwnd,&ps); RECT r; GetClientRect(hwnd,&r); Fill(dc,r,RGB(37,99,235)); Fill(dc,{0,0,160,120},RGB(240,70,80)); Text(dc,L"ZBOX / REAL CAPTURE FIXTURE",{180,70,620,140},22,RGB(255,255,255),true); Text(dc,L"640 × 360 · BGRA8 · no user content",{180,150,620,200},16,RGB(255,255,255)); EndPaint(hwnd,&ps); return 0; }
    if(msg==WM_CLOSE) { if(finished) DestroyWindow(hwnd); return 0; }
    if(msg==WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void PumpWait(DWORD ms) { auto end=GetTickCount64()+ms; while(GetTickCount64()<end) { MSG m; while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); } Sleep(10); } }
double Ms(std::chrono::steady_clock::time_point start) { return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(); }
bool WaitExit(Plugin& plugin) { return WaitForSingleObject(plugin.Process(),3000)==WAIT_OBJECT_0; }
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    auto jobProbe=Argument(L"--job-probe");
    if(!jobProbe.empty()) {
        try { Plugin child(L"zbox-pin.exe"); child.Start(); { std::ofstream ready{std::filesystem::path(jobProbe)}; ready<<child.Pid(); } Sleep(INFINITE); }
        catch(...) { return 3; }
        return 0;
    }
    auto output=Argument(L"--output"); if(output.empty()) output=(ExeDirectory()/L"integration.json").wstring();
    try {
        ComApartment com;
        WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=FixtureProc; cls.lpszClassName=L"ZboxTestFixture"; RegisterClassW(&cls);
        fixture=CreateWindowExW(WS_EX_TOPMOST,cls.lpszClassName,L"Zbox integration fixture",WS_POPUP,100,140,640,360,nullptr,nullptr,instance,nullptr);
        if(Argument(L"--fixture-only")==L"1") SetWindowPos(fixture,HWND_TOPMOST,2100,300,640,360,0);
        ShowWindow(fixture,SW_SHOWNORMAL); UpdateWindow(fixture); DwmFlush();
        if(Argument(L"--fixture-only")==L"1") { finished=true; return MessageLoop(); }
        std::thread task([output] {
            std::ofstream report{std::filesystem::path(output)};
            try {
                ComApartment com; Plugin capture(L"zbox-screenshot.exe"),pin(L"zbox-pin.exe");
                std::vector<double> captureMs,pinMs,totalMs; DWORD firstCapturePid=0,firstPinPid=0;
                std::string captureResources,pinOne,pinFive,pinTwentyOne,pinLarge;
                auto snap=[&] {
                    POINT origin{}; ClientToScreen(fixture,&origin);
                    Message m; m.op=Op::TestCapture; m.x=origin.x; m.y=origin.y; m.width=640; m.height=360;
                    auto reply=capture.Call(m,20000); captureResources=Metrics(capture.Process()); auto image=capture.TakeImage(reply);
                    if(!WaitExit(capture)) throw std::runtime_error("Screenshot did not exit after handoff");
                    capture.Kill(); return image;
                };
                // One first-use sample, then fresh screenshot processes with an existing pin process.
                for(int i=0;i<21;++i) {
                    auto start=std::chrono::steady_clock::now();
                    auto image=snap(); auto captured=Ms(start);
                    auto pixels=ReadImageHandle(image.mapping.get(),image.width,image.height);
                    if(pixels.width!=640||pixels.height!=360) throw std::runtime_error("Wrong capture dimensions");
                    // Pixel inside the fixture's red rectangle; compression/color rounding tolerance only.
                    auto p=pixels.pixels.data()+(50*640+50)*4;
                    if(std::abs(static_cast<int>(p[2])-240)>8||std::abs(static_cast<int>(p[1])-70)>8||std::abs(static_cast<int>(p[0])-80)>8) throw std::runtime_error("Actual captured pixels differ from the fixture");
                    auto pinStart=std::chrono::steady_clock::now(); auto reply=pin.PinImage(image);
                    if(reply.op!=Op::Ack) throw std::runtime_error("Pin first paint missing");
                    captureMs.push_back(captured); pinMs.push_back(Ms(pinStart)); totalMs.push_back(Ms(start));
                    if(i==0) { firstPinPid=pin.Pid(); }
                    if(i==0) pinOne=Metrics(pin.Process());
                    if(i==4) pinFive=Metrics(pin.Process());
                    if(i==20) pinTwentyOne=Metrics(pin.Process());
                    // Hide pins so the next real capture observes the unchanged fixture.
                    Message toggle; toggle.op=Op::Toggle; pin.Call(toggle,5000); DwmFlush();
                    Sleep(100);
                }
                POINT point{}; ClientToScreen(fixture,&point);
                Message window; window.op=Op::TestCapture; window.mode=static_cast<uint32_t>(CaptureMode::Window); window.x=point.x+30; window.y=point.y+30;
                auto windowReply=capture.Call(window,20000); auto windowImage=capture.TakeImage(windowReply);
                auto windowPixels=ReadImageHandle(windowImage.mapping.get(),windowImage.width,windowImage.height);
                if(windowPixels.width!=640||windowPixels.height!=360||windowPixels.pixels[(50*640+50)*4+2]!=240) throw std::runtime_error("Window hit-test or WGC window capture failed");
                WaitExit(capture); capture.Kill(); SavePng(windowPixels,std::filesystem::path(output).parent_path()/L"window-fixture.png");
                Image large(3840,2160);
                for(size_t i=0;i<large.pixels.size();i+=4) { large.pixels[i]=190; large.pixels[i+1]=110; large.pixels[i+2]=40; large.pixels[i+3]=255; }
                SharedImage big{ShareImage(large),3840,2160};
                pin.PinImage(big); SharedImage bigSecond{ShareImage(large),3840,2160}; pin.PinImage(bigSecond); pinLarge=Metrics(pin.Process());
                // Isolated screenshot crash must leave the pin process and broker alive.
                capture.Start(); firstCapturePid=capture.Pid();
                Check(TerminateProcess(capture.Process(),37),"Inject capture crash"); WaitExit(capture);
                Message toggle; toggle.op=Op::Toggle; pin.Call(toggle,5000);
                if(pin.Pid()!=firstPinPid) throw std::runtime_error("Screenshot crash disturbed pin process");
                capture.Start(); if(capture.Pid()==firstCapturePid) throw std::runtime_error("Screenshot retry did not restart"); capture.Stop();
                // Pin crash must not prevent another screenshot, followed by a fresh pin instance.
                Check(TerminateProcess(pin.Process(),38),"Inject pin crash"); WaitExit(pin); pin.Kill();
                auto retry=snap(); pin.PinImage(retry); auto retryPid=pin.Pid();
                if(!retryPid||retryPid==firstPinPid) throw std::runtime_error("Pin retry did not restart");
                if(!CopyImage(fixture,windowPixels)) throw std::runtime_error("Could not copy fixture image");
                auto clipboard=ClipboardImage(fixture);
                if(clipboard.width!=640||clipboard.height!=360||clipboard.pixels!=windowPixels.pixels) throw std::runtime_error("Clipboard image roundtrip changed pixels");
                Message clipboardAction; clipboardAction.op=Op::Clipboard;
                if(pin.Call(clipboardAction,10000).op!=Op::Ack) throw std::runtime_error("Standalone clipboard pin did not paint");
                pin.Stop(); if(pin.Pid()) throw std::runtime_error("Pin cleanup failed");
                // Closing a job lease terminates supervised processes.
                Plugin orphan(L"zbox-pin.exe"); orphan.Start(); Handle observed;
                HANDLE duplicate{}; Check(DuplicateHandle(GetCurrentProcess(),orphan.Process(),GetCurrentProcess(),&duplicate,SYNCHRONIZE,FALSE,0),"Observe child"); observed.reset(duplicate);
                orphan.Kill(); if(WaitForSingleObject(observed.get(),3000)!=WAIT_OBJECT_0) throw std::runtime_error("Job cleanup failed");
                // A separate broker is terminated without running destructors; its pin must also exit.
                auto pidFile=std::filesystem::path(output).parent_path()/L"job-probe.pid";
                if(std::filesystem::exists(pidFile)) std::filesystem::remove(pidFile);
                auto executable=ExeDirectory()/L"zbox-integration.exe";
                auto command=L"\""+executable.wstring()+L"\" --job-probe \""+pidFile.wstring()+L"\"";
                STARTUPINFOW startup{sizeof(startup)}; PROCESS_INFORMATION process{};
                Check(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process),"Start disposable broker");
                Handle broker(process.hProcess),brokerThread(process.hThread);
                DWORD childPid{};
                for(int tries=0;tries<200&&!childPid;++tries) { std::ifstream ready(pidFile); ready>>childPid; if(!childPid) Sleep(50); }
                Handle child(OpenProcess(SYNCHRONIZE,FALSE,childPid));
                if(!child) { TerminateProcess(broker.get(),1); throw std::runtime_error("Disposable broker did not report plugin"); }
                Check(TerminateProcess(broker.get(),39),"Inject broker crash");
                if(WaitForSingleObject(child.get(),5000)!=WAIT_OBJECT_0) throw std::runtime_error("Broker crash left an orphan plugin");
                std::filesystem::remove(pidFile);
                auto array=[&](const char* name,const auto& values,bool last=false) { report<<"  \""<<name<<"\": ["; for(size_t i=0;i<values.size();++i) { if(i) report<<", "; report<<std::fixed<<std::setprecision(3)<<values[i]; } report<<"]"<<(last?"\n":",\n"); };
                report<<"{\n  \"passed\": true,\n  \"samples\": 21,\n  \"fixture\": \"640x360 SDR BGRA8 physical pixels\",\n  \"checks\": [\"actual WGC pixel fidelity\", \"cross-process mapping\", \"pin first paint + DwmFlush\", \"21 captures\", \"window hit-test and WGC window pixels\", \"WIC PNG output\", \"clipboard exact pixel roundtrip and standalone pin\", \"multi-pin process reuse\", \"capture crash isolation\", \"pin crash retry\", \"cooperative cleanup\", \"job close cleanup\", \"broker crash orphan cleanup\"],\n";
                report<<"  \"resources\": {\"capture_before_handoff\":"<<captureResources<<",\"pin_1_image\":"<<pinOne<<",\"pin_5_images\":"<<pinFive<<",\"pin_21_images\":"<<pinTwentyOne<<",\"pin_21_small_and_two_4k_images\":"<<pinLarge<<"},\n";
                array("capture_process_restart_ms",captureMs); array("pin_first_paint_ms",pinMs); array("broker_to_visible_pin_ms",totalMs,true); report<<"}\n";
            } catch(const std::exception& error) { report<<"{\"passed\":false,\"error\":\""<<error.what()<<"\"}\n"; exitCode=1; }
            finished=true; PostMessageW(fixture,WM_CLOSE,0,0);
        });
        MessageLoop(); task.join(); return exitCode;
    } catch(...) { return 2; }
}
