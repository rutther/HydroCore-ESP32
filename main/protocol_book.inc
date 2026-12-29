// This sheet only inspects the loaded decoder. It never selects a model,
// changes a pending bus edit, sends a request or refreshes a saved packet.
enum {book_exit_history=2409,book_open=2410,book_draft,book_packet,book_close,book_prev,book_next,book_settings,book_scan,book_accept,book_connect,book_row=2420};
struct ProtocolBook {
    bool open=false,library=false,from_log=false;
    bool from_wire=false,settings=false;
    int offset=0,page=0;
    Protocol viewed=Protocol::none;
    static constexpr int rows=6;
    int stride() const {return viewed==Protocol::ph?4:5;}
    static int total() {return 3+(catalog && !catalog->broken?catalog->size():0);}
    static Protocol nth(int index) {
        if(index>=0) for(int i=1;i<64;++i) if(lookup(Protocol(i)) && !index--) return Protocol(i);
        return Protocol::none;
    }
    int staged=-1,first_new=0;
    uint64_t inspected=0;
    Reload rendered=Reload::idle;
    bool refreshing=false;
    bool offer_plan=false;
    // The review is immutable until the worker receives "apply".
    // A matching number alone must never authorize a different instrument.
    bool compatible(char *buf,size_t len) const {
        const auto &past=live->past;
        auto &reader=*catalog_refresh;
        unsigned matches=0;
        for(unsigned i=0;i<reader.additions();++i) {
            const unsigned code=reader.code(i);
            if(code>=64 || !past.required[code]) continue;
            if((past.conflicting & (uint64_t(1)<<code)) || reader.candidate(i)->identity!=past.required[code]) {
                snprintf(buf,len,"协议 %02u 与记录不符，请换回原文件后再检查",code);
                return false;
            }
            ++matches;
        }
        if(!matches) {
            snprintf(buf,len,"卡内没有所需协议，请换回原文件后再检查");
            return false;
        }
        snprintf(buf,len,"记录需要 %u 个型号，另含 %u 个。取消后重启仍会读卡",matches,reader.additions()-matches);
        return true;
    }
    static constexpr int preview_rows=5;
    bool changed() const {
        return open && refreshing && catalog_refresh && rendered!=catalog_refresh->step();
    }
    void update_event(int id) {
        auto &reader=*catalog_refresh;
        auto current=reader.step();
        // A worker may complete after the last paint and before release.
        // Never consume a result that has not yet been displayed.
        if(rendered==Reload::scan || rendered==Reload::apply) {
            if(id==book_close) open=false;
            return;
        }
        if(current!=rendered) return;
        if(id==book_close) {
            if(live->medium!=Media::isolated && staged>=0) {inspected|=uint64_t(1)<<staged;staged=-1;return;}
            if(!reader.dismiss()) {open=false;return;}
            refreshing=false;return;
        }
        if(current==Reload::review && staged<0) {
            int n=int(reader.additions());
            char check[160];
            if(id==book_accept && (!from_log || compatible(check,sizeof check)) && reader.accept()) {
                first_new=0;
            }
            if(id==book_next && first_new+preview_rows<n) first_new+=preview_rows;
            if(id==book_prev && first_new>=preview_rows) first_new-=preview_rows;
            if(id>=book_row && id<book_row+preview_rows && first_new+id-book_row<n)
                staged=first_new+(id-book_row);
        }
        if(id==book_scan && !reader.busy() && current!=Reload::review) {inspected=0;first_new=0;reader.request();}
    }
    void event(int id,Protocol draft,Protocol packet) {
        if(!open) {
            from_log=false;
            offset=0;library=id==book_open;from_wire=id==book_packet;settings=false;
            viewed=id==book_draft?draft:id==book_packet?packet:Protocol::none;
            open=library || lookup(viewed);
            staged=-1;first_new=0;inspected=0;
            refreshing=library && catalog_refresh && catalog_refresh->step()!=Reload::idle;
            return;
        }
        if(live->medium==Media::isolated && (id==book_scan || id==book_accept)) return;
        if(refreshing) {update_event(id);return;}
        if(id==book_scan && library && catalog_refresh && !lookup(viewed)) {
            staged=-1;first_new=0;
            inspected=0;refreshing=catalog_refresh->request();
            return;
        }
        if(id==book_settings && parameter(viewed,0)) {settings=!settings;page=0;return;}
        if(id==book_close) {
            settings=false;
            if(library && lookup(viewed)) viewed=Protocol::none;
            else open=false;
        } else if(settings) {
            if(id==book_prev && page) --page;
            if(id==book_next && parameter(viewed,stride()*(page+1))) ++page;
        } else if(!lookup(viewed)) {
            if(id==book_prev && offset>=rows) offset-=rows;
            if(id==book_next && offset+rows<total()) offset+=rows;
            if(id>=book_row && id<book_row+rows) viewed=nth(offset+id-book_row);
        }
    }
    void parameters(lv_obj_t *p,int count) {
        int first=page*stride();
        char buf[80];
        label(p,24,87,310,"参数寄存器（从 0 计）   FC03",muted,&hc16);
        if(viewed==Protocol::ph && !page)
            label(p,606,87,318,"模式 0 为 pH，1 为 ORP",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        if(count>stride()) {
            snprintf(buf,sizeof buf,"%d / %d",page+1,(count+stride()-1)/stride());
            key(p,335,64,64,LV_SYMBOL_UP,page?book_prev:0,false,page?sky:rule,&lv_font_montserrat_16);
            label(p,402,87,92,buf,ink,&hc16,LV_TEXT_ALIGN_CENTER);
            key(p,499,64,64,LV_SYMBOL_DOWN,first+stride()<count?book_next:0,false,first+stride()<count?sky:rule,&lv_font_montserrat_16);
        }
        auto t=box(p,16,119,918,49+52*(count<stride()?count:stride()),bg,10);
        const char *headers[]={"参数名称","单位","寄存器","类型","字节序"};
        int x[]={22,284,438,609,790,913};
        for(int i=0;i<5;i++) label(t,x[i],25,x[i+1]-x[i],headers[i],muted,&hc16);
        for(int j=0;j<stride() && first+j<count;j++) {
            // The live reader groups common settings first. This reference
            // follows the manual's address order without changing reader IDs.
            const Field *f=nullptr;
            for(int k=0;k<count && !f;k++) {
                const auto *candidate=parameter(viewed,k);
                int rank=0;
                for(int h=0;h<count;h++) if(parameter(viewed,h)->reg<candidate->reg) ++rank;
                if(rank==first+j) f=candidate;
            }
            if(!f) continue;
            int y=74+j*52;
            box(t,16,y-26,886,1,rule);
            if(f->integer) snprintf(buf,sizeof buf,"%u",f->reg);
            else snprintf(buf,sizeof buf,"%u – %u",f->reg,f->reg+1);
            const char *data[]={f->title,*f->unit?f->unit:"—",buf,f->integer?"U16":"Float32",f->integer?"AB":"CDAB"};
            for(int i=0;i<5;i++) label(t,x[i],y,x[i+1]-x[i],data[i],ink,&hc16);
        }
    }
    void details(lv_obj_t *root) {
        auto item=staged>=0?catalog_refresh->candidate(staged):instrument(viewed);
        auto m=item?&item->map:lookup(viewed);
        if(!m) return;
        bool ph=viewed==Protocol::ph;
        int count=0;
        if(!item) while(parameter(viewed,count)) ++count;
        int fields=m->count+(ph?2:0);
        int parameter_rows=count<stride()?count:stride();
        int h=184+52*(parameter_rows>fields?parameter_rows:fields);
        auto p=modal(root,950,h);
        char buf[178];
        label(p,24,39,146,m->name,ink,&hc20);
        snprintf(buf,sizeof buf,"%s    /    %s",item?item->vendor:vendor_of(viewed),item?item->model:model_of(viewed));
        label(p,176,39,427,buf,ink,&hc16);
        if(count) key(p,604,15,159,settings?"看采集寄存器":"看参数寄存器",book_settings,false,sky);
        key(p,779,15,147,staged>=0?"返回新增列表":library?"返回协议库":from_wire?"返回报文":"返回接入",book_close);
        if(settings) {parameters(p,count);return;}
        snprintf(buf,sizeof buf,"%s协议编号 %02u       FC%02u       起始寄存器 %u（从 0 计）       读取 %u 个寄存器",
                 staged>=0?"待载入":item?"扩展":"内置",staged>=0?catalog_refresh->code(staged):unsigned(viewed),item?item->fc:function_code(viewed),m->first,item?item->words:register_count(viewed));
        label(p,24,87,ph?570:895,buf,muted,&hc16);
        if(ph) label(p,606,87,318,"模式 0 为 pH，1 为 ORP",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        auto table=box(p,16,119,918,49+fields*52,bg,10);
        auto cell=[&](int col,int y,const char *value,bool head=false) {
            constexpr int x[]={10,128,269,393,493,593,751,905};
            bool right=col>=5;
            label(table,x[col]+6,y,x[col+1]-x[col]-12,value,head?muted:ink,&hc16,
                  right?LV_TEXT_ALIGN_RIGHT:LV_TEXT_ALIGN_LEFT);
        };
        const char *headers[]={"测点","单位","寄存器","类型","字节序","倍率","偏移"};
        for(int i=0;i<7;i++) cell(i,25,headers[i],true);
        for(int i=0;i<m->count;i++) {
            int y=74+i*52;
            box(table,16,y-26,886,1,rule);
            const RegisterValue *f=item?&item->fields[i]:nullptr;
            const int type=f?f->type:2,order=item?item->order:1;
            const unsigned reg=m->first+(f?f->offset:2*i);
            static constexpr const char *types[]={"U16","I16","Float32","U32","I32"};
            static constexpr const char *orders[]={"ABCD","CDAB","BADC","DCBA"};
            const auto &field=m->field[i];
            cell(0,y,field.title);cell(1,y,*field.unit?field.unit:"—");
            if(type>=2) snprintf(buf,sizeof buf,"%u – %u",reg,reg+1);
            else snprintf(buf,sizeof buf,"%u",reg);
            cell(2,y,buf);cell(3,y,types[type]);
            cell(4,y,type>=2?orders[order]:order>=2?"BA":"AB");
            protocol_number(buf,f?f->scale:1);cell(5,y,buf);
            protocol_number(buf,f?f->bias:0);cell(6,y,buf);
        }
        if(ph) for(int i=0;i<2;i++) {
            int y=74+(m->count+i)*52;
            box(table,16,y-26,886,1,rule);
            cell(0,y,i?"测量模式":"报警原码");cell(1,y,"—");cell(2,y,i?"8":"7");
            cell(3,y,"U16");cell(4,y,"AB");
            cell(5,y,"—");cell(6,y,"—");
        }
    }
    void update_sheet(lv_obj_t *root) {
        auto &reader=*catalog_refresh;
        rendered=reader.step();
        if(live->medium==Media::isolated && !reader.busy() && rendered!=Reload::installed) {
            auto p=modal(root,610,205);
            label(p,25,43,550,"SD 卡已隔离",danger,&hc20);
            label(p,25,91,550,"协议载入暂停，已载入的协议仍可使用",ink,&hc18);
            key(p,435,137,150,"返回协议库",book_close);
            return;
        }
        if(rendered==Reload::review) {
            if(staged>=0) {details(root);return;}
            int n=int(reader.additions()),lines=n<preview_rows?n:preview_rows;
            auto p=modal(root,904,198+lines*60);
            char buf[108];
            snprintf(buf,sizeof buf,"待载入 %d 个型号",n);
            label(p,23,41,215,buf,ink,&hc20);
            snprintf(buf,sizeof buf,"原有扩展 %u 个",reader.initial);
            label(p,238,41,224,buf,muted,&hc16);
            if(n>preview_rows) {
                key(p,488,16,64,LV_SYMBOL_UP,first_new?book_prev:0,false,first_new?sky:rule,&lv_font_montserrat_16);
                snprintf(buf,sizeof buf,"%d / %d",first_new/preview_rows+1,(n+preview_rows-1)/preview_rows);
                label(p,556,40,99,buf,ink,&hc16,LV_TEXT_ALIGN_CENTER);
                key(p,661,16,64,LV_SYMBOL_DOWN,first_new+lines<n?book_next:0,false,first_new+lines<n?sky:rule,&lv_font_montserrat_16);
            }
            key(p,748,16,132,"取消",book_close);
            label(p,32,93,80,"协议编号",muted,&hc16);
            label(p,116,93,125,"仪表",muted,&hc16);
            label(p,246,93,210,"厂牌",muted,&hc16);
            label(p,471,93,215,"型号",muted,&hc16);
            label(p,696,93,134,"功能码",muted,&hc16);
            for(int j=0;j<lines && j+first_new<n;j++) {
                auto d=reader.candidate(first_new+j);
                bool seen=inspected & (uint64_t(1)<<(first_new+j));
                auto b=box(p,17,115+60*j,870,54,seen?rule:button,9,book_row+j);
                if(seen) box(b,3,9,4,36,sky,2);
                snprintf(buf,sizeof buf,"%02u",reader.code(first_new+j));label(b,15,27,74,buf,sky,&hc16);
                label(b,99,27,126,d->name,ink,&hc16);
                label(b,229,27,218,d->vendor,muted,&hc16);
                label(b,454,27,218,d->model,sky,&hc16);
                snprintf(buf,sizeof buf,"FC%02u",d->fc);
                label(b,679,27,122,buf,ink,&hc16);
                label(b,800,27,61,seen?"已看":"查看",seen?muted:sky,&hc16,LV_TEXT_ALIGN_CENTER);
            }
            char status[160];
            bool allowed=!from_log || compatible(status,sizeof status);
            label(p,25,151+lines*60,604,from_log?status:"载入整批协议。取消只影响本次，重启仍会读卡",allowed?muted:danger,&hc16);
            snprintf(buf,sizeof buf,"载入全部 %d 个",n);
            if(allowed) key(p,656,128+lines*60,225,n==1?"确认载入":buf,book_accept,true);
            return;
        }
        auto p=modal(root,616,222);
        bool busy=rendered==Reload::scan || rendered==Reload::apply;
        bool good=rendered==Reload::same || rendered==Reload::installed;
        const char *title="存储卡读取失败",*text="当前协议未变";
        char buf[120];
        switch(rendered) {
        case Reload::scan:title="正在检查协议库";text="HC7MAP.BIN";break;
        case Reload::apply:title="正在核对并载入";text="HC7MAP.BIN";break;
        case Reload::missing:title="未找到扩展协议库";text="请检查存储卡根目录的 HC7MAP.BIN";break;
        case Reload::bad:title="协议文件无效";text="请用电脑重新生成 HC7MAP.BIN，当前协议未变";break;
        case Reload::conflict:title="协议定义冲突";text="请保留原有编号、定义及顺序，再追加新型号";break;
        case Reload::changed:title="确认期间文件已变化";text="当前协议未变，请重新检查";break;
        case Reload::restart:title="原协议库未正常加载";text="请恢复原文件后重启检查";break;
        case Reload::same:title="与卡内协议一致";text="没有发现新增型号";break;
        case Reload::installed:
            title="协议已载入";
            snprintf(buf,sizeof buf,"新增 %u 个型号，可在设备接入中选用",reader.additions());text=buf;break;
        default:break;
        }
        bool damaged_result=false;
        bool empty_history=false;
        if(from_log && rendered==Reload::installed) {
            const auto &past=live->past;
            const unsigned left=past.unresolved;
            if(!past.recoverable) text="需重启才能重新读取往次记录";
            else if(past.models!=catalog->size() && live->medium==Media::isolated) {
                text="存储卡已隔离，往次记录未更新。请联系维护人员";
                damaged_result=true;
            }
            else if(past.models!=catalog->size()) text="正在重新读取往次记录";
            else if(past.state==AuditState::failed) {
                damaged_result=true;
                if(past.damaged && left) snprintf(buf,sizeof buf,"存储异常，往次有 %u 条损坏，%u 条缺协议",past.damaged,left);
                else if(past.damaged) snprintf(buf,sizeof buf,"存储异常，往次 %u 条损坏，请检查存储卡",past.damaged);
                else if(left) snprintf(buf,sizeof buf,"存储异常，往次仍有 %u 条缺协议，请检查存储卡",left);
                else if(past.history.used) snprintf(buf,sizeof buf,"往次可查看 %d 条，存储异常，请检查存储卡",int(past.history.used));
                else snprintf(buf,sizeof buf,"记录存储异常，请检查存储卡");
                text=buf;
            }
            else if(past.damaged) {
                damaged_result=true;
                empty_history=!left && !past.history.used && past.state==AuditState::ready;
                if(left) snprintf(buf,sizeof buf,"往次记录中有 %u 条损坏，另有 %u 条缺协议",past.damaged,left);
                else if(past.history.used) snprintf(buf,sizeof buf,"往次记录中有 %u 条损坏，可查看最近 %d 条有效记录",past.damaged,int(past.history.used));
                else if(live->log.used) snprintf(buf,sizeof buf,"往次 %u 条损坏，本次开机有 %d 条记录",past.damaged,int(live->log.used));
                else snprintf(buf,sizeof buf,"往次 %u 条损坏，本次开机暂无记录",past.damaged);
                text=buf;
            }
            else {
                unsigned recovered=past.recovered;
                snprintf(buf,sizeof buf,"已恢复 %u 条判断记录，仍有 %u 条缺协议",recovered,left);
                text=buf;
            }
        }
        if(from_log && rendered==Reload::same) text="请恢复原协议文件，再重启核对";
        char installed[96];
        if(damaged_result && reader.additions()) {
            snprintf(installed,sizeof installed,"协议已载入  ·  新增 %u 个型号",reader.additions());
            if(reader.additions()<=2) {
                char names[128];
                snprintf(names,sizeof names,"协议已载入  ·  %s%s%s",reader.candidate(0)->model,
                         reader.additions()>1?" / ":"",reader.additions()>1?reader.candidate(1)->model:"");
                if(strlen(names)<sizeof installed && fits(names,&hc20,550)) strcpy(installed,names);
            }
            title=installed;
        }
        label(p,26,46,558,title,good || busy?ink:danger,&hc20);
        label(p,26,97,564,text,damaged_result?danger:muted,&hc18);
        if(!busy && !good && rendered!=Reload::restart) key(p,282,149,140,"重新检查",book_scan,false,sky);
        if(busy) key(p,25,149,163,"后台处理",book_close);
        else {
            if(empty_history) {
                offer_plan=!live->log.used;
                key(p,25,149,177,offer_plan?"返回自动计划":"查看本次记录",book_exit_history,true);
                key(p,222,149,184,"返回往次记录",book_connect);
            }
            else if(rendered==Reload::installed) key(p,25,149,177,from_log?"返回判断记录":"去设备接入",book_connect,true);
            key(p,440,149,149,"返回协议库",book_close);
        }
    }
    void draw(lv_obj_t *root) {
        if(refreshing) {update_sheet(root);return;}
        if(lookup(viewed)) {details(root);return;}
        int n=total(),shown=n<rows?n:rows;
        auto p=modal(root,904,144+shown*61);
        char buf[78];bool damaged=catalog && catalog->broken;
        label(p,24,40,118,"协议库",ink,&hc20);
        snprintf(buf,sizeof buf,"内置 3    /    扩展 %d",n-3);
        if(from_log && catalog && live->past.models!=catalog->size()) strcpy(buf,"往次记录未更新");
        else if(from_log) for(unsigned code=4;code<64;++code) if(live->past.required[code]) {
            snprintf(buf,sizeof buf,"记录需要协议 %02u",code);break;
        }
        bool missing=!catalog && (live->medium==Media::missing || live->medium==Media::isolated || live->medium==Media::inaccessible);
        label(p,146,40,damaged || missing?310:180,damaged?"扩展协议库读取失败":missing?"存储卡不可用，只有内置协议":buf,damaged || missing?danger:muted,&hc16);
        if(catalog && !damaged && live->medium==Media::isolated) label(p,331,40,150,from_log?"请联系维护人员":"卡内载入暂停",danger,&hc16);
        else if(catalog_refresh && !damaged && !missing) key(p,333,16,136,"预览卡内协议",book_scan,false,sky);
        if(n>rows) {
            snprintf(buf,sizeof buf,"%d / %d",offset/rows+1,(n+rows-1)/rows);
            key(p,488,16,64,LV_SYMBOL_UP,offset?book_prev:0,false,offset?sky:rule,&lv_font_montserrat_16);
            label(p,556,40,99,buf,ink,&hc16,LV_TEXT_ALIGN_CENTER);
            key(p,661,16,64,LV_SYMBOL_DOWN,offset+rows<n?book_next:0,false,offset+rows<n?sky:rule,&lv_font_montserrat_16);
        }
        key(p,746,16,134,"关闭",book_close);
        label(p,29,100,91,"协议编号",muted,&hc16);
        label(p,255,100,219,"厂牌",muted,&hc16);
        label(p,486,100,232,"型号",muted,&hc16);
        label(p,115,100,128,"仪表",muted,&hc16);
        label(p,732,100,130,"已接入",muted,&hc16);
        for(int j=0;j<rows && offset+j<n;j++) {
            auto code=nth(offset+j);int used=0;
            for(auto &s:live->config.sensors) if(s.protocol==code) ++used;
            auto b=box(p,17,124+j*61,870,55,button,9,book_row+j);
            snprintf(buf,sizeof buf,"%02d",int(code));label(b,12,27,72,buf,muted);
            label(b,238,27,222,vendor_of(code),ink,&hc16);
            label(b,469,27,238,model_of(code),ink,&hc16);
            label(b,98,27,134,lookup(code)->name,ink,&hc16);
            snprintf(buf,sizeof buf,"%d 台",used);
            label(b,715,27,91,used?buf:"—",used?ink:muted,&hc16);
            label(b,827,27,32,LV_SYMBOL_RIGHT,sky,&lv_font_montserrat_16);
        }
    }
} protocol_book;
