#pragma once
#include "volume.hpp"
#include "catalog.hpp"
#include <errno.h>

namespace hc {
// One GUI producer, one storage task. The worker owns the bytes from
// request until publication of a result. It never writes to the card.
enum class Reload {idle,scan,review,apply,installed,same,missing,io,bad,changed,conflict,restart};
struct CatalogRefresh {
    Catalog *active=nullptr;
    int state=0;
    uint8_t chunk[512]{};
    size_t length=0;
    unsigned initial=0;
    Reload step() const {return Reload(__atomic_load_n(&state,__ATOMIC_ACQUIRE));}
    bool busy() const {auto s=step();return s==Reload::scan || s==Reload::apply;}
    void post(Reload s) {__atomic_store_n(&state,int(s),__ATOMIC_RELEASE);}
    bool request() {
        if(!active || busy() || step()==Reload::review) return false;
        post(Reload::scan);return true;
    }
    bool accept() {
        if(step()!=Reload::review) return false;
        post(Reload::apply);return true;
    }
    bool dismiss() {
        if(busy()) return false;
        if(step()==Reload::review)active->reserved=false;
        post(Reload::idle);return true;
    }
    unsigned additions() const {
        auto s=step();
        return s==Reload::review || s==Reload::installed?unsigned((length-12)/323)-initial:0;
    }
    const Instrument *candidate(unsigned i) const {
        if(i>=additions()) return nullptr;
        return active->entries+initial+i;
    }
    unsigned code(unsigned i) const {
        return i<additions()?active->file.rows[initial+i].code:0;
    }
private:
    // The published prefix is immutable. Check it without ever reading
    // into a slot used by an RTU, chart, SD or HTTP reader.
    Reload scan_file(FILE *fp,size_t &consumed) {
        auto image=active->bytes();
        consumed=fread(image,1,8,fp);
        if(consumed!=8 || !image[5] || image[5]>60)return Reload::bad;
        unsigned total=image[5];
        length=12+323*total;
        bool same=total>=initial;
        const size_t boundary=8+323*(same?initial:total);
        uint32_t crc=same?0:checksum(image,8);
        for(size_t pos=8;pos<boundary;) {
            size_t n=boundary-pos;
            if(n>sizeof chunk)n=sizeof chunk;
            auto got=fread(chunk,1,n,fp);
            consumed+=got;
            if(got!=n)return Reload::bad;
            if(same && memcmp(chunk,image+pos,n)){
                crc=checksum(image,pos);
                same=false;
            }
            if(!same)crc=extend_checksum(crc,chunk,n);
            pos+=n;
        }
        // A shorter file's footer would overwrite a published record.
        uint8_t *tail=total<initial?chunk:image+boundary;
        size_t left=length-boundary;
        auto got=fread(tail,1,left+1,fp);
        consumed+=got;
        if(got!=left || !feof(fp))return Reload::bad;
        if(!same){
            uint32_t stored;
            memcpy(&stored,tail+left-4,4);
            if(memcmp(image,"HC7M\1",5) || image[6] || image[7] ||
               extend_checksum(crc,tail,left-4)!=stored)return Reload::bad;
            return Reload::conflict;
        }
        return Reload::review;
    }
public:
    void process(const char *path,bool available,FILE *(*open_read)(const char *)=nullptr) {
        auto job=step();
        if(job!=Reload::scan && job!=Reload::apply) return;
        if(active->reserved!=(job==Reload::apply)){post(Reload::conflict);return;}
        active->reserved=true;
        auto finish=[&](Reload s) {
            active->reserved=s==Reload::review;
            post(s);
        };
        if(!available || isolated()) {finish(Reload::io);return;}
        auto fp=open_read?open_read(path):fopen(path,"rb");
        if(!fp) {finish(errno==ENOENT?Reload::missing:Reload::io);return;}
        auto image=active->bytes();
        Reload result=Reload::review;
        if(job==Reload::scan) {
            initial=active->size();
            size_t consumed;
            result=scan_file(fp,consumed);
            // Preserve the original bounded scan's error precedence even
            // when the file header is wrong or the declared file is short.
            while(consumed<Catalog::capacity && !feof(fp) && !ferror(fp)){
                size_t n=Catalog::capacity-consumed;
                if(n>sizeof chunk)n=sizeof chunk;
                size_t got=fread(chunk,1,n,fp);
                consumed+=got;
                if(got!=n)break;
            }
        } else {
            for(size_t pos=0;pos<length;) {
                size_t n=length-pos;
                if(n>sizeof chunk) n=sizeof chunk;
                if(fread(chunk,1,n,fp)!=n || memcmp(chunk,image+pos,n)) {result=Reload::changed;break;}
                pos+=n;
            }
            if(result==Reload::review && fgetc(fp)!=EOF) result=Reload::changed;
        }
        bool ok=!ferror(fp);
        bool oversized=job==Reload::scan && !feof(fp);
        if(fclose(fp) || !ok || isolated()) {finish(Reload::io);return;}
        if(oversized){finish(Reload::bad);return;}
        if(!active->started || active->broken){finish(Reload::restart);return;}
        if(result!=Reload::review){finish(result);return;}
        if(initial!=active->size()) {finish(Reload::changed);return;}
        auto r=active->stage(image,length,false,job==Reload::apply);
        switch(r) {
        case CatalogResult::invalid:finish(Reload::bad);break;
        case CatalogResult::unchanged:finish(Reload::same);break;
        case CatalogResult::conflict:finish(Reload::conflict);break;
        case CatalogResult::restart:finish(Reload::restart);break;
        case CatalogResult::additions:finish(job==Reload::scan?Reload::review:Reload::installed);break;
        }
    }
};
inline CatalogRefresh *catalog_refresh=nullptr;
}
