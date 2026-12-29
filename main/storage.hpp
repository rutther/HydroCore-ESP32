#pragma once
#include "core.hpp"

namespace hc {
constexpr uint16_t labeled_version=13;
constexpr uint16_t named_version=14;
constexpr uint16_t input_version=15;
constexpr uint16_t strict_version=16;
constexpr uint16_t decimal_version=17;
constexpr uint16_t gap_version=18;
constexpr uint16_t route_version=19;
constexpr uint16_t edge_version=20;
constexpr uint16_t guard_version=21;
constexpr uint16_t current_version=guard_version;
constexpr size_t config_size = 16 + slots*8 + channels*4 + actions*4 + plans*(8+criteria*12) + 4;
constexpr size_t extended_size=config_size+actions*4;
constexpr size_t labeled_size=extended_size+channels*sizeof(Binding::name);
constexpr size_t named_size=labeled_size+plans*sizeof(Plan::name);
constexpr size_t input_size=named_size+sizeof(Config::input_name)+slots*4+plans*criteria;
constexpr size_t gap_size=input_size+plans*sizeof(Plan::gaps);
constexpr size_t route_size=gap_size+plans*sizeof(Plan::visits);
constexpr size_t edge_size=route_size+4*plans;
// Local reboot evidence belongs to the device, never to an installation backup.
struct ChannelGuard {
    uint32_t seconds[channels]{};
    bool any() const {for(auto s:seconds) if(s) return true;return false;}
};
constexpr size_t guard_size=edge_size+4*channels;
struct Record {
    uint8_t bytes[guard_size];
    // In guarded local saves the high format byte binds a review target
    // to these exact bytes. Legacy readers must treat it as a newer format.
    uint8_t subject() const {
        if(!(bytes[5]&0x80)) return 0;
        const uint8_t id=bytes[5]&127;
        return id==1 || id==2 || (id>=16 && id<24) || (id>=32 && id<34) ||
               (id>=48 && id<54) || (id>=64 && id<72) || (id>=80 && id<86)?id:0;
    }
    size_t size() const {return bytes[4]>=guard_version?guard_size:bytes[4]>=edge_version?edge_size:bytes[4]>=route_version?route_size:bytes[4]>=gap_version?gap_size:bytes[4]>=input_version?input_size:bytes[4]>=named_version?named_size:bytes[4]>=labeled_version?labeled_size:bytes[4]==12?extended_size:config_size;}
};
struct Saved {
    Config cfg;
    uint32_t generation;
    int bank;
};
uint32_t checksum(const uint8_t *data, size_t size);
uint32_t extend_checksum(uint32_t prior,const uint8_t *data,size_t size);
Record pack(const Config &cfg, uint32_t generation, const ChannelGuard *guard=nullptr,uint8_t subject=0);
ChannelGuard recovered_guard(const Record &validated);
bool unpack(const Record &record, Config &cfg, uint32_t &generation);
bool same_config(const Config &a,const Config &b);
bool recover(const Record (&banks)[2], Saved &result);
// Only slots 0/1 are candidates. Pending may reveal an interrupted save, never supplies config.
struct BootEvidence {
    const Record *pending=nullptr;
    bool io_fault=false;
    uint8_t present=0;
};
enum class Integrity { clean,review,locked };
Integrity assess(const Record (&banks)[2],const Saved &selected,BootEvidence evidence,ChannelGuard *recovery=nullptr);

constexpr int staging_slot=2;
using WriteBank = bool (*)(int, const Record &, void *);
using ReadBank = bool (*)(int, Record &, void *);
bool save_checked(Saved &current, const Config &candidate, WriteBank write, ReadBank read, void *ctx, bool *uncertain=nullptr,const ChannelGuard *guard=nullptr,const uint32_t *restore_epoch=nullptr,uint8_t subject=0,uint32_t *crc=nullptr);
}
