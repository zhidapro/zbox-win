#include "../src/pin_adjustment.hpp"
#include <iostream>

int main() {
    using namespace zbox::pin;
    double zoom=1;
    int opacity=255;
    if(Zoom(zoom,120)!=1.05||Zoom(zoom,-120)!=0.95)return 1;
    for(int i=0;i<100;++i){zoom=Zoom(zoom,-120);opacity=Opacity(opacity,-120);}
    if(zoom!=0.1||opacity!=38||Zoom(zoom,0)!=zoom||Opacity(opacity,0)!=opacity)return 2;
    for(int i=0;i<100;++i){zoom=Zoom(zoom,120);opacity=Opacity(opacity,120);}
    if(zoom!=4||opacity!=255)return 3;

    const auto wide=FitPicture({800,400},{300,50});
    const auto tall=FitPicture({400,800},{300,80});
    const auto thin=FitPicture({1,32000},{300,50});
    const auto enlarged=FitPicture({600,300},{2400,1200});
    if(wide.width!=100||wide.height!=50||tall.width!=40||tall.height!=80||
       thin.width!=1||thin.height!=50||enlarged.width!=2400||enlarged.height!=1200)return 4;
    std::cout<<"PASS pin zoom, opacity bounds and proportional image sizing\n";
}
