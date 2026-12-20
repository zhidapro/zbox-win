std::wstring SettingsText(const wchar_t* zh,const wchar_t* en){return context.english?en:zh;}
std::wstring UsageName(const std::string& id);
int SettingsTextHeight(const std::wstring& text,int width,int size,bool bold=false){
    if(text.empty())return 0;auto dc=GetDC(mainWindow);auto face=Font(size,bold,GetDpiForWindow(mainWindow));auto old=SelectObject(dc,face);RECT rect{0,0,Scale(mainWindow,std::max(1,width)),0};DrawTextW(dc,text.c_str(),-1,&rect,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);SelectObject(dc,old);DeleteObject(face);ReleaseDC(mainWindow,dc);return MulDiv(rect.bottom,96,GetDpiForWindow(mainWindow));
}
LRESULT CALLBACK SettingsChoiceProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(msg==WM_MOUSEWHEEL&&(GetDlgCtrlID(hwnd)==591||(GetDlgCtrlID(hwnd)>=28200&&GetDlgCtrlID(hwnd)<=28205))&&!SendMessageW(hwnd,CB_GETDROPPEDSTATE,0,0))return SendMessageW(GetParent(hwnd),msg,wp,lp);
    if(msg==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);RECT rect{};GetClientRect(hwnd,&rect);int w=MulDiv(rect.right,96,GetDpiForWindow(mainWindow)),h=MulDiv(rect.bottom,96,GetDpiForWindow(mainWindow));Fill(dc,rect,palette.surface);Box(dc,{0,0,w,h},palette.surface,GetFocus()==hwnd?palette.accent:palette.line,6);wchar_t label[256]{};GetWindowTextW(hwnd,label,256);T(dc,label,{10,0,w-28,h},13,palette.ink);auto pen=CreatePen(PS_SOLID,Scale(mainWindow,1),palette.secondary);auto previous=SelectObject(dc,pen);MoveToEx(dc,Scale(mainWindow,w-21),Scale(mainWindow,h/2-2),nullptr);LineTo(dc,Scale(mainWindow,w-17),Scale(mainWindow,h/2+2));LineTo(dc,Scale(mainWindow,w-13),Scale(mainWindow,h/2-2));SelectObject(dc,previous);DeleteObject(pen);EndPaint(hwnd,&ps);return 0;}
    if(msg==WM_SETFOCUS&&!rendering)EnsureVisible(hwnd);if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS)InvalidateRect(hwnd,nullptr,FALSE);
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,SettingsChoiceProc,3);
    return DefSubclassProc(hwnd,msg,wp,lp);
}
void Choice(int id,int x,int y,const std::vector<std::pair<std::string,std::wstring>>& items,const std::string& selection){
    auto control=CreateWindowExW(0,WC_COMBOBOXW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,Scale(mainWindow,x),Scale(mainWindow,y),Scale(mainWindow,160),Scale(mainWindow,240),settingsPane,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    Check(control!=nullptr,"Preference selector");ui::ThemeNativeScrollControl(control,context);for(size_t i=0;i<items.size();++i){auto label=ui::Localize(items[i].second,context.english);SendMessageW(control,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));if(items[i].first==selection)SendMessageW(control,CB_SETCURSEL,i,0);}SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);SendMessageW(control,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),Scale(mainWindow,30));controls.push_back(control);paneControls.push_back({control,y});SetWindowSubclass(control,SettingsChoiceProc,3,0);
}
void CaptureNumber(int id,int x,int y,const std::string& text,int maximum){int value=0;try{value=std::clamp(std::stoi(text),0,maximum);}catch(...){}auto track=CreateWindowExW(0,TRACKBAR_CLASSW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|TBS_HORZ|TBS_NOTICKS,Scale(mainWindow,x),Scale(mainWindow,y),Scale(mainWindow,108),Scale(mainWindow,32),settingsPane,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);SendMessageW(track,TBM_SETRANGE,TRUE,MAKELPARAM(0,maximum));SendMessageW(track,TBM_SETPOS,TRUE,value);controls.push_back(track);paneControls.push_back({track,y});auto label=CreateWindowExW(0,L"STATIC",(std::to_wstring(value)+L" px").c_str(),WS_CHILD|WS_VISIBLE|SS_CENTERIMAGE|SS_RIGHT,Scale(mainWindow,x+110),Scale(mainWindow,y),Scale(mainWindow,50),Scale(mainWindow,32),settingsPane,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id+100)),GetModuleHandleW(nullptr),nullptr);SendMessageW(label,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);controls.push_back(label);paneControls.push_back({label,y});}
constexpr const char* CaptureSettingKeys[]={"cornerRadius","paddingTop","paddingRight","paddingBottom","paddingLeft"};
Image captureSettingsSource,captureSettingsBackground;
std::optional<COLORREF> captureSettingsColor;
void UpdateCaptureSettingsPreview(){
    auto slider=[](int id){return static_cast<LONG>(SendDlgItemMessageW(settingsPane,id,TBM_GETPOS,0,0));};
    const RECT pad{slider(515),slider(512),slider(513),slider(514)};
    const auto background=captureSettingsBackground.width?&captureSettingsBackground:nullptr;
    captureSettingsPreview=shot::Effects(captureSettingsSource,slider(511),background,pad,captureSettingsColor);
    for(uint32_t y=0;y<captureSettingsPreview.height;++y)for(uint32_t x=0;x<captureSettingsPreview.width;++x){
        auto pixel=&captureSettingsPreview.pixels[(static_cast<size_t>(y)*captureSettingsPreview.width+x)*4];
        const int gray=((x/20+y/20)%2)?220:245;
        for(int channel=0;channel<3;++channel)pixel[channel]=static_cast<BYTE>((pixel[channel]*pixel[3]+gray*(255-pixel[3]))/255);
        pixel[3]=255;
    }
    const auto info=SettingsText(L"合成尺寸",L"Output size")+L"  "+
        std::to_wstring(captureSettingsPreview.width)+L" × "+std::to_wstring(captureSettingsPreview.height)+L" px\r\n"+
        SettingsText(L"截图缩放",L"Capture scale")+L"  100%";
    SetDlgItemTextW(settingsPane,348,info.c_str());
    if(auto preview=GetDlgItem(settingsPane,347))InvalidateRect(preview,nullptr,FALSE);
}
void ShortcutControl(int number,const char* id,const std::wstring& title,int x,int y,std::optional<WORD> switchKey={}){
    int editorID=switchKey?2000+number:number>=10?6000+number-10:600+number;
    auto editor=CreateWindowExW(0,HOTKEY_CLASSW,title.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP,Scale(mainWindow,x),Scale(mainWindow,y),Scale(mainWindow,186),Scale(mainWindow,32),settingsPane,reinterpret_cast<HMENU>(static_cast<INT_PTR>(editorID)),GetModuleHandleW(nullptr),nullptr);
    Check(editor!=nullptr,"Shortcut editor");SetWindowLongPtrW(editor,GWL_STYLE,GetWindowLongPtrW(editor,GWL_STYLE)&~WS_BORDER);SetWindowLongPtrW(editor,GWL_EXSTYLE,GetWindowLongPtrW(editor,GWL_EXSTYLE)&~WS_EX_CLIENTEDGE);SetWindowPos(editor,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);auto found=preferences.windowsShortcuts.find(id);SendMessageW(editor,HKM_SETHOTKEY,switchKey?*switchKey:found==preferences.windowsShortcuts.end()?0:found->second,0);SendMessageW(editor,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);controls.push_back(editor);paneControls.push_back({editor,y});SetWindowSubclass(editor,HoverProc,1,0);
    Add(ShortcutClearID(editorID),SettingsText(L"清除快捷键",L"Clear shortcut").c_str(),x+192,y,32,32,BS_OWNERDRAW,settingsPane);shortcutEditors.emplace(ShortcutSaveID(editorID),std::pair{editor,switchKey?"official.switch:"+std::string(id):std::string(id)});
}
const wchar_t* SettingsGroupGlyph(const std::wstring& title){
    if(page!=General||context.skin!=ui::Skin::ClearSky)return nullptr;
    return title==SettingsText(L"启动与后台",L"Startup & background")?L"settings":title==SettingsText(L"通用快捷键",L"General shortcuts")?L"keyboard":L"sun";
}
std::pair<const wchar_t*,COLORREF> SettingsCategoryIcon(const std::wstring& title){
    // Sidebar icons keep their tint when selected.
    struct Icon{const wchar_t* zh;const wchar_t* en;const wchar_t* name;DWORD sky,lavender;};
    static constexpr Icon icons[]={
        {L"启动与后台",L"Startup & background",L"startup",0x3B7BF8,0x6828FF},
        {L"通用快捷键",L"General shortcuts",L"keyboard",0x8065C7,0x8A3EFF},
        {L"桌面浮窗",L"Desktop launcher",L"launcher",0x279D98,0x00868D},
        {L"外观与语言",L"Appearance & language",L"palette",0xB0792C,0xB15A20},
        {L"基础设置",L"Basic settings",L"basic",0x3B7BF8,0x6828FF},
        {L"应用提醒",L"App reminders",L"reminders",0xB0792C,0xB15A20},
        {L"系统权限",L"System permissions",L"permissions",0x279D98,0x00868D},
        {L"外观界面",L"Appearance",L"appearance",0x8065C7,0x8A3EFF},
        {L"应用数据",L"App data",L"data",0x279D98,0x00868D},
        {L"应用快捷键",L"App shortcuts",L"keyboard",0x8065C7,0x8A3EFF}
    };
    for(const auto& icon:icons)if(title==SettingsText(icon.zh,icon.en)){
        bool dark=ui::IsDark(context);DWORD color=dark?0xA9B5C6:0x3B7BF8;
        if(context.skin==ui::Skin::Minimal)color=dark?0xB4B4B4:0x343434;
        else if(!dark)switch(context.skin){case ui::Skin::ClearSky:color=icon.sky;break;case ui::Skin::Warm:color=0x927658;break;case ui::Skin::Rose:color=0xA8103D;break;case ui::Skin::Lavender:color=icon.lavender;break;default:break;}
        return {icon.name,RGB(color>>16,(color>>8)&255,color&255)};
    }
    return {nullptr,0};
}
#include "host_web_settings.inc"
void SettingsContent(){
    copies.clear();surfaces.clear();paneControls.clear();sectionOffsets.clear();sectionNames.clear();shortcutEditors.clear();settingUnavailable.clear();matchCount=0;
    int right=paneWidth-8,y=0,panel=-1;bool pendingGroup=false;std::wstring groupTitle,groupSubtitle,groupSearch,subTitle,subSearch;
    auto closePanel=[&]{if(panel>=0){surfaces[panel].rect.bottom=y;panel=-1;y+=24;}};
    auto group=[&](const wchar_t* zh,const wchar_t* en,const wchar_t* detailZh=L"",const wchar_t* detailEn=L""){closePanel();groupTitle=SettingsText(zh,en);groupSubtitle=SettingsText(detailZh,detailEn);groupSearch=std::wstring(zh)+L" "+en+L" "+detailZh+L" "+detailEn;subTitle.clear();subSearch.clear();pendingGroup=true;};
    auto sub=[&](const wchar_t* zh,const wchar_t* en){closePanel();subTitle=SettingsText(zh,en);subSearch=std::wstring(zh)+L" "+en;};
    auto row=[&](const wchar_t* zh,const wchar_t* en,const wchar_t* detailZh,const wchar_t* detailEn,int controlWidth=0,const std::function<void(int,int)>& control={},int minimumHeight=63){
        if(!ContainsText(groupSearch+L" "+subSearch+L" "+zh+L" "+en+L" "+detailZh+L" "+detailEn,query))return;
        if(pendingGroup){if(!sectionOffsets.empty()){surfaces.push_back({{0,y,right,y+1},palette.line,true});y+=28;}sectionOffsets.push_back(y);sectionNames.push_back(groupTitle);auto glyph=SettingsGroupGlyph(groupTitle);if(glyph)settingsGlyphs.push_back({glyph,0,y+5,21});CopyAt(groupTitle,glyph?31:0,y,right,30,18,palette.ink,true);y+=38;if(!groupSubtitle.empty()){int h=SettingsTextHeight(groupSubtitle,right,12);CopyAt(groupSubtitle,0,y,right,h,12,palette.secondary,false,DT_WORDBREAK);y+=h;}y+=24;pendingGroup=false;}
        if(!subTitle.empty()){CopyAt(subTitle,0,y,right,22,13,palette.ink,true);y+=32;subTitle.clear();}
        if(panel<0){panel=static_cast<int>(surfaces.size());Card(0,y,right,y);}else{surfaces.push_back({{19,y,right-19,y+1},palette.line,true});++y;}
        auto title=SettingsText(zh,en),detail=SettingsText(detailZh,detailEn);int end=right-19-(controlWidth?controlWidth+20:0),titleH=SettingsTextHeight(title,end-19,14,true),detailH=SettingsTextHeight(detail,end-19,12),textH=titleH+(detailH?detailH+4:0),height=std::max(minimumHeight,textH+26),top=y+(height-textH)/2;
        CopyAt(title,19,top,end,titleH,14,palette.ink,true,DT_WORDBREAK);if(detailH)CopyAt(detail,19,top+titleH+4,end,detailH,12,palette.secondary,false,DT_WORDBREAK);if(control)control(right-19-controlWidth,y+(height-32)/2);y+=height;++matchCount;
    };
    auto action=[&](int id,const wchar_t* zh,const wchar_t* en,bool enabled=true){return [&,id,label=SettingsText(zh,en),enabled](int x,int top){Add(id,label.c_str(),x,top,160,32,BS_OWNERDRAW,settingsPane);if(!enabled)settingUnavailable.insert(id);};};
    auto toggle=[&](int id,bool checked,const wchar_t* zh,const wchar_t* en,bool enabled=true){return [&,id,checked,label=SettingsText(zh,en),enabled](int x,int top){toggleValues[id]=checked;Add(id,id==302?AutostartLabel(context.english,loginStartupAvailable,loginStartup):label.c_str(),x,top+4,40,24,BS_OWNERDRAW,settingsPane);if(!enabled)settingUnavailable.insert(id);};};
    auto badge=[&](const wchar_t* zh,const wchar_t* en){return [&,label=SettingsText(zh,en)](int x,int top){CopyAt(label,x,top,right-19,32,12,palette.secondary,false,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);};};
    auto shortcutGroup=[&]{group(L"应用快捷键",L"App shortcuts",L"点击录入；× 或 Esc 取消，未录入时 × 清除；Delete 清除。",L"Click to record; × or Esc cancels recording. Otherwise × clears. Delete also clears.");};
    auto shortcut=[&](int number,const char* id,const wchar_t* zh,const wchar_t* en){row(zh,en,L"停用轻应用后，释放对应快捷键。",L"Released when this light app is disabled.",224,[&,number,id,title=SettingsText(zh,en)](int x,int top){ShortcutControl(number,id,title,x,top);});};
    #include "host_switch_settings.inc"
    #include "host_layout_settings.inc"
    #include "host_clipboard_settings.inc"
    #include "host_habit_settings.inc"
    #include "host_input_source_settings.inc"
    #include "host_recording_settings.inc"
    #include "host_recorder_settings.inc"
    #include "host_reply_settings.inc"
    if(page==ImportedSettings&&importedID==colorpicker::ID){
        const auto state=registeredApps.find(importedID);
        const bool enabled=state!=registeredApps.end()&&state->second.enabled;
        auto values=ReadLightAppSettings(dataRoot,importedID);
        auto picker=colorpicker::ParseSettings(values["format"],values["uppercase"],values["prefix"]);
        group(L"基础设置",L"Basic settings",L"管理屏幕取色的启用状态与使用偏好。",L"Manage the screen color picker and its preferences.");
        row(L"启用轻应用",L"Enable light app",L"停用后释放对应快捷键，保留已保存的设置。",L"Disabling releases the shortcut and keeps saved settings.",128,[&](int x,int top){
            const auto label=enabled?SettingsText(L"已启用",L"Enabled"):SettingsText(L"已停用",L"Disabled");
            CopyAt(label,x,top,x+76,32,12,palette.secondary,false,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
            toggle(350,enabled,L"启用轻应用",L"Enable light app")(x+88,top);
        });
        sub(L"屏幕取色",L"Screen color picker");
        row(L"开始取色",L"Pick a color",L"冻结当前屏幕，移动鼠标查看像素颜色；点击复制，Esc 或右键取消。",L"Freeze the screen and inspect pixels. Click to copy; Esc or right-click to cancel.",160,action(ColorPickerStart,L"开始取色",L"Pick a color",enabled));
        row(L"精确选点",L"Precise selection",L"方向键逐像素移动，Enter 复制；取色结束后自动退出。",L"Move one pixel with arrow keys; press Enter to copy. The picker exits when finished.",70,badge(L"sRGB",L"sRGB"));
        sub(L"复制格式",L"Copy format");
        row(L"颜色格式",L"Color format",L"选择复制到剪贴板的文本格式。",L"Choose the text format copied to the clipboard.",160,[&](int x,int top){Choice(ColorPickerFormat,x,top,{{"hex",L"HEX"},{"rgb",L"RGB"},{"hsl",L"HSL"}},picker.format);});
        row(L"HEX 大写字母",L"Uppercase HEX",L"例如 #3B7BF8；关闭后为 #3b7bf8。",L"For example, #3B7BF8; when off, #3b7bf8.",40,toggle(ColorPickerUppercase,picker.uppercase,L"HEX 大写字母",L"Uppercase HEX"));
        row(L"HEX 包含 #",L"Include # in HEX",L"仅影响 HEX 格式，不影响 RGB 和 HSL。",L"Only affects HEX; RGB and HSL remain unchanged.",40,toggle(ColorPickerPrefix,picker.prefix,L"HEX 包含 #",L"Include # in HEX"));
        if(state!=registeredApps.end()){
            sub(L"版本与兼容性",L"Version & compatibility");
            auto app=std::find_if(importedApps.begin(),importedApps.end(),[](const auto& item){return item.id==colorpicker::ID;});
            auto version=Wide(state->second.version);
            if(app!=importedApps.end()&&app->minimumHostVersion)version+=L" · ZBox ≥ "+Wide(*app->minimumHostVersion);
            row(L"轻应用版本",L"App version",version.c_str(),version.c_str(),72,badge(L"原生",L"Native"));
        }
        shortcutGroup();shortcut(25,colorpicker::ID,L"开始取色",L"Pick a color");closePanel();
    }else
    #include "host_translator_settings.inc"
    if(page==General){
        group(L"启动与后台",L"Startup & background",L"关闭主窗口后，ZBox 会继续运行。可从托盘菜单退出。",L"ZBox keeps running after you close the main window. Use the tray menu to quit.");
        if(!PortableHost)row(L"随系统启动",L"Launch at sign-in",L"启动后进入后台，不自动打开主窗口。",L"Start in the background without opening the main window.",40,toggle(302,loginStartup,L"随系统启动",L"Launch at sign-in",loginStartupAvailable));
        row(L"始终显示托盘图标",L"Always show tray icon",L"关闭此选项后，托盘图标仅在主窗口隐藏时显示。",L"When off, the tray icon appears only while the main window is hidden.",40,toggle(301,preferences.menuBar,L"始终显示托盘图标",L"Always show tray icon"));
        sub(L"轻应用更新",L"Light app updates");row(L"内置轻应用",L"Built-in light apps",L"随 ZBox 自动升级，保留启停状态和数据。升级未完成时可重试。",L"Update with ZBox while keeping app data and enabled states. Retry unfinished updates.",160,action(341,L"重试内置升级",L"Retry app updates"));
        group(L"通用快捷键",L"General shortcuts",L"仅管理 ZBox 的通用操作，轻应用快捷键在各自设置中管理。",L"Manage ZBox actions here. Configure light app shortcuts in their own settings.");
        row(L"唤醒主窗口",L"Open main window",L"点击录入；× 或 Esc 取消，未录入时 × 清除。",L"Click to record; × or Esc cancels. Otherwise × clears.",224,[&](int x,int top){ShortcutControl(0,"host",SettingsText(L"唤醒主窗口",L"Open main window"),x,top);});
        if(shortcutBefore)row(L"重新加载设置",L"Reload settings",L"先核实已保存的设置，再继续修改。",L"Confirm saved preferences before making further changes.",160,action(690,L"重新加载设置",L"Reload settings"));
        group(L"外观与语言",L"Appearance & language",L"主题与语言应用到所有轻应用。",L"Theme and language apply to all light apps.");
        row(L"主题",L"Theme",L"所有轻应用继承全局主题。",L"All light apps use the global theme.",160,[&](int x,int top){Choice(501,x,top,{{"system",L"跟随系统"},{"light",L"浅色"},{"dark",L"深色"}},preferences.theme);});
        row(L"皮肤",L"Skin",L"极简风支持浅色与深色；其他皮肤应用于浅色。",L"Minimal supports light and dark modes; other skins apply to light mode.",160,[&](int x,int top){Choice(500,x,top,{{"clear-sky",SettingsText(L"晴空蓝",L"Sky Blue")},{"warm-workbench",SettingsText(L"暖白色",L"Warm White")},{"rose-white",SettingsText(L"玫瑰白",L"Rose White")},{"lavender",SettingsText(L"薰衣草",L"Lavender")},{"minimal",SettingsText(L"极简风",L"Minimal")},{"classic",SettingsText(L"经典蓝",L"Classic Blue")}},preferences.skin);});
        row(L"语言",L"Language",L"中文系统使用简体中文，其他系统使用英文。",L"Chinese systems use Simplified Chinese; others use English.",160,[&](int x,int top){Choice(502,x,top,{{"auto",L"跟随系统"},{"zh-CN",L"简体中文"},{"en",L"English"}},preferences.language);});
        row(L"首页轻应用图标展示快捷键",L"Show Home light app shortcuts",L"在轻应用名称下方显示快捷键或设置方式。",L"Show shortcuts or how they are configured below light app names.",40,toggle(343,preferences.showHomeShortcuts,L"首页轻应用图标展示快捷键",L"Show Home light app shortcuts"));
    }else{
        bool imported=page==ImportedSettings,pinPage=page==PinSettings,capturePinPage=page==CapturePinSettings;std::string id=imported?importedID:pinPage?"official.pin":capturePinPage?"official.capture-pin":"official.screenshot";auto state=registeredApps.find(id);bool installed=state!=registeredApps.end(),enabled=installed&&state->second.enabled;auto name=UsageName(id);
        group(L"基础设置",L"Basic settings",(L"管理"+name+L"的启用状态与使用偏好。").c_str(),(L"Manage "+name+L" and its preferences.").c_str());
        row(L"启用轻应用",L"Enable light app",L"停用后释放快捷键与监听，保留已保存的设置。",L"Disabling releases shortcuts and listeners and keeps saved settings.",138,[&](int x,int top){CopyAt(enabled?SettingsText(L"已启用",L"Enabled"):SettingsText(L"已停用",L"Disabled"),x,top,x+86,32,11,enabled?palette.accent:palette.secondary);auto number=imported?350:pinPage?320:capturePinPage?330:310;toggle(number,enabled,L"启用轻应用",L"Enable light app")(x+98,top);});
        if(pinPage){sub(L"创建贴图",L"Create pinned images");row(L"从剪贴板图片创建",L"Create from the clipboard",L"仅在点击时读取图片，不采集剪贴板历史。",L"Read an image only when clicked; no clipboard history is collected.",160,action(321,L"创建贴图",L"Create pin",enabled));row(L"从本地图片创建",L"Create from a local image",L"通过系统文件选择器选择图片。",L"Choose an image with the system file picker.",160,action(322,L"选择图片",L"Choose image",enabled));}
        else if(capturePinPage){sub(L"截屏贴图",L"Capture and pin");row(L"截取屏幕区域",L"Capture a region",L"拖动框选，松手后立即生成置顶贴图。",L"Drag to select a region. Release to pin it above other windows.",160,action(331,L"开始截屏贴图",L"Capture and pin",enabled));row(L"移动与缩放",L"Move and zoom",L"拖动图片移动，滚轮缩放；右键可复制图片。",L"Drag to move, scroll to zoom; right-click to copy the image.");row(L"退出贴图",L"Close a pin",L"贴图获得焦点时按 Esc 关闭，多张贴图可分别关闭。",L"Press Esc with the pin focused. Each pin closes separately.",64,badge(L"Esc",L"Esc"));}
        else if(id=="official.diff"){sub(L"使用方式",L"Usage");row(L"使用方式",L"Usage",L"行差异、行内高亮、跳转和忽略空白；输入仅保留在当前会话。",L"Line and inline differences, navigation and whitespace options. Session-only inputs.",160,action(351,L"打开",L"Open",enabled));}
        else if(id=="official.image-workbench"){sub(L"使用方式",L"Usage");row(L"使用方式",L"Usage",L"在本机处理图片并导出新文件，不修改原图。",L"Process images locally and export copies without modifying originals.",160,action(351,L"打开",L"Open",enabled));}
        else if(id=="official.calendar"){sub(L"使用方式",L"Usage");row(L"使用方式",L"Usage",L"按北京时间查看农历、节气与节日；内置 2024–2026 年调休数据，打开后每日检查当年及次年，离线沿用已有数据。",L"Lunar dates, solar terms and festivals use China Standard Time. Includes 2024–2026 schedules; checks current and next-year schedules daily while open, with offline cache.",160,action(351,L"打开",L"Open",enabled));}
        #include "host_web_settings_rows.inc"
        else if(imported){sub(L"使用轻应用",L"Use this light app");row(L"打开轻应用",L"Open light app",L"打开或唤起同一个轻应用窗口。",L"Open or focus the same light app window.",160,action(351,L"打开",L"Open",enabled));}
        else {sub(L"截图与输出",L"Capture & output");row(L"开始截图",L"Start capture",L"拖动框选屏幕区域，再标注、复制或保存。",L"Select a region, then annotate, copy or save.",160,action(311,L"开始截图",L"Capture",enabled));row(L"窗口截图",L"Capture a window",L"选择需要截取的窗口。",L"Select the window to capture.",160,action(312,L"选择窗口",L"Choose window",enabled));row(L"整屏截图",L"Capture a display",L"截取当前显示器的完整画面。",L"Capture the entire current display.",160,action(313,L"截取整屏",L"Capture display",enabled));row(L"完成动作",L"Output",L"复制到剪贴板；仅点击保存时生成 PNG 文件。",L"Copy to the clipboard; save a PNG only when you choose Save.",64,badge(L"PNG",L"PNG"));}
        if(installed){
            sub(L"版本与兼容性",L"Version & compatibility");
            std::wstring version=Wide(state->second.version)+L" · ZBox ≥ 0.1.0";
            auto app=std::find_if(importedApps.begin(),importedApps.end(),[&](const auto& item){return item.id==id;});
            if(imported&&app!=importedApps.end()){
                version=Wide(app->version)+L" · ZBox ≥ "+Wide(app->minimumHostVersion.value_or("0.1.0"));
                if(app->maximumHostVersion)version+=L" · ≤ "+Wide(*app->maximumHostVersion);
            }
            row(L"轻应用版本",L"App version",version.c_str(),version.c_str(),72,
                app!=importedApps.end()&&app->runtime=="web"?badge(L"Web",L"Web"):badge(L"原生",L"Native"));
        }
        if(id==toolSettings::News){
            group(L"应用数据",L"App data");
            subSearch=L"清除榜单缓存 Clear cache";
            row(L"榜单缓存",L"Feed cache",
                L"X 热议帖仅在窗口中显示，不写入磁盘。其他渠道在本机保留最近一次成功加载的榜单，方便离线查看。",
                L"X posts are never saved to disk. Other sources keep their last successful results on this PC for offline reading.",
                160,action(toolSettings::ClearCache,L"清除榜单缓存",L"Clear cache"));
            toolSettings::WatchData(toolSettings::ClearCache,copies.size()-2);
        }
        if(id==toolSettings::Prompts){
            group(L"应用数据",L"App data");
            const auto path=promptsettings::Location(dataRoot).parent_path().wstring();
            subSearch=L"导出 JSON 备份 Export JSON backup "+path;
            row(L"已保存的提示词",L"Saved prompts",L"",L"",160,
                action(toolSettings::Export,L"导出 JSON 备份",L"Export JSON backup",enabled));
            if(GetDlgItem(settingsPane,toolSettings::Export)){
                toolSettings::WatchData(toolSettings::Export,copies.size()-1);
                y+=toolSettings::PromptPath(path,right-38,y)+14;
            }
        }
        if(id=="official.sql"||id=="official.image-workbench"||id=="official.diff"||id=="official.wechat-editor"){group(L"应用提醒",L"App reminders");row(L"关闭前提醒",L"Confirm before closing",L"有输入内容时，关闭前弹窗确认。关闭提醒后将直接退出，当前输入不会保留。",L"Confirm before closing when there is input. When off, closing discards the input immediately.",40,toggle(356,appData.at(importedID).closeReminder,L"关闭前提醒",L"Confirm before closing"));}
        if(pinPage){group(L"应用提醒",L"App reminders");row(L"关闭前提醒",L"Confirm before closing",L"关闭贴图前确认，取消关闭会保留当前贴图。",L"Confirm before closing; cancelling keeps the current pins.",40,toggle(342,appData.at("official.pin").closeReminder,L"关闭前提醒",L"Confirm before closing"));}
        if(!pinPage&&!imported){group(L"系统权限",L"System permissions");row(L"屏幕捕获",L"Screen capture",L"执行截图时按需捕获。Windows 无需单独开启屏幕录制权限；受保护的画面可能无法截取。",L"Capture only when requested. Windows needs no separate Screen Recording permission; protected content may be unavailable.");}
        if(pinPage){group(L"外观界面",L"Appearance");sub(L"浮窗与操作",L"Pinned windows");row(L"当前贴图",L"Current pins",L"统一隐藏或显示当前贴图。",L"Hide or show all current pinned images.",160,action(323,L"隐藏 / 显示全部",L"Hide / show all",enabled));row(L"关闭所有贴图",L"Close all pins",L"关闭当前贴图，保留原始图片文件。",L"Close current pins and keep the original image files.",160,action(324,L"关闭所有贴图",L"Close all pins",enabled));row(L"移动、缩放与透明度",L"Move, zoom and opacity",L"拖动图片移动，滚轮缩放，Ctrl+滚轮调整透明度；T 置顶，0 恢复尺寸。",L"Drag to move, scroll to zoom, Ctrl+scroll for opacity; T toggles on-top, 0 resets size.");}
        if(!pinPage&&!capturePinPage&&!imported){auto values=ReadLightAppSettings(dataRoot,id);auto value=[&](const char* key,const char* fallback){auto it=values.find(key);return it==values.end()?std::string(fallback):it->second;};
            group(L"外观界面",L"Appearance");
            row(L"工具栏提示条",L"Toolbar hints",L"在工具栏下方显示操作提示。",L"Show instructions below the toolbar.",160,[&](int x,int top){Choice(510,x,top,{{"true",SettingsText(L"显示",L"Show")},{"false",SettingsText(L"隐藏",L"Hide")}},value("showToolbarHint","true"));});
            row(L"默认圆角大小",L"Default corner radius",L"无背景时，圆角外保持透明。",L"Without a background, corners remain transparent.",160,[&](int x,int top){CaptureNumber(511,x,top,value("cornerRadius","0"),200);});
            const bool solid=value("backgroundMode","image")=="color";
            row(L"合成背景",L"Composition background",L"可选择背景图片或纯色。长截图跳过背景合成。",L"Choose an image or a solid color. Scrolling captures skip the background.",160,[&](int x,int top){
                Choice(516,x,top,{{"image",SettingsText(L"背景图片",L"Image")},{"color",SettingsText(L"纯色",L"Solid color")}},solid?"color":"image");
            });
            captureSettingsColor.reset();
            if(solid){
                captureSettingsColor=shot::BackgroundColor(value("backgroundColor","FFFFFF"));
                const auto rgb=*captureSettingsColor;
                auto label=Wide(colorpicker::Hex({GetRValue(rgb),GetGValue(rgb),GetBValue(rgb)}));
                row(L"背景色",L"Background color",L"选择用于填充画布的颜色。",L"Choose the canvas fill color.",160,action(349,label.c_str(),label.c_str()));
            }else{
                row(L"背景图片",L"Background image",L"至少 1920 × 1080 px；导入后保留独立副本。",L"At least 1920 × 1080 px. An independent copy is kept.",160,action(344,L"选择图片",L"Choose image"));
                if(value("backgroundFile","")!="")row(L"移除背景",L"Remove background",L"移除设置，不删除原始图片。",L"Clear the setting without deleting the original.",160,action(345,L"移除",L"Remove"));
            }
            const wchar_t* zh[]={L"上间距",L"右间距",L"下间距",L"左间距"};
            const wchar_t* en[]={L"Top padding",L"Right padding",L"Bottom padding",L"Left padding"};
            for(int i=0;i<4;++i)row(zh[i],en[i],L"按输出图片像素设置。",L"Measured in output-image pixels.",160,
                [&,i](int x,int top){
                    CaptureNumber(512+i,x,top,value(CaptureSettingKeys[i+1],"64"),500);
                    if(!solid&&value("backgroundFile","").empty())EnableWindow(GetDlgItem(settingsPane,512+i),FALSE);
                });
            Image sample(640,360);
            for(size_t i=0;i<sample.pixels.size();i+=4){
                sample.pixels[i]=248;sample.pixels[i+1]=238;sample.pixels[i+2]=225;sample.pixels[i+3]=255;
            }
            shot::Annotation caption{shot::Label,{64,135},{580,250},context.english?L"Screenshot preview":L"截图效果预览"};
            caption.style=shot::Defaults(shot::Label);
            caption.style.size=38;
            captureSettingsSource=shot::Render(sample,std::span(&caption,1));
            captureSettingsBackground={};
            const auto bgName=value("backgroundFile","");
            if(!solid&&bgName.starts_with("background")&&bgName.ends_with(".png")&&bgName.find_first_of("/\\:")==std::string::npos){
                auto path=dataRoot/L"business"/Wide(id)/Wide(bgName);
                if(std::filesystem::exists(path))captureSettingsBackground=LoadImageFile(path);
            }
            row(L"合成预览",L"Composition preview",L"画布保留截图原始尺寸，并在四边添加间距。",L"The canvas keeps the capture at full size and adds padding.",220,
                [&](int x,int top){
                    Add(347,L"",x,top-57,220,108,BS_OWNERDRAW,settingsPane);
                    auto info=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_CENTER,
                        Scale(mainWindow,x),Scale(mainWindow,top+55),Scale(mainWindow,220),Scale(mainWindow,36),
                        settingsPane,reinterpret_cast<HMENU>(348),GetModuleHandleW(nullptr),nullptr);
                    SendMessageW(info,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
                    controls.push_back(info);
                    paneControls.push_back({info,top+55});
                },170);
            UpdateCaptureSettingsPreview();
            group(L"应用数据",L"App data");row(L"保存位置",L"Save location",Wide(value("saveDirectory","")).c_str(),Wide(value("saveDirectory","")).c_str(),160,action(346,L"选择目录",L"Choose folder"));

        }
        if(id=="official.json"){group(L"外观界面",L"Appearance");auto settings=ReadLightAppSettings(dataRoot,id);row(L"默认缩进",L"Default indentation",L"应用到当前及新打开的 JSON 编辑器。",L"Applied to current and future JSON editor sessions.",160,[&](int x,int top){Choice(517,x,top,{{"2",SettingsText(L"2 空格",L"2 spaces")},{"4",SettingsText(L"4 空格",L"4 spaces")},{"tab",SettingsText(L"制表符",L"Tab")}},settings.contains("indent")?settings.at("indent"):"2");});}
        if(id=="official.wechat-editor"){group(L"应用数据",L"App data");row(L"文章与保存目录",L"Articles and save location",L"在公众号排版的文章管理中选择目录、迁移和管理文章。",L"Choose a folder, migrate and manage articles in WeChat Formatter.",160,action(351,L"打开轻应用",L"Open light app",enabled));}
        shortcutGroup();
        if(id==toolSettings::Prompts||id==toolSettings::News||id=="official.network-assistant"||id=="official.timestamp"){
            auto open=(context.english?L"Open ":L"打开")+name;
            shortcut(5,id.c_str(),open.c_str(),open.c_str());
        }else if(pinPage){shortcut(1,id.c_str(),L"打开或唤起贴图窗口",L"Open pinned images");shortcut(2,"official.pin:clipboard",L"从剪贴板创建贴图",L"Pin from clipboard");shortcut(3,"official.pin:toggle",L"隐藏 / 显示全部",L"Hide / show all");}else shortcut(imported?5:4,id.c_str(),capturePinPage?L"开始截屏贴图":imported?L"打开轻应用":L"开始截图",capturePinPage?L"Capture and pin":imported?L"Open light app":L"Start capture");
    }
    closePanel();if(sectionOffsets.empty()){CopyAt(SettingsText(L"没有匹配的设置。清除搜索可显示全部内容。",L"No matching settings. Clear the search to show everything."),0,0,right,80,13,palette.secondary,false,DT_WORDBREAK);y=80;}
    settingsHeight=y+16;
}
