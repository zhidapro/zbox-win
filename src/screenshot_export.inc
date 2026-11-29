// Prepare both Windows clipboard formats before opening the clipboard.
struct ClipboardBlock {
    HGLOBAL value{};
    ~ClipboardBlock(){if(value)GlobalFree(value);}
    bool Publish(UINT format){
        if(!SetClipboardData(format,value))return false;
        value=nullptr;
        return true;
    }
};
Microsoft::WRL::ComPtr<IStream> EncodeCapturePng(const Image& image){
    using Microsoft::WRL::ComPtr;
    auto checked=[](HRESULT result){Check(SUCCEEDED(result),"PNG encoding");};
    ComPtr<IStream> stream;
    checked(CreateStreamOnHGlobal(nullptr,TRUE,&stream));
    ComPtr<IWICImagingFactory> factory;
    checked(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapEncoder> encoder;
    checked(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));
    checked(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    checked(encoder->CreateNewFrame(&frame,nullptr));
    checked(frame->Initialize(nullptr));
    checked(frame->SetSize(image.width,image.height));
    auto format=GUID_WICPixelFormat32bppBGRA;
    checked(frame->SetPixelFormat(&format));
    checked(frame->WritePixels(image.height,image.width*4,static_cast<UINT>(image.pixels.size()),const_cast<BYTE*>(image.pixels.data())));
    checked(frame->Commit());
    checked(encoder->Commit());
    checked(stream->Seek({},STREAM_SEEK_SET,nullptr));
    return stream;
}
bool CopyCapturePng(HWND owner,const Image& image){
    auto stream=EncodeCapturePng(image);
    auto checked=[](HRESULT result){Check(SUCCEEDED(result),"PNG clipboard encoding");};
    STATSTG stats{};
    checked(stream->Stat(&stats,STATFLAG_NONAME));
    Check(stats.cbSize.QuadPart>0&&stats.cbSize.QuadPart<=ULONG_MAX,"PNG clipboard size");
    const auto length=static_cast<ULONG>(stats.cbSize.QuadPart);
    ClipboardBlock png{GlobalAlloc(GMEM_MOVEABLE,length)};
    ClipboardBlock dib{GlobalAlloc(GMEM_MOVEABLE,sizeof(BITMAPV5HEADER)+image.pixels.size())};
    if(!png.value||!dib.value)return false;
    auto buffer=GlobalLock(png.value);
    if(!buffer)return false;
    ULONG read{};
    const auto result=stream->Read(buffer,length,&read);
    GlobalUnlock(png.value);
    checked(result);
    Check(read==length,"Read encoded PNG");

    auto header=static_cast<BITMAPV5HEADER*>(GlobalLock(dib.value));
    if(!header)return false;
    *header={};
    header->bV5Size=sizeof(*header);
    header->bV5Width=image.width;
    header->bV5Height=-static_cast<LONG>(image.height);
    header->bV5Planes=1;
    header->bV5BitCount=32;
    header->bV5Compression=BI_BITFIELDS;
    header->bV5RedMask=0x00ff0000;
    header->bV5GreenMask=0x0000ff00;
    header->bV5BlueMask=0x000000ff;
    header->bV5AlphaMask=0xff000000;
    header->bV5CSType=LCS_sRGB;
    header->bV5SizeImage=static_cast<DWORD>(image.pixels.size());
    memcpy(header+1,image.pixels.data(),image.pixels.size());
    GlobalUnlock(dib.value);

    const auto clipboardFormat=RegisterClipboardFormatW(L"PNG");
    if(!clipboardFormat||!OpenClipboard(owner))return false;
    const bool copied=EmptyClipboard()&&png.Publish(clipboardFormat)&&dib.Publish(CF_DIBV5);
    CloseClipboard();
    return copied;
}
void SaveCapturePng(const Image& image,const std::filesystem::path& destination){
    // Put the temporary file beside its destination so replacement remains atomic.
    GUID token{};
    Check(SUCCEEDED(CoCreateGuid(&token)),"Create screenshot temporary name");
    wchar_t name[40]{};
    StringFromGUID2(token,name,ARRAYSIZE(name));
    auto temp=destination.parent_path()/(std::wstring(L".zbox-capture-")+name+L".tmp");
    try{
        SavePng(image,temp);
        Check(MoveFileExW(temp.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING),"Save screenshot");
    }catch(...){
        std::error_code ignored;
        std::filesystem::remove(temp,ignored);
        throw;
    }
}
std::filesystem::path ChooseCaptureDestination(HWND owner){
    const bool scrolling=scrollToolbar!=nullptr;
    auto setVisible=[&](bool visible){
        if(scrolling)SetScrollVisible(visible);
        else{
            ShowWindow(owner,visible?SW_SHOW:SW_HIDE);
            if(visible)SetForegroundWindow(owner);
        }
    };
    setVisible(false);
    try{
        const auto key=captureSettings.contains("lastSaveDirectory")?"lastSaveDirectory":"saveDirectory";
        // The selection is hidden during the dialog. A visible top-level picker keeps Alt+Tab and focus usable.
        auto path=PickSavePath(nullptr,Wide(captureSettings[key]));
        if(path.empty()&&CommDlgExtendedError())throw std::runtime_error("Could not open the save dialog");
        setVisible(true);
        return path;
    }catch(...){
        setVisible(true);
        throw;
    }
}
