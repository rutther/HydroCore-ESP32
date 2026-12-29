#pragma once
#include <stdint.h>
namespace hc {
struct Lighting {
    uint8_t brightness;
    uint8_t delay_min:7;
    uint8_t dark:1;
    constexpr Lighting(uint8_t level=100,uint8_t minutes=0,bool night=true):
        brightness(level),delay_min(minutes>127?127:minutes),dark(night) {}
    bool valid() const {
        return brightness>=20 && brightness<=100 &&
            (!delay_min || delay_min==1 || delay_min==5 || delay_min==15);
    }
    // The entire delay byte belongs to the 295 reader. Keep the on-disk
    // word unchanged for both themes, independent of the bitfield layout.
    uint32_t pack() const {
        uint32_t v=brightness | (uint32_t(delay_min)<<8);
        return v|(~v<<16);
    }
    static bool unpack(uint32_t word,Lighting &out) {
        Lighting temp{uint8_t(word),uint8_t(word>>8)};
        if(!temp.valid() || temp.pack()!=word) return false;
        out=temp;return true;
    }
};
static_assert(sizeof(Lighting)==2,"LCD preferences grew");
enum class LightSave:uint8_t {idle,saving,ok,failed,damaged,brightness_only,theme_only};
struct LightStore {
    enum class Read:uint8_t {missing,valid,error};
    struct Word {Read status;uint32_t bits;};
    // Distinct tags keep a flipped theme bit from looking like a user choice.
    static constexpr uint32_t night=0x4441524bu,day=0x4c495445u;
    static LightSave restore(Word lcd,Word theme,Lighting &out) {
        out={};
        bool bad=lcd.status==Read::error || theme.status==Read::error;
        if(lcd.status==Read::valid) {
            // Accept B2 dark records on import. B2 white is byte-for-byte
            // identical to a 295 record, so the 295 black default wins.
            uint32_t word=lcd.bits;
            if(theme.status==Read::missing && (word&0x8000u)) word^=0x80008000u;
            if(!Lighting::unpack(word,out)) bad=true;
        }
        if(theme.status==Read::valid) {
            if(theme.bits==day) out.dark=false;
            else if(theme.bits!=night) bad=true;
            if(lcd.status==Read::missing) bad=true;
        }
        return bad?LightSave::damaged:LightSave::idle;
    }
    // A theme toggle and the brightness dialog are independent actions.
    // Re-submit even an identical value: a failed commit can be visible
    // through the live NVS handle before it is durable.
    template<class Get,class Put>
    static LightSave edit(Lighting before,Lighting &value,Get get,Put put) {
        bool toggle=before.dark!=value.dark;
        if(!value.valid() || (toggle && before.pack()!=value.pack())) return LightSave::failed;
        Word lcd=get("lcd"),theme=get("lcd_theme");
        auto store=[&](const char *key,Word &word,uint32_t bits) {
            if(word.status==Read::error) return false;
            if(!put(key,bits)) return false;
            word=get(key);
            return word.status==Read::valid && word.bits==bits;
        };
        if(toggle) {
            if(theme.status==Read::error) return LightSave::failed;
            // First use or imported B2 dark: establish the exact 295 word
            // before adding a theme. Never repair an unreadable sibling.
            Lighting imported;
            if(theme.status==Read::missing && restore(lcd,theme,imported)==LightSave::idle &&
               (lcd.status==Read::missing || lcd.bits!=imported.pack()) &&
               !store("lcd",lcd,imported.pack())) return LightSave::failed;
            if(!store("lcd_theme",theme,value.dark?night:day)) return LightSave::failed;
        } else if(!store("lcd",lcd,value.pack())) return LightSave::failed;
        Lighting actual;
        if(restore(lcd,theme,actual)!=LightSave::idle)
            return toggle?LightSave::theme_only:LightSave::brightness_only;
        value=actual;
        return LightSave::ok;
    }
};
using SetLight=bool(*)(unsigned);
using SaveLight=bool(*)(Lighting);
class IdleDim {
    uint32_t since=0;
    bool pressed=false;
    bool wait_release=false;
public:
    bool dark=false;
    bool touch(uint32_t now,bool contact) {
        if(contact || pressed) since=now;
        pressed=contact;
        if(dark && contact) {dark=false;wait_release=true;}
        bool consume=wait_release;
        if(!contact) wait_release=false;
        return consume;
    }
    unsigned update(uint32_t now,Lighting value) {
        if(!pressed && value.delay_min && uint32_t(now-since)>=value.delay_min*60000u) dark=true;
        return dark?10:value.brightness;
    }
    void restart(uint32_t now) {dark=false;since=now;}
};
void init_lighting(SetLight,SaveLight);
bool wake_display(bool contact);
}
