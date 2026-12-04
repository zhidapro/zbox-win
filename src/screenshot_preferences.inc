Image captureBackground;
std::optional<COLORREF> captureColor;
int SettingInt(const std::map<std::string,std::string>& values,const std::string& key,int fallback,int low,int high){auto it=values.find(key);if(it==values.end())return fallback;try{size_t count{};int v=std::stoi(it->second,&count);return count==it->second.size()?std::clamp(v,low,high):fallback;}catch(...){return fallback;}}
void LoadCaptureSettings(){effectPreview={};if(settingsRoot.empty())return;captureSettings=ReadLightAppSettings(settingsRoot,settingsID);cornerRadius=SettingInt(captureSettings,"radiusOverride",SettingInt(captureSettings,"cornerRadius",0,0,200),0,200);hintVisible=captureSettings["showToolbarHint"]!="false";capturePadding={SettingInt(captureSettings,"paddingLeft",64,0,500),SettingInt(captureSettings,"paddingTop",64,0,500),SettingInt(captureSettings,"paddingRight",64,0,500),SettingInt(captureSettings,"paddingBottom",64,0,500)};captureBackground={};captureColor.reset();
    auto backgroundName=captureSettings["backgroundFile"];
    if(captureSettings["backgroundMode"]=="color")captureColor=shot::BackgroundColor(captureSettings["backgroundColor"]);
    else if(!backgroundName.empty()&&backgroundName.starts_with("background")&&backgroundName.ends_with(".png")&&backgroundName.find_first_of("/\\:")==std::string::npos){auto path=settingsRoot/L"business"/Wide(settingsID)/Wide(backgroundName);if(std::filesystem::exists(path))captureBackground=LoadImageFile(path);}
    useBackground=captureSettings["composeBackground"]=="true"&&(captureColor||captureBackground.width);
    for(int i=1;i<10;++i){auto prefix="style."+std::to_string(i)+".";auto& s=styles[i];s.color=SettingInt(captureSettings,prefix+"color",s.color,0,0xffffff);s.effectColor=SettingInt(captureSettings,prefix+"effectColor",s.effectColor,0,0xffffff);s.size=SettingInt(captureSettings,prefix+"size",s.size,1,80);s.opacity=SettingInt(captureSettings,prefix+"opacity",s.opacity,10,100);s.strength=SettingInt(captureSettings,prefix+"strength",s.strength,4,30);s.effect=SettingInt(captureSettings,prefix+"effect",s.effect,i==Mosaic?1:0,2);s.textStyle=SettingInt(captureSettings,prefix+"textStyle",s.textStyle,0,2);s.filled=SettingInt(captureSettings,prefix+"filled",s.filled,0,1)!=0;s.rounded=SettingInt(captureSettings,prefix+"rounded",s.rounded,0,1)!=0;s.region=SettingInt(captureSettings,prefix+"region",s.region,0,1)!=0;s.ellipse=SettingInt(captureSettings,prefix+"ellipse",s.ellipse,0,1)!=0;auto f=captureSettings.find(prefix+"font");if(f!=captureSettings.end()&&(f->second=="Segoe UI"||f->second=="Microsoft YaHei"||f->second=="Consolas"))s.font=Wide(f->second);}
}
void SaveStyles(){if(settingsRoot.empty())return;auto values=ReadLightAppSettings(settingsRoot,settingsID);for(int i=1;i<10;++i){auto prefix="style."+std::to_string(i)+".";auto& s=styles[i];for(auto [key,value]:std::initializer_list<std::pair<const char*,int>>{{"color",static_cast<int>(s.color)},{"effectColor",static_cast<int>(s.effectColor)},{"size",s.size},{"opacity",s.opacity},{"strength",s.strength},{"effect",s.effect},{"textStyle",s.textStyle},{"filled",s.filled},{"rounded",s.rounded},{"region",s.region},{"ellipse",s.ellipse}})values[prefix+key]=std::to_string(value);values[prefix+"font"]=Utf8(s.font);}values["radiusOverride"]=std::to_string(cornerRadius);
    if(values["backgroundFile"]==captureSettings["backgroundFile"]&&values["backgroundMode"]==captureSettings["backgroundMode"]&&values["backgroundColor"]==captureSettings["backgroundColor"])
        values["composeBackground"]=useBackground?"true":"false";
    values["showToolbarHint"]=hintVisible?"true":"false";SaveLightAppSettings(settingsRoot,settingsID,values);}
Image OutputImage(){
    if(!useBackground||stitcher)return shot::Effects(composed,cornerRadius);
    const Image* source=&composed;
    Image marked;
    if(compositionWindow){
        LoadCompositionWindow();
        source=&isolatedWindow;
        if(applied||draft||editor){
            std::vector<Annotation> marks(annotations.begin(),annotations.begin()+applied);
            if(draft)marks.push_back(*draft);
            if(editor){
                wchar_t value[2048]{};
                GetWindowTextW(editor,value,ARRAYSIZE(value));
                if(editingMark>=0&&static_cast<size_t>(editingMark)<applied)marks[editingMark].text=value;
                else if(value[0])marks.push_back(TextAnnotation(value));
            }
            marked=shot::Render(isolatedWindow,marks);
            source=&marked;
        }
    }
    return shot::Effects(*source,cornerRadius,captureBackground.width?&captureBackground:nullptr,capturePadding,captureColor);
}

const Image& EffectPreview(bool applyEffects=true){
    if(effectPreview.width)return effectPreview;
    auto image=applyEffects?OutputImage():composed;
    for(uint32_t y=0;y<image.height;++y)for(uint32_t x=0;x<image.width;++x){
        auto pixel=image.pixels.data()+(size_t(y)*image.width+x)*4;
        const int checker=(x/10+y/10)%2?220:245;
        for(int c=0;c<3;++c)pixel[c]=BYTE((pixel[c]*pixel[3]+checker*(255-pixel[3]))/255);
    }
    effectPreview=std::move(image);
    return effectPreview;
}
