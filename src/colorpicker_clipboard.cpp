#include "colorpicker_clipboard.hpp"
#include <algorithm>
#include <limits>

namespace zbox::colorpicker {
CopyResult CopyText(ClipboardOps& clipboard,std::wstring_view text) {
    if(text.size()>std::numeric_limits<std::size_t>::max()/sizeof(wchar_t)-1)return CopyResult::Unavailable;
    auto memory=clipboard.Allocate((text.size()+1)*sizeof(wchar_t)); if(!memory)return CopyResult::Unavailable;
    auto value=static_cast<wchar_t*>(clipboard.Lock(memory));
    if(!value){clipboard.Free(memory);return CopyResult::Unavailable;}
    std::copy(text.begin(),text.end(),value);value[text.size()]=L'\0';clipboard.Unlock(memory);
    if(!clipboard.Open()){clipboard.Free(memory);return CopyResult::Unavailable;}
    bool cleared=clipboard.Empty();
    bool success=cleared&&clipboard.SetText(memory);
    clipboard.Close();if(!success)clipboard.Free(memory);
    return success?CopyResult::Copied:cleared?CopyResult::WriteFailedAfterClear:CopyResult::Unavailable;
}
}
