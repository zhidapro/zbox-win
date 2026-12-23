#include "capture.hpp"
#include <d3d11.h>
#include <dwmapi.h>
#include <cmath>
#include <dxgi1_2.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <atomic>
#include <mutex>
#include <cstring>

namespace zbox {
using namespace winrt;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;
static Image ReadFrame(Direct3D11CaptureFrame frame,const com_ptr<ID3D11Device>& device,
    const com_ptr<ID3D11DeviceContext>& context,com_ptr<ID3D11Texture2D>& staging,const RECT* region,bool window=false){
    auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>(); com_ptr<ID3D11Texture2D> texture;
    check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
    D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
    auto content = frame.ContentSize();
    if (content.Width <= 0 || content.Height <= 0 || static_cast<UINT>(content.Width)>desc.Width || static_cast<UINT>(content.Height)>desc.Height) throw std::runtime_error("截图目标尺寸在捕获中改变，请重试");
    RECT area=region?*region:RECT{0,0,content.Width,content.Height};
    if(IsRectEmpty(&area)||area.left<0||area.top<0||area.right>content.Width||area.bottom>content.Height)
        throw std::runtime_error("截图选区超出当前显示范围");
    Image image(area.right-area.left,area.bottom-area.top);
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ; desc.MiscFlags=0;
    if(region){desc.Width=image.width;desc.Height=image.height;}
    if(!staging)check_hresult(device->CreateTexture2D(&desc,nullptr,staging.put()));
    if(region){
        D3D11_BOX box{static_cast<UINT>(area.left),static_cast<UINT>(area.top),0,
                      static_cast<UINT>(area.right),static_cast<UINT>(area.bottom),1};
        context->CopySubresourceRegion(staging.get(),0,0,0,0,texture.get(),0,&box);
    }else context->CopyResource(staging.get(),texture.get());
    D3D11_MAPPED_SUBRESOURCE map{};
    check_hresult(context->Map(staging.get(),0,D3D11_MAP_READ,0,&map));
    for (UINT y=0;y<image.height;++y) memcpy(image.pixels.data()+static_cast<size_t>(y)*image.width*4,static_cast<BYTE*>(map.pData)+static_cast<size_t>(y)*map.RowPitch,image.width*4);
    context->Unmap(staging.get(),0);
    for(size_t i=0;i<image.pixels.size();i+=4){
        auto* pixel=&image.pixels[i];
        if(!window)pixel[3]=255;
        else if(pixel[3]>0&&pixel[3]<255){
            // The capture surface is premultiplied; Image and PNG use straight alpha.
            for(int c=0;c<3;++c)pixel[c]=static_cast<BYTE>(std::min(255,(pixel[c]*255+pixel[3]/2)/pixel[3]));
        }
    }
    frame.Close(); return image;
}
static Image Capture(const GraphicsCaptureItem& item,HANDLE cancel,bool window=false) {
    if (!GraphicsCaptureSession::IsSupported()) throw std::runtime_error("当前设备不支持 Windows.Graphics.Capture");
    com_ptr<ID3D11Device> device; com_ptr<ID3D11DeviceContext> context;
    check_hresult(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,device.put(),nullptr,context.put()));
    auto dxgi = device.as<IDXGIDevice>(); com_ptr<IInspectable> inspectable;
    check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(),inspectable.put()));
    auto projected = inspectable.as<IDirect3DDevice>();
    auto pool = Direct3D11CaptureFramePool::CreateFreeThreaded(projected,DirectXPixelFormat::B8G8R8A8UIntNormalized,1,item.Size());
    struct State {
        Handle ready{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
        std::mutex mutex;
        Direct3D11CaptureFrame frame{nullptr};
        std::exception_ptr error;
    };
    auto state=std::make_shared<State>();
    auto token = pool.FrameArrived([state](auto const& sender, auto const&) {
        std::lock_guard lock(state->mutex);
        try { if (!state->frame) state->frame=sender.TryGetNextFrame(); }
        catch(...) { state->error=std::current_exception(); }
        if(state->frame||state->error) SetEvent(state->ready.get());
    });
    auto session = pool.CreateCaptureSession(item); session.IsCursorCaptureEnabled(false); session.StartCapture();
    HANDLE waits[]{state->ready.get(),cancel};
    auto status = cancel?WaitForMultipleObjects(2,waits,FALSE,10000):WaitForSingleObject(state->ready.get(),10000);
    session.Close(); pool.FrameArrived(token);
    if(cancel&&WaitForSingleObject(cancel,0)==WAIT_OBJECT_0)throw std::runtime_error("capture_cancelled");
    Direct3D11CaptureFrame frame{nullptr};
    {
        std::lock_guard lock(state->mutex);
        if(state->error) std::rethrow_exception(state->error);
        frame=state->frame;
    }
    if (status != WAIT_OBJECT_0 || !frame) { pool.Close(); throw std::runtime_error("屏幕捕获超时，请检查远程会话、锁屏或受保护内容"); }
    com_ptr<ID3D11Texture2D> staging;
    auto image=ReadFrame(frame,device,context,staging,nullptr,window);
    pool.Close();return image;
}
Image CaptureMonitor(HMONITOR monitor) {
    return CaptureMonitor(monitor,nullptr);
}
Image CaptureMonitor(HMONITOR monitor,HANDLE cancel) try {
    auto interop = get_activation_factory<GraphicsCaptureItem,IGraphicsCaptureItemInterop>(); GraphicsCaptureItem item{nullptr};
    check_hresult(interop->CreateForMonitor(monitor,guid_of<GraphicsCaptureItem>(),put_abi(item))); return Capture(item,cancel);
}catch(const winrt::hresult_error& error){
    // Keep permission failures inside the native request / reply boundary,
    // including exceptions rethrown on the UI thread by a capture future.
    throw std::runtime_error(winrt::to_string(error.message()));
}
struct MonitorRegionCapture::State {
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<ID3D11Texture2D> staging;
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession session{nullptr};
    Direct3D11CaptureFramePool::FrameArrived_revoker arrived;
    struct Frames {
        Handle ready{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
        std::mutex mutex;
        Direct3D11CaptureFrame latest{nullptr};
        std::exception_ptr error;
    };
    std::shared_ptr<Frames> frames=std::make_shared<Frames>();
    RECT region;
    bool received=false;

