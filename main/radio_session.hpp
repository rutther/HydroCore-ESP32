#pragma once
#include "lan.hpp"
#include <string.h>

namespace hc {
// Call under the same lock as Network and the download receipt table.
// Connecting, associating and having a usable IP are distinct milestones.
struct RadioSession {
    int64_t since=-1;
    bool associated=false;

    template<class Table>
    void revoke(Network &n,Table &downloads) {
        downloads={};
        n.sharing=false;
        memset(n.token,0,sizeof(n.token));
        ++n.generation;
    }
    template<class Table>
    void lose(Network &n,Table &downloads,Link next,bool keep_association=false) {
        revoke(n,downloads);
        since=-1;
        associated=keep_association && associated;
        n.ip[0]=0;
        n.time.accepts=false;
        ++n.time.revision;
        n.link=next;
    }
    template<class Table>
    void associate(Network &n,Table &downloads,const uint8_t *ssid,size_t length) {
        bool matches=ssid && length && length<sizeof(n.ssid) &&
                     strlen(n.ssid)==length && memcmp(n.ssid,ssid,length)==0;
        lose(n,downloads,matches?Link::starting:Link::lost);
        associated=matches;
    }
    template<class Table>
    void address(Network &n,Table &downloads,const char *ip,int64_t now) {
        if(!associated) return;
        if(!ip || !ip[0] || !strcmp(ip,"0.0.0.0") || strlen(ip)>=sizeof(n.ip)) {
            lose(n,downloads,Link::lost,true);
            return;
        }
        if(n.link==Link::online && !strcmp(n.ip,ip)) return; // ordinary renewal
        lose(n,downloads,Link::online,true);
        memcpy(n.ip,ip,strlen(ip)+1);
        since=now;
    }
    bool stable(const Network &n,int64_t now) const {
        return associated && n.link==Link::online && since>=0 && now>=since && now-since>=60000;
    }
    bool may_share(const Network &n,const WifiRequest &q) const {
        return q.op==Operation::share && n.link==Link::online && associated &&
               since>=0 && q.generation==n.generation;
    }
};
}
