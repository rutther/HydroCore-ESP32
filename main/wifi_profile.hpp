#pragma once
#include "storage.hpp"
#include "lan.hpp"
#include <string.h>
namespace hc {
// Engineering builds use unencrypted NVS. Persistence is a separate, confirmed operation.
struct SourceImage {
    uint8_t version;
    TimeSource value;
    uint8_t check[4];
    static SourceImage pack(const TimeSource &v) {
        SourceImage image={1,v,{}};
        auto sum=checksum(reinterpret_cast<const uint8_t *>(&image),1+sizeof(v));
        for(int i=0;i<4;i++) image.check[i]=uint8_t(sum>>(8*i));
        return image;
    }
    bool unpack(TimeSource &out) const {
        auto wanted=pack(value);
        if(!value.valid() || memcmp(this,&wanted,sizeof(wanted))) return false;
        out=value;
        return true;
    }
};
static_assert(sizeof(SourceImage)==22);
struct WifiImage {uint8_t bytes[4+33+64+4];};
inline bool printable(const char *s,size_t max,size_t min) {
    for(size_t n=0;n<max;n++){
        if(!s[n]) return n>=min;
        if(uint8_t(s[n])<32 || uint8_t(s[n])>126) return false;
    }
    return false;
}
inline bool usable(const WifiRequest &r){
    return r.op==Operation::join && printable(r.ssid,sizeof(r.ssid),1) && printable(r.pass,sizeof(r.pass),8);
}
inline void wipe(void *ptr,size_t n) {
    auto p=static_cast<volatile uint8_t *>(ptr);
    while(n--) *p++=0;
}
inline bool wifi_pack(const WifiRequest &v,WifiImage &image) {
    image={};
    if(!usable(v)) return false;
    memcpy(image.bytes,"NET1",4);
    memcpy(image.bytes+4,v.ssid,strlen(v.ssid));
    memcpy(image.bytes+37,v.pass,strlen(v.pass));
    uint32_t crc=checksum(image.bytes,101);
    for(int i=0;i<4;i++) image.bytes[101+i]=uint8_t(crc>>(8*i));
    return true;
}
inline bool wifi_unpack(const WifiImage &image,WifiRequest &out) {
    out={};
    WifiRequest v{};v.op=Operation::join;
    memcpy(v.ssid,image.bytes+4,33);
    memcpy(v.pass,image.bytes+37,64);
    WifiImage expected{};
    bool ok=wifi_pack(v,expected) && !memcmp(expected.bytes,image.bytes,sizeof(image.bytes));
    if(ok) out=v;
    wipe(&v,sizeof(v));wipe(&expected,sizeof(expected));
    return ok;
}
}
