// Real archive reader with one short read at a controlled payload offset.
#include <stdio.h>
#include <errno.h>
#include <assert.h>
#include <string.h>
#include <sys/stat.h>
#include "archive.hpp"

static long stop=-1;
static unsigned failures=0;
static size_t short_read(void *buf,size_t unit,size_t n,FILE *f) {
    long pos=ftell(f);
    if(unit==1 && stop>=pos && pos>=0 && size_t(stop-pos)<n) {
        auto read=fread(buf,1,size_t(stop-pos),f);
        stop=-1;
        ++failures;
        assert(!fseek(f,0,SEEK_END) && fgetc(f)==EOF && feof(f) && !ferror(f));
        return read;
    }
    return fread(buf,unit,n,f);
}
static bool understate=false;
static int length_query(const char *path,struct stat *info) {
    int rc=stat(path,info);
    if(!rc && understate && strstr(path,"00000001.HC7")) info->st_size-=sizeof(hc::Entry);
    return rc;
}
// VFS can return an error before or after directory mutation. On FAT
// two directory entries may still reference the same cluster chain.
static int injected;
static unsigned removals;
static int publish(const char *a,const char *b) {
    if(!injected) return rename(a,b);
    if(injected==2) assert(!rename(a,b));
    errno=EIO;return -1;
}
static int unlink_probe(const char *path) {++removals;return remove(path);}
#define remove unlink_probe
#define rename publish
#define stat(path,info) length_query(path,info)
#define fread short_read
#include "archive.cpp"
#undef fread
#undef stat
#undef rename
#undef remove
using namespace hc;
static void file(const char *path,int count,int start) {
    FILE *out=fopen(path,"wb");assert(out);
    for(int k=start;k<start+count;++k) {
        Snapshot s{};
        s.sensor={Protocol::ec,10,1,0,3,10};
        s.end_ms=k*10000;s.window.start_ms=s.end_ms-10000;
        s.window.good=1;
        auto row=encode_entry({12,1704153600000LL+s.end_ms,s,TimeBasis::network});
        assert(fwrite(&row,1,sizeof row,out)==sizeof row);
    }
    assert(!fclose(out));
}
static bool receive(const Stored &,void *) {return true;}
static bool send_row(const char *,size_t,void *) {return true;}
static void same_boundary() {
    const char *path="HC7LOG/00000001.HC7";
    file(path,256,1);
    struct SampleCut { unsigned calls; Entry boundary; } cut{};
    auto f=fopen(path,"rb");
    assert(f && !fseek(f,127*128,SEEK_SET) && fread(&cut.boundary,1,128,f)==128 && !fclose(f));
    auto sink=[](const char*,size_t,void *ctx){
        auto &s=*static_cast<SampleCut*>(ctx);
        if(++s.calls==129) {
            auto p="HC7LOG/00000001.HC7";
            file(p,256,1001);
            auto out=fopen(p,"r+b");
            assert(out && !fseek(out,127*128,SEEK_SET) && fwrite(&s.boundary,1,128,out)==128 && !fclose(out));
        }
        return true;
    };
    Report r{};
    bool ok=csv(".",{},sink,&cut,r);
    printf("same boundary: success=%d callbacks=%u records=%u\n",ok,cut.calls,r.records);fflush(stdout);
    if(ok || cut.calls!=129) exit(4);
}
static void interrupted_tail() {
    auto path="HC7LOG/00000001.HC7";
    file(path,256,1);
    Report r{};
    unsigned calls=0;
    auto write=[](const char*,size_t,void *ctx) {
        if(++*static_cast<unsigned*>(ctx)==129) file("HC7LOG/00000001.HC7",256,1001);
        return true;
    };
    bool ok=csv(".",{},write,&calls,r);
    printf("changed after block 1: success=%d callbacks=%u records=%u\n",ok,calls,r.records);
    understate=true;
    auto truncated=visit(".",{},receive,nullptr,r);
    understate=false;
    printf("underreported tail: success=%d records=%u\n",truncated,r.records);
    fflush(stdout);
    if(ok || truncated || calls!=129) exit(3);
    assert(visit(".",{},receive,nullptr,r) && r.records==256 && !r.corrupt);
}
static void bad_publish() {
    unsigned unsafe=0;
    for(int mode=1; mode<=2; ++mode) for(int parts=1;parts<=2;++parts) {
        auto id=300+2*mode+parts;
        injected=mode;removals=0;
        auto r=copy_csv(".",{},id,nullptr,parts==1?200:70);
        injected=0;
        printf("publish mode=%d parts=%d remove attempts=%u residue=%d\n",mode,parts,removals,r.residue);
        assert(!r.parts && !r.rows && !r.name[0] && r.state!=FileState::done);
        if(removals || !r.residue) {++unsafe;continue;}
        assert(r.state==FileState::unconfirmed && r.uncertain_id==unsigned(id));
        char path[96];
        snprintf(path,sizeof path,"%08X%s",id,mode==1?".TMP/00000001.CSV":parts==1?".CSV":"/00000001.CSV");
        struct stat before{},after{};
        assert(!stat(path,&before) && before.st_size>0);
        assert(copy_csv(".",{},id,nullptr,200).state!=FileState::done);
        assert(copy_csv(".",{},id+10,nullptr,200).state==FileState::done);
        assert(!stat(path,&after) && after.st_size==before.st_size);
    }
    fflush(stdout);assert(!unsafe);
}
int main() {
    interrupted_tail();
    same_boundary();
    file("HC7LOG/00000001.HC7",132,1);
    file("HC7LOG/00000002.HC7",2,133);
    Report report{};
    assert(visit(".",{},receive,nullptr,report) && report.records==134 && !report.corrupt);
    unsigned bad_query=0,bad_stream=0,bad_copy=0,unexpected=0;
    const long positions[]={0,1,127,128,129,16383,16384,16512,16895};
    unsigned id=0;
    for(auto cut:positions) {
        ++id;
        stop=cut;bad_query+=visit(".",{},receive,nullptr,report);
        stop=cut;bad_stream+=csv(".",{},send_row,nullptr,report);
        stop=cut;
        auto copy=copy_csv(".",{},id,nullptr,9);
        bad_copy+=copy.state==FileState::done;
        assert(copy.state==FileState::read_failed);
        char path[32]{};
        const char *suffix[]={"",".TMP",".CSV"};
        for(auto s:suffix) {
            snprintf(path,sizeof path,"%08X%s",id,s);
            struct stat info{};
            unexpected+=!stat(path,&info);
        }
    }
    printf("Injected %u early EOFs: accepted visit %u stream %u copy %u leftover %u\n",
           failures,bad_query,bad_stream,bad_copy,unexpected);
    fflush(stdout);
    assert(failures==27 && !bad_query && !bad_stream && !bad_copy && !unexpected);
    understate=true;
    bool query=visit(".",{},receive,nullptr,report),stream=csv(".",{},send_row,nullptr,report);
    auto small=copy_csv(".",{},199,nullptr,9);
    printf("Underreported closed segment accepted: query %d stream %d copy %d rows %llu\n",
           int(query),int(stream),int(small.state==FileState::done),(unsigned long long)small.rows);
    fflush(stdout);
    assert(!query && !stream && small.state==FileState::read_failed && !small.residue);
    understate=false;
    auto retry=copy_csv(".",{},200,nullptr,9);
    assert(retry.state==FileState::done && retry.rows==134 && retry.parts==15);
    puts("PASS complete retry including a valid short sealed segment");
    bad_publish();
}
