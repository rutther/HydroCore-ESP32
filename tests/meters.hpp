#pragma once
#include "probe.hpp"
#include "catalog.hpp"
#include <string.h>
#include <math.h>
namespace hc {
struct TestBus {
    uint32_t baudrate=9600;
    uint8_t addresses[4]={0,10,9,8};
    bool no_echo=false,wrong_code=false,ghost=false,silence_after=false;
    unsigned writes=0;
    unsigned after_write_reads=0;
    bool extended=false,offline=false,extra_ph=false;
    int64_t now=0;
    unsigned preflight_ms=3020;
    bool hold_duplicate=false;
    bool sub_reads=false;
    uint8_t prior_address=0;
    Protocol prior_protocol=Protocol::none;
    bool residue=false;
    static int assign(const uint8_t (&q)[8],uint8_t (&r)[64],uint32_t baud,void *ctx,const AddressWindow &w) {
        auto &bus=*static_cast<TestBus*>(ctx);
        if(q[1]==6) {
            if(bus.residue) return AddressWindow::residue;
            if(w.begin_ms>INT64_MAX-bus.preflight_ms) return AddressWindow::expired;
            if(int stop=w.gate(w.begin_ms+bus.preflight_ms)) return stop;
        }
        return run(q,r,baud,ctx);
    }
    Telegram last{};
    bool corrupt=false;
    uint16_t mode=0,warning=0;
    Protocol model(int address) const {
        for(int i=1;i<=3;i++) if(address==addresses[i]) return Protocol(i);
        if(extra_ph && address==11) return Protocol::ph;
        if(extended && address>=243 && address<=247) return Protocol::ec;
        return Protocol::none;
    }
    Sample read(const Sensor &s,uint32_t baud,int64_t ms) {
        now=ms;
        last={};
        int n=request(s,last.tx)?run(last.tx,last.rx,baud,this):-1;
        if(corrupt && n>0) last.rx[n-1]^=1;
        last.finish(n,n>0?5+(8+n)*10000/baud:500);
        if(n<0) {Sample bad{};bad.ms=ms;bad.status=Status::io;return bad;}
        return decode(s,last.rx,last.size,ms);
    }
    static int run(const uint8_t (&q)[8],uint8_t (&reply)[64],uint32_t baud,void *ctx) {
        auto &bus=*static_cast<TestBus*>(ctx);
        if(crc(q,8)) return -1;
        if(baud!=bus.baudrate || bus.offline) return 0;
        if(bus.writes && q[1]!=6) ++bus.after_write_reads;
        // Only the offline PT-01 training fixture at address 1. No auto-success for user mappings.
        auto demo=instrument(Protocol(8));
        if(demo && !strcmp(demo->vendor,"演练设备") && !strcmp(demo->model,"PT-01") &&
           q[0]==1 && q[1]==4 && q[2]==1 && q[3]==44 && q[4]==0 && q[5]==2) {
            uint8_t raw[9]={1,4,4,4,210,255,133};
            auto sum=crc(raw,7);raw[7]=uint8_t(sum);raw[8]=uint8_t(sum>>8);
            memcpy(reply,raw,9);return 9;
        }
        Protocol p=bus.model(q[0]);
        if(bus.silence_after && bus.writes) return 0;
        if(bus.ghost && bus.writes && q[0]==bus.prior_address) p=bus.prior_protocol;
        if(!lookup(p)) return 0;
        int reg=p==Protocol::ph?25:20;
        if(q[1]==6) {
            ++bus.writes;
            if(q[3]!=reg || q[2] || q[4] || !q[5] || q[5]>247) return -1;
            bus.prior_address=q[0];bus.prior_protocol=p;
            bus.addresses[int(p)]=q[5];
            if(bus.no_echo) return 0;
            memcpy(reply,q,8);return 8;
        }
        if(q[1]==4) {
            reply[0]=q[0];reply[1]=0x84;reply[2]=1;
            auto sum=crc(reply,3);reply[3]=uint8_t(sum);reply[4]=uint8_t(sum>>8);
            return 5;
        }
        if(q[1]!=3) return -1;
        if(bus.sub_reads && p==Protocol::ec && !q[2] &&
           ((q[3]==0 && q[5]==4) || (q[3]==18 && q[5]==1))) {
            // An EC controller also accepting the short corrosion query.
            uint8_t data[]={q[0],3,uint8_t(2*q[5]),0,0,62,128,0,0,69,122};
            unsigned n=3+data[2];memcpy(reply,data,n);
            auto check=crc(reply,n);reply[n]=uint8_t(check);reply[n+1]=uint8_t(check>>8);
            return int(n+2);
        }
        memset(reply,0,64);reply[0]=q[0];reply[1]=3;
        int n=0;
        if(q[3]==reg) {
            int address=bus.wrong_code?123:q[0];
            if(p==Protocol::ph) {
                if(q[5]!=1) return -1;
                reply[2]=2;reply[4]=uint8_t(address);n=7;
            } else {
                if(q[5]!=2) return -1;
                float v=float(address);
                uint32_t bits;memcpy(&bits,&v,4);
                reply[2]=4;reply[3]=bits>>8;reply[4]=bits;reply[5]=bits>>24;reply[6]=bits>>16;n=9;
            }
        } else {
            auto f=field_at(p,q[3]);
            if(f && q[2]==0 && q[5]==(f->integer?1:2)) {
                reply[2]=2*q[5];n=5+reply[2];
                if(f->integer) {
                    auto v=q[3]==7?bus.warning:q[3]==8?bus.mode:q[3]==26?2:q[3]==18?bus.baudrate:1;
                    reply[3]=v>>8;reply[4]=v;
                } else {
                    float v=p==Protocol::corrosion?(q[3]==6?1.25f:q[3]==8?-0.25f:20.f):p==Protocol::ec && q[3]==18?float(bus.baudrate):q[3]==10?(p==Protocol::ec?1.f:9.f):q[3]==16?-0.5f:0.f;
                    uint32_t bits;memcpy(&bits,&v,4);
                    reply[3]=bits>>8;reply[4]=bits;reply[5]=bits>>24;reply[6]=bits>>16;
                }
            } else if(q[3]!=lookup(p)->first || q[5]!=register_count(p)) {
                reply[1]=0x83;reply[2]=2;n=5;
            } else {
                reply[2]=q[5]*2;n=5+reply[2];
                if(p==Protocol::ph) {
                    reply[15]=bus.warning>>8;reply[16]=bus.warning;
                    reply[17]=bus.mode>>8;reply[18]=bus.mode;
                }
                int i=int(p)-1;
                double t=bus.now*(i==0?.000018:i==1?.0000022:.0000054)+i;
                double scale=p==Protocol::ph?7.45:p==Protocol::ec?.343:.014;
                float values[width]{};
                values[0]=float(scale*(1+.012*sin(t)+.006*cos(2.67*t)+.003*sin(t*11.4)+.001*cos(bus.now*.00032)));
                values[1]=p==Protocol::ec?1000/values[0]:float(20+sin(.5*t));
                values[2]=float(20+sin(.2*t));values[3]=float(scale*460);values[4]=float(scale*550);
                for(int j=0;j<lookup(p)->count;j++) {
                    uint32_t bits;memcpy(&bits,&values[j],4);
                    auto out=reply+3+j*4;
                    out[0]=bits>>8;out[1]=bits;out[2]=bits>>24;out[3]=bits>>16;
                }
            }
        }
        auto c=crc(reply,n-2);reply[n-2]=uint8_t(c);reply[n-1]=uint8_t(c>>8);return n;
    }
};
}
