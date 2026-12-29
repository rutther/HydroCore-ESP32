// Compile the actual private reader in a scratch tree and observe only bitmap allocations.
#include "archive.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif
static unsigned requests,returned;
static bool denied;
static void *bitmap_probe(size_t n,size_t size){
    if(n*size==8192) {
        ++requests;
        if(denied)return nullptr;
        ++returned;
    }
    return calloc(n,size);
}
#define calloc bitmap_probe
#include "archive.cpp"
#undef calloc
using namespace hc;
struct Sequence {
    unsigned next=0,total,offset;
    static bool consume(const Stored &s,void *arg){
        auto &self=*static_cast<Sequence*>(arg);
        assert(s.session==self.offset+1+self.next);
        assert(++self.next<=self.total);
        return true;
    }
};
static void make_dir(const char *name){
#ifdef _WIN32
    assert(!_mkdir(name));
#else
    assert(!mkdir(name,0755));
#endif
}
int main(){
    const unsigned counts[]={0,1,17,63,64,65,66,127,128,129,257};
    const unsigned offsets[]={0,65000,65535,UINT32_MAX-257};
    Snapshot s{};s.sensor={Protocol::ph,12,3,0,3,10};s.end_ms=10000;
    Sample m{};m.status=Status::valid;m.values[0]=6.5f;m.values[1]=26;
    s.window.add(m,3);
    unsigned scans=0;
    for(auto count:counts) for(auto offset:offsets) {
        char root[40],path[128];
        snprintf(root,sizeof(root),"d%u-%x",count,offset);
        make_dir(root);snprintf(path,sizeof(path),"%s/HC7LOG",root);make_dir(path);
        for(unsigned i=count;i>0;--i) {
            unsigned id=i+offset;
            snprintf(path,sizeof(path),"%s/HC7LOG/%08X.HC7",root,id);
            FILE *f=fopen(path,"wb");assert(f);
            auto e=encode_entry({id,1766361600000LL+i,s});
            assert(fwrite(&e,sizeof(e),1,f)==1 && !fclose(f));
        }
        for(unsigned mode=0;mode<2;++mode) {
            denied=mode;requests=returned=0;
            Sequence seq{0,count,offset};
            Report r{};
            assert(visit(root,{},Sequence::consume,&seq,r));
            assert(seq.next==count && r.records==count && !r.corrupt && !r.undated);
            assert(returned==unsigned(!denied)*requests);
#ifdef OLD_DIR
            assert(requests==1);
#else
            assert(requests==unsigned(count>64 && offset+count<Directory::limit));
#endif
            ++scans;
        }
    }
    printf("PASS: %u full scans, 64/65, descending ids, three batches, sparse and maximum ids, bitmap denial\n",scans);
}