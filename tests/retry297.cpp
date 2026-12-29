// Windows only. Every run uses a new private directory and a three-window journal.
#include "archive.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <assert.h>
#define WIN32_LEAN_AND_MEAN
#include "host_cleanup.hpp"
#include <direct.h>
using namespace hc;
static unsigned calls,mode;
static HANDLE held,worker;
static char temp_name[128];
static DWORD WINAPI release_reader(void*) {
    Sleep(8);
    assert(CloseHandle(held));
    return 0;
}
static CopySpace second_low() {
    if(++calls==1)return CopySpace::ready;
    assert(calls==2);
    if(mode) {
        held=CreateFileA(temp_name,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                         OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        assert(held!=INVALID_HANDLE_VALUE);
        if(mode<=2) {
            worker=CreateThread(nullptr,0,release_reader,nullptr,0,nullptr);
            assert(worker);
        }
    }
    return CopySpace::low;
}
static void replacement() {
    const char *file="same.csv";
    auto write=[&](char ch) {
        FILE *f=fopen(file,"wb");assert(f && fputc(ch,f)==ch && !fclose(f));
    };
    auto read=[](const char *path,char ch) {
        FILE *f=fopen(path,"rb");assert(f && fgetc(f)==ch && fgetc(f)==EOF && !fclose(f));
    };
    write('A');
    unsigned budget=5;
    auto valid=[](){return true;};
    auto moved=[&](){
        assert(!rename(file,"old.csv"));
        write('B');
        _doserrno=ERROR_SHARING_VIOLATION;
        return false;
    };
    assert(!host_cleanup::discard(file,false,budget,moved,valid) && budget==4);
    read(file,'B');read("old.csv",'A');
    auto busy=[](){_doserrno=ERROR_SHARING_VIOLATION;return false;};
    unsigned calls=0;
    auto lost=[&calls](){return ++calls<3;};
    assert(!host_cleanup::discard(file,false,budget,busy,lost) && budget==3);
    read(file,'B');
    auto denied=[](){_doserrno=ERROR_ACCESS_DENIED;return false;};
    assert(!host_cleanup::discard(file,false,budget,denied,valid) && budget==3);
    read(file,'B');
    assert(!_mkdir("same.TMP"));
    auto changed=[](){
        assert(!rename("same.TMP","first.TMP"));
        assert(!_mkdir("same.TMP"));
        _doserrno=ERROR_SHARING_VIOLATION;
        return false;
    };
    assert(!host_cleanup::discard("same.TMP",true,budget,changed,valid) && budget==2);
    const char *dirs[]={"same.TMP","first.TMP"};for(auto p:dirs)assert(GetFileAttributesA(p)!=INVALID_FILE_ATTRIBUTES);
    puts("PASS replacement file and directory retained, cancellation and denial stop the retry");
}
int main(int argc,char **argv) {
    assert(argc==3);
    replacement();
    mode=unsigned(atoi(argv[1]));
    int n=atoi(argv[2]);
    assert(mode<=4 && n>0 && n<=8192);
    unsigned failed=0,residue=0,other=0;
    assert(!_mkdir("hc7-retry"));
    Snapshot sample{};
    sample.sensor={Protocol::ph,12,3,0,3,10};sample.end_ms=10000;
    Sample s{};s.status=Status::valid;s.values[0]=6.5f;s.values[1]=26;
    sample.window.add(s,3);
    Journal log;
    for(unsigned i=0;i<3;++i)assert(log.append("hc7-retry",17+i,sample,1766400000000LL+10000*i));
    for(unsigned i=0;i<unsigned(n);i++){
        calls=0;
        unsigned id=126+i;
        snprintf(temp_name,sizeof(temp_name),"hc7-retry/%08X.TMP%s",id,mode%2?"/00000001.CSV":"");
        auto low=copy_csv("hc7-retry",{},id,second_low,3);
        assert(calls==2 && low.state==FileState::low_space && !low.parts);
        if(mode && mode<=2) {
            assert(WaitForSingleObject(worker,10000)==WAIT_OBJECT_0);
            assert(CloseHandle(worker));
        } else if(mode)assert(CloseHandle(held));
        auto res=copy_csv("hc7-retry",{},id,nullptr,3);
        if(low.residue)++residue;
        if(res.state!=FileState::done) {
            if(!low.residue)++other;
            if(failed<2)printf("id=%u low.residue=%u retry.state=%u uncertain=%u errno=%d winerr=%lu\n",id,
                unsigned(low.residue),unsigned(res.state),unsigned(res.residue),errno,(unsigned long)GetLastError());
            failed++;
        } else {
            assert(res.parts==3 && res.rows==6 && res.report.records==3 && !res.residue);
            char name[128];
            snprintf(name,sizeof(name),"hc7-retry/%08X",id);
            assert(GetFileAttributesA(name)!=INVALID_FILE_ATTRIBUTES);
            assert(copy_csv("hc7-retry",{},id,nullptr,3).state==FileState::failed);
        }
    }
    printf("mode=%u cases=%d residue=%u retry-fail=%u clean-fail=%u\n",mode,n,residue,failed,other);
    return mode>=3 ? (failed==unsigned(n) && residue==unsigned(n) && !other?0:2) : int(failed!=0 || residue!=0);
}
