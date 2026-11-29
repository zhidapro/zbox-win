#pragma once
#include "image.hpp"
#include <memory>
#include <span>
namespace zbox::shot {
enum Tool { Select, RectTool, Arrow, Mosaic, Label, OvalTool, Line, Pencil, Step, Highlight };
struct Style {
    COLORREF color=RGB(59,123,248),effectColor=RGB(255,255,255);
    int size=3,opacity=100,strength=12,effect=0,textStyle=0;
    bool filled=false,rounded=false,region=false,ellipse=false;
    std::wstring font=L"Segoe UI";
};
Style Defaults(Tool tool);
struct Annotation {Tool tool=Select;POINT a{},b{};std::wstring text;Style style;std::vector<POINT> points;int number=0;};
RECT Bounds(const Annotation&);
RECT StepTextBounds(const Annotation&,LONG imageWidth,LONG imageHeight);
bool Hit(const Annotation&,POINT,LONG imageWidth=0,LONG imageHeight=0);
void Move(Annotation&,LONG dx,LONG dy);
Image Render(const Image&,std::span<const Annotation>);
RECT MarkPaintBounds(const Annotation&);
void PaintMark(Image&,const Annotation&);
void PaintLabel(Image&,const Annotation&,RECT bounds,RECT clip);
struct EffectLayout { uint32_t width,height; double scale; };
EffectLayout CaptureEffectLayout(const Image&,const Image* background,RECT padding);
Image Effects(const Image&,int radius,const Image* background=nullptr,RECT padding={64,64,64,64});
// Accepted frames must retain unambiguous overlap. Rejected frames never change output.
class Stitcher {
    std::shared_ptr<const Image> previous_;
    Image result_;
public:
    enum Result { Added, Unchanged, Reverse, Unmatched, Limit };
    struct Match {Result result;int offset=0,seam=0;};
    explicit Stitcher(Image first):previous_(std::make_shared<const Image>(first)),result_(std::move(first)){}
    std::shared_ptr<const Image> Previous()const{return previous_;}
    static Match FindOverlap(const Image&,const Image&,HANDLE cancel=nullptr);
    Result Append(const Image&);
    Result Append(Image&&,Match);
    const Image& ImageResult()const{return result_;}
};
}
