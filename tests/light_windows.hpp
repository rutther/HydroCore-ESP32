#pragma once
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "light.hpp"

namespace hc {
// The launcher keeps assets in one stable folder across sessions. A null
// folder denotes automated replay, even with a populated test asset path.
struct DesktopLight {
    static bool path(const wchar_t *folder,wchar_t (&dest)[MAX_PATH]) {
        if(!*folder) return false;
        int n=swprintf(dest,MAX_PATH,L"%ls\\display.bin",folder);
        return n>0 && n<MAX_PATH;
    }
    static LightSave read(const wchar_t *folder,Lighting &value,bool verify=false) {
        value={};
        wchar_t name[MAX_PATH];
        if(!path(folder,name)) return LightSave::damaged;
        HANDLE f=CreateFileW(name,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
                             nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(f==INVALID_HANDLE_VALUE)
            return !verify && GetLastError()==ERROR_FILE_NOT_FOUND?LightSave::idle:LightSave::damaged;
        uint32_t words[2]{};
        LARGE_INTEGER len{};
        DWORD got=0;
        bool ok=GetFileSizeEx(f,&len) && ReadFile(f,words,sizeof words,&got,nullptr);
        if(!CloseHandle(f) || !ok || got<4) return LightSave::damaged;
        using R=LightStore::Read;
        // Only startup accepts legacy files. A save requires both words on
        // disk, even if the requested settings match the power-on defaults.
        auto theme=!verify && len.QuadPart==4?R::missing:len.QuadPart==8 && got==8?R::valid:R::error;
        return LightStore::restore({R::valid,words[0]},{theme,words[1]},value);
    }
    static LightSave load(const wchar_t *folder,const char *cmd,Lighting &value) {
        value={};
        auto state=folder?read(folder,value):LightSave::idle;
        if(strstr(cmd,"--dark")) value.dark=true;
        else if(strstr(cmd,"--light") || (!folder && getenv("HC7_TEST_LIGHT"))) value.dark=false;
        return state;
    }
    static bool save(const wchar_t *folder,Lighting value) {
        if(!value.valid()) return false;
        if(!folder) return true;
        wchar_t name[MAX_PATH],temp[MAX_PATH];
        if(!path(folder,name) || !GetTempFileNameW(folder,L"lcd",0,temp)) return false;
        HANDLE f=CreateFileW(temp,GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        bool ok=false;
        if(f!=INVALID_HANDLE_VALUE) {
            uint32_t words[]={value.pack(),value.dark?LightStore::night:LightStore::day};
            DWORD wrote=0;
            ok=WriteFile(f,words,sizeof words,&wrote,nullptr) && wrote==sizeof words && FlushFileBuffers(f);
            if(!CloseHandle(f)) ok=false;
        }
        if(!ok || !MoveFileExW(temp,name,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(temp);
            return false;
        }
        Lighting actual;
        return read(folder,actual,true)==LightSave::idle && actual.pack()==value.pack() && actual.dark==value.dark;
    }
};
}
