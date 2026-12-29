#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

namespace hc {
// Recover the decimal that the operator actually sees: round binary32 at
// 6, 7, 8, then 9 significant digits, stopping at the first round-trip.
// No libc formatting, allocation, locale or tolerance in the decision path.
namespace displayed {
constexpr uint32_t ten[]={1,10,100,1000,10000,100000,1000000,10000000,100000000,1000000000};
constexpr uint32_t base=ten[9];
constexpr double block[]={1.,1e9,1e18,1e27,1e36,1e45,1e54};
inline double scaled(double v,int e) {
    unsigned n=unsigned(e<0?-e:e);
    double scale=block[n/9]*ten[n%9];
    return e<0?v/scale:v*scale;
}
struct Term {
    int32_t digits{};
    int exponent{};
    double number() const {return scaled(digits,exponent);}
    static Term from(float value) {
        uint32_t u;
        memcpy(&u,&value,4);
        unsigned biased=(u>>23)&255;
        uint32_t m=u&0x7fffffu;
        if(biased) m|=0x800000;
        if(!m || biased==255) return {};
        int shift=(biased?int(biased):1)-150;
        // Exact decimal expansion. Negative powers of two become 5^n * 10^-n.
        // (2^24-1)*5^149 has 112 digits, fitting in 13 base-10^9 limbs.
        uint32_t words[13];words[0]=m;
        unsigned used=1;
        int exp=shift<0?shift:0;
        while(shift) {
            uint32_t factor=1;
            if(shift<0) {
                static constexpr uint32_t five[]={1,5,25,125,625,3125,15625,78125,390625,1953125,9765625,48828125,244140625};
                int k=shift<-12?12:-shift;
                factor=five[k];shift+=k;
            } else {
                int k=shift>29?29:shift;
                factor=1u<<k;shift-=k;
            }
            uint32_t carry=0;
            for(unsigned i=0;i<used;++i) {
                uint64_t v=uint64_t(words[i])*factor+carry;
                words[i]=uint32_t(v%base);
                carry=uint32_t(v/base);
            }
            if(carry) words[used++]=carry;
        }
        uint32_t high=words[used-1];
        unsigned len=1;
        while(high>=ten[len]) ++len;
        uint64_t prefix=uint64_t(high)*base+(used>1?words[used-2]:0);
        bool sticky=false;
        for(unsigned i=2;i<used;i++) sticky|=words[used-i-1]!=0;
        int power=exp+int((used-1)*9+len);
        for(unsigned n=6;n<=9;n++) {
            unsigned drop=len+9-n;
            uint64_t divisor=drop>9?uint64_t(base)*ten[drop-9]:ten[drop];
            uint32_t q=uint32_t(prefix/divisor);
            uint64_t twice=(prefix%divisor)*2;
            if(twice>divisor || (twice==divisor && (sticky || (q&1)))) ++q;
            Term t{u>>31?-int32_t(q):int32_t(q),power-int(n)};
            if(n==9 || float(t.number())==value) return t;
        }
        return {};
    }
};

// 11 limbs span powers -54 .. +44, including ten terms and ten thresholds.
// Keep signed coefficients during addition, so cancellation is exact.
class Sum {
    int64_t a[11]{};
public:
    void add(Term t,int factor=1) {
        int p=t.exponent+54;
        a[p/9]+=int64_t(t.digits)*ten[p%9]*factor;
    }
    // Only for display and the binary32 legacy summary, never a predicate.
    double average(unsigned count) const {
        int sign=compare({},0);
        if(!sign) return 0;
        uint32_t parts[11];
        int64_t carry=0;
        for(int i=0;i<11;i++) {
            int64_t x=a[i]*sign+carry;
            carry=x/int64_t(base);
            auto rem=x%int64_t(base);
            if(rem<0) {rem+=base;--carry;}
            parts[i]=uint32_t(rem);
        }
        double result=0;
        for(int i=10;i>=0;--i) result=result*base+parts[i];
        return sign*result/1e54/count;
    }
    int compare(Term limit,unsigned count) const {
        Sum d=*this;
        d.add(limit,-int(count));
        int64_t carry=0;
        int sign=0;
        for(auto limb:d.a) {
            int64_t x=limb+carry;
            carry=x/int64_t(base);
            auto rem=x%int64_t(base);
            if(rem) sign=rem>0?1:-1;
        }
        return carry?(carry>0?1:-1):sign;
    }
};
}
}
