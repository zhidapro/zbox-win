#pragma once
#include "reply_core.hpp"
#include "ui.hpp"
#include <commctrl.h>
#include <uxtheme.h>

namespace zbox::reply {
inline const std::wstring& GroupName(const Library& library,const std::string& id){
    static const std::wstring empty;
    const auto group=std::find_if(library.groups.begin(),library.groups.end(),[&](const auto& entry){return entry.id==id;});
    return group==library.groups.end()?empty:group->name;
}

inline std::wstring EditText(const std::wstring& text){
    std::wstring result;
    for(size_t i=0;i<text.size();++i){
        if(text[i]==L'\n'&&(i==0||text[i-1]!=L'\r'))result+=L'\r';
        result+=text[i];
    }
    return result;
}

inline void ApplyMultilinePadding(HWND edit){
    RECT area{};
    GetClientRect(edit,&area);
    InflateRect(&area,-Scale(edit,10),-Scale(edit,8));
    if(!IsRectEmpty(&area))SendMessageW(edit,EM_SETRECT,0,reinterpret_cast<LPARAM>(&area));
}

inline LRESULT CALLBACK MultilinePaddingProc(HWND edit,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(message==WM_NCDESTROY)RemoveWindowSubclass(edit,MultilinePaddingProc,id);
    const auto result=DefSubclassProc(edit,message,wp,lp);
    if(message==WM_SIZE||message==WM_SETFONT||message==WM_THEMECHANGED)ApplyMultilinePadding(edit);
    return result;
}

inline void PadMultilineEdit(HWND edit){
    SetWindowSubclass(edit,MultilinePaddingProc,1,0);
    ApplyMultilinePadding(edit);
}

inline void SetGroupChoices(HWND control,const std::vector<Group>& groups,const std::string& active,const wchar_t* all=nullptr){
    SendMessageW(control,CB_RESETCONTENT,0,0);
    if(all)SendMessageW(control,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(all));
    int row=0;
    for(size_t i=0;i<groups.size();++i){
        SendMessageW(control,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(groups[i].name.c_str()));
        if(groups[i].id==active)row=static_cast<int>(i)+(all?1:0);
    }
    SendMessageW(control,CB_SETCURSEL,row,0);
}

inline void ThemeList(HWND list,const ui::ThemePalette& colors){
    ListView_SetBkColor(list,colors.surface);
    ListView_SetTextBkColor(list,colors.surface);
    ListView_SetTextColor(list,colors.ink);
}

inline void DrawChoice(HWND owner,const DRAWITEMSTRUCT& item,const ui::ThemePalette& colors){
    const bool selected=(item.itemState&ODS_SELECTED)&&!(item.itemState&ODS_COMBOBOXEDIT);
    Fill(item.hDC,item.rcItem,selected?colors.soft:colors.surface);
    if(item.itemID!=static_cast<UINT>(-1)){
        wchar_t label[121]{};
        SendMessageW(item.hwndItem,CB_GETLBTEXT,item.itemID,reinterpret_cast<LPARAM>(label));
        auto rect=item.rcItem;
        rect.left+=Scale(owner,8);rect.right-=Scale(owner,4);
        Text(item.hDC,label,rect,type::body,colors.ink,DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    }
    if(item.itemState&ODS_FOCUS){auto rect=item.rcItem;InflateRect(&rect,-1,-1);DrawFocusRect(item.hDC,&rect);}
}

inline void ThemeControl(HWND control,const ui::ReminderContext& theme){
    ui::ThemeNativeScrollControl(control,theme);
    InvalidateRect(control,nullptr,TRUE);
}

inline LRESULT CALLBACK ChoiceProc(HWND control,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR context){
    if(message==WM_PAINT){
        const auto& theme=*reinterpret_cast<const ui::ReminderContext*>(context);
        const auto colors=ui::Colors(theme);
        PAINTSTRUCT paint{};
        auto dc=BeginPaint(control,&paint);
        RECT bounds{};GetClientRect(control,&bounds);
        Fill(dc,bounds,colors.surface);
        ui::Box(dc,bounds,colors.surface,GetFocus()==control?colors.accent:colors.line,Scale(control,6));
        wchar_t label[121]{};
        GetWindowTextW(control,label,ARRAYSIZE(label));
        Text(dc,label,{Scale(control,9),0,bounds.right-Scale(control,25),bounds.bottom},type::body,colors.ink,
            DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        const auto x=bounds.right-Scale(control,15),y=bounds.bottom/2;
        auto pen=CreatePen(PS_SOLID,Scale(control,1),colors.secondary);
        const auto old=SelectObject(dc,pen);
        MoveToEx(dc,x-Scale(control,4),y-Scale(control,2),nullptr);
        LineTo(dc,x,y+Scale(control,2));LineTo(dc,x+Scale(control,4),y-Scale(control,2));
        SelectObject(dc,old);DeleteObject(pen);EndPaint(control,&paint);
        return 0;
    }
    if(message==WM_NCDESTROY)RemoveWindowSubclass(control,ChoiceProc,id);
    const auto result=DefSubclassProc(control,message,wp,lp);
    if(message==WM_SETFOCUS||message==WM_KILLFOCUS||message==CB_SETCURSEL)InvalidateRect(control,nullptr,FALSE);
    return result;
}

inline void ThemeChoice(HWND control,const ui::ReminderContext& theme){
    ThemeControl(control,theme);
    SetWindowSubclass(control,ChoiceProc,4,reinterpret_cast<DWORD_PTR>(&theme));
}
}
