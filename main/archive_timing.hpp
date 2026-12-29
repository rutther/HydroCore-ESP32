#pragma once
#include <stdint.h>
namespace hc {
enum class TimingState:uint8_t {loaded,saving,confirmed,failed,damaged};
struct ArchiveTiming {
    bool wall=false,active=false,wanted=false;
    TimingState state=TimingState::loaded;
    // Whole-word constants let the legacy missing key mean the original mode.
    static constexpr uint32_t word(bool on) {return on?0x48435731u:0x48435230u;}
    static bool read(uint32_t value,bool &on) {
        if(value!=word(true) && value!=word(false)) return false;
        on=value==word(true);return true;
    }
    template<class Write,class Read>
    static bool persist(bool mode,Write write,Read readback,uint32_t &value) {
        if(!write(word(mode))) return false;
        // A failed read cannot tell us whether the committed key changed.
        // Confirm a transient read failure without issuing a second write.
        return (readback(value) || readback(value)) && value==word(mode);
    }
    void finish(bool want,bool ok,uint32_t value) {
        wanted=want;
        if(ok && word(want)==value) {
            wall=want;state=TimingState::confirmed;
        } else state=TimingState::failed;
    }
};
using SaveTiming=bool(*)(bool);
}
