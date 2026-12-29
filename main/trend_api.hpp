#pragma once
#include "trend.hpp"
#include <stdio.h>
#include <math.h>
#include <string.h>
namespace hc {
inline int decimal(const char *p,int maximum) {
    if(!p || !*p) return -1;
    int n=0;
    for(;*p;p++) {
        if(*p<'0'||*p>'9') return -1;
        n=n*10+*p-'0';
        if(n>maximum) return -1;
    }
    return n;
}
inline bool single_query(const Config &cfg,int64_t utc,const char *address,const char *metric,
                         const char *hours, Query &out,const char *protocol=nullptr) {
    int n=decimal(hours,1095*24),a=decimal(address,247);
    if(a<1 || n<1 || !metric || utc<n*hour_ms || utc>=4102444800000LL) return false;
    for(const auto &s:cfg.sensors) {
        auto m=lookup(s.protocol);
        if(!m || s.address!=a || (protocol && decimal(protocol,255)!=int(s.protocol))) continue;
        for(int i=0;i<m->count;i++) {
            if(!(s.selected&(1u<<i)) || strcmp(metric,m->field[i].key)) continue;
            out={};
            out.n=1;
            out.keys[0]={s.address,s.protocol,uint8_t(i)};
            out.range={utc-n*hour_ms+1,utc+1};
            out.step=interval(n*hour_ms);
            return true;
        }
    }
    return false;
}
inline bool point_selected(const Config &cfg,const Key &key) {
    auto model=lookup(key.protocol);
    if(!model || key.metric>=model->count) return false;
    for(auto &s:cfg.sensors)
        if(s.protocol==key.protocol && s.address==key.address && (s.selected&(1u<<key.metric))) return true;
    return false;
}
// Stream bounded pieces. A missing sample is JSON null, including broken/uncalibrated spans.
template<int N> inline bool single_json(const TrendStorage<N> &t,Send send,void *ctx) {
    if(!t.ok || t.query.n!=1 || !send || t.size<1 || t.size>bins) return false;
    auto &k=t.query.keys[0];
    auto model=lookup(k.protocol);
    if(!model || k.metric>=model->count) return false;
    char buf[420];
    auto &s=t.stats[0];
    int len=snprintf(buf,sizeof(buf),
        "{\"address\":%u,\"protocol\":%u,\"metric\":\"%s\",\"unit\":\"%s\",\"from\":%lld,\"until\":%lld,\"step\":%lld,"
        "\"samples\":%llu,\"errors\":%llu,\"corrupt\":%lu,\"undated\":%lu,\"estimated\":%lu,\"epoch\":%lu,\"values\":[",
        k.address,unsigned(k.protocol),model->field[k.metric].key,model->field[k.metric].unit,(long long)t.query.range.from_ms,(long long)t.query.range.until_ms,
        (long long)t.query.step,(unsigned long long)s.count,(unsigned long long)s.errors,
        (unsigned long)t.report.corrupt,(unsigned long)t.report.undated,(unsigned long)t.estimated,(unsigned long)t.report.epoch);
    if(len<0 || size_t(len)>=sizeof(buf) || !send(buf,len,ctx)) return false;
    for(int i=0;i<t.size;i++) {
        auto v=t.values[0][i];
        if(isfinite(v)) len=snprintf(buf,sizeof(buf),"%s%.9g",i?",":"",double(v));
        else len=snprintf(buf,sizeof(buf),"%snull",i?",":"");
        if(len<0 || size_t(len)>=sizeof(buf) || !send(buf,len,ctx)) return false;
    }
    return send("]}",2,ctx);
}
}
