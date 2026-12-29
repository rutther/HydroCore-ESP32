#pragma once
#include "volume.hpp"
#include "identity.hpp"
#include <stdio.h>
#include <math.h>

namespace hc {
// HC7M v1 on-card bytes. Keep unused slots and padding verbatim for prefix
// comparison. No unaligned numeric loads, including on the 323-byte stride.
struct RegisterImage {
    uint8_t offset,type,scale[4],bias[4];
    char key[17],title[16],unit[13];
};
struct InstrumentImage {
    uint8_t code,fc,order,count,first[2];
    char vendor[37],model[37],name[19];
    RegisterImage fields[4];
};
static_assert(sizeof(RegisterImage)==56 && sizeof(InstrumentImage)==323 && alignof(InstrumentImage)==1);
struct RegisterValue {
    uint8_t offset,type;
    float scale,bias;
    const char *key,*title,*unit;
    float read(const uint8_t *data,unsigned order) const {
        auto p=data+2*offset;
        unsigned n=type>=2?4:2;
        unsigned swap=(order>=2?1:0)|(n==4 && (order&1)?2:0);
        uint32_t bits=0;
        for(unsigned i=0;i<n;i++) bits=bits*256+p[i^swap];
        float raw;
        if(type==2) memcpy(&raw,&bits,4);
        else if(type==1) raw=int16_t(bits);
        else if(type==4) raw=int32_t(bits);
        else raw=float(bits);
        return raw*scale+bias;
    }
};
struct Instrument {
    Map map{};
    const char *vendor=nullptr,*model=nullptr,*name=nullptr;
    uint8_t fc=0,order=0,words=0;
    uint32_t identity=0;
    RegisterValue fields[4]{};
private:
    friend struct Catalog;
    template<size_t N> static bool read_text(const char *&out,const char (&src)[N],int max,bool required=true) {
        out=src;
        auto nul=(const char*)memchr(out,0,N);
        if(!nul) return false;
        for(auto p=nul;p<out+N;++p) if(*p) return false;
        if(!required) {
            // Keep the wider symbol set local to engineering units.
            char filtered[N]{};int j=0;
            for(const char *p=out;p<nul;) {
                bool special=false;
                static constexpr const char *symbols[]={"%","°","Ω","·","μ","³","²","℃"};
                for(auto s:symbols) if(!strncmp(p,s,strlen(s))) {
                    filtered[j++]='U';p+=strlen(s);special=true;break;
                }
                if(!special) filtered[j++]=*p++;
            }
            return !out[0] || valid_field(filtered,N,max,true);
        }
        return valid_field(out,N,max,true);
    }
    bool load(const InstrumentImage &b) {
        fc=b.fc;order=b.order;map.count=b.count;map.first=uint16_t(b.first[0]|(b.first[1]<<8));words=0;
        if((fc!=3 && fc!=4) || order>3 || !map.count || map.count>4 ||
           !read_text(vendor,b.vendor,12) || !read_text(model,b.model,12) || !read_text(name,b.name,6)) return false;
        map.name=name;
        unsigned used=0;
        for(int k=0;k<map.count;k++) {
            const auto &p=b.fields[k];
            auto &f=fields[k];
            f.offset=p.offset;f.type=p.type;
            memcpy(&f.scale,p.scale,4);memcpy(&f.bias,p.bias,4);
            unsigned end=f.offset+(f.type>=2?2:1);
            if(end>10 || end+map.first>65536 || f.type>4 || !isfinite(f.scale) || !f.scale || !isfinite(f.bias) ||
               !read_text(f.key,p.key,16) || !read_text(f.title,p.title,5) || !read_text(f.unit,p.unit,8,false)) return false;
            unsigned mask=((f.type>=2?3:1)<<f.offset);
            if(mask&used) return false;
            used|=mask;
            for(const char *q=f.key;*q;q++) if(!((*q>='A' && *q<='Z') || (*q>='a' && *q<='z') ||
                (*q>='0' && *q<='9' && q!=f.key) || *q=='_')) return false;
            for(int j=0;j<k;j++) if(!strcmp(fields[j].key,f.key)) return false;
            if(words<end) words=end;
            map.field[k]={f.key,f.title,f.unit};
        }
        identity=checksum(reinterpret_cast<const uint8_t*>(&b),sizeof b);
        return identity!=0;
    }
};
enum class CatalogResult {unchanged, additions, invalid, conflict, restart};

struct Catalog {
    static constexpr size_t capacity=13+323*60;
    // Strings refer to this catalog's own records, never the caller's input.
    Catalog()=default;
    Catalog(const Catalog&)=delete;
    Catalog &operator=(const Catalog&)=delete;
    Instrument entries[60]{};
    bool broken=false; // Set only during boot, before readers exist.
private:
    uint32_t index[64]{},published=0;
    friend struct CatalogRefresh;
    struct File {
        uint8_t header[8];
        InstrumentImage rows[60];
        uint8_t end[5]; // maximum-size trailer and a trailing-byte probe
    } file{};
    static_assert(sizeof(File)==capacity);
    uint8_t *bytes() {return reinterpret_cast<uint8_t*>(&file);}
    bool reserved=false;
    bool started=false;
    static bool valid_file(const uint8_t *src,size_t n) {
        if(!src || n<12 || memcmp(src,"HC7M\1",5) || src[6] || src[7] ||
           !src[5] || src[5]>60 || n!=12u+323u*src[5]) return false;
        uint32_t tail;memcpy(&tail,src+n-4,4);
        return checksum(src,n-4)==tail;
    }
    static bool unambiguous(const Instrument &d,const uint8_t *b) {
        if(same_label(d.vendor,"Lanchang") &&
           (same_label(d.model,"lanchang_ph") || same_label(d.model,"lanchang_ec"))) return false;
        for(unsigned i=0;i<d.map.count;i++) for(unsigned j=0;j<i;j++)
            if(same_label(d.fields[i].title,d.fields[j].title)) return false;
        for(unsigned i=99+56*d.map.count;i<323;i++) if(b[i]) return false;
        return true;
    }
    // Exactly one writer. The input is a private, stable byte buffer. Existing
    // records must be a byte-exact prefix, including the ID, not just a CRC.
    CatalogResult stage(const uint8_t *src,size_t n,bool boot,bool publish) {
        if(broken) return CatalogResult::restart;
        if(!valid_file(src,n)) return CatalogResult::invalid;
        unsigned base=size(),total=src[5];
        auto &originals=file.rows;
        if(total<base || memcmp(originals,src+8,323*base)) return CatalogResult::conflict;
        if(total==base) return CatalogResult::unchanged;
        bool seen[64]{};
        for(unsigned i=0;i<base;i++) seen[originals[i].code]=true;
        for(unsigned i=base;i<total;i++) {
            auto b=src+8+323*i;
            auto code=*b;
            auto &item=entries[i];
            item=Instrument{};
            if(code<4 || code>=64 || seen[code]) return CatalogResult::invalid;
            // Only unpublished rows may be overwritten by preview or retry.
            if(src!=bytes())memcpy(&originals[i],b,sizeof originals[i]);
            if(!item.load(originals[i])) return CatalogResult::invalid;
            seen[code]=true;
            // Legacy libraries must still open. Apply stricter name checks to additions only.
            if(!boot && !unambiguous(item,b)) return CatalogResult::conflict;
            for(unsigned j=0;j<i;j++) {
                auto &other=entries[j];
                bool duplicate=boot?(!strcmp(other.vendor,item.vendor) && !strcmp(other.model,item.model)):
                    (same_label(other.vendor,item.vendor) && same_label(other.model,item.model));
                if(duplicate) return CatalogResult::conflict;
            }
        }
        if(isolated()) return CatalogResult::invalid;
        if(publish) {
            for(unsigned i=base;i<total;i++) {
                __atomic_store_n(index+originals[i].code,i+1,__ATOMIC_RELAXED);
            }
            __atomic_store_n(&published,total,__ATOMIC_RELEASE);
        }
        return CatalogResult::additions;
    }
public:
    unsigned size() const {return __atomic_load_n(&published,__ATOMIC_ACQUIRE);}
    const Instrument *get(unsigned code,unsigned published_limit=60) const {
        if(code>=64 || broken) return nullptr;
        auto limit=size();
        auto slot=__atomic_load_n(index+code,__ATOMIC_RELAXED);
        return slot && slot<=limit && slot<=published_limit?entries+slot-1:nullptr;
    }
    bool load(const uint8_t *src,size_t n) {
        if(started) return false;
        started=true;
        broken=stage(src,n,true,true)!=CatalogResult::additions;
        return !broken;
    }
    void read(FILE *f,uint8_t *buf=nullptr) {
        if(started) {if(f) fclose(f);return;}
        if(!f) {broken=isolated();started=true;return;}
        if(!buf)buf=bytes();
        auto n=fread(buf,1,capacity,f);
        bool ok=!ferror(f) && feof(f);
        if(fclose(f) || !ok || isolated()) {broken=true;started=true;return;}
        load(buf,n);
    }
    CatalogResult preview(const uint8_t *src,size_t n) {
        if(reserved)return CatalogResult::conflict;
        return started?stage(src,n,false,false):CatalogResult::restart;
    }
    CatalogResult append(const uint8_t *src,size_t n) {
        if(reserved)return CatalogResult::conflict;
        return started?stage(src,n,false,true):CatalogResult::restart;
    }
};
inline const Catalog *catalog=nullptr;
inline const Instrument *instrument(Protocol p) {
    return catalog?catalog->get(unsigned(p)):nullptr;
}
inline uint32_t model_stamp(Protocol p) {auto d=instrument(p);return d?d->identity:0;}
inline unsigned function_code(Protocol p) {auto d=instrument(p);return d?d->fc:3;}
inline const char *vendor_of(Protocol p) {
    if(auto d=instrument(p)) return d->vendor;
    return p==Protocol::corrosion?"Huchen":"Lanchang";
}
inline const char *model_of(Protocol p) {
    if(auto d=instrument(p)) return d->model;
    return p==Protocol::ph?"lanchang_ph":p==Protocol::ec?"lanchang_ec":"lanchang_cr_huchen";
}
}
