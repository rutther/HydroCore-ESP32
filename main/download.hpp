#pragma once
#include "archive.hpp"
#include <string.h>
#include <stdio.h>

namespace hc {
// The HTTP worker owns one request at a time. Probe a browser socket during
// long scans, including spans with no matching records (hence no sends).
struct RemoteRead {
    uint32_t epoch;
    int fd;
    int64_t next=0;
    bool gone=false;
    template<class Probe> bool stopped(int64_t now,Probe peek) {
        if(gone || epoch!=Journal::epoch()) return true;
        if(fd>=0 && now>=next) {
            next=now+100;
            gone=peek(fd);
        }
        return gone;
    }
};
// An optional request id correlates an ordinary browser download with its receipt.
// It grants no permissions. Callers authenticate and serialize access under guard.
struct Download {
    uint64_t id=0;
    Span span{};
    bool interactive=false;
    CsvFormat format=CsvFormat::legacy;
    uint32_t session=0,epoch=0;
    uint64_t share=0;
    bool bound() const {return interactive && format==CsvFormat::source;}
    static bool hex16(const char *s,uint64_t &out) {
        uint64_t v=0;
        for(int i=0;i<16;i++) {
            char c=s[i];
            unsigned digit=c>='0' && c<='9'?c-'0':c>='a' && c<='f'?10+c-'a':16;
            if(digit>=16) return false;
            v=(v<<4)|digit;
        }
        if(s[16]) return false;
        out=v;
        return true;
    }
    static uint64_t token(const char *s) {
        uint64_t v;
        return s && !strncmp(s,"job=",4) && hex16(s+4,v)?v:0;
    }
    bool parse(char *q) {
        if(!q) return false;
        Download d;
        auto tail=strrchr(q,'&');
        if(!strncmp(tail?tail+1:q,"job=",4)) {
            d.id=token(tail?tail+1:q);
            if(!d.id || tail==q) return false;
            if(tail) *tail=0; else *q=0;
            auto flag=strrchr(q,'&');
            if(!strcmp(q,"watch=1")) {
                d.interactive=true;
                *q=0;
            } else if(flag && flag!=q && !strcmp(flag,"&watch=1")) {
                d.interactive=true;
                *flag=0;
            }
        }
        // A click predates the HTTP worker's mount snapshot. Preserve both.
        auto source=strrchr(q,'&');
        bool bound=source && source!=q && !strncmp(source,"&source=",8);
        if(bound) {
            uint64_t origin;
            auto id=source+8;
            if(strlen(id)!=32 || !hex16(id+16,d.share)) return false;
            id[16]=0;
            if(!hex16(id,origin)) return false;
            d.session=uint32_t(origin>>32);d.epoch=uint32_t(origin);
            *source=0;
        }
        if(!csv_range(q,d.span,&d.format) || bound!=d.bound()) return false;
        *this=d;
        return true;
    }
};
enum class Delivery {unknown,sending,busy,failed,sent,changed,reshared,recovering,service};
struct Receipt {
    uint64_t id=0;
    Delivery state=Delivery::unknown;
    uint32_t windows=0,corrupt=0,undated=0;
    uint64_t lines=0;
    bool pending=false;
    bool json(char (&out)[160]) const {
        const char *names[]={"unknown","sending","busy","failed","sent","changed","reshared","recovering","service"};
        int n=snprintf(out,sizeof(out),R"({"state":"%s","windows":%lu,"corrupt":%lu,"undated":%lu,"lines":%llu%s})",
                       names[unsigned(state)],(unsigned long)windows,(unsigned long)corrupt,(unsigned long)undated,
                       (unsigned long long)lines,pending?",\"pending\":true":"");
        return n>0 && n<int(sizeof(out));
    }
};
class Downloads {
    uint64_t active=0;
    Receipt recent[4]{};
    unsigned next=0;
    void add(Receipt item) { recent[next]=item;next=(next+1)%4; }
public:
    Receipt find(uint64_t id) const {
        if(id && id==active) return {id,Delivery::sending};
        for(auto &r:recent) if(id && id==r.id) return r;
        return {};
    }
    bool begin(uint64_t id,bool available) {
        if(!id) return available;
        if(find(id).state!=Delivery::unknown) return false;
        if(active || !available) { add({id,Delivery::busy});return false; }
        active=id;
        return true;
    }
    void finish(uint64_t id,bool sent,const Report &r,uint64_t lines=0,Delivery failure=Delivery::failed,bool pending=false) {
        if(!id || id!=active) return;
        if(sent) add({id,Delivery::sent,r.records,r.corrupt,r.undated,lines,pending});
        else add({id,failure==Delivery::changed||failure==Delivery::reshared||
                     failure==Delivery::recovering||failure==Delivery::service?failure:Delivery::failed});
        active=0;
    }
};
}
