#include "recording_devices.hpp"
#include <winrt/base.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl.h>
#include <fstream>
#include <deque>
#include <cmath>
namespace zbox::recording {
using winrt::check_hresult;using winrt::com_ptr;
std::string CurrentFailure(){try{throw;}catch(const winrt::hresult_error& e){return Utf8(e.message().c_str())+" (HRESULT "+std::to_string(uint32_t(e.code()))+")";}catch(const std::exception& e){return e.what();}catch(...){return "Recording failed / 录屏失败";}}
namespace {
constexpr DWORD FirstVideoStream=static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
struct MF {MF(){check_hresult(MFStartup(MF_VERSION));}~MF(){MFShutdown();}};
std::vector<com_ptr<IMFActivate>> VideoSources(){com_ptr<IMFAttributes> attr;check_hresult(MFCreateAttributes(attr.put(),1));check_hresult(attr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));IMFActivate** list{};UINT32 count{};check_hresult(MFEnumDeviceSources(attr.get(),&list,&count));std::vector<com_ptr<IMFActivate>> sources;for(UINT32 i=0;i<count;++i){com_ptr<IMFActivate> item;item.attach(list[i]);sources.push_back(item);}CoTaskMemFree(list);return sources;}
std::wstring Attribute(IMFAttributes* a,REFGUID key){wchar_t* p{};UINT32 n{};check_hresult(a->GetAllocatedString(key,&p,&n));std::wstring result(p,n);CoTaskMemFree(p);return result;}
com_ptr<IMMDeviceEnumerator> Enumerator(){com_ptr<IMMDeviceEnumerator> result;check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(result.put())));return result;}
}
uint64_t Clock100ns(){LARGE_INTEGER now{},frequency{};QueryPerformanceCounter(&now);QueryPerformanceFrequency(&frequency);return uint64_t(double(now.QuadPart)*10000000./double(frequency.QuadPart));}
AudioInput OpenAudioInput(bool loopback,const std::string& microphoneID){
    auto enumerator=Enumerator();
    com_ptr<IMMDevice> device;
    if(loopback||microphoneID.empty())
        check_hresult(enumerator->GetDefaultAudioEndpoint(loopback?eRender:eCapture,eConsole,device.put()));
    else
        check_hresult(enumerator->GetDevice(Wide(microphoneID).c_str(),device.put()));
    AudioInput input;
    check_hresult(device->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,input.client.put_void()));
    WAVEFORMATEX format{};
    format.wFormatTag=WAVE_FORMAT_IEEE_FLOAT;
    format.nChannels=2;format.nSamplesPerSec=48000;format.wBitsPerSample=32;
    format.nBlockAlign=8;format.nAvgBytesPerSec=384000;
    DWORD flags=AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if(loopback)flags|=AUDCLNT_STREAMFLAGS_LOOPBACK;
    check_hresult(input.client->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,1000000,0,&format,nullptr));
    check_hresult(input.client->GetService(IID_PPV_ARGS(input.capture.put())));
    return input;
}
std::vector<Device> Microphones(){std::vector<Device> result;auto enumerator=Enumerator();com_ptr<IMMDeviceCollection> list;check_hresult(enumerator->EnumAudioEndpoints(eCapture,DEVICE_STATE_ACTIVE,list.put()));UINT count{};check_hresult(list->GetCount(&count));for(UINT i=0;i<count;++i){com_ptr<IMMDevice> device;check_hresult(list->Item(i,device.put()));LPWSTR id{};check_hresult(device->GetId(&id));com_ptr<IPropertyStore> props;check_hresult(device->OpenPropertyStore(STGM_READ,props.put()));PROPVARIANT value{};PropVariantInit(&value);check_hresult(props->GetValue(PKEY_Device_FriendlyName,&value));result.push_back({Utf8(id),value.vt==VT_LPWSTR?value.pwszVal:L"Microphone"});PropVariantClear(&value);CoTaskMemFree(id);}return result;}
std::vector<Device> Cameras(){MF mf;std::vector<Device> result;for(auto& source:VideoSources())result.push_back({Utf8(Attribute(source.get(),MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK)),Attribute(source.get(),MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME)});return result;}
struct Camera::Impl {
    MF mf;com_ptr<IMFMediaSource> source;com_ptr<IMFSourceReader> reader;
    struct Callback:Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,IMFSourceReaderCallback>{
        std::mutex mutex;std::shared_ptr<const Image> latest;HRESULT error=S_OK;com_ptr<IMFSourceReader> reader;bool stopped=false;LONG stride{};UINT32 width{},height{};
        STDMETHODIMP OnReadSample(HRESULT status,DWORD,DWORD flags,LONGLONG,IMFSample* sample)override{
            std::lock_guard lock(mutex);if(stopped)return S_OK;
            try{check_hresult(status);if(flags&MF_SOURCE_READERF_ERROR)throw std::runtime_error("Camera disconnected");if(sample){com_ptr<IMFMediaBuffer> buffer;check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));BYTE* bytes{};DWORD length{};check_hresult(buffer->Lock(&bytes,nullptr,&length));if(length>=size_t(abs(stride))*height){auto frame=std::make_shared<Image>(width,height);for(UINT y=0;y<height;++y)memcpy(frame->pixels.data()+size_t(y)*width*4,bytes+size_t(stride<0?height-1-y:y)*abs(stride),width*4);latest=std::move(frame);}buffer->Unlock();}if(reader)check_hresult(reader->ReadSample(FirstVideoStream,0,nullptr,nullptr,nullptr,nullptr));}catch(...){error=E_FAIL;}return S_OK;
        }
        STDMETHODIMP OnFlush(DWORD)override{return S_OK;}STDMETHODIMP OnEvent(DWORD,IMFMediaEvent*)override{return S_OK;}
    };
    Microsoft::WRL::ComPtr<Callback> callback;
    explicit Impl(const std::string& id){for(auto& a:VideoSources())if(Utf8(Attribute(a.get(),MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK))==id){check_hresult(a->ActivateObject(IID_PPV_ARGS(source.put())));break;}if(!source)throw std::runtime_error("Camera unavailable / 摄像头不可用");callback=Microsoft::WRL::Make<Callback>();com_ptr<IMFAttributes> attr;check_hresult(MFCreateAttributes(attr.put(),2));check_hresult(attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,TRUE));check_hresult(attr->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK,callback.Get()));check_hresult(MFCreateSourceReaderFromMediaSource(source.get(),attr.get(),reader.put()));com_ptr<IMFMediaType> type;check_hresult(MFCreateMediaType(type.put()));check_hresult(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video));check_hresult(type->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_RGB32));check_hresult(reader->SetCurrentMediaType(FirstVideoStream,nullptr,type.get()));type=nullptr;check_hresult(reader->GetCurrentMediaType(FirstVideoStream,type.put()));check_hresult(MFGetAttributeSize(type.get(),MF_MT_FRAME_SIZE,&callback->width,&callback->height));UINT32 stride{};if(FAILED(type->GetUINT32(MF_MT_DEFAULT_STRIDE,&stride)))stride=callback->width*4;callback->stride=LONG(stride);callback->reader=reader;}
    ~Impl(){if(callback){std::lock_guard lock(callback->mutex);callback->stopped=true;callback->reader=nullptr;}if(source)source->Shutdown();reader=nullptr;}
};
Camera::Camera(const std::string& id):impl_(std::make_unique<Impl>(id)){}Camera::~Camera()=default;
void Camera::Start(){check_hresult(impl_->reader->ReadSample(FirstVideoStream,0,nullptr,nullptr,nullptr,nullptr));}
std::shared_ptr<const Image> Camera::Frame(){std::lock_guard lock(impl_->callback->mutex);check_hresult(impl_->callback->error);return impl_->callback->latest;}
struct Audio::Impl {

