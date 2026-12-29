static void quality_panel(lv_obj_t *root) {
    auto p=modal(root,800,474);
    auto &q=snapshot.quality;
    auto summary=q.summary();
    char buf[168];
    snprintf(buf,sizeof(buf),"通信统计   /   %s   ·   地址 %u",lookup(snapshot.sensor.protocol)->name,snapshot.sensor.address);
    label(p,24,37,348,buf,ink,&hc20);
    if(q.used) {
        snapshot.age=label(p,376,37,190,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        snapshot.state=label(p,579,37,195,"",ink,&hc18,LV_TEXT_ALIGN_RIGHT);
        auto b=box(p,24,74,752,146,bg,12);
        const char *k[]={"有效读数","连续失败","最长轮询"};
        for(int i=0;i<3;i++) {
            int x=18+249*i;
            if(i==0) snprintf(buf,sizeof(buf),"%d / %u",summary.good,q.used);
            if(i==1) snprintf(buf,sizeof(buf),"%d 次",summary.streak);
            if(i==2) {
                if(summary.timed) snprintf(buf,sizeof(buf),"%lu ms",(unsigned long)summary.peak);
                else strcpy(buf,"--");
            }
            label(b,x,29,118,k[i],muted,&hc16);
            label(b,x+119,29,94,buf,i==1 && summary.streak?danger:ink,&hc18,LV_TEXT_ALIGN_RIGHT);
        }
        for(int i=0;i<32;i++) {
            int j=i-32+q.used;
            bool error=j>=0 && q.at(j)!=Status::valid;
            int h=j<0?3:error?41:22;
            box(b,18+22*i,98-h,14,h,j<0?rule:error?danger:sky,2);
        }
        snprintf(buf,sizeof(buf),"最近 %u 次轮询",q.used);
        label(b,18,122,189,buf,muted,&hc16);
        label(b,212,122,164,"短柱  有效",sky,&hc16);
        label(b,383,122,172,"长柱  异常",danger,&hc16);
        label(b,595,122,119,"快照末次 →",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        const char *names[]={"无响应","校验失败","地址不符","仪表异常","串口或报文错误","读数不可用"};
        for(int i=0;i<6;i++) {
            int x=42+249*(i%3),y=253+44*(i/3);
            label(p,x,y,159,names[i],muted,&hc16);
            snprintf(buf,sizeof(buf),"%d",summary.counts[i]);
            label(p,x+161,y,52,buf,summary.counts[i]?danger:ink,&hc18,LV_TEXT_ALIGN_RIGHT);
        }
        box(p,24,326,752,1,rule);
        int64_t diff=snapshot.sample.ms-q.bad_ms;
        if(q.used==summary.good) strcpy(buf,"本段应答均有效");
        else {
            char when[65],code[18]{};
            if(diff<=0) strcpy(when,"最新一次");
            else if(diff<60000) snprintf(when,sizeof(when),"快照前 %ld 秒",long(diff/1000));
            else snprintf(when,sizeof(when),"快照前 %ld 分钟",long(diff/60000));
            if(summary.last==Status::exception) snprintf(code,sizeof(code)," %02X",q.exception);
            snprintf(buf,sizeof(buf),"最近异常    %s%s    /    %s",describe(summary.last),code,when);
        }
        label(p,26,361,459,buf,summary.good==q.used?muted:ink,&hc18);
        snprintf(buf,sizeof(buf),"本表配置以来跳过 %lu 次轮询",(unsigned long)q.skipped);
        label(p,26,428,385,buf,q.skipped?danger:muted,&hc16);
        snapshot.update=label(p,496,361,246,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    } else label(p,24,224,748,"尚无轮询记录",muted,&hc18,LV_TEXT_ALIGN_CENTER);
    key(p,434,404,166,"取最新快照",wire_refresh,false,sky);
    key(p,610,404,166,"返回报文",wire_stats,true);
}
