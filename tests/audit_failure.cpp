// Host-only short writes to the aligned decision log. No control actions.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <stdio.h>
#include <assert.h>
#include <string.h>
#include "archive.hpp"
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
static unsigned fail_sync;
static int sync_test(int fd) {
    if(fail_sync && !--fail_sync) return -1;
#ifdef _WIN32
    return _commit(fd);
#else
    return fsync(fd);
#endif
}
#ifdef _WIN32
#define _commit sync_test
#else
#define fsync sync_test
#endif
static unsigned target,blocks,cuts;
static size_t bytes;
static size_t writes(const void *buf,size_t unit,size_t count,FILE *f){
    if(unit==1 && count==512) ++blocks;
    if(blocks==target && cuts && unit==1 && count<=512) {
        --cuts;
        const auto n=count==512?bytes:count/2;
        assert(fwrite(buf,1,n,f)==n);
        return n;
    }
    return fwrite(buf,unit,count,f);
}
#define fwrite writes
#include "journal.cpp"
#undef fwrite
using namespace hc;
static const char *path="HC7LOG/DECISION.BIN";
static void sync_failure(bool first) {
    AuditWriter w;
    PastDecisions past{};
    DecisionLog ring{};
    LogItem v{1000,Decision::interlock,1,1,{1,-1},false,Pause::active,Load::pump,0,0,1},next{};
    assert(w.recover(".",past,0));
    if(!first) {
        ring.add(v);
        assert(w.take(ring,next,true) && w.append(next,1));
        v.ms+=1000;
    }
    fail_sync=first?2:1;
    ring.add(v);
    assert(w.take(ring,next,true) && !w.append(next,2) && w.lost()==1);
    assert(w.recover(".",past,60003) && w.ready());
    fprintf(stderr,"sync fault first=%d visible=%d unconfirmed=%llu\n",first,past.history.used,(unsigned long long)w.lost());
    assert(w.lost()==1 && !w.take(ring,next,true));
    v.ms+=1000;
    ring.add(v);
    assert(w.take(ring,next,true) && w.append(next,60004) && w.lost()==1);
    AuditFile check;
    assert(check.load(".",past) && past.history.used==int(ring.produced));
    assert(past.history.at(0).ms==v.ms && past.history.at(1).ms==v.ms-1000);
    assert(!remove(path));
}
static void run(unsigned slot,size_t prefix,unsigned interruptions,unsigned foreign=0){
    target=slot;blocks=0;cuts=interruptions;bytes=prefix;
    AuditWriter w;
    PastDecisions past{};
    DecisionLog ring{};
    LogItem item{1000,Decision::interlock,1,1,{1,-1},false,Pause::active,Load::pump,0,0,1},next{};
    assert(w.recover(".",past,0));
    if(slot==3) {
        ring.add(item);
        assert(w.take(ring,next,true) && w.append(next,1));
        item.ms+=1000;
    }
    ring.add(item);
    assert(w.take(ring,next,true) && !w.append(next,5));
    assert(w.accounted()+1==ring.produced);
    if(foreign) {
        auto f=fopen(path,"rb+");assert(f);
        if(foreign==1) assert(!fseek(f,(slot-1)*512,SEEK_SET) && fputc(255,f)!=EOF);
        else if(foreign==2) assert(!fseek(f,0,SEEK_END) && fputc(122,f)!=EOF);
        else {
            assert(slot==2);
            uint8_t header[512]{};
            assert(fread(header,1,512,f)==512);
            header[155]=17;
            put(header+508,checksum(header,508));
            assert(!fseek(f,0,SEEK_SET) && fwrite(header,1,512,f)==512);
        }
        uint8_t before[1024]{},after[1024]{};
        assert(!fseek(f,0,SEEK_SET));
        const auto length=fread(before,1,sizeof(before),f);
        assert(length==(slot-1)*512+prefix+size_t(foreign==2) && !fclose(f));
        assert(!w.recover(".",past,60005));
        assert(!w.recover(".",past,120005));
        assert(w.accounted()+1==ring.produced && !w.ready());
        f=fopen(path,"rb");
        assert(f && fread(after,1,sizeof(after),f)==length && !memcmp(before,after,length) && !fclose(f));
    } else {
        AuditFile fresh;
        if(slot<3 && prefix) assert(!fresh.load(".",past));
        if(interruptions>1) assert(!w.recover(".",past,60005));
        assert(w.recover(".",past,120005));
        if(w.take(ring,next,true)) assert(w.append(next,120006));
        assert(w.ready() && w.accounted()==ring.produced && !w.lost());
        item.ms+=1000;ring.add(item);
        assert(w.take(ring,next,true) && w.append(next,120100));
        assert(fresh.load(".",past) && !past.damaged && past.history.used==int(ring.produced));
        for(int i=0;i<past.history.used;++i)
            assert(past.history.at(i).ms==item.ms-i*1000 && past.history.at(i).batch==1);
    }
    assert(!remove(path));
}
int main(int argc,char **argv){
    sync_failure(true);
    sync_failure(false);
    const bool full=argc==2 && !strcmp(argv[1],"--all");
    unsigned tested=0;
    for(unsigned slot=1;slot<=3;++slot)
        for(size_t n=0;n<512;++n) {
            if(!full && n>1 && n!=37 && n!=128 && n!=255 && n<508) continue;
            run(slot,n,1);
            ++tested;
        }
    for(unsigned slot=1;slot<=2;++slot) {
        run(slot,37,2);
        run(slot,37,1,1);
        run(slot,37,1,2);
    }
    run(2,37,1,3);
    printf("PASS: %u short audit writes, repeated interruption, changed prefix/size/header and fresh reader\n",tested);
}