    std::vector<AudioInput> inputs;std::ofstream file;std::thread worker;std::atomic<bool> stop=false,failed=false;std::exception_ptr error;uint64_t began{};size_t written{};std::deque<float> samples;
    Impl(const Preferences& p,const std::filesystem::path& path):file(path,std::ios::binary){if(!file)throw std::runtime_error("Cannot create audio / 无法创建音轨");if(p.systemAudio)inputs.push_back(OpenAudioInput(true));if(!p.microphone.empty())inputs.push_back(OpenAudioInput(false,p.microphone));}
    void Flush(size_t until){if(until<=written)return;size_t count=(until-written)*2;std::vector<float> out(count,0);for(size_t i=0;i<count&&!samples.empty();++i){out[i]=std::clamp(samples.front(),-1.f,1.f);samples.pop_front();}file.write(reinterpret_cast<const char*>(out.data()),out.size()*sizeof(float));if(!file)throw std::runtime_error("Audio write failed / 音轨写入失败");written=until;}
    void Poll(){for(auto& input:inputs){UINT32 next{};check_hresult(input.capture->GetNextPacketSize(&next));while(next){BYTE* bytes{};UINT32 frames{};DWORD flags{};UINT64 devicePosition{},qpc{};check_hresult(input.capture->GetBuffer(&bytes,&frames,&flags,&devicePosition,&qpc));auto pos=qpc>began?size_t((qpc-began)*48000/10000000):size_t(0);if(flags&AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR)pos=size_t((Clock100ns()-began)*48000/10000000);if(pos>written+48000*2){input.capture->ReleaseBuffer(frames);throw std::runtime_error("Audio timestamp changed / 音频时钟发生变化");}for(size_t f=0;f<frames;++f){if(pos+f<written)continue;size_t index=(pos+f-written)*2;if(samples.size()<index+2)samples.resize(index+2,0);if(!(flags&AUDCLNT_BUFFERFLAGS_SILENT)){auto data=reinterpret_cast<float*>(bytes)+f*2;samples[index]+=data[0];samples[index+1]+=data[1];}}check_hresult(input.capture->ReleaseBuffer(frames));check_hresult(input.capture->GetNextPacketSize(&next));}}}
    void Start(){began=Clock100ns();for(auto& input:inputs)check_hresult(input.client->Start());worker=std::thread([this]{CoInitializeEx(nullptr,COINIT_MULTITHREADED);try{while(!stop){Poll();auto elapsed=(Clock100ns()-began)*48000/10000000;if(elapsed>4800)Flush(size_t(elapsed-4800));Sleep(5);}Poll();Flush(size_t((Clock100ns()-began)*48000/10000000));}catch(...){error=std::current_exception();failed=true;}CoUninitialize();});}
    void Finish(){stop=true;if(worker.joinable())worker.join();for(auto& input:inputs)input.client->Stop();file.close();if(error)std::rethrow_exception(error);}
    ~Impl(){try{Finish();}catch(...){}}
};
Audio::Audio(const Preferences& p,const std::filesystem::path& file):impl_(std::make_unique<Impl>(p,file)){}Audio::~Audio()=default;void Audio::Start(){impl_->Start();}void Audio::CheckHealth(){if(impl_->failed)impl_->Finish();}void Audio::Finish(){impl_->Finish();}
}
