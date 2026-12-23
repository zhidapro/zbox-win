#include "screenshot_edit.hpp"
#include "screenshot_ocr.hpp"
#include <iostream>
#include <future>
#include <cstring>
#include <appmodel.h>
using namespace zbox;
using namespace zbox::shot;
void Require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
Image White(int w,int h){Image image(w,h);std::fill(image.pixels.begin(),image.pixels.end(),BYTE{255});return image;}
int main(int argc,char** argv){try{
    ComApartment com;if(argc==3&&std::string_view(argv[1])=="--scroll-frames"){
        std::vector<std::filesystem::path> frames;
        for(auto& entry:std::filesystem::directory_iterator(argv[2])){
            auto name=entry.path().stem().wstring();
            if(name.size()==6&&name.find_first_not_of(L"0123456789")==name.npos)frames.push_back(entry.path());
        }
        std::sort(frames.begin(),frames.end());
        Require(frames.size()>1,"browser frames");
        Stitcher replay(LoadImageFile(frames.front()));
        const auto firstHeight=replay.ImageResult().height;
        for(size_t n=1;n<frames.size();++n){
            replay.Append(LoadImageFile(frames[n]));
            if(replay.ImageResult().height!=firstHeight+std::stoul(frames[n].stem().wstring()))
                throw std::runtime_error("incorrect browser overlap at "+frames[n].filename().string());
        }
        std::cout<<"PASS "<<frames.size()<<" browser frames, height "<<replay.ImageResult().height<<'\n';
        return 0;
    }
    auto base=White(240,160);Annotation rect{RectTool,{20,20},{120,100}};rect.style=Defaults(RectTool);rect.style.filled=true;auto output=Render(base,std::span(&rect,1));auto at=[&](int x,int y,int c){return output.pixels[(y*output.width+x)*4+c];};Require(at(40,40,2)>240&&at(40,40,0)<20,"rectangle fill");Require(at(2,2,0)==255,"untouched outside");Require(Hit(rect,{50,50})&&!Hit(rect,{200,120}),"shape hit");Move(rect,10,5);Require(rect.a.x==30&&rect.b.y==105,"move shape");
    Annotation step{Step,{80,80},{80,80}};
    step.style=Defaults(Step);step.style.color=RGB(0,0,0);
    for(int size:{14,32,72})for(bool filled:{true,false})for(int number:{1,12,123}){
        step.style.size=size;step.style.filled=filled;step.number=number;
        auto badge=Render(base,std::span(&step,1));
        RECT ink{160,160,0,0};
        for(LONG y=0;y<160;++y)for(LONG x=0;x<160;++x){
            if(std::hypot(double(x-step.a.x),double(y-step.a.y))>=size*.8-2)continue;
            const auto pixel=badge.pixels[(y*badge.width+x)*4];
            if(filled?pixel<128:pixel>=128)continue;
            ink.left=std::min(ink.left,x);ink.right=std::max(ink.right,x);
            ink.top=std::min(ink.top,y);ink.bottom=std::max(ink.bottom,y);
        }
        Require(ink.right>=ink.left&&std::abs(ink.left+ink.right-2*step.a.x)<=2&&
                std::abs(ink.top+ink.bottom-2*step.a.y)<=2,"visible number centered in step badge within one pixel");
    }
    auto rounded=Effects(base,30);Require(rounded.pixels[3]==0,"transparent corners");Require(rounded.pixels[(80*240+120)*4+3]==255,"opaque center");auto plain=Effects(base,0);Require(plain.pixels==base.pixels,"zero radius identity");
    Annotation high{Highlight,{20,20},{120,100}};high.style=Defaults(Highlight);auto high2=high;high2.a.x=80;high2.b.x=180;std::vector<Annotation> lights{high,high2};auto lit=Render(base,lights);Require(lit.pixels[(40*240+90)*4]==255,"highlight union overlap");Require(lit.pixels[0]==127,"highlight darkness");
    Image document(160,500);uint32_t random=12345;for(size_t i=0;i<document.pixels.size();i+=4){random=random*1664525u+1013904223u;document.pixels[i]=static_cast<BYTE>(random>>24);document.pixels[i+1]=static_cast<BYTE>(random>>16);document.pixels[i+2]=static_cast<BYTE>(random>>8);document.pixels[i+3]=255;}
    auto first=Crop(document,{0,0,160,180});Stitcher stitcher(first);Require(stitcher.Append(first)==Stitcher::Unchanged,"stationary frame");auto second=Crop(document,{0,60,160,240});Require(stitcher.Append(second)==Stitcher::Added,"forward stitch");Require(stitcher.ImageResult().pixels==Crop(document,{0,0,160,240}).pixels,"pixel exact seam");Require(stitcher.Append(first)==Stitcher::Reverse,"reverse frame");Require(stitcher.ImageResult().height==240,"reverse retains output");Require(stitcher.Append(White(160,180))==Stitcher::Unmatched,"blank rejected");
    // Fast scrolling leaves only a narrow overlap. Verify both directions and
    // the complete output, including the pixels above and below the seam.
    Require(Stitcher::FindOverlap(Crop(document,{0,0,160,80}),Crop(document,{0,60,160,140})).offset==60,
        "minimum viewport still accepts a three-quarter scroll");
    auto fast=Crop(document,{0,0,160,240});
    auto advanced=Crop(document,{0,212,160,452});
    Stitcher fastStitch(fast);
    Require(fastStitch.Append(advanced)==Stitcher::Added&&
        fastStitch.ImageResult().pixels==Crop(document,{0,0,160,452}).pixels,"short overlap, exact pixels");
    Require(fastStitch.Append(fast)==Stitcher::Reverse,"short overlap reverse");
    Require(Stitcher::FindOverlap(fast,Crop(document,{0,225,160,465})).result==Stitcher::Unmatched,"too little overlap");
    Handle cancelled(CreateEventW(nullptr,TRUE,TRUE,nullptr));
    Require(cancelled&&Stitcher::FindOverlap(fast,advanced,cancelled.get()).result==Stitcher::Unchanged,"cancel before scoring");
    Image repeated=document;
    const size_t pitch=static_cast<size_t>(repeated.width)*4;
    for(uint32_t y=31;y<repeated.height;++y)
        memcpy(repeated.pixels.data()+pitch*y,repeated.pixels.data()+pitch*(y%31),pitch);
    Require(Stitcher::FindOverlap(Crop(repeated,{0,0,160,240}),Crop(repeated,{0,10,160,250})).result==Stitcher::Unmatched,
        "several equally likely offsets must not create a seam");
    auto rows=document;
    for(uint32_t y=0;y<rows.height;++y){
        auto row=rows.pixels.data()+size_t(y)*rows.width*4;
        for(uint32_t x=1;x<rows.width;++x)memcpy(row+4*x,row,4);
    }
    Stitcher rowStitcher(Crop(rows,{0,0,160,180}));
    Require(rowStitcher.Append(Crop(rows,{0,52,160,232}))==Stitcher::Added&&
        rowStitcher.ImageResult().pixels==Crop(rows,{0,0,160,232}).pixels,"stitch horizontally uniform rows");
    // Sticky navigation, an animated panel and a footer coexist with scrolling content.
    auto viewport=[&](int offset){
        auto view=Crop(document,{0,offset,160,offset+180});
        const size_t stride=view.width*4;
        memcpy(view.pixels.data(),document.pixels.data(),32*stride);
        memcpy(view.pixels.data()+156*stride,document.pixels.data()+320*stride,24*stride);
        for(int y=35;y<110;++y)memset(view.pixels.data()+y*stride,BYTE(offset),72*4);
        return view;
    };
    Stitcher page(viewport(0));
    for(int offset:{45,90,97}){
        auto view=viewport(offset);
        Require(page.Append(view)==Stitcher::Added&&page.ImageResult().height==180u+offset,"web viewport advances by actual content, including short last scroll");
        const size_t stride=view.width*4;
        Require(memcmp(page.ImageResult().pixels.data()+(156+offset)*stride,view.pixels.data()+156*stride,24*stride)==0,
                "fixed footer is at the final viewport edge");
        for(int y=145;y<156+offset;++y)
            Require(!memcmp(page.ImageResult().pixels.data()+y*stride+96*4,document.pixels.data()+y*stride+96*4,40*4),
                    "moving content replaces the previous fixed footer without skipped rows");
    }
    auto background=White(1920,1080);auto composite=Effects(base,30,&background,{11,12,13,14});Require(composite.width==264&&composite.height==186,"independent padding");Require(composite.pixels[3]==255,"background fills rounded transparency");
    auto translucent=White(13,11);
    for(size_t i=3;i<translucent.pixels.size();i+=4)translucent.pixels[i]=128;
    auto curved=Effects(translucent,5);
    Require(Effects(curved,5).pixels==curved.pixels,"rounding native translucent corners twice preserves coverage");
    const RECT pad{3,4,5,6};
    auto tinyBackground=White(2,2);
    auto patterned=Effects(base,0,&tinyBackground,pad);
    Require(patterned.width==base.width+8&&patterned.height==base.height+10,"small backgrounds scale up to the full padded canvas");
    Require(Crop(patterned,{3,4,3+LONG(base.width),4+LONG(base.height)}).pixels==base.pixels,"source pixels retain their native size");
    auto solid=Effects(base,12,nullptr,pad,BackgroundColor("263858"));
    Require(solid.width==patterned.width&&solid.height==patterned.height,"solid and image canvas dimensions match");
    for(auto offset:{size_t(0),(size_t(4)*solid.width+3)*4}){
        Require(solid.pixels[offset]==0x58&&solid.pixels[offset+1]==0x38&&solid.pixels[offset+2]==0x26&&solid.pixels[offset+3]==255,"solid color fills padding and transparent corners");
    }
    Require(BackgroundColor("")==RGB(255,255,255)&&BackgroundColor("1122Q3")==RGB(255,255,255),"invalid saved color defaults to white");
    auto black=White(117,89);
    for(size_t i=0;i<black.pixels.size();i+=4)std::fill_n(&black.pixels[i],3,BYTE{0});
    const RECT margins{3,5,7,9};
    for(int width:{200,61})for(int radius:{0,8}){
        auto white=White(width,125);
        auto image=Effects(black,radius,&white,margins);
        const int right=image.width-margins.right,bottom=image.height-margins.bottom;
        for(int y=0;y<int(image.height);++y)for(int x=0;x<int(image.width);++x){
            const auto pixel=&image.pixels[(size_t(y)*image.width+x)*4];
            Require(pixel[3]==255,"opaque composition stays opaque up to the canvas edges");
            const bool inside=x>=margins.left&&x<right&&y>=margins.top&&y<bottom;
            if(inside&&(x<margins.left+radius||x>=right-radius)&&(y<margins.top+radius||y>=bottom-radius))continue;
            Require(pixel[0]==(inside?0:255),"straight capture edges meet the background without a fringe");
        }
    }
    Annotation pencil{Pencil,{20,20},{100,60}};pencil.style=Defaults(Pencil);pencil.points={{20,20},{40,60},{100,60}};auto painted=Render(base,std::span(&pencil,1));Require(painted.pixels!=base.pixels,"pencil path rendered");Require(Hit(pencil,{40,60})&&!Hit(pencil,{180,120}),"pencil path hit");
    pencil.a={20,100};pencil.b={160,20};pencil.points={pencil.a,{90,100},pencil.b};
    painted=Render(base,std::span(&pencil,1));
    auto ink=[&](int x,int y){return painted.pixels[(y*painted.width+x)*4+2]<245;};
    Require(ink(20,100)&&ink(160,20),"smooth pencil preserves endpoints");
    Require(ink(55,105),"pencil bends smoothly between sampled points");
    Annotation shaky=pencil;
    shaky.a={20,60};shaky.b={120,60};shaky.points={shaky.a};shaky.style.size=1;
    for(int x=22;x<120;x+=2)shaky.points.push_back({x,60+(x%4?2:-2)});
    shaky.points.push_back(shaky.b);
    auto smooth=Render(base,std::span(&shaky,1));
    for(int x=30;x<110;++x)Require(smooth.pixels[(60*base.width+x)*4+2]<244,"pencil suppresses small alternating pointer jitter");
    const auto bounds=MarkPaintBounds(pencil);
    for(LONG y=0;y<static_cast<LONG>(base.height);++y)for(LONG x=0;x<static_cast<LONG>(base.width);++x){
        const size_t offset=(static_cast<size_t>(y)*base.width+x)*4;
        if(!PtInRect(&bounds,{x,y}))Require(!memcmp(painted.pixels.data()+offset,base.pixels.data()+offset,4),"draft backing encloses the whole curved stroke");
    }
    const auto third=Crop(document,{0,120,160,300});
    const auto overlap=Stitcher::FindOverlap(*stitcher.Previous(),third);
    Require(stitcher.Append(Image(third),overlap)==Stitcher::Added&&
        stitcher.ImageResult().pixels==Crop(document,{0,0,160,300}).pixels,"worker overlap yields the exact extended seam");
    Annotation arrow{Arrow,{20,20},{120,100}};arrow.style=Defaults(Arrow);Require(Render(base,std::span(&arrow,1)).pixels!=base.pixels,"arrow rendered");Require(Hit(arrow,{70,60})&&!Hit(arrow,{100,20}),"arrow segment hit");
    if(argc>1){UINT32 length=0;auto identity=GetCurrentPackageFullName(&length,nullptr);std::cout<<"Package identity probe: "<<identity<<" (15700 means unpackaged)\n";auto fixture=White(700,200);Annotation text{Label,{24,25},{680,190},L"Hello screenshot 123\n屏幕截图文字识别"};text.style=Defaults(Label);text.style.color=RGB(0,0,0);text.style.size=32;text.style.font=L"Microsoft YaHei";fixture=Render(fixture,std::span(&text,1));SavePng(fixture,ExeDirectory()/L"ocr-fixture.png");auto result=std::async(std::launch::async,[&]{return Recognize(fixture,{});}).get();std::cout<<Utf8(result)<<'\n';Require(result.find(L"Hello")!=result.npos&&result.find(L"截图")!=result.npos,"real English and Chinese OCR");}
    std::cout<<"PASS shape rendering, hit/move, highlight union, alpha corners, exact scrolling seam, reverse/blank rejection\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
