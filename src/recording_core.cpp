#include "recording_core.hpp"
#include "recording_devices.hpp"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <fstream>
#include <chrono>
#include <sstream>
#include <array>
#include <span>
#include <shellscalingapi.h>
namespace zbox::recording {
using namespace winrt;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;
RECT KeyBounds(RECT region,UINT dpi){
    const int width=std::min(MulDiv(300,dpi,96),int(region.right-region.left));
    const int height=MulDiv(44,dpi,96);
    const int bottom=region.bottom-MulDiv(12,dpi,96);
    if(width<MulDiv(32,dpi,96)||bottom-height<region.top)return {};
    const int left=region.left+(region.right-region.left-width)/2;
    return {left,bottom-height,left+width,bottom};
}
Image KeyOverlay(const std::wstring& key,int width,UINT dpi){
    if(width<1)return {};int height=MulDiv(44,dpi,96),radius=std::min({MulDiv(10,dpi,96),width/2,height/2});Image image(width,height);
    auto dc=CreateCompatibleDC(nullptr);BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};void* bits{};auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);Check(bitmap!=nullptr,"Keystroke overlay");auto old=SelectObject(dc,bitmap);auto pixels=static_cast<uint32_t*>(bits);std::fill(pixels,pixels+size_t(width)*height,0u);
    for(int y=0;y<height;++y)for(int x=0;x<width;++x){int dx=std::max({radius-x,0,x-(width-1-radius)}),dy=std::max({radius-y,0,y-(height-1-radius)});if(dx*dx+dy*dy<=radius*radius)pixels[size_t(y)*width+x]=0xc0000000u;}
    auto font=Font(20,false,dpi);auto prior=SelectObject(dc,font);SetTextColor(dc,RGB(255,255,255));SetBkMode(dc,TRANSPARENT);RECT text{MulDiv(8,dpi,96),0,width-MulDiv(8,dpi,96),height};DrawTextW(dc,key.c_str(),-1,&text,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);GdiFlush();for(size_t i=0;i<size_t(width)*height;++i)if(pixels[i]&0x00ffffffu)pixels[i]|=0xff000000u;
    memcpy(image.pixels.data(),bits,image.pixels.size());SelectObject(dc,prior);DeleteObject(font);SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);return image;
}
namespace {
class MediaProcess {
    Handle process,input,job;
public:
    MediaProcess(const std::wstring& arguments,const std::filesystem::path& log,bool pipe,bool probe=false){
        auto executable=ExeDirectory()/L"recording-media"/(probe?L"ffprobe.exe":L"ffmpeg.exe");
        SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};HANDLE read{},write{};
        if(pipe){Check(CreatePipe(&read,&write,&security,1024*1024),"Encoder pipe");input.reset(write);Check(SetHandleInformation(write,HANDLE_FLAG_INHERIT,0),"Encoder pipe inheritance");}
        Handle source(pipe?read:CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr));
        Handle output(CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));Check(bool(output),"Encoder log");
        STARTUPINFOEXW start{};start.StartupInfo.cb=sizeof(start);start.StartupInfo.dwFlags=STARTF_USESTDHANDLES;start.StartupInfo.hStdInput=source.get();start.StartupInfo.hStdOutput=output.get();start.StartupInfo.hStdError=output.get();
        SIZE_T size{};InitializeProcThreadAttributeList(nullptr,1,0,&size);std::vector<BYTE> attributes(size);start.lpAttributeList=reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());Check(InitializeProcThreadAttributeList(start.lpAttributeList,1,0,&size),"Encoder attributes");HANDLE handles[]={source.get(),output.get()};Check(UpdateProcThreadAttribute(start.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr),"Encoder handles");
        auto command=Quote(executable.wstring())+(probe?L" -v error ":L" -hide_banner -loglevel error -nostdin ")+arguments;PROCESS_INFORMATION pi{};
        auto ok=CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT|CREATE_SUSPENDED,nullptr,ExeDirectory().c_str(),&start.StartupInfo,&pi);DeleteProcThreadAttributeList(start.lpAttributeList);Check(ok,"Start media encoder");process.reset(pi.hProcess);Handle thread(pi.hThread);
        job.reset(CreateJobObjectW(nullptr,nullptr));JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!job||!SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits))||!AssignProcessToJobObject(job.get(),process.get())){TerminateProcess(process.get(),1);throw std::runtime_error("Cannot supervise media encoder");}ResumeThread(thread.get());
    }
    void Write(const BYTE* bytes,size_t remaining){while(remaining){DWORD count{};Check(WriteFile(input.get(),bytes,DWORD(std::min<size_t>(remaining,1<<20)),&count,nullptr)&&count,"Video encoding failed / 视频编码失败");bytes+=count;remaining-=count;}}
    bool Finish(){input.reset();WaitForSingleObject(process.get(),INFINITE);DWORD status{};Check(GetExitCodeProcess(process.get(),&status),"Encoder result");return status==0;}
};
D3D11_BOX TextureBox(RECT r){return {UINT(r.left),UINT(r.top),0,UINT(r.right),UINT(r.bottom),1};}
void CopyRows(void* destination,UINT destinationPitch,const void* source,UINT sourcePitch,RECT r){
    for(LONG y=r.top;y<r.bottom;++y)
        memcpy(static_cast<BYTE*>(destination)+size_t(y)*destinationPitch+r.left*4,
               static_cast<const BYTE*>(source)+size_t(y)*sourcePitch+r.left*4,(r.right-r.left)*4);
}
// Read all affected rectangles with one Map, keeping background and overlays in capture coordinates.
void ReadRegions(ID3D11DeviceContext* context,ID3D11Texture2D* screen,ID3D11Texture2D* staging,
                 Image& image,std::span<const RECT> regions){
    for(const auto& r:regions)if(!IsRectEmpty(&r)){
        auto box=TextureBox(r);
        context->CopySubresourceRegion(staging,0,r.left,r.top,0,screen,0,&box);
    }
    D3D11_MAPPED_SUBRESOURCE map{};check_hresult(context->Map(staging,0,D3D11_MAP_READ,0,&map));
    if(regions.empty())CopyRows(image.pixels.data(),image.width*4,map.pData,map.RowPitch,{0,0,LONG(image.width),LONG(image.height)});
    else for(const auto& r:regions)if(!IsRectEmpty(&r))CopyRows(image.pixels.data(),image.width*4,map.pData,map.RowPitch,r);
    context->Unmap(staging,0);
}
// Convert before CPU readback so raw video sent to the encoder already has its output dimensions.
class VideoFrames {
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<ID3D11VideoContext> video;
    com_ptr<ID3D11VideoProcessor> processor;
    com_ptr<ID3D11VideoProcessorInputView> screenView,overlayView;
    com_ptr<ID3D11VideoProcessorOutputView> outputView;
    com_ptr<ID3D11Texture2D> screenTexture,overlay,output,staging;
    SIZE size;
    UINT inputPitch;
    std::vector<BYTE> bytes;
public:
    VideoFrames(const com_ptr<ID3D11Device>& device,const com_ptr<ID3D11DeviceContext>& ctx,
                const com_ptr<ID3D11Texture2D>& screen,UINT width,UINT height,SIZE target,UINT fps)
        :context(ctx),video(ctx.as<ID3D11VideoContext>()),screenTexture(screen),size(target),inputPitch(width*4),
         bytes(size_t(target.cx)*target.cy*3/2){
        auto engine=device.as<ID3D11VideoDevice>();
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc{};
        desc.InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        desc.InputFrameRate=desc.OutputFrameRate={fps,1};
        desc.InputWidth=width;desc.InputHeight=height;desc.OutputWidth=size.cx;desc.OutputHeight=size.cy;
        desc.Usage=D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        com_ptr<ID3D11VideoProcessorEnumerator> modes;
        check_hresult(engine->CreateVideoProcessorEnumerator(&desc,modes.put()));
        check_hresult(engine->CreateVideoProcessor(modes.get(),0,processor.put()));
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC input{};
        input.ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D;
        check_hresult(engine->CreateVideoProcessorInputView(screen.get(),modes.get(),&input,screenView.put()));
        D3D11_TEXTURE2D_DESC texture{};screen->GetDesc(&texture);
        check_hresult(device->CreateTexture2D(&texture,nullptr,overlay.put()));
        check_hresult(engine->CreateVideoProcessorInputView(overlay.get(),modes.get(),&input,overlayView.put()));
        texture.Width=size.cx;texture.Height=size.cy;texture.Format=DXGI_FORMAT_NV12;texture.BindFlags=D3D11_BIND_RENDER_TARGET;
        check_hresult(device->CreateTexture2D(&texture,nullptr,output.put()));
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC out{};
        out.ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2D;
        check_hresult(engine->CreateVideoProcessorOutputView(output.get(),modes.get(),&out,outputView.put()));
        texture.BindFlags=0;texture.Usage=D3D11_USAGE_STAGING;texture.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check_hresult(device->CreateTexture2D(&texture,nullptr,staging.put()));
        RECT destination{0,0,size.cx,size.cy};
        video->VideoProcessorSetStreamFrameFormat(processor.get(),0,D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        video->VideoProcessorSetStreamAutoProcessingMode(processor.get(),0,FALSE);
        video->VideoProcessorSetStreamDestRect(processor.get(),0,TRUE,&destination);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE colors{};
        colors.Nominal_Range=D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        video->VideoProcessorSetStreamColorSpace(processor.get(),0,&colors);
        colors.Nominal_Range=D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        video->VideoProcessorSetOutputColorSpace(processor.get(),&colors);
    }
    const std::vector<BYTE>& Convert(const void* decorated,std::span<const RECT> regions={}){
        if(decorated){
            context->CopyResource(overlay.get(),screenTexture.get());
            for(const auto& r:regions)if(!IsRectEmpty(&r)){
                auto box=TextureBox(r);
                auto source=static_cast<const BYTE*>(decorated)+size_t(r.top)*inputPitch+r.left*4;
                context->UpdateSubresource(overlay.get(),0,&box,source,inputPitch,0);
            }
        }
        D3D11_VIDEO_PROCESSOR_STREAM stream{};stream.Enable=TRUE;stream.pInputSurface=decorated?overlayView.get():screenView.get();
        check_hresult(video->VideoProcessorBlt(processor.get(),outputView.get(),0,1,&stream));
        context->CopyResource(staging.get(),output.get());
        D3D11_MAPPED_SUBRESOURCE map{};
        check_hresult(context->Map(staging.get(),0,D3D11_MAP_READ,0,&map));
        auto src=static_cast<const BYTE*>(map.pData);
        if(map.RowPitch==static_cast<UINT>(size.cx))memcpy(bytes.data(),src,bytes.size());
        else for(int y=0;y<size.cy+size.cy/2;++y)
            memcpy(bytes.data()+size_t(y)*size.cx,src+size_t(y)*map.RowPitch,size.cx);
        context->Unmap(staging.get(),0);
        return bytes;
    }
    const std::vector<BYTE>& Last()const{return bytes;}
};
class Capture {
    com_ptr<ID3D11Device> device;com_ptr<ID3D11DeviceContext> context;com_ptr<ID3D11Texture2D> staging;
    GraphicsCaptureItem item{nullptr};Direct3D11CaptureFramePool pool{nullptr};GraphicsCaptureSession session{nullptr};SIZE size{};RECT area{};Image latest;
    com_ptr<ID3D11Texture2D> screen;
    std::unique_ptr<VideoFrames> converter;
    bool ready=false,rawDirty=true,encodedDirty=true;
public:
    Capture(HMONITOR monitor,RECT region,bool cursor):area(region){
        if(!GraphicsCaptureSession::IsSupported())throw std::runtime_error("Screen capture unsupported / 当前会话不支持屏幕采集");
        MONITORINFO info{sizeof(info)};Check(GetMonitorInfoW(monitor,&info),"Recording monitor");OffsetRect(&area,-info.rcMonitor.left,-info.rcMonitor.top);
        check_hresult(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,device.put(),nullptr,context.put()));
        auto dxgi=device.as<IDXGIDevice>();com_ptr<IInspectable> inspectable;check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(),inspectable.put()));
        auto interop=get_activation_factory<GraphicsCaptureItem,IGraphicsCaptureItemInterop>();check_hresult(interop->CreateForMonitor(monitor,guid_of<GraphicsCaptureItem>(),put_abi(item)));size={item.Size().Width,item.Size().Height};
        if(area.left<0||area.top<0||area.right>size.cx||area.bottom>size.cy)throw std::runtime_error("Recording region must stay on one display");
        pool=Direct3D11CaptureFramePool::CreateFreeThreaded(inspectable.as<IDirect3DDevice>(),DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size());session=pool.CreateCaptureSession(item);session.IsCursorCaptureEnabled(cursor);
    }
    void Start(){session.StartCapture();}
    ~Capture(){if(session)session.Close();if(pool)pool.Close();}
    bool PrepareVideo(SIZE output,UINT fps){
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=area.right-area.left;desc.Height=area.bottom-area.top;desc.MipLevels=desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        try{
            check_hresult(device->CreateTexture2D(&desc,nullptr,screen.put()));
            auto candidate=std::make_unique<VideoFrames>(device,context,screen,desc.Width,desc.Height,output,fps);
            candidate->Convert(nullptr); // Negotiate the actual driver path before starting FFmpeg.
            converter=std::move(candidate);
        }catch(const hresult_error&){
            screen=nullptr;
            desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check_hresult(device->CreateTexture2D(&desc,nullptr,staging.put()));
            latest=Image(desc.Width,desc.Height);
            return false;
        }
        return true;
    }
    bool Next(){
        auto frame=pool.TryGetNextFrame();
        if(!frame)return ready;
        auto content=frame.ContentSize();
        if(content.Width!=size.cx||content.Height!=size.cy)throw std::runtime_error("Display changed. Recording saved / 显示器配置改变，录制已停止");
        auto access=frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        com_ptr<ID3D11Texture2D> texture;
        check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
        D3D11_BOX box{UINT(area.left),UINT(area.top),0,UINT(area.right),UINT(area.bottom),1};
        context->CopySubresourceRegion(converter?screen.get():staging.get(),0,0,0,0,texture.get(),0,&box);
        ready=rawDirty=encodedDirty=true;
        return true;
    }
    const Image& Raw(std::span<const RECT> regions={}){
        if(!converter&&!rawDirty)return latest;
        if(!staging){
            D3D11_TEXTURE2D_DESC desc{};screen->GetDesc(&desc);
            desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check_hresult(device->CreateTexture2D(&desc,nullptr,staging.put()));latest=Image(desc.Width,desc.Height);
        }
        ReadRegions(context.get(),screen.get(),staging.get(),latest,regions);
        rawDirty=false;
        return latest;
    }
    void Write(MediaProcess& encoder,const void* decorated,std::span<const RECT> regions={}){
        if(converter){
            const auto& bytes=encodedDirty||decorated?converter->Convert(decorated,regions):converter->Last();
            encodedDirty=decorated!=nullptr;
            encoder.Write(bytes.data(),bytes.size());
        }else{
            const auto& frame=Raw();
            encoder.Write(decorated?static_cast<const BYTE*>(decorated):frame.pixels.data(),frame.pixels.size());
        }
    }
};
RECT CameraBounds(int width,int height,UINT dpi){
    const int w=std::min(MulDiv(200,dpi,96),int(width*.3)),h=std::min(MulDiv(150,dpi,96),int(height*.3));
    const int x=width-w-MulDiv(8,dpi,96),y=height-h-MulDiv(8,dpi,96);
    return {x,y,x+w,y+h};
}
std::array<RECT,3> OverlayRegions(bool camera,bool key,bool clicked,POINT click,RECT desktop,UINT dpi){
    RECT frame{0,0,desktop.right-desktop.left,desktop.bottom-desktop.top};
    std::array<RECT,3> regions{};
    if(camera)regions[0]=CameraBounds(frame.right,frame.bottom,dpi);
    if(key){regions[1]=KeyBounds(desktop,dpi);OffsetRect(&regions[1],-desktop.left,-desktop.top);}
    if(clicked){
        const LONG x=click.x-desktop.left,y=click.y-desktop.top;
        regions[2]={x-15,y-15,x+15,y+15}; // 12px radius plus the pen width.
    }
    for(auto& r:regions)IntersectRect(&r,&frame,&r);
    return regions;
}
class FrameOverlay {
    HDC dc{};
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    Image keyImage;
    std::wstring lastKey;
    UINT lastDpi{};
public:
    void* pixels{};
    FrameOverlay(LONG width,LONG height){
        dc=CreateCompatibleDC(nullptr);
        BITMAPINFO format{};format.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
        if(dc)bitmap=CreateDIBSection(dc,&format,DIB_RGB_COLORS,&pixels,nullptr,0);
        if(!bitmap){if(dc)DeleteDC(dc);throw std::runtime_error("Recording overlay allocation failed");}
        previous=SelectObject(dc,bitmap);
    }
    ~FrameOverlay(){SelectObject(dc,previous);DeleteObject(bitmap);DeleteDC(dc);}
    void Draw(const Image& image,const Image* camera,const std::wstring& key,POINT click,bool showClick,RECT desktop,UINT dpi,std::span<const RECT> regions={}){
        if(regions.empty())memcpy(pixels,image.pixels.data(),image.pixels.size());
        else for(const auto& r:regions)if(!IsRectEmpty(&r))CopyRows(pixels,image.width*4,image.pixels.data(),image.width*4,r);
        if(camera){auto bounds=CameraBounds(image.width,image.height,dpi);auto x=bounds.left,y=bounds.top,w=bounds.right-x,h=bounds.bottom-y;double ratio=std::max(double(w)/camera->width,double(h)/camera->height);int dw=int(camera->width*ratio),dh=int(camera->height*ratio);SaveDC(dc);IntersectClipRect(dc,x,y,x+w,y+h);SetStretchBltMode(dc,HALFTONE);DrawImage(dc,*camera,{x-(dw-w)/2,y-(dh-h)/2,x+(dw+w)/2,y+(dh+h)/2});RestoreDC(dc,-1);}
        if(showClick){auto pen=CreatePen(PS_SOLID,3,RGB(255,70,70));auto oldPen=SelectObject(dc,pen),brush=SelectObject(dc,GetStockObject(HOLLOW_BRUSH));int x=click.x-desktop.left,y=click.y-desktop.top;Ellipse(dc,x-12,y-12,x+12,y+12);SelectObject(dc,oldPen);SelectObject(dc,brush);DeleteObject(pen);}
        if(!key.empty()){auto bounds=KeyBounds(desktop,dpi);if(lastKey!=key||lastDpi!=dpi||keyImage.width!=UINT(bounds.right-bounds.left)){
            keyImage=KeyOverlay(key,bounds.right-bounds.left,dpi);lastKey=key;lastDpi=dpi;
        }const auto& overlay=keyImage;int x=bounds.left-desktop.left,y=bounds.top-desktop.top;GdiFlush();auto target=static_cast<BYTE*>(pixels);for(int row=0;row<int(overlay.height);++row)for(int col=0;col<int(overlay.width);++col){if(x+col<0||y+row<0||x+col>=int(image.width)||y+row>=int(image.height))continue;auto from=overlay.pixels.data()+(size_t(row)*overlay.width+col)*4;auto to=target+(size_t(y+row)*image.width+x+col)*4;for(int channel=0;channel<3;++channel)to[channel]=BYTE(from[channel]+(unsigned(to[channel])*(255-from[3])+127)/255);}}
        GdiFlush();
    }
};
bool Convert(const std::wstring& args,const std::filesystem::path& log){MediaProcess process(args,log,false);return process.Finish();}
struct Metadata{int width{},height{},video{},audio{},rotation{};double duration{};};
Metadata Probe(const std::filesystem::path& file,const std::filesystem::path& log){MediaProcess process(L"-show_entries stream=codec_type,width,height:stream_side_data=rotation:format=duration -of default=noprint_wrappers=1 "+Quote(file.wstring()),log,false,true);if(!process.Finish())throw std::runtime_error("Media validation failed");Metadata m;std::ifstream in(log);std::string line;while(std::getline(in,line)){auto pos=line.find('=');if(pos==line.npos)continue;auto key=line.substr(0,pos),value=line.substr(pos+1);if(!value.empty()&&value.back()=='\r')value.pop_back();if(key=="codec_type"){if(value=="video")++m.video;else if(value=="audio")++m.audio;}else if(key=="width")m.width=std::stoi(value);else if(key=="height")m.height=std::stoi(value);else if(key=="duration")m.duration=std::stod(value);else if(key=="rotation")m.rotation=std::stoi(value);}if(m.video!=1||m.width<2||m.height<2||m.duration<=0)throw std::runtime_error("Incomplete media output");return m;}
}
struct Session::Impl {
    Preferences p;HMONITOR monitor;RECT region;std::function<void()> ready,started;Done done;Progress progress;std::thread worker;std::atomic<bool> stop=false,begin=false;std::mutex mutex;std::wstring key;std::shared_ptr<const Image> cameraPreview;POINT click{};ULONGLONG keyAt{},clickAt{};
    Impl(const Preferences& prefs,HMONITOR m,RECT r,std::function<void()> prepared,Done finished,std::function<void()> didStart,Progress finalizing):p(prefs),monitor(m),region(r),ready(std::move(prepared)),started(std::move(didStart)),done(std::move(finished)),progress(std::move(finalizing)){worker=std::thread([this]{Run();});}
    void Run(){std::filesystem::path final,temporary,audioFile,log;std::string error;bool encoded=false,hasFrames=false;try{
        init_apartment(apartment_type::multi_threaded);final=OutputPath(p);std::filesystem::create_directories(final.parent_path());temporary=final;temporary+=L".capture.mp4";audioFile=final;audioFile+=L".audio.f32";log=final;log+=L".encode.log";
        std::unique_ptr<Camera> camera;if(!p.camera.empty())camera=std::make_unique<Camera>(p.camera);
        std::unique_ptr<Audio> audio;if(p.systemAudio||!p.microphone.empty())audio=std::make_unique<Audio>(p,audioFile);
        auto capture=std::make_unique<Capture>(monitor,region,p.cursor);std::unique_ptr<FrameOverlay> decorated;
        const auto width=region.right-region.left,height=region.bottom-region.top;
        UINT dpi=96,verticalDpi=96;GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dpi,&verticalDpi);auto size=OutputSize(region.right-region.left,region.bottom-region.top,p.quality);int bitrate=int(std::clamp(double(size.cx)*size.cy*p.fps*.16,1000000.,40000000.));
        const bool nv12=capture->PrepareVideo(size,p.fps);
        const auto pipeWidth=nv12?size.cx:width,pipeHeight=nv12?size.cy:height;
        std::wstring args=std::wstring(L"-f rawvideo -pixel_format ")+(nv12?L"nv12":L"bgra")+L" -video_size "+std::to_wstring(pipeWidth)+L"x"+std::to_wstring(pipeHeight)+L" -framerate "+std::to_wstring(p.fps)+L" -i pipe:0 -an";
        if(!nv12)args+=L" -vf "+(width==size.cx&&height==size.cy?std::wstring(L"format=yuv420p"):L"scale="+std::to_wstring(size.cx)+L":"+std::to_wstring(size.cy)+L":flags=lanczos,format=yuv420p");
        args+=L" -c:v h264_mf -b:v "+std::to_wstring(bitrate)+L" -movflags +faststart -n "+Quote(temporary.wstring());
        ready();while(!begin&&!stop)Sleep(10);if(stop)throw std::runtime_error("Recording cancelled / 已取消录制");MediaProcess encoder(args,log,true);capture->Start();if(camera)camera->Start();for(int i=0;i<200&&!stop;++i){if(capture->Next()&&(!camera||camera->Frame()))break;Sleep(25);}if(stop){encoder.Finish();throw std::runtime_error("Recording cancelled / 已取消录制");}if(!capture->Next())throw std::runtime_error("Screen capture timed out / 屏幕采集超时");if(camera&&!camera->Frame())throw std::runtime_error("Camera unavailable / 摄像头未返回画面");if(audio)audio->Start();auto began=std::chrono::steady_clock::now();uint64_t frames=0;std::string captureError;
        try{while(!stop){if(audio)audio->CheckHealth();capture->Next();auto cam=camera?camera->Frame():nullptr;auto now=GetTickCount64();std::wstring shown;POINT point{};bool clicked=false;{std::lock_guard lock(mutex);cameraPreview=cam;if(p.keys&&now-keyAt<800)shown=key;point=click;clicked=p.clicks&&now-clickAt<400;}if(cam||!shown.empty()||clicked){
            if(!decorated)decorated=std::make_unique<FrameOverlay>(width,height);
            auto areas=OverlayRegions(bool(cam),!shown.empty(),clicked,point,region,dpi);
            const std::span<const RECT> regions=nv12?std::span<const RECT>(areas):std::span<const RECT>{};
            decorated->Draw(capture->Raw(regions),cam.get(),shown,point,clicked,region,dpi,regions);
            capture->Write(encoder,decorated->pixels,regions);
        }else capture->Write(encoder,nullptr);hasFrames=true;if(++frames==1&&started)started();auto elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();if(p.durationMinutes>0&&elapsed>=p.durationMinutes*60)break;if(elapsed-double(frames)/p.fps>2)throw std::runtime_error("Encoder cannot keep up. Recording stopped / 编码速度不足，已停止录制");auto target=began+std::chrono::microseconds(frames*1000000/p.fps);std::this_thread::sleep_until(target);}}catch(...){captureError=CurrentFailure();}
        if(progress)progress(Finalization::Saving);
        capture.reset();camera.reset();decorated.reset();
        if(audio)try{audio->Finish();}catch(...){captureError=CurrentFailure();}encoded=encoder.Finish();if(!encoded||!frames)throw std::runtime_error("Video encoding failed. Intermediate retained / 视频编码失败，已保留中间文件");
        bool success=false;if(p.format=="gif"){if(progress)progress(Finalization::ExportingGif);auto palette=final;palette+=L".palette.bmp";success=Convert(L"-i "+Quote(temporary.wstring())+L" -vf palettegen=stats_mode=diff -frames:v 1 -update 1 -n "+Quote(palette.wstring()),log);if(success)success=Convert(L"-i "+Quote(temporary.wstring())+L" -i "+Quote(palette.wstring())+L" -filter_complex paletteuse=dither=sierra2_4a -loop 0 -n "+Quote(final.wstring()),log);std::error_code ignored;std::filesystem::remove(palette,ignored);}
        else if(audio){success=Convert(L"-i "+Quote(temporary.wstring())+L" -f f32le -ar 48000 -ac 2 -i "+Quote(audioFile.wstring())+L" -map 0:v:0 -map 1:a:0 -c:v copy -c:a aac -b:a 192k -af apad -shortest -movflags +faststart -f "+Wide(p.format)+L" -n "+Quote(final.wstring()),log);}
        else if(p.format=="mov")success=Convert(L"-i "+Quote(temporary.wstring())+L" -map 0 -c copy -f mov -movflags +faststart -n "+Quote(final.wstring()),log);
        else{std::filesystem::rename(temporary,final);success=true;}
        if(!success)throw std::runtime_error("Export failed. Intermediate retained / 导出失败，已保留中间视频");auto original=Probe(final,log);if(original.width!=size.cx||original.height!=size.cy||original.audio!=(audio?1:0))throw std::runtime_error("Export validation failed. Intermediate retained / 导出校验失败，已保留中间文件");
        try{if(p.optimize&&p.format!="gif"){if(progress)progress(Finalization::Optimizing);auto candidate=final;candidate+=L".optimized."+Wide(p.format);bool optimized=Convert(L"-i "+Quote(final.wstring())+L" -map 0 -c:v hevc_mf -b:v "+std::to_wstring(bitrate/2)+L" -tag:v hvc1 -c:a copy -movflags +faststart -f "+Wide(p.format)+L" -n "+Quote(candidate.wstring()),log);if(optimized&&std::filesystem::file_size(candidate)<std::filesystem::file_size(final)){// Keep the original until the candidate decodes completely.
                bool valid=false;try{auto check=Probe(candidate,log);valid=check.width==original.width&&check.height==original.height&&check.rotation==original.rotation&&check.audio==original.audio&&abs(check.duration-original.duration)<.1;}catch(...){}if(valid&&Convert(L"-i "+Quote(candidate.wstring())+L" -map 0 -f null -",log)){auto backup=final;backup+=L".original";std::filesystem::rename(final,backup);try{std::filesystem::rename(candidate,final);std::filesystem::remove(backup);}catch(...){std::filesystem::rename(backup,final);throw;}}}
            std::error_code ignored;std::filesystem::remove(candidate,ignored);}}catch(...){/* Optional optimization must preserve the completed recording. */}
        std::error_code ignored;std::filesystem::remove(temporary,ignored);std::filesystem::remove(audioFile,ignored);std::filesystem::remove(log,ignored);error=captureError;
    }catch(...){error=CurrentFailure();std::error_code ignored;if(stop&&!hasFrames){for(auto& path:{temporary,audioFile,log})if(!path.empty())std::filesystem::remove(path,ignored);}else if(!temporary.empty()&&std::filesystem::exists(temporary,ignored))error+="\n"+Utf8(temporary.wstring());if(!final.empty()&&std::filesystem::exists(final,ignored))error+="\n"+Utf8(final.wstring());else final.clear();}
        done(final,error);
    }
    ~Impl(){stop=true;if(worker.joinable())worker.join();}
};
Session::Session(const Preferences& p,HMONITOR m,RECT r,std::function<void()> ready,Done done,std::function<void()> started,Progress progress):impl_(std::make_unique<Impl>(p,m,r,std::move(ready),std::move(done),std::move(started),std::move(progress))){}Session::~Session()=default;
void Session::Stop(){impl_->stop=true;}void Session::Key(std::wstring k){std::lock_guard lock(impl_->mutex);impl_->key=std::move(k);impl_->keyAt=GetTickCount64();}void Session::Click(POINT p){std::lock_guard lock(impl_->mutex);impl_->click=p;impl_->clickAt=GetTickCount64();}
void Session::Start(){impl_->begin=true;}
std::shared_ptr<const Image> Session::CameraFrame(){std::lock_guard lock(impl_->mutex);return impl_->cameraPreview;}
}
