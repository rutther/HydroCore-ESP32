#include "compact.hpp"
#include "storage.hpp"
#include "order.hpp"
#include "journal.hpp"
#include "catalog.hpp"
#include <string.h>

namespace hc {
namespace {
struct CrcTable {
    uint32_t entry[4][256]{};
    constexpr CrcTable() {
        for(unsigned n=0;n<256;n++) {
            uint32_t v=n;
            for(int k=0;k<8;k++) v=(v>>1)^((v&1u)?0xedb88320u:0u);
            entry[0][n]=v;
        }
        for(unsigned n=0;n<256;n++) {
            uint32_t v=entry[0][n];
            for(int k=1;k<4;k++) {
                v=(v>>8)^entry[0][v&255];
                entry[k][n]=v;
            }
        }
    }
};
constexpr CrcTable crc_table{};
}
uint32_t checksum(const uint8_t *data, size_t size) {
    return extend_checksum(0,data,size);
}
uint32_t extend_checksum(uint32_t prior,const uint8_t *data,size_t size) {
    uint32_t v=~prior;
    // Slicing by four. Combine byte contributions in the same order as
    // the existing record format, independent of alignment and host endian.
    while(size>=4) {
        const uint32_t word=uint32_t(data[0]) | uint32_t(data[1])<<8 |
                            uint32_t(data[2])<<16 | uint32_t(data[3])<<24;
        v^=word;
        v=crc_table.entry[3][v&255]^crc_table.entry[2][(v>>8)&255]^
          crc_table.entry[1][(v>>16)&255]^crc_table.entry[0][v>>24];
        size-=4;data+=4;
    }
    for(size_t i=0;i<size;++i)v=(v>>8)^crc_table.entry[0][(v^data[i])&255];
    return ~v;
}
static void put(uint8_t *dst, uint32_t v, int n=4) {
    for(int i=0;i<n;i++) dst[i]=uint8_t(v>>(8*i));
}
static uint32_t get(const uint8_t *src, int n=4) {
    uint32_t v=0;
    for(int i=0;i<n;i++) v|=uint32_t(src[i])<<(8*i);
    return v;
}
// V10 stores the 29 window bits in the upper five bits of three fields of
// each of condition headers 2 and 3. The first condition word remains available
// to the interval trigger. Decode on a private copy before reading either form.
static_assert(width<=8 && uint8_t(Protocol::corrosion)<8 && criteria==3);
static bool store_hours(uint8_t *raw,Hours h) {
    uint32_t word=h.start|(uint32_t(h.span)<<11)|(uint32_t(h.days)<<22);
    for(int j=1;j<3;++j) for(int k=1;k<=3;++k) {
        auto &v=raw[12*j+k];
        if(v>=8) return false;
        v|=uint8_t((word&31)<<3);word>>=5;
    }
    return word==0;
}
static bool load_hours(uint8_t *raw,Hours &h) {
    uint32_t word=0;
    for(int j=2;j>0;--j) for(int k=3;k>0;--k) {
        auto &v=raw[12*j+k];
        word=(word<<5)|(v>>3);v&=7;
    }
    h={uint16_t(word&2047),uint16_t((word>>11)&2047),uint8_t(word>>22)};
    return h.valid();
}
// V4 assigns the 8 sensor and final 4 binding padding bytes to six little-endian durations.
static constexpr size_t hold_byte(int n) {
    return n<slots?16+8*n+3:16+slots*8+4*(2+n-slots)+3;
}
static_assert(plans*2==slots+channels-2);
static bool has_decimal(const Config &cfg) {
    for(const auto &r:cfg.rules) if(r.reduction.displayed()) return true;
    return false;
}
static bool has_strict(const Config &cfg) {
    for(const auto &r:cfg.rules) for(int j=0;j<r.count && j<criteria;++j)
        if(r.when[j].op().strict()) return true;
    return false;
}
ChannelGuard recovered_guard(const Record &validated) {
    ChannelGuard hold{};
    if(validated.bytes[4]==guard_version)
        for(int k=0;k<channels;k++) hold.seconds[k]=get(validated.bytes+edge_size-4+4*k);
    return hold;
}
HC7_COMPACT Record pack(const Config &cfg,uint32_t generation,const ChannelGuard *guard,uint8_t subject) {
    const bool held=guard && guard->any();
    // Return the same named object on every path. A separate anonymous
    // result prevents RV32 GCC from encoding in the caller's return slot.
    // Clear the entire record on rejection, even after the last field.
    Record out{};
    auto b=out.bytes;
    memcpy(b,"HC7B",4);
    const bool tanks=cfg.tank[0]!=LowLevel::unused || cfg.tank[1]!=LowLevel::unused;
    bool holds=false,weekly=false,interval=false,once=false;
    for(auto &r:cfg.rules) {holds|=r.sustain_s!=0;weekly|=r.weekdays!=0;interval|=r.trigger==Trigger::interval;once|=r.once_day!=0;}
    bool steps=false;
    bool capped=false,scheduled=false,filtered=false;
    for(auto &r:cfg.rules) {filtered|=r.reduction.code!=0;steps|=r.sequence || r.pause_s;capped|=r.hourly!=0;scheduled|=r.hours.days || r.hours.start || r.hours.span;}
    bool patterned=false;
    for(auto &a:cfg.commands) patterned|=a.patterned();
    bool labeled=false;
    for(auto &bnd:cfg.bindings) for(char ch:bnd.name) labeled|=ch!=0;
    bool named=false;
    for(const auto &r:cfg.rules) for(char ch:r.name) named|=ch!=0;
    const bool strict=has_strict(cfg);
    const bool exact=has_decimal(cfg);
    bool varied=false,visits=false,edges=held;
    for(const auto &r:cfg.rules) {varied|=r.varied();visits|=r.visits!=0;edges|=r.bordered();}
    bool inputs=edges || visits || varied || exact || strict || cfg.input_name[0][0] || cfg.input_name[1][0];
    for(auto &s:cfg.sensors) inputs|=unsigned(s.protocol)>3;
    named|=inputs;
    labeled|=named;
    scheduled|=filtered || patterned || labeled;
    if((scheduled || capped) && validate(cfg)!=Error::ok) {out={};return out;}
    put(b+4,held?guard_version:edges?edge_version:visits?route_version:varied?gap_version:exact?decimal_version:strict?strict_version:inputs?input_version:named?named_version:labeled?labeled_version:patterned?12:filtered?11:scheduled?10:capped?9:steps?8:once?7:interval?6:weekly?5:holds?4:tanks?3:2,2);
    if(subject) {
        b[5]=uint8_t(0x80|subject);
        if(out.subject()!=subject) {out={};return out;}
    }
    put(b+6,out.size(),2);
    put(b+8,generation);
    put(b+12,cfg.baud);
    for(int i=0;i<slots;i++) {
        auto p=b+16+i*8;
        const auto &s=cfg.sensors[i];
        p[0]=uint8_t(s.protocol); p[1]=s.address; p[2]=s.selected;
        put(p+4,s.period_s,2);
        put(p+6,s.persist_s,2);
    }
    auto p=b+16+slots*8;
    // V3 uses two previously zero padding bytes. Legacy records have no tank alarms.
    p[3]=uint8_t(cfg.tank[0]);p[7]=uint8_t(cfg.tank[1]);
    for(auto &a:cfg.bindings) {
        p[0]=uint8_t(a.load);p[1]=uint8_t(a.contact);p[2]=uint8_t(a.guard);p+=4;
    }
    for(auto &a:cfg.commands) {
        p[0]=a.target;p[1]=a.duty;put(p+2,a.seconds,2);p+=4;
    }
    for(auto &r:cfg.rules) {
        p[0]=uint8_t(r.trigger);p[1]=r.enabled;p[2]=r.mask;p[3]=r.count;
        put(p+4,r.minute,2);put(p+6,r.cooldown_s,2);
        // V8 uses high bits previously zero: trigger 5, enabled 7, count 6, minute 4.
        // Bit 15 of minute stays reserved. Invalid values must never be truncated into a valid plan.
        if(steps) {
            if(!Order::valid(r) || r.minute>=1440 || r.enabled>1 || r.count>criteria || r.trigger>Trigger::interval) {
                out={};return out;
            }
            uint32_t extra=uint32_t(r.sequence)|(uint32_t(r.pause_s)<<10);
            p[0]|=uint8_t((extra&31)<<3);
            p[1]|=uint8_t(((extra>>5)&127)<<1);
            p[3]|=uint8_t(((extra>>12)&63)<<2);
            p[5]|=uint8_t((extra>>18)<<3);
        }
        p+=8;
        if((once || steps || capped || scheduled) && r.trigger==Trigger::daily) {
            put(p,r.once_day);p+=12*criteria;continue;
        }
        // V6 intervals have no sensor conditions. Reuse their first word, keep the record size.
        if(r.trigger==Trigger::interval) {
            put(p,r.interval_s);
            if(scheduled && !store_hours(p,r.hours)) {out={};return out;}
            p+=12*criteria;continue;
        }
        for(auto &c:r.when) {
            p[0]=c.address;p[1]=uint8_t(c.protocol)&7;p[2]=c.metric;p[3]=c.comparison;
            uint32_t bits;
            memcpy(&bits,&c.trip,4);put(p+4,bits);
            memcpy(&bits,&c.recover,4);put(p+8,bits);
            p+=12;
        }
        if(filtered && r.count) {
            auto &first=p[-12*criteria+1];
            if(first>=8) {out={};return out;}
            first|=uint8_t(r.reduction.code<<3);
        }
        if(scheduled && !store_hours(p-12*criteria,r.hours)) {out={};return out;}
    }
    for(int i=0;i<plans;i++) {
        const auto &r=cfg.rules[i];
        // V9 uses 0xf for weekday masks, 0..12 for hourly limits and 12 bits for sustain.
        uint16_t extension=r.weekdays?uint16_t((scheduled || capped?0xf000u:0x8000u)|r.weekdays):
            uint16_t((r.hourly<<12)|r.sustain_s);
        b[hold_byte(2*i)]=uint8_t(extension);
        b[hold_byte(2*i+1)]=uint8_t(extension>>8);
    }
    if(patterned || labeled) for(const auto &a:cfg.commands) {
        put(p,a.on_s,2);put(p+2,a.off_s,2);p+=4;
    }
    if(labeled) for(const auto &binding:cfg.bindings) {
        memcpy(p,binding.name,sizeof(binding.name));p+=sizeof(binding.name);
    }
    if(named) for(const auto &r:cfg.rules) {
        memcpy(p,r.name,sizeof r.name);p+=sizeof r.name;
    }
    if(inputs) {
        memcpy(p,cfg.input_name,sizeof cfg.input_name);p+=sizeof cfg.input_name;
        for(auto &s:cfg.sensors) {put(p,model_stamp(s.protocol));p+=4;}
        for(auto &r:cfg.rules) for(auto &c:r.when) *p++=uint8_t(c.protocol)>>3;
    }
    if(edges || visits || varied) for(auto &r:cfg.rules) for(auto g:r.gaps) {put(p,g,2);p+=2;}
    if(edges || visits) for(auto &r:cfg.rules) {put(p,r.visits,4);p+=4;}
    if(edges) for(auto &r:cfg.rules) {put(p,r.lead_s,2);put(p+2,r.tail_s,2);p+=4;}
    if(held) for(auto s:guard->seconds) {
        if(s>65535u+3600) {out={};return out;}
        put(p,s);p+=4;
    }
    put(b+out.size()-4,checksum(b,out.size()-4));
    return out;
}
static bool intact(const Record &record) {
    auto b=record.bytes;
    const auto length=record.size();
    if(memcmp(b,"HC7B",4)||(b[4]<2 || b[4]>current_version || (b[5] && !record.subject()))||get(b+6,2)!=length||
       get(b+length-4)!=checksum(b,length-4)) return false;
    for(size_t i=length;i<sizeof(record.bytes);i++) if(b[i]) return false;
    return true;
}
// A missing map does not make an intact bank a torn write. Keep it until
// the matching catalog has been restored, including the staging witness.
static bool unresolved_map(const Record &record) {
    const auto b=record.bytes;
    if(b[4]<input_version || !intact(record)) return false;
    auto stamps=b+named_size-4+sizeof(Config::input_name);
    for(int i=0;i<slots;i++) {
        auto code=b[16+8*i];
        if(code<=3) continue;
        auto stamp=model_stamp(Protocol(code));
        if(!stamp || stamp!=get(stamps+4*i)) return true;
    }
    return false;
}
HC7_COMPACT bool unpack(const Record &record,Config &cfg,uint32_t &generation) {
    if(!intact(record)) return false;
    const auto length=record.size();
    auto b=record.bytes;
    Config tmp{};
    tmp.baud=get(b+12);
    auto version=b[4];
    bool capped=false;
    bool holds=false,weekly=false,interval=false,once=false;
    for(int i=0;i<plans;i++) {
        auto &r=tmp.rules[i];
        auto extension=uint16_t(b[hold_byte(2*i)] | (b[hold_byte(2*i+1)]<<8));
        if(version>=9) {
            if((extension>>12)==15) {
                if(extension<=0xf000 || extension>=0xf07f) return false;
                r.weekdays=uint8_t(extension);weekly=true;
            } else {
                r.hourly=uint8_t(extension>>12);capped|=r.hourly!=0;
                r.sustain_s=extension&4095;
            }
        } else if(extension&0x8000) {
            if(extension<=0x8000 || extension>=0x807f) return false;
            r.weekdays=uint8_t(extension);weekly=true;
        } else if(extension) {r.sustain_s=extension;holds=true;}
    }
    if(version<6 && (weekly!=(version==5) || (!weekly && holds!=(version==4)))) return false;
    for(int i=0;i<slots;i++) {
        auto p=b+16+i*8;
        if(p[0]>3 && version<input_version) return false;
        tmp.sensors[i]={Protocol(p[0]),p[1],p[2],0,uint16_t(get(p+4,2)),uint16_t(get(p+6,2))};
    }
    auto p=b+16+slots*8;
    if(version>=3) {
        tmp.tank[0]=LowLevel(p[3]);tmp.tank[1]=LowLevel(p[7]);
        if(!p[3] && !p[7] && !holds && !weekly && version<6) return false;
    } else if(p[3] || p[7]) return false;
    for(auto &a:tmp.bindings) {
        a={Load(p[0]),Contact(p[1]),Guard(p[2])};p+=4;
    }
    for(auto &a:tmp.commands) {
        a={p[0],p[1],uint16_t(get(p+2,2))};p+=4;
    }
    bool steps=false,scheduled=false,filtered=false;
    for(auto &r:tmp.rules) {
        r.trigger=Trigger(p[0]);r.enabled=p[1];r.mask=p[2];r.count=p[3];
        r.minute=get(p+4,2);r.cooldown_s=get(p+6,2);
        if(version>=8) {
            if(p[5]&0x80) return false;
            uint32_t extra=(p[0]>>3)|((p[1]>>1)<<5)|((p[3]>>2)<<12)|((p[5]>>3)<<18);
            r.sequence=extra&1023;r.pause_s=uint16_t(extra>>10);steps|=r.sequence!=0;
            r.trigger=Trigger(p[0]&7);r.enabled&=1;r.count&=3;r.minute&=2047;
        }
        p+=8;
        if(version>=7 && r.trigger==Trigger::daily) {
            r.once_day=get(p);once|=r.once_day!=0;
            for(int j=4;j<12*criteria;j++) if(p[j]) return false;
            p+=12*criteria;continue;
        }
        uint8_t raw[12*criteria];
        memcpy(raw,p,sizeof(raw));p+=sizeof(raw);
        if(version>=10) {
            if(!load_hours(raw,r.hours)) return false;
            scheduled|=r.hours.days!=0;
        }
        if(r.trigger==Trigger::interval) {
            interval=true;r.interval_s=get(raw);
            for(int j=4;j<12*criteria;j++) if(raw[j]) return false;
            continue;
        }
        if(version>=11 && r.count) {
            r.reduction.code=raw[1]>>3;raw[1]&=7;
            filtered|=r.reduction.code!=0;
        }
        auto q=raw;
        for(auto &c:r.when) {
            c.address=q[0];c.protocol=Protocol(q[1]);c.metric=q[2];c.comparison=q[3];
            uint32_t bits=get(q+4);memcpy(&c.trip,&bits,4);
            bits=get(q+8);memcpy(&c.recover,&bits,4);q+=12;
        }
    }
    bool patterned=false;
    if(version>=12) for(auto &a:tmp.commands) {
        a.on_s=uint16_t(get(p,2));a.off_s=uint16_t(get(p+2,2));p+=4;
        patterned|=a.patterned();
    }
    if(version>=labeled_version) {
        bool labeled=false;
        for(auto &binding:tmp.bindings) {
            memcpy(binding.name,p,sizeof(binding.name));p+=sizeof(binding.name);
            labeled|=binding.name[0]!=0;
        }
        if(!labeled && version==labeled_version) return false;
    }
    if(version>=named_version) {
        bool named=false;
        for(auto &r:tmp.rules) {
            memcpy(r.name,p,sizeof r.name);p+=sizeof r.name;
            named|=r.name[0]!=0;
        }
        if(!named && version==named_version) return false;
    }
    if(version<gap_version && has_decimal(tmp)!=(version==decimal_version)) return false;
    if(version<decimal_version && has_strict(tmp)!=(version==strict_version)) return false;
    if(version>=input_version) {
        memcpy(tmp.input_name,p,sizeof tmp.input_name);p+=sizeof tmp.input_name;
        bool used=version>=strict_version || tmp.input_name[0][0] || tmp.input_name[1][0];
        for(auto &s:tmp.sensors) {
            if(get(p)!=model_stamp(s.protocol)) return false;
            used|=unsigned(s.protocol)>3;p+=4;
        }
        for(auto &r:tmp.rules) for(auto &c:r.when) {
            if(*p>7) return false;
            c.protocol=Protocol(unsigned(c.protocol)|(*p++<<3));
        }
        if(!used) return false;
    }
    if(version>=gap_version) {
        bool varied=false;
        for(auto &r:tmp.rules) {
            for(auto &g:r.gaps) {g=uint16_t(get(p,2));p+=2;}
            varied|=r.varied();
        }
        if(version>=route_version) {
            bool any=false;
            for(auto &r:tmp.rules) {r.visits=get(p);p+=4;any|=r.visits!=0;}
            if(!any && version==route_version) return false;
        } else if(!varied) return false;
        if(version>=edge_version) {
            bool edges=false;
            for(auto &r:tmp.rules) {
                r.lead_s=uint16_t(get(p,2));r.tail_s=uint16_t(get(p+2,2));p+=4;
                edges|=r.bordered();
            }
            if(!edges && version==edge_version) return false;
        }
        if(version==guard_version) {
            bool any=false;
            for(int i=0;i<channels;i++) {
                auto s=get(p);p+=4;
                if(s>65535u+3600) return false;
                any|=s!=0;
            }
            if(!any) return false;
        }
        if(p!=b+length-4) return false;
    }
    if ((version<labeled_version && patterned!=(version==12)) || (version<12 && filtered!=(version==11)) || (version<11 && scheduled!=(version==10)) || (version<10 && capped!=(version==9)) || (version<9 && steps!=(version==8)) || (version<8 && once!=(version==7)) || (version<7 && interval!=(version==6)) || validate(tmp)!=Error::ok) return false;
    cfg=tmp;
    generation=get(b+8);
    return true;
}
[[gnu::noinline]] bool same_config(const Config &a,const Config &b) {
    auto x=pack(a,0),y=pack(b,0);
    return !memcmp(&x,&y,sizeof(x));
}
HC7_COMPACT bool recover(const Record (&banks)[2], Saved &result) {
    result={defaults(),0,-1};
    for(int i=0;i<2;i++) {
        Saved test{};
        if(!unpack(banks[i],test.cfg,test.generation)) continue;
        auto delta=test.generation-result.generation;
        if(result.bank<0 || (delta && delta<0x80000000u)) {
            test.bank=i;
            result=test;
        }
    }
    return result.bank>=0;
}
HC7_COMPACT Integrity assess(const Record (&banks)[2],const Saved &selected,BootEvidence evidence,ChannelGuard *recovery) {
    if(recovery) *recovery={};
    uint32_t gen=0;Config previous{};
    if(evidence.io_fault || unresolved_map(banks[0]) || unresolved_map(banks[1]) ||
       (evidence.pending && unresolved_map(*evidence.pending))) return Integrity::locked;
    auto newer=[](const Record &item) {
        return !memcmp(item.bytes,"HC7B",4) &&
            (item.bytes[4]>current_version || (item.bytes[5] && !item.subject()));
    };
    if(evidence.pending && newer(*evidence.pending)) return Integrity::locked;
    if(selected.bank<0) {
        if(evidence.present) return Integrity::locked;
        // Only an interrupted first-ever save is compatible with an empty
        // controller. A stage record is never a configuration source.
        auto p=evidence.pending;
        if(p && (!unpack(*p,previous,gen) || gen!=1 || recovered_guard(*p).any())) return Integrity::locked;
        // The only committed slot might have disappeared. Do not apply
        // staged settings, but preserve the delay of any possibly active plan.
        if(p && recovery) for(int k=0;k<channels;k++) recovery->seconds[k]=boot_guard(previous,k);
        return Integrity::clean;
    }
    const int peer=1-selected.bank;
    auto &other=banks[peer];
    if(newer(other)) return Integrity::locked;
    const auto p=evidence.pending;
    // Saving always writes the pending key first and retains it. A probed
    // store with banks but no key has lost evidence, even with a sound pair.
    // Callers decoding legacy records without a store probe pass no evidence.
    const bool disputed=p ? memcmp(p,&banks[selected.bank],sizeof(Record))!=0 : evidence.present!=0;
    if(unpack(other,previous,gen)) {
        if(selected.generation-gen!=1u) return Integrity::locked;
        if(!disputed) return Integrity::clean;
    } else {
        bool initial=selected.bank==0 && selected.generation==1 && !(evidence.present&(1<<peer));
        for(auto b:other.bytes) if(b) initial=false;
        if(initial && !disputed) return Integrity::clean;
    }
    // A consecutive pair can also be stale. Never apply staged settings.
    // Preserve the longer hold even after adoption and a second reboot.
    if(recovery) {
        if(p && unpack(*p,previous,gen) && (gen==selected.generation || gen==selected.generation+1)) {
            *recovery=recovered_guard(*p);
            for(int k=0;k<channels;k++) if(auto wait=boot_guard(previous,k);wait>recovery->seconds[k])
                recovery->seconds[k]=wait;
        } else for(auto &s:recovery->seconds) s=65535u+3600;
    }
    return Integrity::review;
}
HC7_COMPACT bool save_checked(Saved &current,const Config &cfg,WriteBank write,ReadBank read,void *ctx,bool *uncertain,const ChannelGuard *guard,const uint32_t *restore_epoch,uint8_t subject,uint32_t *crc) {
    if(uncertain) *uncertain=false;
    if(!write||!read||validate(cfg)!=Error::ok) return false;
    int bank=current.bank==0?1:0;
    auto target=pack(cfg,current.generation+1,guard,subject);
    if(!target.bytes[4]) return false;
    Record actual{};
    if(!write(staging_slot,target,ctx) || !read(staging_slot,actual,ctx) ||
       memcmp(&target,&actual,sizeof(target))) return false;
    Saved next{};
    if(!unpack(actual,next.cfg,next.generation)) return false;
    // A backup can be revoked while the temporary bank is read back.
    // Once the final write starts, only its readback determines success.
    if(restore_epoch && (isolated() || Journal::epoch()!=*restore_epoch)) return false;
    if(uncertain) *uncertain=true;
    if(!write(bank,actual,ctx)) return false;
    if(!read(bank,actual,ctx) || memcmp(&target,&actual,sizeof(target))) return false;
    next.bank=bank;
    current=next;
    if(crc) *crc=get(actual.bytes+actual.size()-4);
    if(uncertain) *uncertain=false;
    return true;
}
}
