#pragma once
#include "ui.hpp"
#include <commctrl.h>

namespace zbox::ui {
inline int SearchEditHeight(HWND edit){
    const auto dc=GetDC(edit);
    const auto previous=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(edit,WM_GETFONT,0,0)));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc,&metrics);
    SelectObject(dc,previous);
    ReleaseDC(edit,dc);
    return metrics.tmHeight;
}

inline LRESULT CALLBACK SearchEditProc(HWND edit,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR appearance){
    constexpr auto composing=L"zBox.SearchEdit.Composing";
    if(message==WM_IME_STARTCOMPOSITION)SetPropW(edit,composing,reinterpret_cast<HANDLE>(1));
    if(message==WM_IME_ENDCOMPOSITION||message==WM_KILLFOCUS||message==WM_NCDESTROY)RemovePropW(edit,composing);

    if((message==WM_PAINT||message==WM_PRINTCLIENT)&&!GetPropW(edit,composing)&&!GetWindowTextLengthW(edit)){
        wchar_t hint[128]{};
        if(SendMessageW(edit,EM_GETCUEBANNER,reinterpret_cast<WPARAM>(hint),ARRAYSIZE(hint))){
            const auto colors=Colors(*reinterpret_cast<const ReminderContext*>(appearance));
            const bool caretHidden=message==WM_PAINT&&GetFocus()==edit&&HideCaret(edit);
            PAINTSTRUCT paint{};
            const auto dc=message==WM_PAINT?BeginPaint(edit,&paint):reinterpret_cast<HDC>(wp);
            RECT bounds{};
            GetClientRect(edit,&bounds);
            const auto saved=SaveDC(dc);
            Fill(dc,bounds,colors.surface);
            SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(edit,WM_GETFONT,0,0)));
            SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,colors.secondary);
            DrawTextW(dc,hint,-1,&bounds,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
            RestoreDC(dc,saved);
            if(message==WM_PAINT)EndPaint(edit,&paint);
            if(caretHidden)ShowCaret(edit);
            return 0;
        }
    }

    if(message==WM_NCDESTROY)RemoveWindowSubclass(edit,SearchEditProc,id);
    const auto result=DefSubclassProc(edit,message,wp,lp);
    if(message==WM_SETFOCUS||message==WM_KILLFOCUS||message==WM_IME_ENDCOMPOSITION)InvalidateRect(edit,nullptr,FALSE);
    return result;
}

inline void SetSearchHint(HWND edit,const wchar_t* hint,const ReminderContext& context){
    SendMessageW(edit,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(hint));
    SetWindowSubclass(edit,SearchEditProc,1,reinterpret_cast<DWORD_PTR>(&context));
    InvalidateRect(edit,nullptr,FALSE);
}
}
