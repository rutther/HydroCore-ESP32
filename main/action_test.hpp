#pragma once
#include "control.hpp"
namespace hc {
// An isolated step clock for a single saved command. Never takes a live event source.
struct ActionTest {
    int index=-1;
    Command command{};
    Binding binding{};
    int8_t levels[2]={-1,-1};
    enum Stage : uint8_t { idle, running, ended, cut, stopped } stage=idle;
    uint16_t elapsed=0;
    void select(const Config &cfg,int i) {
        *this={};
        if(i<0 || i>=actions || !cfg.commands[i].target || validate(cfg)!=Error::ok) return;
        index=i;command=cfg.commands[i];binding=cfg.bindings[command.target-1];
    }
    int input() const {return binding.guard<=Guard::none?-1:binding.guard>=Guard::d2_open?1:0;}
    Interlock check() const {return check_guard(binding,levels);}
    bool allowed() const {return index>=0 && (check()==Interlock::pass || check()==Interlock::bypassed);}
    bool start() {
        if(stage==running || !allowed()) return false;
        stage=running;elapsed=0;
        return true;
    }
    void level(int value) {
        auto di=input();
        if(di<0) return;
        levels[di]=value==0 || value==1?int8_t(value):-1;
        if(stage==running && !allowed()) stage=cut;
    }
    uint8_t duty() const {
        return stage==running && allowed()?command_duty(command,1000LL*elapsed):0;
    }
    void advance(unsigned seconds) {
        if(stage!=running) return;
        unsigned left=command.seconds-elapsed;
        elapsed+=seconds>left?left:seconds;
        if(elapsed>=command.seconds) stage=ended;
    }
    void stop() {if(stage==running) stage=stopped;}
};
}
