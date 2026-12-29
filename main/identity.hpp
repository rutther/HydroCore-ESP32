#pragma once
#include <stdint.h>
#include <string.h>
#include "storage.hpp"
#include "characters.hpp"
namespace hc {
struct Identity {
    char title[49],location[61],code[17];
};
enum class IdentityState : uint8_t {idle,saving,ok,failed,damaged};
struct IdentityImage {
    uint8_t bytes[4+sizeof(Identity)+4];
};
using SaveIdentity=bool (*)(const Identity &);
inline bool valid_field(const char *v,size_t capacity,unsigned limit,bool required,bool latin=false) {
    size_t n=0;unsigned glyphs=0;
    bool visible=false;
    while(n<capacity && v[n]) {
        unsigned char c=v[n++];
        if(++glyphs>limit) return false;
        if(c!=' ') visible=true;
        if(c>=0xe4 && c<=0xe9 && !latin) {
            if(n+1>=capacity || (v[n]&0xc0)!=0x80 || (v[n+1]&0xc0)!=0x80) return false;
            unsigned cp=((c&15)<<12)|((v[n]&63)<<6)|(v[n+1]&63);
            if(!keyboard_glyph(cp)) return false;
            n+=2;
        } else if(!((c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || strchr(" .-_/",c))) return false;
    }
    return n<capacity && (!required || visible);
}
// For a small touch panel, spaces and Latin case alone are poor distinguishing marks.
inline bool same_label(const char *a,const char *b) {
    auto next=[](const char *&s) {
        while(*s==' ') ++s;
        unsigned char c=*s++;
        return c>='a' && c<='z'?c-32:int(c);
    };
    for(;;) {
        int x=next(a);
        if(x!=next(b)) return false;
        if(!x) return true;
    }
}
inline bool terminal_label(const char *name) {
    static constexpr const char *reserved[]={"K1","K2","K3","K4","PWM1","PWM2","DI1","DI2"};
    for(auto label:reserved) if(same_label(name,label)) return true;
    return false;
}
inline bool reserved_plan_label(const char *name) {
    if(terminal_label(name)) return true;
    const char *s=name;
    if(!strncmp(s,"计划",strlen("计划"))) s+=strlen("计划");
    else return false;
    while(*s==' ') ++s;
    if(!*s) return true;
    for(;*s;++s) if(*s!=' ' && (*s<'0' || *s>'9')) return false;
    return true;
}
inline bool valid_identity(const Identity &v) {
    return valid_field(v.title,sizeof(v.title),16,true) &&
           valid_field(v.location,sizeof(v.location),20,false) && valid_field(v.code,sizeof(v.code),16,false,true);
}
inline IdentityImage identity_record(const Identity &v) {
    IdentityImage r{};
    memcpy(r.bytes,"ID01",4);
    memcpy(r.bytes+4,&v,sizeof(v));
    auto crc=checksum(r.bytes,sizeof(v)+4);
    for(int j=0;j<4;j++) r.bytes[4+sizeof(v)+j]=uint8_t(crc>>(8*j));
    return r;
}
inline bool read_identity(const IdentityImage &r,Identity &v) {
    Identity candidate{};
    memcpy(&candidate,r.bytes+4,sizeof(v));
    auto expected=identity_record(candidate);
    if(memcmp(expected.bytes,r.bytes,sizeof(r)) || !valid_identity(candidate)) return false;
    v=candidate;return true;
}
}
