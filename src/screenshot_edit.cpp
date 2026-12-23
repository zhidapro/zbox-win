#include "screenshot_edit.hpp"
#include "capture.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <cmath>
#include <cstring>
#include <charconv>
namespace zbox::shot {
namespace {
struct GraphicsRuntime {ULONG_PTR token{};GraphicsRuntime(){Gdiplus::GdiplusStartupInput in;if(Gdiplus::GdiplusStartup(&token,&in,nullptr)!=Gdiplus::Ok)throw std::runtime_error("Graphics initialization failed");}~GraphicsRuntime(){Gdiplus::GdiplusShutdown(token);}};
void Ready(){static GraphicsRuntime runtime;}
double Distance(POINT p,POINT a,POINT b){double dx=b.x-a.x,dy=b.y-a.y,len=dx*dx+dy*dy,t=len?std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/len,0.0,1.0):0;return std::hypot(p.x-a.x-t*dx,p.y-a.y-t*dy);}
bool Contains(RECT r,POINT p){return p.x>=r.left&&p.x<=r.right&&p.y>=r.top&&p.y<=r.bottom;}
Gdiplus::Color Color(COLORREF c,int opacity=100){return Gdiplus::Color(static_cast<BYTE>(opacity*255/100),GetRValue(c),GetGValue(c),GetBValue(c));}
void PencilPath(Gdiplus::GraphicsPath& path,std::span<const POINT> samples){
    std::vector<Gdiplus::PointF> points;
    points.reserve(samples.size());
    for(size_t i=0;i<samples.size();++i){
        const auto p=samples[i];
        Gdiplus::PointF filtered(float(p.x),float(p.y));
        if(i>0&&i+1<samples.size()){
            // Dampen dense mouse jitter without rounding off sparse, deliberate turns.
            const auto a=samples[i-1],b=samples[i+1];
            if(std::hypot(double(p.x-a.x),double(p.y-a.y))<=8&&std::hypot(double(b.x-p.x),double(b.y-p.y))<=8)
                filtered={(a.x+2*p.x+b.x)*.25f,(a.y+2*p.y+b.y)*.25f};
        }
        points.push_back(filtered);
    }
    if(points.size()==2)path.AddLine(points.front(),points.back());
    else path.AddCurve(points.data(),static_cast<INT>(points.size()),.35f);
}
void Shape(Gdiplus::GraphicsPath& path,const Annotation& a){auto r=Bounds(a);float x=static_cast<float>(r.left),y=static_cast<float>(r.top),w=static_cast<float>(r.right-r.left),h=static_cast<float>(r.bottom-r.top);
    if(a.tool==OvalTool||(a.tool==Highlight&&a.style.ellipse))path.AddEllipse(x,y,std::max(1.f,w),std::max(1.f,h));
    else if(a.style.rounded&&w>16&&h>16){path.AddArc(x,y,16.f,16.f,180.f,90.f);path.AddArc(x+w-16,y,16.f,16.f,270.f,90.f);path.AddArc(x+w-16,y+h-16,16.f,16.f,0.f,90.f);path.AddArc(x,y+h-16,16.f,16.f,90.f,90.f);path.CloseFigure();}
    else path.AddRectangle(Gdiplus::RectF(x,y,std::max(1.f,w),std::max(1.f,h)));
}
void Filter(Image& image,const Annotation& a){auto r=Bounds(a);int margin=a.style.size/2+2;r.left=std::max<LONG>(0,r.left-margin);r.top=std::max<LONG>(0,r.top-margin);r.right=std::min<LONG>(image.width,r.right+margin);r.bottom=std::min<LONG>(image.height,r.bottom+margin);if(r.right<=r.left||r.bottom<=r.top)return;
    // Work only on the affected crop. Box blur uses separable running sums.
    Image src=Crop(image,r),filtered=src;int w=src.width,h=src.height,k=std::max(2,a.style.strength);
    if(a.style.effect==2){for(int y=0;y<h;y+=k)for(int x=0;x<w;x+=k){int sums[3]{},n=0;for(int yy=y;yy<std::min(y+k,h);++yy)for(int xx=x;xx<std::min(x+k,w);++xx){auto p=&src.pixels[(yy*w+xx)*4];for(int c=0;c<3;++c)sums[c]+=p[c];++n;}for(int yy=y;yy<std::min(y+k,h);++yy)for(int xx=x;xx<std::min(x+k,w);++xx)for(int c=0;c<3;++c)filtered.pixels[(yy*w+xx)*4+c]=static_cast<BYTE>(sums[c]/n);}}
    else{Image temp=src;int radius=std::max(1,k/2);for(int pass=0;pass<2;++pass){const auto& in=pass?temp:src;auto& out=pass?filtered:temp;int rows=pass?w:h,cols=pass?h:w;for(int row=0;row<rows;++row){int sums[3]{};auto offset=[&](int col){return pass?(col*w+row)*4:(row*w+col)*4;};for(int col=0;col<=std::min(radius,cols-1);++col)for(int c=0;c<3;++c)sums[c]+=in.pixels[offset(col)+c];for(int col=0;col<cols;++col){int lo=std::max(0,col-radius),hi=std::min(cols-1,col+radius);for(int c=0;c<3;++c)out.pixels[offset(col)+c]=static_cast<BYTE>(sums[c]/(hi-lo+1));if(col-radius>=0)for(int c=0;c<3;++c)sums[c]-=in.pixels[offset(col-radius)+c];if(col+radius+1<cols)for(int c=0;c<3;++c)sums[c]+=in.pixels[offset(col+radius+1)+c];}}}}
    std::vector<BYTE> stroke;
    if(!a.style.region&&!a.points.empty()){
        stroke.resize(static_cast<size_t>(w)*h);
        const auto tolerance=std::max(5.,a.style.size/2.);
        const LONG strokePad=static_cast<LONG>(std::ceil(tolerance));
        for(size_t i=0;i<a.points.size();++i){
            const auto first=a.points[i?i-1:0],last=a.points[i];
            for(LONG y=std::max(r.top,std::min(first.y,last.y)-strokePad);y<std::min(r.bottom,std::max(first.y,last.y)+strokePad+1);++y){
                for(LONG x=std::max(r.left,std::min(first.x,last.x)-strokePad);x<std::min(r.right,std::max(first.x,last.x)+strokePad+1);++x){
                    auto& pixel=stroke[static_cast<size_t>(y-r.top)*w+x-r.left];
                    if(!pixel&&Distance({x,y},first,last)<=tolerance)pixel=1;
                }
            }
        }
    }
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){POINT p{x+r.left,y+r.top};if(stroke.empty()?!Hit(a,p):!stroke[static_cast<size_t>(y)*w+x])continue;auto target=&image.pixels[(static_cast<size_t>(p.y)*image.width+p.x)*4];auto source=&filtered.pixels[(y*w+x)*4];for(int c=0;c<3;++c)target[c]=static_cast<BYTE>((source[c]*a.style.opacity+target[c]*(100-a.style.opacity))/100);}
}
}
Style Defaults(Tool tool){Style s;if(tool==RectTool||tool==OvalTool){s.size=2;s.color=RGB(255,0,0);}if(tool==Label)s.size=22;if(tool==Step){s.size=14;s.filled=true;}if(tool==Pencil)s.size=4;if(tool==Mosaic){s.size=32;s.effect=1;}if(tool==Highlight)s.opacity=50;return s;}
RECT Bounds(const Annotation& a){RECT r{std::min(a.a.x,a.b.x),std::min(a.a.y,a.b.y),std::max(a.a.x,a.b.x),std::max(a.a.y,a.b.y)};if(a.tool==Step){LONG radius=static_cast<LONG>(std::ceil(a.style.size*.8));r={a.a.x-radius,a.a.y-radius,a.a.x+radius,a.a.y+radius};}if(a.tool==Label){Ready();Gdiplus::Bitmap bitmap(1,1,PixelFormat32bppARGB);Gdiplus::Graphics g(&bitmap);Gdiplus::FontFamily family(a.style.font.c_str());Gdiplus::Font font(&family,float(a.style.size),0,Gdiplus::UnitPixel);Gdiplus::RectF measured;g.MeasureString(a.text.c_str(),-1,&font,Gdiplus::SizeF(float(std::max<LONG>(8,r.right-r.left)),10000.f),nullptr,&measured);r.right=r.left+std::max(8L,LONG(std::ceil(measured.Width)));r.bottom=r.top+std::max<LONG>(a.style.size+4,LONG(std::ceil(measured.Height)));}if(a.tool==Pencil||a.tool==Mosaic)for(auto p:a.points){r.left=std::min(r.left,p.x);r.right=std::max(r.right,p.x);r.top=std::min(r.top,p.y);r.bottom=std::max(r.bottom,p.y);}return r;}
RECT StepTextBounds(const Annotation& a,LONG imageWidth,LONG imageHeight){
    Ready();
    const auto badge=Bounds(a);
    LONG x=badge.right+8,available=imageWidth-x;
    if(available<=0||imageHeight<=0)return {};
    Gdiplus::Bitmap bitmap(1,1,PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bitmap);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    Gdiplus::FontFamily family(a.style.font.c_str());
    Gdiplus::Font font(&family,float(a.style.size),Gdiplus::FontStyleRegular,Gdiplus::UnitPixel);
    Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
    format.SetFormatFlags(format.GetFormatFlags()|Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
    Gdiplus::RectF measured{};
    g.MeasureString(a.text.c_str(),-1,&font,Gdiplus::PointF(),&format,&measured);
    LONG width=std::clamp<LONG>(static_cast<LONG>(std::ceil(measured.Width))+2,1,available);
    g.MeasureString(a.text.c_str(),-1,&font,Gdiplus::RectF(0.f,0.f,float(width),float(imageHeight)),&format,&measured);
    LONG height=std::min(imageHeight,static_cast<LONG>(std::ceil(std::max(measured.Height,font.GetHeight(&g))))+2);
    LONG y=std::clamp(badge.top,0L,imageHeight-height);
    return {x,y,x+width,y+height};
}
bool Hit(const Annotation& a,POINT p,LONG imageWidth,LONG imageHeight){auto r=Bounds(a);if(a.tool==Step)return Contains(r,p)||(!a.text.empty()&&imageWidth>0&&p.x>=r.right+8&&Contains(StepTextBounds(a,imageWidth,imageHeight),p));double tolerance=std::max(5.,a.style.size/2.);if(a.tool==Line||a.tool==Arrow)return Distance(p,a.a,a.b)<=tolerance;
    if(a.tool==Pencil&&!a.style.effect&&a.points.size()>2){
        Ready();
        Gdiplus::GraphicsPath path;
        PencilPath(path,a.points);
        Gdiplus::Pen hitPen(Gdiplus::Color(255,0,0,0),float(tolerance*2));
        hitPen.SetLineJoin(Gdiplus::LineJoinRound);
        hitPen.SetStartCap(Gdiplus::LineCapRound);
        hitPen.SetEndCap(Gdiplus::LineCapRound);
        return path.IsOutlineVisible(float(p.x),float(p.y),&hitPen)!=FALSE;
    }
    if((a.tool==Pencil||a.tool==Mosaic)&&!a.style.region&&!a.points.empty()){if(a.points.size()==1)return Distance(p,a.points[0],a.points[0])<=tolerance;for(size_t i=1;i<a.points.size();++i)if(Distance(p,a.points[i-1],a.points[i])<=tolerance)return true;return false;}if(a.tool==OvalTool||(a.tool==Highlight&&a.style.ellipse)){double rx=(r.right-r.left)/2.,ry=(r.bottom-r.top)/2.;if(rx<1||ry<1)return false;double q=std::hypot((p.x-r.left-rx)/rx,(p.y-r.top-ry)/ry);return a.style.filled||a.tool==Highlight?q<=1:std::abs(q-1)*std::min(rx,ry)<=tolerance;}if(a.style.filled||a.tool==Label||a.tool==Step||a.tool==Highlight||a.tool==Mosaic)return Contains(r,p);RECT outer=r;InflateRect(&outer,static_cast<int>(tolerance),static_cast<int>(tolerance));InflateRect(&r,-static_cast<int>(tolerance),-static_cast<int>(tolerance));return Contains(outer,p)&&!Contains(r,p);}
void Move(Annotation& a,LONG dx,LONG dy){a.a.x+=dx;a.a.y+=dy;a.b.x+=dx;a.b.y+=dy;for(auto& p:a.points){p.x+=dx;p.y+=dy;}}
namespace {
void DrawLabel(Gdiplus::Graphics& graphics,const Annotation& label,RECT bounds){
    Gdiplus::FontFamily family(label.style.font.c_str());
    Gdiplus::Font font(&family,float(label.style.size),Gdiplus::FontStyleRegular,Gdiplus::UnitPixel);
    Gdiplus::SolidBrush brush(Color(label.style.color,label.style.opacity));
    const Gdiplus::RectF box(float(bounds.left),float(bounds.top),float(bounds.right-bounds.left),float(bounds.bottom-bounds.top));
    Gdiplus::StringFormat format;
    format.SetTrimming(Gdiplus::StringTrimmingNone);
    if(label.style.textStyle==1){
        Gdiplus::SolidBrush background(Color(label.style.effectColor,label.style.opacity));
        graphics.FillRectangle(&background,box);
    }
    if(label.style.textStyle==2){
        Gdiplus::GraphicsPath path;
        path.AddString(label.text.c_str(),-1,&family,0,float(label.style.size),box,&format);
        Gdiplus::Pen stroke(Color(label.style.effectColor,label.style.opacity),3);
        graphics.DrawPath(&stroke,&path);
        graphics.FillPath(&brush,&path);
    }else graphics.DrawString(label.text.c_str(),-1,&font,box,&format,&brush);
}
}
void PaintLabel(Image& image,const Annotation& label,RECT bounds,RECT clip){
    Ready();
    Gdiplus::Bitmap bitmap(image.width,image.height,image.width*4,PixelFormat32bppARGB,image.pixels.data());
    Gdiplus::Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    graphics.SetClip(Gdiplus::Rect(clip.left,clip.top,clip.right-clip.left,clip.bottom-clip.top));
    DrawLabel(graphics,label,bounds);
}
void PaintMark(Image& out,const Annotation& a){
    if(!out.width||a.tool==Highlight)return;
    Ready();
    if(a.tool==Mosaic||(a.tool==Pencil&&a.style.effect)){Filter(out,a);return;}
    Gdiplus::Bitmap bitmap(out.width,out.height,out.width*4,PixelFormat32bppARGB,out.pixels.data());Gdiplus::Graphics g(&bitmap);g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);Gdiplus::Pen pen(Color(a.style.color,a.style.opacity),static_cast<float>(a.style.size));pen.SetStartCap(Gdiplus::LineCapRound);pen.SetEndCap(Gdiplus::LineCapRound);Gdiplus::SolidBrush brush(Color(a.style.color,a.style.opacity));
    if(a.tool==RectTool||a.tool==OvalTool){Gdiplus::GraphicsPath path;Shape(path,a);if(a.style.filled)g.FillPath(&brush,&path);else g.DrawPath(&pen,&path);}
    if(a.tool==Line||a.tool==Arrow){g.DrawLine(&pen,int(a.a.x),int(a.a.y),int(a.b.x),int(a.b.y));if(a.tool==Arrow){double angle=std::atan2(double(a.b.y-a.a.y),double(a.b.x-a.a.x)),len=std::min(std::max(12.,a.style.size*4.),std::hypot(double(a.b.x-a.a.x),double(a.b.y-a.a.y))*.65);Gdiplus::PointF points[3]{{float(a.b.x),float(a.b.y)},{float(a.b.x-len*std::cos(angle-.52)),float(a.b.y-len*std::sin(angle-.52))},{float(a.b.x-len*std::cos(angle+.52)),float(a.b.y-len*std::sin(angle+.52))}};g.FillPolygon(&brush,points,3);}}
    if(a.tool==Pencil){
        if(a.points.size()>1){
            Gdiplus::GraphicsPath path;
            PencilPath(path,a.points);
            pen.SetLineJoin(Gdiplus::LineJoinRound);
            g.DrawPath(&pen,&path);
        }else if(a.points.size()==1){
            g.FillEllipse(&brush,float(a.a.x)-a.style.size/2.f,float(a.a.y)-a.style.size/2.f,float(a.style.size),float(a.style.size));
        }
    }
    if(a.tool==Label)DrawLabel(g,a,Bounds(a));
    if(a.tool==Step){
        Gdiplus::FontFamily family(a.style.font.c_str());
        const float d=float(a.style.size)*1.6f;
        Gdiplus::RectF circle(a.a.x-d/2,a.a.y-d/2,d,d);
        if(a.style.filled)g.FillEllipse(&brush,circle);
        else{Gdiplus::Pen outline(Color(a.style.color,a.style.opacity),2);g.DrawEllipse(&outline,circle);}
        Gdiplus::SolidBrush numberBrush(Color(a.style.filled?RGB(255,255,255):a.style.color,a.style.opacity));
        const auto number=std::to_wstring(a.number);
        Gdiplus::GraphicsPath digits;
        digits.AddString(number.c_str(),-1,&family,Gdiplus::FontStyleBold,float(a.style.size),
                         Gdiplus::PointF(),Gdiplus::StringFormat::GenericTypographic());
        Gdiplus::RectF ink{};
        digits.GetBounds(&ink);
        const float fit=std::min(1.f,(d*.85f)/std::max(1.f,ink.Width));
        Gdiplus::Matrix center(fit,0,0,fit,a.a.x-fit*(ink.X+ink.Width/2),a.a.y-fit*(ink.Y+ink.Height/2));
        digits.Transform(&center);
        g.FillPath(&numberBrush,&digits);
        if(a.text.empty())return;
        const auto bounds=StepTextBounds(a,out.width,out.height);
        if(IsRectEmpty(&bounds))return;
        Gdiplus::RectF box(float(bounds.left),float(bounds.top),float(bounds.right-bounds.left),float(bounds.bottom-bounds.top));
        Gdiplus::StringFormat stepFormat(Gdiplus::StringFormat::GenericTypographic());
        stepFormat.SetFormatFlags(stepFormat.GetFormatFlags()|Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
        Gdiplus::Font font(&family,float(a.style.size),Gdiplus::FontStyleRegular,Gdiplus::UnitPixel);
        g.DrawString(a.text.c_str(),-1,&font,box,&stepFormat,&brush);
    }
}
RECT MarkPaintBounds(const Annotation& a){
    auto bounds=Bounds(a);
    if(a.tool==Pencil&&!a.style.effect&&a.points.size()>1){
        Ready();Gdiplus::GraphicsPath path;PencilPath(path,a.points);
        Gdiplus::RectF pathBounds{};path.GetBounds(&pathBounds);
        bounds={LONG(std::floor(pathBounds.X)),LONG(std::floor(pathBounds.Y)),
                LONG(std::ceil(pathBounds.GetRight())),LONG(std::ceil(pathBounds.GetBottom()))};
    }
    const int pad=a.tool==Arrow?a.style.size*4+12:a.style.size/2+4;
    InflateRect(&bounds,pad,pad);
    return bounds;
}
Image Render(const Image& base,std::span<const Annotation> marks){Ready();Image out=base;if(!out.width)return out;
    // Mark the union one row at a time. Rectangles can fill spans without per-pixel hit tests.
    struct HighlightArea {const Annotation* mark;RECT bounds;LONG first,last;};
    std::vector<HighlightArea> highlights;
    for(const auto& mark:marks)if(mark.tool==Highlight){
        const auto bounds=Bounds(mark);
        highlights.push_back({&mark,bounds,std::max(0L,bounds.left),
            std::min(static_cast<LONG>(out.width),bounds.right+1)});
    }
    if(!highlights.empty()){
        std::vector<BYTE> lit(out.width);
        BYTE dim[256]{};
        const int remaining=100-highlights.front().mark->style.opacity;
        for(int value=0;value<256;++value)dim[value]=static_cast<BYTE>(value*remaining/100);
        for(LONG y=0;y<static_cast<LONG>(out.height);++y){
            std::fill(lit.begin(),lit.end(),BYTE{0});
            for(const auto& area:highlights){
                if(y<area.bounds.top||y>area.bounds.bottom||area.first>=area.last)continue;
                if(area.mark->style.ellipse){
                    for(LONG x=area.first;x<area.last;++x)
                        if(!lit[x]&&Hit(*area.mark,{x,y}))lit[x]=1;
                }else std::fill(lit.begin()+area.first,lit.begin()+area.last,BYTE{1});
            }
            auto pixel=out.pixels.data()+static_cast<size_t>(y)*out.width*4;
            for(uint32_t x=0;x<out.width;++x,pixel+=4)if(!lit[x]){
                pixel[0]=dim[pixel[0]];
                pixel[1]=dim[pixel[1]];
                pixel[2]=dim[pixel[2]];
            }
        }
    }
    for(const auto& mark:marks)PaintMark(out,mark);
    return out;
}
COLORREF BackgroundColor(std::string_view hex){
    unsigned rgb{};
    if(hex.size()!=6)return RGB(255,255,255);
    const auto [end,error]=std::from_chars(hex.data(),hex.data()+hex.size(),rgb,16);
    if(error!=std::errc{}||end!=hex.data()+hex.size())return RGB(255,255,255);
    return RGB(rgb>>16,(rgb>>8)&255,rgb&255);
}
Image Effects(const Image& source,int radius,const Image* bg,RECT pad,std::optional<COLORREF> solidColor){
    Ready();
    if(radius<0||pad.left<0||pad.right<0||pad.top<0||pad.bottom<0)throw std::runtime_error("Invalid capture appearance");
    Image rounded=source;
    ClipRoundedCorners(rounded,radius);
    if(!bg&&!solidColor)return rounded;
    const uint64_t width=uint64_t(source.width)+pad.left+pad.right,height=uint64_t(source.height)+pad.top+pad.bottom;
    if(width>UINT32_MAX||height>UINT32_MAX)throw std::runtime_error("Invalid capture dimensions");
    Image result(static_cast<uint32_t>(width),static_cast<uint32_t>(height));
    Gdiplus::Bitmap target(result.width,result.height,result.width*4,PixelFormat32bppARGB,result.pixels.data());
    Gdiplus::Graphics g(&target);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    if(solidColor){
        g.Clear(Color(*solidColor));
    }else{
        Gdiplus::Bitmap background(bg->width,bg->height,bg->width*4,PixelFormat32bppARGB,const_cast<BYTE*>(bg->pixels.data()));
        Gdiplus::ImageAttributes edges;
        edges.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        const double fill=std::max(double(result.width)/bg->width,double(result.height)/bg->height);
        const Gdiplus::RectF cover(float((result.width-bg->width*fill)/2),float((result.height-bg->height*fill)/2),
                                   float(bg->width*fill),float(bg->height*fill));
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(&background,cover,0.f,0.f,float(bg->width),float(bg->height),Gdiplus::UnitPixel,&edges);
    }
    Gdiplus::Bitmap foreground(source.width,source.height,source.width*4,PixelFormat32bppARGB,rounded.pixels.data());
    g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
    g.DrawImage(&foreground,Gdiplus::Rect(pad.left,pad.top,source.width,source.height),0,0,source.width,source.height,Gdiplus::UnitPixel);
    return result;
}
Stitcher::Match Stitcher::FindOverlap(const Image& previous,const Image& frame,HANDLE cancel){
    if(frame.width!=previous.width||frame.height!=previous.height)return {Unmatched};
    const int w=frame.width,h=frame.height;
    if(w<40||h<80)return {Unmatched};
    if(frame.pixels==previous.pixels)return {Unchanged};
    const int stride=w*4;
    // Compare an edge neighbourhood. A white pixel beside a glyph is not evidence
    // of correspondence with an arbitrary white patch elsewhere on the page.
    auto sameEdge=[stride](const BYTE* a,const BYTE* b){
        auto similar=[](const BYTE* x,const BYTE* y){
            return std::abs(x[0]-y[0])<=6&&std::abs(x[1]-y[1])<=6&&std::abs(x[2]-y[2])<=6;
        };
        return similar(a,b)&&similar(a+4,b+4)&&similar(a+stride,b+stride);
    };
    std::vector<int> moving;
    int stationary=0;
    for(int y=3;y<h-3;y+=std::max(2,h/256))for(int x=8;x<w-8;x+=std::max(1,w/128)){
        const int index=y*stride+x*4;
        const auto a=previous.pixels.data()+index;
        int contrast=0;
        for(int c=0;c<3;++c)contrast+=std::abs(a[c]-a[4+c])+std::abs(a[c]-a[stride+c]);
        if(contrast<12)continue;
        if(sameEdge(a,frame.pixels.data()+index))++stationary;
        else moving.push_back(index);
    }
    if(moving.size()<20)return stationary>20?Match{Unchanged}:Match{Unmatched};
    // Keep the search bounded on detailed photographs without losing sparse page text.
    constexpr size_t maxFeatures=8192;
    if(moving.size()>maxFeatures){
        for(size_t i=0;i<maxFeatures;++i)moving[i]=moving[i*moving.size()/maxFeatures];
        moving.resize(maxFeatures);
    }
    // Locate a promising offset cheaply. This only determines evaluation order;
    // all plausible offsets still compete on the full set of moving features.
    const int maxShift=std::max(h*3/4,h-std::max(24,h/16));
    auto candidates=[&](int shift){
        const auto begin=std::lower_bound(moving.begin(),moving.end(),(std::max(0,shift)+3)*stride);
        const auto end=std::lower_bound(begin,moving.end(),(std::min(h,h+shift)-3)*stride);
        return std::span<const int>(begin,end);
    };
    auto matches=[&](int position,int shift){
        return sameEdge(previous.pixels.data()+position,frame.pixels.data()+(position-shift*stride));
    };
    auto cancelled=[&]{return cancel&&WaitForSingleObject(cancel,0)==WAIT_OBJECT_0;};
    if(cancelled())return {Unchanged};
    constexpr int samples=16;
    int likely=0,bestSample=0;
    for(int shift=-maxShift;shift<=maxShift;++shift){
        if(!shift)continue;
        if(shift%64==0&&cancelled())return {Unchanged};
        const auto points=candidates(shift);
        if(points.size()<20)continue;
        int hits=0;
        for(int i=0;i<samples;++i)hits+=matches(points[(2*i+1)*points.size()/(2*samples)],shift);
        if(hits>bestSample){likely=shift;bestSample=hits;}
        if(bestSample==samples)break;
    }

    double best=0,second=0;
    int offset=0,seam=0;
    auto evaluate=[&](int shift){
        const auto points=candidates(shift);
        const int count=static_cast<int>(points.size());
        if(count<20)return;
        // Even if every remaining feature matches, a score below 90% of the
        // best accepted score can neither win nor make the result ambiguous.
        // A very short overlap needs stronger evidence to avoid spurious seams.
        int required=std::max(20,int(std::max(.20,best)*.90*(count+32)));
        if(std::abs(shift)>h*3/4)required=std::max(required,(count*3+3)/4);
        const int center=(h-shift)/2;
        int nearest=h,hits=count;
        for(int position:points){
            if(!matches(position,shift)){
                if(--hits<required)return;
                continue;
            }
            const int y=position/stride-shift;
            if(std::abs(y-center)<std::abs(nearest-center))nearest=y;
        }
        const double score=double(hits)/(count+32);
        if(score>best){second=best;best=score;offset=shift;seam=nearest;}
        else second=std::max(second,score);
    };
    if(likely)evaluate(likely);
    for(int shift=-maxShift;shift<=maxShift;++shift){
        if(!shift||shift==likely)continue;
        if(shift%64==0&&cancelled())return {Unchanged};
        evaluate(shift);
    }
    if(best<.20||second>=best*.90)return {Unmatched};
    if(offset<0)return {Reverse};
    return {Added,offset,seam};
}
Stitcher::Result Stitcher::Append(const Image& frame){
    const auto match=FindOverlap(*previous_,frame);
    if(match.result!=Added)return match.result;
    return Append(Image(frame),match);
}
Stitcher::Result Stitcher::Append(Image&& frame,Match match){
    if(match.result!=Added)return match.result;
    const auto height=result_.height+match.offset;
    const size_t stride=static_cast<size_t>(result_.width)*4;
    const size_t limit=std::min<size_t>(MaxImageBytes,30000*stride);
    const size_t bytes=height*stride;
    if(bytes>limit)return Limit;
    auto next=std::make_shared<const Image>(std::move(frame));
    auto& pixels=result_.pixels;
    if(bytes>pixels.capacity())pixels.reserve(std::min(limit,std::max(bytes,pixels.capacity()+pixels.capacity()/2)));
    // Splice inside the matching content, so fixed footers and partially revealed
    // content at the old viewport edge are replaced by the newly exposed page.
    pixels.resize(bytes);
    const size_t tail=(next->height-match.seam)*stride;
    memcpy(pixels.data()+bytes-tail,next->pixels.data()+match.seam*stride,tail);
    result_.height=height;
    previous_=std::move(next);
    return Added;
}
}
