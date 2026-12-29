#pragma once
#include "volume.hpp"
#include "storage.hpp"
#include <stdio.h>
#include <string.h>

namespace hc {
struct Emblem {
    uint32_t tag;
    alignas(4) uint16_t pixels[32*32];
    uint32_t crc;
    void seal() {
        tag=0x31474348;
        crc=checksum(reinterpret_cast<const uint8_t*>(pixels),sizeof(pixels));
    }
    bool valid() const {
        return tag==0x31474348 && crc==checksum(reinterpret_cast<const uint8_t*>(pixels),sizeof(pixels));
    }
};
static_assert(sizeof(Emblem)==2056);
enum class EmblemStep { idle, read, save, remove, preview, absent, invalid, done, error };
constexpr const char *emblem_names[]={"LOGO.BMP","LOGO2.BMP","LOGO3.BMP"};
struct EmblemBox {
    Emblem original, candidate, verified;
    Emblem thumbnails[3];
    EmblemStep status[3];
    bool damaged;
    int handoff;
    EmblemStep step() const {return EmblemStep(__atomic_load_n(&handoff,__ATOMIC_ACQUIRE));}
    void post(EmblemStep step) {__atomic_store_n(&handoff,int(step),__ATOMIC_RELEASE);}
    static bool decode(FILE *file,Emblem &dest) {
        uint8_t header[54],row[96];
        if(fread(header,1,54,file)!=54) return false;
        auto le=[&](int i){return uint32_t(header[i])|(uint32_t(header[i+1])<<8)|
                (uint32_t(header[i+2])<<16)|(uint32_t(header[i+3])<<24);};
        if(header[0]!='B'||header[1]!='M'||le(2)!=3126||le(10)!=54||le(14)!=40||
           le(18)!=32||(le(22)!=32 && le(22)!=uint32_t(-32))||le(26)!=0x00180001||
           le(30)!=0||(le(34)!=0 && le(34)!=3072)) return false;
        for(int y=0;y<32;y++) {
            if(fread(row,1,sizeof(row),file)!=sizeof(row)) return false;
            auto *out=dest.pixels+(le(22)==32?31-y:y)*32;
            for(int x=0;x<32;x++) {
                auto *b=row+x*3;
                out[x]=((b[2]>>3)<<11)|((b[1]>>2)<<5)|(b[0]>>3);
            }
        }
        if(fgetc(file)!=EOF || ferror(file)) return false;
        dest.seal();return true;
    }
    // One GUI producer, one background consumer. No shared frame is mutated by the worker.
    void process(const char *root,bool (*write)(const Emblem *,Emblem &),FILE *(*open_slot)(int)=nullptr) {
        auto task=step();
        if(task==EmblemStep::read) {
            auto failed=[&](){
                for(auto &s:status) s=EmblemStep::error;
                post(EmblemStep::error);
            };
            for(int i=0;i<3;i++) {
                if(isolated()) {failed();return;}
                char name[80];
                snprintf(name,sizeof(name),"%s/%s",root,emblem_names[i]);
                auto file=open_slot?open_slot(i):fopen(name,"rb");
                if(!file) {status[i]=EmblemStep::absent;continue;}
                status[i]=decode(file,thumbnails[i])?EmblemStep::preview:EmblemStep::invalid;
                if(fclose(file) || isolated()) {failed();return;}
            }
            if(isolated()) failed();
            else post(EmblemStep::preview);
        } else if(task==EmblemStep::save || task==EmblemStep::remove) {
            auto value=task==EmblemStep::save?&candidate:nullptr;
            bool ok=(!value || (!isolated() && value->valid())) && write(value,verified);
            if(ok && value) ok=!memcmp(value,&verified,sizeof(Emblem));
            post(ok?EmblemStep::done:EmblemStep::error);
        }
    }
};
inline EmblemBox *emblems;
}
