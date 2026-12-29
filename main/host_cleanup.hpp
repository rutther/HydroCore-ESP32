#pragma once
// Windows preview only. No wait or automatic retry on FAT or during publication.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <errno.h>
namespace hc::host_cleanup {
struct Handle {
    HANDLE h;
    explicit Handle(HANDLE v):h(v){}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    ~Handle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
    bool info(BY_HANDLE_FILE_INFORMATION &i,bool directory) const {
        return h!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(h,&i) &&
               bool(i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==directory &&
               !(i.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) &&
               (i.nFileIndexLow || i.nFileIndexHigh);
    }
};
// A reader can briefly hold a closed part, or its TMP folder, without
// FILE_SHARE_DELETE. Keep the original object alive throughout the retry.
// A newly created file with the same name must never be removed.
template<class Drop,class Valid>
bool discard(const char *path,bool directory,unsigned &waits,Drop drop,Valid valid) {
    constexpr DWORD flags=FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT;
    constexpr DWORD sharing=FILE_SHARE_READ|FILE_SHARE_WRITE;
    Handle original(CreateFileA(path,FILE_READ_ATTRIBUTES,sharing|FILE_SHARE_DELETE,
                                nullptr,OPEN_EXISTING,flags,nullptr));
    BY_HANDLE_FILE_INFORMATION a{};
    if(!original.info(a,directory) || !valid()) return false;
    if(drop()) return true;
    if(_doserrno!=ERROR_SHARING_VIOLATION) return false;
    while(waits && valid()) {
        --waits;
        Sleep(4);
        if(!valid())return false;
        Handle target(CreateFileA(path,DELETE|FILE_READ_ATTRIBUTES,sharing,
                                  nullptr,OPEN_EXISTING,flags,nullptr));
        if(target.h==INVALID_HANDLE_VALUE && GetLastError()==ERROR_SHARING_VIOLATION)continue;
        BY_HANDLE_FILE_INFORMATION b{};
        if(!target.info(b,directory) || a.dwVolumeSerialNumber!=b.dwVolumeSerialNumber ||
           a.nFileIndexHigh!=b.nFileIndexHigh || a.nFileIndexLow!=b.nFileIndexLow || !valid())return false;
        FILE_DISPOSITION_INFO disposition{TRUE};
        return SetFileInformationByHandle(target.h,FileDispositionInfo,&disposition,sizeof disposition);
    }
    return false;
}
}
#endif
