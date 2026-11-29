#pragma once
#ifndef ZBOX_CHANNEL_VALIDATION
#error This diagnostic is available only in the isolated validation build.
#endif
#include <windows.h>
#include <array>
#include <mutex>

namespace zbox::validation {
enum class Event { TransferRead, TransferWrite, ReaderEof, FaultBefore, TerminateRequested, ExitObserved, RequestAttempt, ContextAttempt, ProcessClose };
enum class Action { Other, Context, Open, Capture, PinReceive, PrepareClose, Stop };
struct Record { ULONGLONG tick; Event event; DWORD error; DWORD processWait; DWORD exitCode; unsigned flags; DWORD pid; Action action; unsigned long long request; };
inline std::mutex traceMutex;
inline std::array<Record,256> traceRecords{};
inline size_t traceSize=0,traceDropped=0;
inline void Reset() { std::lock_guard lock(traceMutex);traceSize=traceDropped=0; }
inline void RecordEvent(Event event,DWORD error=0,HANDLE process=nullptr,unsigned flags=0,Action action=Action::Other,unsigned long long request=0) {
    DWORD wait=process?WaitForSingleObject(process,0):WAIT_FAILED,exitCode=0;
    if(process&&!GetExitCodeProcess(process,&exitCode))exitCode=0;
    std::lock_guard lock(traceMutex);
    if(traceSize==traceRecords.size()){++traceDropped;return;}
    traceRecords[traceSize++]={GetTickCount64(),event,error,wait,exitCode,flags,process?GetProcessId(process):0,action,request};
}
inline std::array<Record,256> Snapshot(size_t& count,size_t& dropped) {
    std::lock_guard lock(traceMutex);count=traceSize;dropped=traceDropped;return traceRecords;
}
}
