// Chart exports are separate from the unfiltered download on the settings page.
enum { chart_summary=691,chart_records,chart_write,chart_stop,chart_reveal,chart_range,chart_close,chart_period,chart_reload };
struct ExportView {
    uint32_t source=0;
    Contents choice=Contents::summary;
    uint32_t pending=0;
    const char *message=nullptr;
    FileState shown=FileState::idle;
    bool stopping=false,finishing=false,paused=false,sharing=false;
    lv_obj_t *progress=nullptr;
    lv_obj_t *stop=nullptr;
    bool started_live=false,editing=false,detached=false;
    bool observing_download=false;
    bool estimated=false;
    int count=0,frequency=0;
    int64_t step=0;
    Statistic mode=Statistic::mean;
    struct Series {Key key;uint32_t color;double value;} series[max_lines]{};
};
static ExportView chart_file_ui{};
static constexpr int show_download_receipt=622;
static bool pending_receipt() {
    auto &e=chart_file_ui;
    return e.detached && e.pending && e.pending==live->download.ticket;
}
static uint32_t file_ticket;
// Never replay a background request against a different chart selection.
static bool same_chart(const ExportView &e) {
    if(!e.count || st.nvisible!=e.count) return false;
    for(int i=0;i<e.count;i++) {
        Key a=e.series[i].key,b=metric_key(st.visible[i]);
        if(a.address!=b.address || a.protocol!=b.protocol || a.metric!=b.metric) return false;
    }
    return true;
}
static bool may_reload(const ExportView &e,const CopyStatus &f) {
    if(live->reader!=ReadHealth::ready || !e.pending || e.pending!=f.ticket || f.state==FileState::writing ||
       !live->storage || !live->network.synced || !timebar.request || !same_chart(e)) return false;
    return f.empty || f.state==FileState::read_failed || f.previous(live->storage) || (f.state==FileState::done && f.report.corrupt) ||
           (e.detached && (f.state==FileState::failed || f.state==FileState::space_unknown || f.state==FileState::unconfirmed));
}
static const char *export_problem(ChartRequest &r) {
    auto &u=timebar;
    if(!st.nvisible) return "请先在仪表左侧勾选曲线";
    if(live->medium==Media::isolated) return "无法导出，SD 卡已隔离。请联系维护人员";
    if(!live->storage) return "SD 卡不可用";
    if(live->reader!=ReadHealth::ready) return read_issue();
    if(!live->network.synced) return "请先校时再查历史";
    if(!u.result || u.pending) return u.pending?"正在读取所选时段":"等待读取历史记录";
    auto &t=*u.result;
    if(!t.ok || t.report.epoch!=Journal::epoch() || u.revision!=live->chart_revision || t.query.ticket!=u.ticket || t.query.mode!=u.mode)
        return "未读到当前曲线，请重选时段";
    if(!request_copy || live->medium!=Media::writable) return "SD 卡不可写";
    if(live->backlogged) return "请保持供电，补写结束后重新读取原时段";
    if(headroom(live->config,live->medium,live->health.disk_total,live->health.disk_used).copy_low)
        return "空间不足，请清理已备份的文件后重试";
    r.trend=&t;r.n=st.nvisible;r.content=chart_file_ui.choice;r.revision=u.revision;
    bool values=false,records=false;
    for(int i=0;i<r.n;i++) {
        int x=series_for(t.query,st.visible[i]);
        if(x<0) return "测点已变更，请重新读取";
        r.series[i]=x;
        values|=t.stats[x].count!=0;
        records|=t.stats[x].errors!=0;
    }
    if(!values && !records) return t.report.corrupt?"未找到匹配记录，无法确认时段完整性":"所选曲线在这段时间没有记录";
    if(!values && r.content!=Contents::selected) return "没有有效数值，可导出入库记录检查错误";
    return nullptr;
}
static void export_event(int id) {
    auto &e=chart_file_ui;auto &u=timebar;
    e.message=nullptr;
    if(id==chart_download) {
        if(live->download.paused() && !pending_receipt()) {
            e={};e.started_live=!u.span;u.popup=chart_download;return;
        }
        if(e.pending && e.pending==live->download.ticket && e.detached) {
            e.started_live=!u.span;u.popup=chart_download;return;
        }
        e={};e.started_live=!u.span;
        if(!u.span) {
            auto span=duration();query_again();u.span=span<60000?60000:span;u.frequency=0;
            u.until=live->network.utc_ms;u.mode=Statistic::mean;
        }
        u.popup=chart_download;
        return;
    }
    if(id==chart_reload) {
        if(live->reader!=ReadHealth::ready) return;
        if(u.recheck.until_ms) {
            if(!live->storage || !live->network.synced || live->download.state==FileState::writing) return;
            const auto old=u.recheck;
            e.pending=0;
            query_again();
            u.until=old.until_ms-1;u.span=old.until_ms-old.from_ms;
            return;
        }
        auto &f=live->download;
        if(!may_reload(e,f)) return;
        query_again();
        u.until=f.range.until_ms-1;u.span=f.range.until_ms-f.range.from_ms;
        u.mode=e.mode;u.frequency=e.frequency;
        e.detached=false;e.pending=0;
        return;
    }
    if(id==chart_stop) {
        if(!request_copy || !request_copy({},true,nullptr,0)) e.message="未能停止，请检查导出状态";
        return;
    }
    if(id==chart_reveal) {
#ifdef _WIN32
        if(!reveal_csv(live->download)) e.message="无法打开文件夹";
#endif
        return;
    }
    if(id==chart_range) {if(live->medium==Media::isolated || live->reader!=ReadHealth::ready) return;u.popup=time_menu;e.editing=true;return;}
    if(id==chart_close) {
        if(u.recheck.until_ms) query_again();
        if(e.pending && e.pending==live->download.ticket && live->download.empty) query_again();
        if(export_origin.active) {
            band=export_origin;export_origin={};
            query_again();u.span=band.original_span;u.until=band.original_end;
            u.frequency=band.original_frequency;u.mode=band.span?band.mode:Statistic::mean;
        }
        if(e.started_live && !e.detached && u.span) {query_again();u.span=0;u.until=0;}
        if(e.pending && e.pending==live->download.ticket &&
           (live->download.state==FileState::writing || live->download.directory==ReadHealth::recovering)) {
            e.detached=true;e.progress=nullptr;e.stop=nullptr;
        } else e={};
        u.popup=0;return;
    }
    if(u.recheck.until_ms || e.detached || (e.pending && e.pending==live->download.ticket && live->download.empty)) return;
    if(id==chart_summary || id==chart_records || id==chart_period) {
        auto choice=id==chart_period?Contents::period:id==chart_summary?Contents::summary:Contents::selected;
        if(e.choice==choice || live->download.state==FileState::writing) return;
        e.choice=choice;
        e.pending=0;return;
    }
    if(id==chart_write) {
        if(live->download.paused()) return;
        ChartRequest r{};
        e.message=export_problem(r);
        if(e.message || live->download.state==FileState::writing) return;
        if(!++file_ticket) ++file_ticket;
        r.ticket=file_ticket;
        if(request_copy(r.trend->query.range,false,&r,r.trend->report.epoch)) {
            e.pending=r.ticket;e.estimated=false;e.count=r.n;
            e.mode=r.trend->query.mode;e.step=r.trend->query.step;e.frequency=u.frequency;
            for(int i=0;i<r.n;i++) {
                auto &s=r.trend->stats[r.series[i]];
                e.estimated|=s.windows.estimated;
                e.series[i]={r.trend->query.keys[r.series[i]],line_color(i),s.count?s.aggregate(e.mode):NAN};
            }
        }
        else e.message="未能开始，请检查存储后重试";
    }
}
HC7_COMPACT static void export_panel(lv_obj_t *root) {
    auto &u=timebar;auto &e=chart_file_ui;
    const auto &f=live->download;
    e.source=Journal::epoch();
    if(e.shown==FileState::writing && (f.finishing || f.state!=FileState::writing)) e.message=nullptr;
    e.shown=f.state;e.stopping=f.stopping;e.finishing=f.finishing;e.progress=nullptr;
    e.paused=f.paused();e.sharing=live->network.sharing;
    if(f.paused()) {
        auto panel=modal(root,654,350);
        label(panel,25,41,336,"数据导出",ink,&hc20);
        key(panel,486,16,142,(export_origin.active || band.active)?"返回选区":e.started_live?"返回实时":"返回图表",chart_close);
        box(panel,25,81,604,1,rule);
        paused_copy(panel,25,112,604,f);
        if(live->network.sharing && live->storage && live->reader==ReadHealth::ready)
            label(panel,25,314,604,live->simulated?"模拟手机下载  ·  设置 / 数据下载":"手机下载入库记录  ·  设置 / 数据下载",muted,&hc16);
        return;
    }
    bool ours=e.pending && f.ticket==e.pending;
    bool busy=f.state==FileState::writing;
    if(!ours && f.content==Contents::archive && (f.finishing || e.observing_download)) {
        e.observing_download=true;
        auto panel=modal(root,524,238);
        label(panel,30,42,305,"原始数据下载",ink,&hc20);
        key(panel,350,16,144,band.active?"返回选区":e.started_live?"返回实时":"返回图表",chart_close);
        if(busy) e.progress=check_meter(panel,30,106,"正在核验文件");
        else {
            char line[128];
            bool good=f.state==FileState::done && !f.previous(live->storage) &&
                      !f.report.corrupt && !f.prior_uncertain && !f.residue;
            if(good) snprintf(line,sizeof line,"%s    %s    %lu 份 CSV",
                live->simulated?"模拟导出完成":"已导出到 SD 卡",f.name,(unsigned long)f.parts);
            else if(f.state==FileState::unconfirmed)
                snprintf(line,sizeof line,"文件编号 %08lX 未确认，请勿删除或使用",(unsigned long)f.uncertain_id);
            else strcpy(line,"请核对下载结果");
            label(panel,30,110,458,line,good?sky:danger,&hc18);
            key(panel,30,156,208,good?"查看下载结果":"查看异常详情",show_download_receipt,false,sky);
        }
        return;
    }
    bool done=ours && f.state==FileState::done;
    bool old=done && f.previous(live->storage);
    const bool recheck=u.recheck.until_ms && !done && !(ours && busy);
    bool locked=busy || recheck || e.detached || (ours && f.empty);
    bool frozen=ours && (locked || done);
    bool reload=may_reload(e,f);
    bool summary=e.choice==Contents::summary,whole=e.choice==Contents::period;
    ChartRequest r{};auto problem=export_problem(r);
    char b[206],from[25],until[25],step[32];
    int count=frozen?e.count:st.nvisible;
    int h=380+((count+1)/2)*32;
    auto p=modal(root,792,h);
    label(p,26,40,158,"图表数据导出",ink,&hc20);
    key(p,622,16,144,export_origin.active || band.active?"返回选区":e.started_live?"返回实时":"返回图表",chart_close);
    auto t=u.result && u.result->ok?u.result:nullptr;
    if(frozen || t || recheck) {
        Span span=recheck?u.recheck:frozen?f.range:t->query.range;
        exact_time(from,span.from_ms);
        exact_time(until,span.until_ms);
        snprintf(b,sizeof b,"%s   至   %s",from,until);
        label(p,26,97,567,b,ink,&hc18);
    } else label(p,26,97,497,"当前图表时段",muted);
    if(!busy && !e.detached && !old && live->medium!=Media::isolated && live->reader==ReadHealth::ready) key(p,622,73,144,"修改时段",chart_range,false,sky);
    snprintf(b,sizeof b,"%s   ·   %s   ·   不含结束时刻",e.started_live?"已固定时段":"图表时段",zone_name());
    if(done && reload) snprintf(b,sizeof b,"%s   ·   不含结束时刻",zone_name());
    label(p,175,40,done && reload?265:441,b,muted,&hc16);
    box(p,26,133,740,1,rule);
    auto mode=mode_names[unsigned(frozen?e.mode:u.mode)];
    bool estimated=frozen && e.estimated;
    uint64_t rows=0;
    for(int i=0;i<count;i++) {
        int x=28+i%2*372,y=162+32*(i/2);
        auto k=frozen?e.series[i].key:metric_key(st.visible[i]);
        auto &field=lookup(k.protocol)->field[k.metric];
        int source=!frozen && t?series_for(t->query,st.visible[i]):-1;
        auto stats=source<0?nullptr:&t->stats[source];
        if(stats) {estimated|=stats->windows.estimated;rows+=stats->windows.count;}
        box(p,x,y-5,11,11,frozen?e.series[i].color:line_color(i),6);
        snprintf(b,sizeof b,"%s   地址 %u",field.title,k.address);
        label(p,x+22,y,178,b,ink,&hc16);
        if(whole && !old) {
            double value=frozen?e.series[i].value:stats && stats->count?stats->aggregate(u.mode):NAN;
            if(isfinite(value)) reading(b,sizeof b,value,field.unit,k.protocol==Protocol::corrosion && !k.metric);
            else strcpy(b,"—");
            if(count==1) {
                char title[64];snprintf(title,sizeof title,"整段%s",mode);
                label(p,x+290,y,142,title,muted,&hc16);
                label(p,x+438,y,295,b,ink,&hc20,LV_TEXT_ALIGN_RIGHT);
            } else label(p,x+172,y,180,b,ink,&hc16,LV_TEXT_ALIGN_RIGHT);
        } else label(p,x+192,y,152,field.unit,muted,&hc16);
    }
    duration_label(frozen?e.step:interval(u.span,steps[u.frequency]),step,sizeof step);
    if(old) {
        char kind[80];
        if(whole) snprintf(kind,sizeof kind,"整段%s",mode);
        else if(summary) snprintf(kind,sizeof kind,"每 %s%s",step,mode);
        else strcpy(kind,"入库记录");
        snprintf(b,sizeof b,"上次导出    %s%s    ·    %lu 份 CSV    ·    %s    ·    %llu 行数据",
                 f.parts>1?"文件夹 ":"",f.name,(unsigned long)f.parts,kind,(unsigned long long)f.rows);
        label(p,26,h-121,740,b,muted,&hc18);
        const char *reason=live->medium==Media::isolated?"无法导出，SD 卡已隔离。请联系维护人员":!live->storage?"SD 卡不可用，恢复后可重新读取原时段":
            live->reader!=ReadHealth::ready?read_issue():!live->network.synced?"存储已变化，请先校时":!reload?"存储已变化，请返回图表重选曲线":"存储已变化，请核对 SD 卡。重读后需再次导出";
        label(p,26,h-182,740,reason,danger,&hc18);
        if(reload) key(p,26,h-73,220,"重新读取原时段",chart_reload,true);
        b[0]=0;
        if(f.report.corrupt) snprintf(b,sizeof b,"上次未读出 %lu 条",(unsigned long)f.report.corrupt);
        if(f.report.undated) snprintf(b+strlen(b),sizeof(b)-strlen(b),"  未校时 %lu 条",(unsigned long)f.report.undated);
        if(estimated) strcat(b,"  含推算时间");
        char prior[164]{};
        previous_copy(prior,f);
        if(*b) label(p,258,(f.residue || *prior)?h-69:h-49,508,b,danger,&hc16,LV_TEXT_ALIGN_RIGHT);
        if(*prior && f.residue) {
            snprintf(b,sizeof b,"原卡 %.8s.TMP 未清理",f.name);
            label(p,26,h-153,740,b,danger,&hc16);
        }
        if(*prior || f.residue) label(p,258,h-37,508,*prior?prior:"上次临时目录未清理，请检查原卡",danger,&hc16,LV_TEXT_ALIGN_RIGHT);
        return;
    }
    if(ours && f.state==FileState::unconfirmed) {
        snprintf(b,sizeof b,"文件编号  %08lX",(unsigned long)f.uncertain_id);
        label(p,26,h-178,370,f.check_original(live->storage)?"上次导出未确认，请检查原卡":"导出结果未确认",danger,&hc20);
        label(p,402,h-178,363,b,ink,&hc18,LV_TEXT_ALIGN_RIGHT);
        label(p,26,h-129,740,"原文件请交维护人员核查，请勿删除或使用",ink,&hc18);
        if(recheck || e.detached) {
            if(!busy && live->storage && live->network.synced && live->reader==ReadHealth::ready && (recheck || reload)) {
                key(p,26,h-73,220,"重新读取原时段",chart_reload,false,sky);
                label(p,266,h-49,495,"重读后需再次导出，另存为新文件",muted,&hc16);
            }
            else if(!busy) label(p,26,h-49,740,live->medium==Media::isolated?"SD 卡已隔离，请联系维护人员":!live->storage?"请检查 SD 卡":live->reader!=ReadHealth::ready?read_issue():!live->network.synced?
                       "请先校时":"测点已变，请返回图表重选",danger,&hc16);
        } else if(!busy && !problem) {
            if(whole) snprintf(b,sizeof b,"整段%s    ·    %d 行",mode,st.nvisible);
            else if(summary) snprintf(b,sizeof b,"每 %s%s    ·    %d 行",step,mode,st.nvisible*t->size);
            else snprintf(b,sizeof b,"入库记录    ·    %llu 行",(unsigned long long)rows);
            label(p,26,e.message?h-69:h-49,490,b,muted,&hc16);
            if(e.message) label(p,26,h-37,490,"另存未开始，请重试",danger,&hc16);
            key(p,546,h-73,220,"按原时段另存",chart_write,true);
        }
        else if(problem) label(p,26,h-49,740,problem,muted,&hc16);
        return;
    }
    char history[164]{};
    if(!done) previous_copy(history,f);
    if(recheck) {
        if(whole) snprintf(b,sizeof b,"整段%s",mode);
        else if(summary) snprintf(b,sizeof b,"每 %s%s",step,mode);
        else strcpy(b,"入库记录");
        label(p,26,h-181,740,b,muted,&hc18);
        const char *reason=live->medium==Media::isolated?"无法导出，SD 卡已隔离。请联系维护人员":!live->storage?"SD 卡不可用，恢复后可重新读取原时段":live->reader!=ReadHealth::ready?read_issue():!live->network.synced?"设备时钟未同步":
            ours && f.state==FileState::cancelled?"导出已停止，未生成导出文件。存储状态已变化":
            ours?"未生成导出文件，存储状态已变化":"存储状态已变化，请重新读取后确认";
        label(p,26,h-(ours && f.residue?135:117),730,reason,danger,&hc18);
        if(!busy && live->storage && live->network.synced && live->reader==ReadHealth::ready) key(p,26,h-73,220,"重新读取原时段",chart_reload,true);
        if(ours && f.residue) label(p,26,h-102,730,"临时目录未清理，请检查存储",danger,&hc16);
        if(*history) label(p,258,h-49,508,history,danger,&hc16,LV_TEXT_ALIGN_RIGHT);
        return;
    }
    if(ours && busy) {
        if(whole) snprintf(b,sizeof b,"整段%s",mode);
        else if(summary) snprintf(b,sizeof b,"每 %s%s",step,mode);
        else strcpy(b,"入库记录");
        box(p,26,h-211,740,1,rule);
        label(p,26,h-181,740,b,muted,&hc18);
        if(f.finishing) e.progress=check_meter(p,26,h-139,"正在核验文件");
        else {
            bool failed_stop=e.message && !f.stopping;
            const char *writing=live->simulated?"正在导出 CSV  ·  模拟导出":"正在导出 CSV  ·  请勿拔卡";
            label(p,26,h-134,494,f.stopping?"正在停止导出":failed_stop?e.message:writing,failed_stop?danger:sky);
            e.progress=label(p,26,*history?h-49:h-85,263,"",ink,&hc16);
            if(!f.stopping) e.stop=key(p,305,h-73,180,"停止导出",chart_stop,false,danger);
        }
        if(*history) label(p,26,f.finishing?h-30:h-91,738,history,danger,&hc16);
        return;
    }
    auto choice=box(p,26,h-210,740,56,bg,12);
    auto option=[&](int x,int width,const char *title,int id,bool selected) {
        // The underline is a separate child, positioned in the full tab.
        auto tab=box(choice,x,4,width,48,button,11,locked?0:id);
        label(tab,2,24,width-4,title,selected?sky:locked?muted:ink,&hc18,LV_TEXT_ALIGN_CENTER);
        if(selected) box(tab,width/2-25,43,50,3,sky);
    };
    snprintf(b,sizeof b,"每 %s%s",step,mode);
    option(4,256,b,chart_summary,summary);
    snprintf(b,sizeof b,"整段%s",mode);
    option(268,226,b,chart_period,whole);
    option(502,234,"入库记录",chart_records,!summary && !whole);
    if(done) {
        snprintf(b,sizeof b,"%s%s%s    %lu 份 CSV    %llu 行数据",f.prior_uncertain?"已保存    ":live->simulated?"临时目录 / ":"SD 卡 / ",
                f.parts>1?"文件夹 ":"",f.name,(unsigned long)f.parts,(unsigned long long)f.rows);
        label(p,26,h-122,535,b,ink);
        label(p,566,h-122,200,f.report.corrupt?"完整性未知":live->simulated?"模拟导出完成":"导出完成",
              f.report.corrupt?danger:sky,&hc18,LV_TEXT_ALIGN_RIGHT);
#ifdef _WIN32
        key(p,26,h-73,174,e.message && (f.prior_uncertain || f.residue)?"重试打开文件夹":"打开文件夹",chart_reveal,false,sky);
#endif
        if(reload) key(p,448,16,162,"重新读取",chart_reload,true);
        char prior[164]{};
        previous_copy(prior,f);
        const char *msg=*prior?prior:f.residue?"临时目录未清理，请检查存储":e.message;
        if(f.residue && *prior) {
            snprintf(b,sizeof b,"%.8s.TMP 未清理",f.name);
            label(p,212,h-95,552,b,danger,&hc16,LV_TEXT_ALIGN_RIGHT);
        }
        if(f.report.corrupt || f.report.undated || estimated) {
            b[0]=0;
            if(f.report.corrupt) snprintf(b,sizeof b,"未读出 %lu 条，归属未知",(unsigned long)f.report.corrupt);
            if(f.report.undated) snprintf(b+strlen(b),sizeof(b)-strlen(b),"  未校时 %lu 条",(unsigned long)f.report.undated);
            if(estimated) strcat(b,"  含推算时间");
            label(p,212,(f.residue || msg)?h-69:h-49,552,b,danger,&hc16,LV_TEXT_ALIGN_RIGHT);
        }
        if(msg) label(p,212,h-37,552,msg,danger,&hc16,LV_TEXT_ALIGN_RIGHT);
        return;
    }
    const char *msg=e.message?e.message:busy?"设置中的数据下载正在进行，完成后可重试":problem;
    if(ours) {
        const char *reason=f.state==FileState::cancelled?"已停止":f.empty?"入库记录已变化":
             f.state==FileState::read_failed?"历史记录读取中断":f.state==FileState::space_unknown?"无法查询剩余空间":
             f.state==FileState::low_space?"存储空间不足":"导出失败";
        const char *action=f.state==FileState::cancelled?"":reload?"":live->reader==ReadHealth::recovering?"，正在自动恢复":live->reader==ReadHealth::unresolved?"，请联系维护人员":e.detached && !same_chart(e)?"，测点已变，请返回后重选":
             e.detached?"，请返回后重新选择时段":
             problem?"，请返回图表检查":f.empty?"，请修改时段重新读取":"，请检查存储卡后重试";
        snprintf(b,sizeof b,"%s，未生成导出文件%s",reason,action);
        msg=b;
    }
    if(msg) label(p,26,h-(ours && f.residue?135:117),730,msg,(busy || u.pending || (ours && f.state==FileState::cancelled))?muted:danger,&hc16);
    else {
        if(whole) snprintf(b,sizeof b,"每条曲线一个%s    ·    共 %d 行",mode,st.nvisible);
        else if(summary) snprintf(b,sizeof b,"%d 条曲线   ×   每条 %d 行    ·    共 %d 行%s",
            st.nvisible,t->size,st.nvisible*t->size,summary?"    ·    缺失值留空":"");
        else snprintf(b,sizeof b,"%d 条曲线    ·    各测点按入库时间逐行导出，含样本数和错误次数",st.nvisible);
        label(p,26,h-117,733,b,ink,&hc16);
    }
    bool residue=ours && f.residue;
    snprintf(b,sizeof b,"%s   ·   CSV   ·   UTC%s",live->simulated?"模拟数据":"SD 卡",estimated?"   ·   含推算时间":"");
    if(residue) label(p,26,h-102,730,"临时目录未清理，请检查存储",danger,&hc16);
    if(*history) label(p,reload?258:26,h-49,508,history,danger,&hc16);
    else if(!reload) label(p,26,h-49,508,b,muted,&hc16);
    if(reload) key(p,26,h-73,220,"重新读取原时段",chart_reload,true);
    else if(!busy && !problem && !locked) {
        if(whole) rows=st.nvisible;
        else if(summary) rows=uint64_t(st.nvisible)*t->size;
        snprintf(b,sizeof b,"%s %llu 行",ours && !f.empty && f.state!=FileState::cancelled?"重试导出":"导出",(unsigned long long)rows);
        key(p,546,h-73,220,b,chart_write,true);
    }
}
