#pragma once
#include "probe.hpp"

namespace hc {
// Sole owner is the bus task. Keep one transport across normal polls, probes
// and writes so even a failed TX cannot be followed by a mid-frame baud change.
struct RtuPort {
    bool draining=false,settling=false;
    static uint32_t ticks(int64_t us,unsigned hz) {
        return us>0?uint32_t((us*hz+999999)/1000000):0;
    }
    template<class Link>
    static void wait(Link &link,int64_t us) {
        const auto end=link.clock_us()+us;
        int64_t left;
        while((left=end-link.clock_us())>0) link.delay(ticks(left,link.hz));
    }
    template<class Link>
    bool idle(Link &link) {
        if(draining && !link.tx_idle()) return false;
        draining=false;
        if(settling) {wait(link,400000);settling=false;}
        return true;
    }
    template<class Link>
    int transfer(Link &link,const uint8_t (&req)[8],uint8_t (&buf)[64],uint32_t baud,const AddressWindow *window) {
        const bool write=req[1]==6;
        if(!baud || (write && !window) || !idle(link) || !link.rate(baud)) return -1;
        const auto quiet=(39000000u+baud-1)/baud+2000u;
        wait(link,quiet);
        if(window) {
            if(link.read(buf,1,0)!=0) return AddressWindow::residue;
        } else if(!link.clear()) return -1;
        if(write) {
            if(int refusal=window->gate(link.clock_us()/1000)) return refusal;
        }
        const bool sent=link.send(req);
        settling=write;
        if(!link.tx_idle()) {
            draining=true;
            return AddressWindow::tx_busy;
        }
        // Deadline is for the END of the response. Allow one 8N1 symbol
        // for RX timeout plus 2 ms dispatch margin during address checks.
        // Unknown slave response times still require physical isolation.
        const auto allowance=window?(10000000u+baud-1)/baud+2000u:0u;
        const auto deadline=link.clock_us()+500000+allowance;
        int n=sent?0:-1;
        while(n>=0 && n<64) {
            const int64_t left=deadline-link.clock_us();
            int got=link.read(buf+n,1,ticks(left,link.hz));
            if(got<0) {n=-1;break;}
            if(!got) {
                if(left>0) continue; // confirm silence once more with a zero-time read
                break;
            }
            ++n;
            if(n>=3 && n>=((buf[1]&128)?5:buf[1]==6?8:5+buf[2])) {
                wait(link,quiet);
                int extra=link.read(buf+n,64-n,0);
                n=extra<0?-1:n+extra;
                break;
            }
            // At the deadline, drain already buffered bytes without waiting.
            // The fixed 64 byte limit also bounds a continuous stream.
        }
        idle(link);
        return n;
    }
};
}