    State(HMONITOR monitor,RECT area):region(area){
        if(!GraphicsCaptureSession::IsSupported())throw std::runtime_error("Screen capture unavailable");
        Check(static_cast<bool>(frames->ready),"Screen capture event");
        check_hresult(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,device.put(),nullptr,context.put()));
        auto interop=get_activation_factory<GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
        GraphicsCaptureItem item{nullptr};
        check_hresult(interop->CreateForMonitor(monitor,guid_of<GraphicsCaptureItem>(),put_abi(item)));
        com_ptr<IInspectable> inspectable;
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(device.as<IDXGIDevice>().get(),inspectable.put()));
        pool=Direct3D11CaptureFramePool::CreateFreeThreaded(inspectable.as<IDirect3DDevice>(),
            DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size());
        arrived=pool.FrameArrived(auto_revoke,[frames=frames](auto const& sender,auto const&){
            std::lock_guard lock(frames->mutex);
            try{if(auto frame=sender.TryGetNextFrame())frames->latest=std::move(frame);}
            catch(...){frames->error=std::current_exception();}
            if(frames->latest||frames->error)SetEvent(frames->ready.get());
        });
        session=pool.CreateCaptureSession(item);session.IsCursorCaptureEnabled(false);session.StartCapture();
    }
    ~State(){arrived.revoke();try{if(session)session.Close();if(pool)pool.Close();}catch(...) {}}
};
MonitorRegionCapture::MonitorRegionCapture(HMONITOR monitor,RECT area):state_(std::make_unique<State>(monitor,area)){}
MonitorRegionCapture::~MonitorRegionCapture()=default;
std::optional<Image> MonitorRegionCapture::Sample(HANDLE cancel){
    auto& state=*state_;
    HANDLE events[]{cancel,state.frames->ready.get()};
    const auto wait=WaitForMultipleObjects(2,events,FALSE,state.received?150:2500);
    if(wait==WAIT_OBJECT_0||(wait==WAIT_TIMEOUT&&state.received))return std::nullopt;
    Check(wait==WAIT_OBJECT_0+1,"Screen capture timed out");
    Direct3D11CaptureFrame frame{nullptr};
    {
        std::lock_guard lock(state.frames->mutex);
        if(state.frames->error)std::rethrow_exception(state.frames->error);
        frame=std::exchange(state.frames->latest,nullptr);
        ResetEvent(state.frames->ready.get());
    }
    state.received=true;
    return ReadFrame(frame,state.device,state.context,state.staging,&state.region);
}
void ClipRoundedCorners(Image& image,double radius){
    radius=std::min({radius,image.width/2.,image.height/2.});
    if(radius<=0)return;
    const uint32_t extent=static_cast<uint32_t>(std::ceil(radius));
    const auto ix=std::min(extent,(image.width-1)/2),iy=std::min(extent,(image.height-1)/2);
    auto alpha=[&](uint32_t x,uint32_t y)->BYTE&{return image.pixels[(size_t(y)*image.width+x)*4+3];};
    const BYTE interior[]={alpha(ix,iy),alpha(image.width-1-ix,iy),
                           alpha(ix,image.height-1-iy),alpha(image.width-1-ix,image.height-1-iy)};
    const double squared=radius*radius;
    auto integral=[&](double x){return (x*std::sqrt(std::max(0.,squared-x*x))+squared*std::asin(std::min(1.,x/radius)))/2;};
    for(uint32_t y=0;y<extent;++y)for(uint32_t x=0;x<extent;++x){
        const double right=radius-x,top=radius-y;
        if(right*right+top*top<=squared)continue;
        const double left=std::max(0.,right-1),bottom=std::max(0.,top-1);
        double coverage=0;
        if(left*left+bottom*bottom<squared){
            const double full=std::sqrt(std::max(0.,squared-top*top)),empty=std::sqrt(std::max(0.,squared-bottom*bottom));
            const double low=std::max(left,full),high=std::min(right,empty);
            const double area=std::max(0.,std::min(right,full)-left)*(top-bottom)
                +(high>low?integral(high)-integral(low)-bottom*(high-low):0);
            coverage=1-(right-left)*(top-bottom)+area;
        }
        const auto mx=image.width-1-x,my=image.height-1-y;
        coverage=std::clamp(1-(1-coverage)*(mx==x?2:1)*(my==y?2:1),0.,1.);
        // Intersect with existing coverage so a native window corner is not antialiased twice.
        auto clip=[&](uint32_t px,uint32_t py,BYTE inside){
            auto& old=alpha(px,py);
            old=std::min(old,static_cast<BYTE>(std::lround(coverage*std::max(old,inside))));
        };
        clip(x,y,interior[0]);
        if(mx!=x)clip(mx,y,interior[1]);
        if(my!=y){clip(x,my,interior[2]);if(mx!=x)clip(mx,my,interior[3]);}
    }
}
WindowCaptureFrame DescribeWindowFrame(HWND window,RECT visible){
    WindowCaptureFrame frame{visible,visible,0,window};
    if(IsZoomed(window)||!(GetWindowLongPtrW(window,GWL_STYLE)&(WS_BORDER|WS_THICKFRAME)))return frame;
    UINT border{};
    COLORREF color{};
    if(FAILED(DwmGetWindowAttribute(window,DWMWA_VISIBLE_FRAME_BORDER_THICKNESS,&border,sizeof(border)))||!border||
       (SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_BORDER_COLOR,&color,sizeof(color)))&&color==DWMWA_COLOR_NONE))return frame;
    // The first content pixel can still include antialiasing from the system stroke.
    const int inset=static_cast<int>(border)+1;
    InflateRect(&frame.content,-inset,-inset);
    if(IsRectEmpty(&frame.content))return {visible,visible,0,window};
    DWM_WINDOW_CORNER_PREFERENCE corners{};
    if(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_WINDOW_CORNER_PREFERENCE,&corners,sizeof(corners)))&&corners!=DWMWCP_DONOTROUND){
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor);
        if(visible.top!=monitor.rcWork.top||visible.bottom!=monitor.rcWork.bottom)
            frame.radius=std::max(0,MulDiv(corners==DWMWCP_ROUNDSMALL?4:8,GetDpiForWindow(window),96)-inset);
    }
    return frame;
}
Image CaptureWindow(HWND window) try {
    auto interop = get_activation_factory<GraphicsCaptureItem,IGraphicsCaptureItemInterop>(); GraphicsCaptureItem item{nullptr};
    // Free-threaded window capture can still run shutdown callbacks after COM releases its factory.
    HMODULE captureModule{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN,L"GraphicsCapture.dll",&captureModule);
    check_hresult(interop->CreateForWindow(window,guid_of<GraphicsCaptureItem>(),put_abi(item)));
    RECT visible{};
    const auto status=DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&visible,sizeof(visible));
    auto image=Capture(item,nullptr,true);
    if(SUCCEEDED(status)&&LONG(image.width)==visible.right-visible.left&&LONG(image.height)==visible.bottom-visible.top){
        auto frame=DescribeWindowFrame(window,visible);
        if(!EqualRect(&visible,&frame.content)){
            OffsetRect(&frame.content,-visible.left,-visible.top);
            image=Crop(image,frame.content);
            ClipRoundedCorners(image,frame.radius);
        }
    }
    return image;
}catch(const winrt::hresult_error& error){
    throw std::runtime_error(winrt::to_string(error.message()));
}
RECT MonitorRect(HMONITOR monitor) { MONITORINFO info{sizeof(info)}; Check(GetMonitorInfoW(monitor,&info),"Monitor info"); return info.rcMonitor; }
}
