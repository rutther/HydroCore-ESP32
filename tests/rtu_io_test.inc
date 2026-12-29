#include "rtu_io.hpp"
struct TimedUART {
    unsigned hz,baud;
    int64_t now=0,visible=-1,tx_start=0,tx_end=0,last_read=0;
    int sends=0,rx=0,mode=0;
    bool busy=false,residue=false,fail=false;
    int64_t clock_us() const {return now;}
    int64_t tick() const {return 1000000/hz;}
    int64_t until(unsigned count) const {return count?(now/tick()+count)*tick():now;}
    void delay(unsigned count) {assert(count);now=until(count);}
    bool rate(unsigned v) const {return baud==v;}
    bool clear() const {return true;}
    bool send(const uint8_t (&)[8]) {
        ++sends;tx_start=now;tx_end=now+150000;
        if(mode==1) visible=tx_end+500000+(10000000+baud-1)/baud+2000;
        if(mode>=2) visible=tx_end+100;
        return !fail;
    }
    bool tx_idle() {now=now>tx_end?now:tx_end;return !busy;}
    int read(uint8_t *out,int bytes,unsigned count) {
        if(residue) return 1;
        auto end=until(count);
        if(visible<0 || visible>end) {now=end;return 0;}
        now=now>visible?now:visible;
        if(mode==2 || (mode==3 && bytes>1)) return -1;
        if(rx==8) return 0;
        last_read=now;
        *out=rx++==1?6:1;
        return 1;
    }
};
static void rtu_boundaries() {
    unsigned checks=0;
    int64_t longest=0;
    const unsigned speeds[]={1200,2400,4800,9600,19200,38400,57600,115200};
    for(auto baud:speeds) for(unsigned hz=100;hz<=1000;hz*=10) for(int p=0;p<100;++p) {
        AddressWindow guard{0,0};
        int64_t start=p*(1000000/hz)/100;
        const int64_t quiet=(39000000+baud-1)/baud+2000;
        uint8_t req[8]={9,3},out[64]{};
        RtuPort port;
        for(int mode=0;mode<=4;++mode) {
            TimedUART bus{hz,baud,start};
            bus.mode=mode;
            req[1]=mode>=2?6:3;
            int n=port.transfer(bus,req,out,baud,&guard);
            const auto settle=mode>=2?400000:0;
            assert((mode==0?n==0:mode==1 || mode==4?n==8:n==-1));
            assert(bus.sends==1 && bus.tx_start-start>=quiet && bus.now-bus.tx_end>=settle);
            if(mode==4) assert(bus.now-bus.last_read>=quiet+settle);
            if(mode==0) assert(bus.now-bus.tx_end>=500000+(10000000+baud-1)/baud+2000);
            int64_t elapsed=bus.now-start-settle;
            if(elapsed>longest) longest=elapsed;
            assert(elapsed<=800000);
            ++checks;
        }
        TimedUART jam{hz,baud,start};
        req[1]=6;jam.busy=true;
        assert(port.transfer(jam,req,out,baud,&guard)==AddressWindow::tx_busy);
        req[1]=3;
        assert(port.transfer(jam,req,out,baud,&guard)<0 && jam.sends==1);
        jam.busy=false;
        auto idle_at=jam.now;
        assert(port.transfer(jam,req,out,baud,&guard)==0 && jam.sends==2 && jam.tx_start-idle_at>=400000+quiet);
        TimedUART fail{hz,baud,start};fail.fail=true;req[1]=6;
        assert(port.transfer(fail,req,out,baud,&guard)<0 && fail.now-fail.tx_end>=400000);
        TimedUART stale{hz,baud,start};stale.residue=true;
        assert(port.transfer(stale,req,out,baud,&guard)==AddressWindow::residue && !stale.sends);
    }
    printf("PASS: %u RTU time edges, worst %lld us excluding settle, TX drain and late FIFO responses\n",checks,(long long)longest);
}
