#pragma once
#include <stdint.h>

namespace hc::board {
constexpr int tx=27, rx=26, enable_n=36;
constexpr int relay_n[4]={31,30,29,28};
constexpr int level[2]={5,2};
constexpr int pwm[2]={4,3};
// Ordered by field diagnostic bit. Index zero is the global inhibit.
struct Idle {int pin,level;};
constexpr Idle inactive[]={{enable_n,1},{relay_n[0],1},{relay_n[1],1},{relay_n[2],1},
                           {relay_n[3],1},{pwm[0],0},{pwm[1],0}};
template<class Read>
uint8_t deviations(Read read) {
    uint8_t mask=0;
    for(unsigned i=0;i<sizeof(inactive)/sizeof(*inactive);i++)
        if(read(inactive[i].pin)!=inactive[i].level) mask|=uint8_t(1u<<i);
    return mask;
}
constexpr bool pins_unique() {
    constexpr int pins[] = {tx,rx,enable_n,relay_n[0],relay_n[1],relay_n[2],relay_n[3],
        level[0],level[1],pwm[0],pwm[1],7,8,32,33,39,40,41,42,43,44,14,15,16,17,18,19,54};
    uint64_t used=0;
    for(int p:pins) {
        if(p<0 || p>=55 || (used & (1ULL<<p))) return false;
        used |= 1ULL<<p;
    }
    return true;
}
static_assert(pins_unique(), "Conflicting 7B/B22 resource assignments");
}
