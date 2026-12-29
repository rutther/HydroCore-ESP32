// Windows harness for the single-writer/multiple-reader P4 model.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <assert.h>
#include "catalog_refresh.hpp"
using namespace hc;
static Catalog lib;
static CatalogRefresh worker;
static uint8_t raw[Catalog::capacity];
struct Reader {int phase=0; unsigned checks=0;};
static DWORD WINAPI reader(void *arg) {
    auto &r=*static_cast<Reader*>(arg);
    auto initial=lib.get(8);
    assert(initial && !strcmp(initial->model,"PT-01"));
    __atomic_store_n(&r.phase,1,__ATOMIC_RELEASE);
    for(;;) {
        auto n=lib.size();
        assert(n==2 || n==60);
        for(unsigned id=4;id<64;id++) {
            auto p=lib.get(id);
            if(!p) {assert(n==2 && id!=8 && id!=9);continue;}
            assert(p->map.name==p->name && p->map.field[0].key==p->fields[0].key && p->identity);
            if(id==8) assert(initial==p && !strcmp(p->fields[1].unit,"°C"));
            else if(id!=9) {
                char want[10];snprintf(want,sizeof want,"T-%u",id);
                assert(!strcmp(p->model,want) && p->fc==4 && p->words==2);
            }
        }
        ++r.checks;
        if(n==60) return 0;
        SwitchToThread();
    }
}
int main() {
    lib.read(fopen("HC7MAP.BIN","rb"),raw);
    // The caller can immediately recycle both boot and reload staging.
    memset(raw,0x55,sizeof raw);
    auto fixed=lib.get(8);
    assert(fixed && !strcmp(fixed->vendor,"演练设备") && !strcmp(fixed->map.name,"压力表"));
    const char *unit=fixed->fields[1].unit;
    worker.active=&lib;
    HANDLE threads[4];Reader readers[4];
    for(unsigned i=0;i<4;i++) {
        threads[i]=CreateThread(nullptr,0,reader,&readers[i],0,nullptr);
        assert(threads[i]);
        while(!__atomic_load_n(&readers[i].phase,__ATOMIC_ACQUIRE)) Sleep(1);
    }
    for(int i=0;i<32;i++) {
        assert(worker.request());
        worker.process("FULL.BIN",true);
        assert(worker.step()==Reload::review);
        assert(lib.preview(raw,sizeof raw)==CatalogResult::conflict);
        assert(lib.append(raw,sizeof raw)==CatalogResult::conflict);
        assert(!strcmp(worker.candidate(57)->model,"T-63"));
        assert(worker.accept());
        worker.process(i<31?"HC7MAP.BIN":"FULL.BIN",true);
        assert(worker.step()==(i<31?Reload::changed:Reload::installed));
    }
    assert(WaitForMultipleObjects(4,threads,TRUE,10000)==WAIT_OBJECT_0);
    assert(worker.dismiss());
    memset(worker.chunk,0x55,sizeof worker.chunk);
    assert(fixed==lib.get(8) && unit==fixed->fields[1].unit && !strcmp(unit,"°C"));
    for(unsigned id=4;id<64;id++){
        auto d=lib.get(id);
        assert(d && d->map.name==d->name);
        if(id==9)assert(!strcmp(d->fields[0].unit,"L/min"));
        else {
            assert(!strcmp(d->fields[0].key,"pressure") && !strcmp(d->map.field[1].title,"温度"));
            assert(!strcmp(d->name,"压力表") && !strcmp(d->fields[1].unit,"°C"));
            if(id!=8){
                char model[12],vendor[12];
                snprintf(model,sizeof model,"T-%u",id);
                snprintf(vendor,sizeof vendor,"B%u",id/6);
                assert(!strcmp(d->model,model) && !strcmp(d->vendor,vendor));
            }
        }
    }
    unsigned sum=0;
    for(unsigned i=0;i<4;i++) {CloseHandle(threads[i]);sum+=readers[i].checks;}
    printf("PASS: 4 concurrent readers, 31 refused replacements, 1 append, %u scans, %zu bytes including staging\n",sum,sizeof lib+sizeof worker);
}
