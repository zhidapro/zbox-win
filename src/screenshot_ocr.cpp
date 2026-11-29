#include "screenshot_ocr.hpp"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>
namespace zbox::shot {
std::wstring Recognize(const Image& image,std::stop_token stop){
    winrt::init_apartment(winrt::apartment_type::multi_threaded);struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
    using namespace winrt::Windows;auto engine=Media::Ocr::OcrEngine::TryCreateFromLanguage(Globalization::Language(L"zh-Hans-CN"));if(!engine)engine=Media::Ocr::OcrEngine::TryCreateFromUserProfileLanguages();if(!engine)throw std::runtime_error("Local OCR is unavailable. Install a supported Windows recognition language.");
    if(image.width>Media::Ocr::OcrEngine::MaxImageDimension())throw std::runtime_error("The capture is too wide for local OCR. Select a narrower region.");
    std::wstring text;std::vector<std::pair<std::wstring,double>> lines;
    for(uint32_t top=0;top<image.height;){if(stop.stop_requested())return {};auto height=std::min<uint32_t>(2048,image.height-top);auto tile=Crop(image,{0,static_cast<LONG>(top),static_cast<LONG>(image.width),static_cast<LONG>(top+height)});Storage::Streams::DataWriter writer;writer.WriteBytes(tile.pixels);auto buffer=writer.DetachBuffer();Graphics::Imaging::SoftwareBitmap bitmap(Graphics::Imaging::BitmapPixelFormat::Bgra8,tile.width,tile.height,Graphics::Imaging::BitmapAlphaMode::Ignore);bitmap.CopyFromBuffer(buffer);auto task=engine.RecognizeAsync(bitmap);std::stop_callback cancel(stop,[&]{task.Cancel();});auto result=task.get();if(stop.stop_requested())return {};
        for(auto line:result.Lines()){std::wstring value(line.Text());auto cjk=[](wchar_t c){return c>=0x3400&&c<=0x9fff;};for(size_t i=1;i+1<value.size();)if(value[i]==L' '&&cjk(value[i-1])&&cjk(value[i+1]))value.erase(i,1);else ++i;if(value.empty()||line.Words().Size()==0)continue;double y=top+line.Words().GetAt(0).BoundingRect().Y;bool duplicate=false;for(auto it=lines.rbegin();it!=lines.rend()&&y-it->second<120;++it)if(it->first==value&&std::abs(y-it->second)<30){duplicate=true;break;}if(!duplicate){lines.emplace_back(value,y);text+=value+L"\r\n";}}if(top+height>=image.height)break;top+=height-100;
    }return text;
}
}
