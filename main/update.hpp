#pragma once
#include <stdint.h>
#include <string.h>

namespace hc {
enum class Install : uint8_t { idle, checking, preview, writing, staged, restarting, missing, invalid,
    version, changed, io, signature, partition, uncertain, storage, sharing, busy, plans, pause, locked, power, note };
enum class Request : uint8_t { inspect, install, close, restart, retry_media, acknowledge };
struct RestartReceipt {
    uint32_t missed,unconfirmed;
    uint64_t decisions;
    uint8_t medium;
    bool matches(const RestartReceipt &r) const {
        return missed==r.missed && unconfirmed==r.unconfirmed &&
            decisions==r.decisions && medium==r.medium;
    }
};
using UpdateChoice=bool(*)(Request,const RestartReceipt &);
void update_listener(UpdateChoice fn);
struct Update {
    Install state;
    char version[16];
    unsigned progress;
    bool allows(Request request,bool queued=false,bool risk=false) const {
        switch(request) {
        case Request::inspect: return state==Install::idle;
        case Request::install: return state==Install::preview;
        case Request::close: return state==Install::preview || (state>=Install::missing && state!=Install::uncertain);
        case Request::retry_media:return state==Install::staged && queued;
        case Request::acknowledge:return state==Install::staged && !queued && risk;
        case Request::restart:return state==Install::staged && !queued && !risk;
        }
        return false;
    }
};
// Only canonical x.y.z. Read metadata as untrusted fixed-size bytes, never a C string from SD.
inline uint64_t release_id(const char *s,size_t limit) {
    uint64_t id=0;size_t pos=0;
    for(int n=0;n<3;n++) {
        size_t start=pos;
        unsigned v=0;
        while(pos<limit && s[pos]>='0' && s[pos]<='9') {
            if(pos-start>=4 || (pos>start && s[start]=='0')) return 0;
            v=10*v+s[pos++]-'0';
        }
        if(pos==start || pos>=limit || s[pos++]!=(n==2?0:'.')) return 0;
        id=10000*id+v;
    }
    return id;
}
struct Candidate {
    // esp_image_header_t + esp_image_segment_header_t + esp_app_desc_t
    uint8_t prefix[288];
    size_t bytes;
    static constexpr size_t capacity=12U*1024*1024;
    const char *version() const {return reinterpret_cast<const char *>(prefix+48);}
    Install inspect(const char *current,const uint8_t *running_hash) const {
        if(bytes<8192 || bytes>capacity || bytes%4096 || prefix[0]!=0xe9 || !prefix[1] || prefix[1]>16 ||
           prefix[12]!=0x12 || prefix[13]!=0 || memcmp(prefix+32,"\x32\x54\xcd\xab",4) ||
           memcmp(prefix+80,"hydrocore_7b",sizeof("hydrocore_7b"))) return Install::invalid;
        uint64_t version_now=release_id(current,33);
        if(!version_now || release_id(version(),32)<=version_now || !memcmp(prefix+176,running_hash,32))
            return Install::version;
        return Install::preview;
    }
    bool matches(const Candidate &other) const {
        return bytes==other.bytes && !memcmp(prefix,other.prefix,sizeof(prefix));
    }
};
// The reopened file is positioned immediately after prefix. Only finish() can activate the slot.
// It must verify the complete signature, read back the descriptor and recheck the interlocks.
template<class Input,class Sink>
Install transfer(const Candidate &preview,const Candidate &file,Input &input,Sink &slot,uint8_t *buf,size_t block) {
    if(!block || !buf || !preview.matches(file) || file.bytes<8192 || file.bytes>Candidate::capacity || file.bytes%4096)
        return Install::changed;
    if(!slot.start(file.bytes)) return Install::partition;
    if(!slot.write(file.prefix,sizeof(file.prefix))) {slot.abort();return Install::io;}
    size_t used=sizeof(file.prefix);
    while(used<file.bytes) {
        size_t amount=file.bytes-used;
        if(amount>block) amount=block;
        if(!input.read(buf,amount) || !slot.write(buf,amount)) {slot.abort();return Install::io;}
        used+=amount;
        slot.progress(unsigned(used*99/file.bytes));
    }
    auto tail=input.end_result();
    if(tail!=Install::idle) {slot.abort();return tail;}
    return slot.finish(file);
}
}
