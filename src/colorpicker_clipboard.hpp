#pragma once
#include <cstddef>
#include <string_view>

namespace zbox::colorpicker {
// Adapter keeps Win32 ownership semantics explicit and permits isolated failure tests.
struct ClipboardOps {
    virtual ~ClipboardOps() = default;
    virtual void* Allocate(std::size_t bytes) = 0;
    virtual void* Lock(void* memory) = 0;
    virtual void Unlock(void* memory) = 0;
    virtual void Free(void* memory) = 0;
    virtual bool Open() = 0;
    virtual bool Empty() = 0;
    virtual bool SetText(void* memory) = 0; // On success system takes ownership.
    virtual void Close() = 0;
};
enum class CopyResult { Copied, Unavailable, WriteFailedAfterClear };
CopyResult CopyText(ClipboardOps& clipboard,std::wstring_view text);
}
