// Build from esp32 with the same Windows C++17 flags as tests/windows.cpp.
// Run in an isolated directory. The test only writes to its own new folder.
#define WIN32_LEAN_AND_MEAN
#include "light_windows.hpp"
#include <assert.h>

using namespace hc;

static void restart(const wchar_t *folder,bool dark) {
    wchar_t exe[MAX_PATH],args[64];
    auto n=GetModuleFileNameW(nullptr,exe,MAX_PATH);
    assert(n && n<MAX_PATH);
    assert(swprintf(args,64,L"test %ls",dark?L"black":L"white")>0);
    STARTUPINFOW si{};
    si.cb=sizeof si;
    PROCESS_INFORMATION pi{};
    assert(CreateProcessW(exe,args,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,folder,&si,&pi));
    assert(WaitForSingleObject(pi.hProcess,10000)==WAIT_OBJECT_0);
    DWORD rc=1;
    assert(GetExitCodeProcess(pi.hProcess,&rc) && !rc);
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
}

int main(int argc,char **argv) {
    Lighting value;
    if(argc==2) {
        assert(DesktopLight::load(L".","",value)==LightSave::idle);
        assert(value.dark==(!strcmp(argv[1],"black")) && value.brightness==63 && value.delay_min==15);
        return 0;
    }
    wchar_t folder[MAX_PATH],name[MAX_PATH],base[64];
    assert(swprintf(base,64,L"屏幕 297-%lu",GetCurrentProcessId())>0);
    auto n=GetFullPathNameW(base,MAX_PATH,folder,nullptr);
    assert(n && n<MAX_PATH && CreateDirectoryW(folder,nullptr));
    assert(DesktopLight::path(folder,name));
    assert(DesktopLight::load(folder,"",value)==LightSave::idle && value.dark && value.brightness==100 && !value.delay_min);
    assert(DesktopLight::read(folder,value,true)==LightSave::damaged);
    assert(!DesktopLight::save(folder,{0,0,true}) && GetFileAttributesW(name)==INVALID_FILE_ATTRIBUTES);
    for(int i=0;i<3;i++) {
        assert(DesktopLight::save(folder,{63,15,i==1}));
        restart(folder,i==1);
    }
    assert(DesktopLight::load(folder,"--dark",value)==LightSave::idle && value.dark && value.brightness==63);
    assert(DesktopLight::load(folder,"--light",value)==LightSave::idle && !value.dark && value.delay_min==15);
    assert(!_putenv("HC7_TEST_LIGHT="));
    assert(DesktopLight::load(nullptr,"",value)==LightSave::idle && value.dark && value.brightness==100);
    assert(!_putenv("HC7_TEST_LIGHT=1"));
    assert(DesktopLight::load(nullptr,"",value)==LightSave::idle && !value.dark);
    assert(DesktopLight::load(nullptr,"--dark",value)==LightSave::idle && value.dark);
    assert(DesktopLight::save(nullptr,{100,0,true}));
    restart(folder,false);
    // The destination allows reads but denies replacement. The previous
    // preferences must survive and the temporary file must be removed.
    auto locked=CreateFileW(name,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    assert(locked!=INVALID_HANDLE_VALUE && !DesktopLight::save(folder,{80,1,true}));
    assert(CloseHandle(locked));
    restart(folder,false);
    locked=CreateFileW(name,GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    assert(locked!=INVALID_HANDLE_VALUE && DesktopLight::load(folder,"",value)==LightSave::damaged);
    assert(CloseHandle(locked));
    uint32_t bits[]={0xfeaf0150u,LightStore::day,0};
    for(unsigned len=0;len<=9;len++) {
        FILE *f=_wfopen(name,L"wb");
        assert(f && fwrite(bits,1,len,f)==len && !fclose(f));
        auto status=DesktopLight::load(folder,"",value);
        assert(status==(len==4 || len==8?LightSave::idle:LightSave::damaged));
        assert(value.brightness==(len<4?100:80) && value.delay_min==(len<4?0:1) && value.dark==(len!=8));
        assert(DesktopLight::read(folder,value,true)==(len==8?LightSave::idle:LightSave::damaged));
    }
    assert(DesktopLight::save(folder,{63,15,true}));
    restart(folder,true);
    assert(DeleteFileW(name) && RemoveDirectoryW(folder));
    puts("PASS: native LCD file, 6 process restarts, flags, test isolation, locked destination, read error and ten lengths");
}
