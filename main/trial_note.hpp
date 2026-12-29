#pragma once
#include "storage.hpp"
#include <string.h>

namespace hc {
// Configuration identity comes from the exact selected bytes, not a decoded
// structure (padding), or a reserialization by the next format version.
struct ConfigStamp {
    uint32_t generation=0,crc=0;
    uint8_t slot=0; // zero = no saved configuration
    uint8_t subject=0;
    uint64_t seal() const {return (uint64_t(generation)<<32)|crc;}
    static ConfigStamp read(const Saved &s,const Record &r) {
        if(s.bank<0) return {};
        return {s.generation,checksum(r.bytes,r.size()-4),uint8_t(s.bank+1),r.subject()};
    }
};
enum class Progress:uint8_t { staged,entered,manual,timeout };
enum class TrialReceipt:uint8_t { none,interrupted,manual,timeout };
enum class Transfer:uint8_t { missing,changed,verified };

// HCTU v1. This is an integrity/continuity check, not image authentication.
// The bootloader and IDF still perform their own image checks.
struct TrialNote {
    uint8_t bytes[84]{};
    static uint32_t read(const uint8_t *at) {
        uint32_t v=0;
        for(int i=0;i<4;i++) v|=uint32_t(at[i])<<(8*i);
        return v;
    }
    static void write(uint8_t *at,uint32_t value) {
        for(int i=0;i<4;i++) at[i]=uint8_t(value>>(8*i));
    }
    void mark(Progress step) {
        bytes[5]=uint8_t(step);
        write(bytes+80,checksum(bytes,80));
    }
    void stage(const uint8_t *original,const uint8_t *next,ConfigStamp stamp) {
        memcpy(bytes,"HCTU",4);bytes[4]=1;bytes[6]=stamp.slot;bytes[7]=0;
        write(bytes+8,stamp.generation);write(bytes+12,stamp.crc);
        memcpy(bytes+16,original,32);memcpy(bytes+48,next,32);
        mark(Progress::staged);
    }
    bool matches(const uint8_t *original,const uint8_t *next) const {
        return !memcmp(bytes,"HCTU",4) && bytes[4]==1 && bytes[5]<=uint8_t(Progress::timeout) &&
            bytes[6]<=2 && !bytes[7] && read(bytes+80)==checksum(bytes,80) &&
            memcmp(original,next,32) && !memcmp(bytes+16,original,32) && !memcmp(bytes+48,next,32);
    }
    Transfer enter(const uint8_t *original,const uint8_t *next,ConfigStamp after) {
        if(!matches(original,next) || bytes[5]!=uint8_t(Progress::staged)) return Transfer::missing;
        mark(Progress::entered);
        return bytes[6]==after.slot && read(bytes+8)==after.generation && read(bytes+12)==after.crc?
            Transfer::verified:Transfer::changed;
    }
    TrialReceipt result(const uint8_t *running,const uint8_t *other,bool rejected,bool aborted) const {
        if(!matches(running,other) || rejected==aborted || bytes[5]==uint8_t(Progress::staged))
            return TrialReceipt::none;
        if(rejected && bytes[5]==uint8_t(Progress::manual)) return TrialReceipt::manual;
        if(rejected && bytes[5]==uint8_t(Progress::timeout)) return TrialReceipt::timeout;
        return TrialReceipt::interrupted;
    }
};
static_assert(sizeof(TrialNote)==84);
}
