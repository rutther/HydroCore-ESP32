struct EdgeWait {
    uint16_t before=0,after=0;
    bool timed=false;
    void open(const Plan &r) {
        before=r.lead_s;after=r.tail_s;
        timed=r.trigger==Trigger::interval || r.trigger==Trigger::daily;
        st.picker=edge_open;
    }
    void draw(lv_obj_t *root) const {
        const int h=timed?354:274;
        auto p=modal(root,556,h);
        label(p,24,36,440,timed?"动作前后等待":"动作结束后等待",ink,&hc20);
        char b[56];
        int y=78;
        if(timed) {
            label(p,24,y+24,285,"触发后，开始动作前",ink);
            snprintf(b,sizeof b,"%u 秒",before);
            key(p,350,y,182,b,edge_lead,false,sky);
            y+=72;
        }
        label(p,24,y+24,285,"动作结束后，冷却前",ink);
        snprintf(b,sizeof b,"%u 秒",after);
        key(p,350,y,182,b,edge_tail,false,sky);
        label(p,24,y+82,512,"等待时不输出，其他计划不能使用这些通道",muted,&hc16);
        box(p,24,h-86,508,1,rule);
        key(p,218,h-67,145,"取消",cancel_pick);
        key(p,379,h-67,153,"确定",accept_pick,true);
    }
};
static EdgeWait edge_wait{};
// Isolate all picker edits, including the wait keypad, until the user accepts the list.
enum { group_parallel=408, group_serial, group_pause, group_clear };
enum { gap_panel=1920, gap_all, gap_first };
// The plan draft owns accepted waits. Closing a nested picker must not forget
// removed pairs, and cancelling a picker must not leak unconfirmed changes.
enum { arrange=1940, step_up, step_down=step_up+channels, step_clone=step_down+channels, step_drop=step_clone+channels, step_end=step_drop+channels };
constexpr int tags=actions+channels;
struct DraftPairs {
    uint8_t tag[channels]{};
    uint16_t saved[tags][tags]{};
    bool specific=false;
};
static DraftPairs draft_pairs{};
struct GroupPicker {
    Order order;
    uint8_t tag[channels]{};
    bool same_target(int a,int b) const {
        return st.draft.commands[order.id[a]].target==st.draft.commands[order.id[b]].target;
    }
    bool multiple() const {
        for(int i=0;i<order.count;++i)
            for(int j=0;j<i;++j) if(same_target(i,j)) return true;
        return false;
    }
    int uses(int id) const {
        int n=0;
        for(int i=0;i<order.count;++i) n+=order.id[i]==id;
        return n;
    }
    // Stable identity belongs to this occurrence, not just its action.
    void assign_tag(int index,bool fresh=false) {
        uint16_t used=0;
        for(int i=0;i<index;i++) used|=uint16_t(1u<<tag[i]);
        int id=order.id[index];
        if(used&(1u<<id)) {
            id=actions;
            while(used&(1u<<id)) ++id;
            fresh=true;
        }
        if(fresh) for(int k=0;k<tags;++k) pair_wait[id][k]=pair_wait[k][id]=0;
        tag[index]=uint8_t(id);
    }
    void drop(int index) {
        --order.count;
        for(int i=index;i<order.count;i++) {
            order.id[i]=order.id[i+1];
            tag[i]=tag[i+1];
        }
    }
    bool joined(const unsigned *values) const {
        for(int i=1;i<order.count;i++) if(!values[i-1] && same_target(i-1,i)) return true;
        return false;
    }

    bool serial;
    unsigned wait;
    static constexpr unsigned unset=65535;
    unsigned gaps[channels-1]{},edit[channels-1]{};
    int picking=-1;
    void begin(const Plan &r) {
        *this={};
        order=Order(r);serial=r.sequence!=0;wait=r.pause_s;
        if(serial && draft_pairs.specific) {
            specific=true;
            memcpy(pair_wait,draft_pairs.saved,sizeof pair_wait);
            memcpy(tag,draft_pairs.tag,sizeof tag);
        } else for(int n=0;n<order.count;n++) assign_tag(n);
        for(int k=1;k<order.count;k++) gaps[k-1]=r.before(k);
        remember();
    }
    bool varied() const {
        for(int k=1;k<order.count-1;k++) if(gaps[k]!=gaps[0]) return true;
        return false;
    }
    bool missing(const unsigned *values) const {
        for(int k=0;k<order.count-1;k++) if(values[k]>3600) return true;
        return false;
    }
    uint16_t pair_wait[tags][tags]{};
    bool specific=false,uniform_edit=false;
    void remember() {
        if(!specific && !varied() && !multiple()) return;
        specific=true;
        for(int k=0;k+1<order.count;++k)
            if(gaps[k]!=unset) pair_wait[tag[k]][tag[k+1]]=uint16_t(1+gaps[k]);
    }
    void remap() {
        for(int k=0;k+1<order.count;++k) {
            auto code=pair_wait[tag[k]][tag[k+1]];
            gaps[k]=!specific?wait:code?code-1u:unset;
        }
        if(order.count>=2 && !varied() && gaps[0]!=unset) wait=gaps[0];
    }
    void number(unsigned value) {
        if(picking==-1) {
            wait=value;specific=false;memset(pair_wait,0,sizeof pair_wait);
            for(auto &g:gaps) g=value;
            st.picker=choose_actions;
        } else {
            if(picking==-2) {uniform_edit=true;for(auto &g:edit) g=value;}
            else edit[picking]=value;
            st.picker=gap_panel;
        }
    }
    void gap_event(int id) {
        if(id==cancel_pick) st.picker=choose_actions;
        if(id==accept_pick && !missing(edit) && !joined(edit)) {
            memcpy(gaps,edit,sizeof gaps);wait=gaps[0];
            if(uniform_edit) {specific=false;memset(pair_wait,0,sizeof pair_wait);}
            remember();st.picker=choose_actions;
        }
        if(id==gap_all || (id>=gap_first && id<gap_first+order.count-1)) {
            picking=id==gap_all?-2:id-gap_first;
            st.number_text[0]=0;st.picker=group_pause;
        }
    }
    void draw_gaps(lv_obj_t *root) const {
        const int h=174+order.count*59;
        auto p=modal(root,728,h);
        label(p,24,36,340,"分步等待",ink,&hc20);
        key(p,510,12,194,"统一设置",gap_all,false,sky);
        const int x[]={24,92,324,453,555};
        const char *titles[]={"步骤","动作 / 执行器","距首步启动","运行","到下步等待"};
        for(int i=0;i<5;i++) label(p,x[i],85,i==4?149:x[i+1]-x[i],titles[i],muted,&hc16);
        char b[112];
        unsigned start=0;
        bool known=true;
        for(int i=0;i<order.count;i++) {
            int j=order.id[i],y=129+i*59;
            const auto &cmd=st.draft.commands[j];
            const auto &binding=st.draft.bindings[cmd.target-1];
            box(p,24,y-29,679,1,rule);
            snprintf(b,sizeof b,"%02d",i+1);
            label(p,x[0],y,57,b,muted);
            snprintf(b,sizeof b,"动作%02d  %s  %s",j+1,ports[cmd.target-1],equipment(binding));
            label(p,x[1],y,227,b,ink,&hc16);
            snprintf(b,sizeof b,"+%u 秒",start);
            label(p,x[2],y,127,!i?"立即":known?b:"待定",ink,&hc16);
            snprintf(b,sizeof b,"%u 秒",cmd.seconds);
            label(p,x[3],y,101,b,ink,&hc16);
            start+=cmd.seconds;
            if(i+1==order.count) {
                label(p,x[4],y,149,"结束",muted,&hc16,LV_TEXT_ALIGN_CENTER);
            } else {
                snprintf(b,sizeof b,"%u 秒",edit[i]);
                bool blocked=!edit[i] && same_target(i,i+1);
                key(p,x[4],y-24,149,edit[i]==unset?"请设置":b,gap_first+i,false,blocked || edit[i]==unset?danger:sky);
                if(edit[i]==unset) known=false;
                else start+=edit[i];
            }
        }
        snprintf(b,sizeof b,"总时长   %u 秒",start);
        if(joined(edit)) label(p,24,h-37,495,"同一端子连续两步之间至少等待 1 秒",danger);
        else label(p,24,h-37,300,known?b:"请补齐等待时间",known?ink:danger);
        key(p,356,12,139,"取消",cancel_pick);
        if(known && !joined(edit)) key(p,561,h-61,143,"确定",accept_pick,true);
    }
    int position(int id) const {
        for(int i=0;i<order.count;i++) if(order.id[i]==id) return i;
        return -1;
    }
    void arrange_step(int id) {
        if(id<step_up || id>=step_end) return;
        int i=(id-step_up)%channels;
        if(i>=order.count) return;
        remember();
        if(id>=step_drop) {
            if(order.count<=1) return;
            drop(i);
        } else if(id>=step_clone) {
            if(order.count>=channels) return;
            specific=true;
            remember();
            int n=order.count++;
            order.id[n]=order.id[i];
            assign_tag(n,true);
        } else {
            int j=i+(id>=step_down?1:-1);
            if(j<0 || j>=order.count) return;
            auto exchange=[](uint8_t &a,uint8_t &b){auto tmp=a;a=b;b=tmp;};
            exchange(order.id[i],order.id[j]);exchange(tag[i],tag[j]);
        }
        remap();
    }
    void draw_steps(lv_obj_t *root) const {
        const int h=531;
        auto p=modal(root,898,h);
        label(p,24,36,240,"编排步骤",ink,&hc20);
        char b[96];
        snprintf(b,sizeof b,"%d / 6 步",order.count);
        label(p,248,36,112,b,muted,&hc16);
        key(p,748,12,126,"取消",cancel_pick);
        const int x[]={24,85,318,433,521,616,776};
        const char *titles[]={"步骤","动作 / 执行器","运行","调整顺序","", order.count<channels?"重复动作":"已满 6 步",""};
        for(int i=0;i<7;i++) if(*titles[i])
            label(p,x[i],84,i==3?158:i==6?98:x[i+1]-x[i],titles[i],muted,&hc16);
        for(int i=0;i<order.count;i++) {
            int y=129+i*59,j=order.id[i];
            const auto &a=st.draft.commands[j];
            const auto &w=st.draft.bindings[a.target-1];
            box(p,24,y-29,850,1,rule);
            snprintf(b,sizeof b,"%02d",i+1);label(p,x[0],y,56,b,ink);
            snprintf(b,sizeof b,"动作%02d  %s  %s",j+1,ports[a.target-1],equipment(w));
            label(p,x[1],y,230,b,ink,&hc16);
            snprintf(b,sizeof b,a.patterned()?"总 %u 秒":"%u 秒",a.seconds);
            label(p,x[2],y,110,b,ink,&hc16);
            if(i) key(p,x[3],y-24,78,"上移",step_up+i);
            if(i<order.count-1) key(p,x[4],y-24,78,"下移",step_down+i);
            if(order.count<channels) key(p,x[5],y-24,144,"追加到末尾",step_clone+i,false,sky);
            if(order.count>1) key(p,x[6],y-24,98,"移除",step_drop+i,false,danger);
        }
        if(missing(gaps) || joined(gaps)) label(p,24,h-37,520,"确定顺序后设置等待时间",muted);
        else if(order.count==channels) label(p,24,h-37,520,"已达到 6 步上限",muted);
        key(p,714,h-61,160,"确定顺序",accept_pick,true);
    }
    void event(int id,Plan &r) {
        if(id==group_serial) serial=true;
        if(id==group_parallel) {
            if(multiple()) {st.message="重复端子须顺序执行";return;}
            serial=false;
        }
        if(id==group_clear) {
            // Removing everything breaks the identity of every previous pair.
            // If the order had delays, ask again instead of silently inheriting them.
            specific=specific || wait!=0;
            order.count=0;wait=0;uniform_edit=false;picking=-1;
            memset(pair_wait,0,sizeof pair_wait);
            for(auto &g:gaps) g=unset;
        }
        if(id==gap_panel && serial) {memcpy(edit,gaps,sizeof edit);uniform_edit=false;st.picker=gap_panel;return;}
        if(id==group_pause && serial) {picking=-1;st.picker=group_pause;st.number_text[0]=0;}
        if(id>=action_id && id<action_id+actions) {
            remember();
            int j=id-action_id;
            auto &cmd=st.draft.commands[j];
            int old=position(j);
            if(old>=0) {
                drop(old);
            } else if(cmd.target) {
                for(int i=0;i<order.count;i++) if(!serial && st.draft.commands[order.id[i]].target==cmd.target) {
                    st.message="同一端子只能选一个动作";return;
                }
                if(order.count>=channels) {st.message="最多 6 步";return;}
                order.id[order.count++]=uint8_t(j);
                assign_tag(order.count-1);
                if(multiple() && !specific) {
                    specific=true;
                    for(int n=1;n<order.count-1;n++)
                        pair_wait[tag[n-1]][tag[n]]=uint16_t(wait+1);
                }
            }
            remap();
        }
        if(id==accept_pick && order.count>=(serial?2:1) && (!serial || (!missing(gaps) && !joined(gaps)))) {
            remember();
            memcpy(draft_pairs.tag,tag,sizeof tag);
            draft_pairs.specific=serial && specific;
            if(draft_pairs.specific) memcpy(draft_pairs.saved,pair_wait,sizeof pair_wait);
            r.mask=0;
            for(int i=0;i<order.count;i++) r.mask|=1u<<order.id[i];
            r.visits=0;
            if(multiple()) for(int i=0;i<order.count;i++) r.visits|=uint32_t(order.id[i]+1)<<(4*i);
            r.sequence=r.visits?Order::explicit_steps:serial?order.rank():0;
            r.pause_s=serial?uint16_t(gaps[0]):0;
            memset(r.gaps,0,sizeof r.gaps);
            if(serial) for(int k=2;k<order.count;k++)
                if(gaps[k-1]!=r.pause_s) r.gaps[k-2]=uint16_t(gaps[k-1]+1);
            st.picker=0;
        }
        if(id==cancel_pick) st.picker=0;
    }
    void draw(lv_obj_t *root) const {
        auto b=modal(root,690,472);
        label(b,24,36,173,serial?"执行顺序":"组合动作",ink,&hc20);
        if(serial && order.count) key(b,186,12,147,"编排步骤",arrange,false,sky);
        key(b,353,12,147,"同时启动",group_parallel,!serial);
        key(b,511,12,151,"顺序执行",group_serial,serial);
        int n=0;
        char buf[100];
        for(int j=0;j<actions;j++) {
            const auto &a=st.draft.commands[j];
            if(!a.target) continue;
            int pos=position(j),x=24+(n%2)*326,y=76+(n/2)*64;
            auto button_row=box(b,x,y,314,52,pos>=0?ink:button,10,action_id+j);
            bool show_steps=serial && pos>=0 && multiple();
            if(pos>=0) {
                auto badge=box(button_row,10,9,36,34,bg,9);
                snprintf(buf,sizeof(buf),"%d步",pos+1);
                label(badge,0,17,36,serial && !show_steps?buf:LV_SYMBOL_OK,sky,serial && !show_steps?&hc16:&lv_font_montserrat_16,LV_TEXT_ALIGN_CENTER);
            }
            snprintf(buf,sizeof(buf),a.patterned()?"%02d  %s  %s 间歇":"%02d   %s  %s",j+1,ports[a.target-1],loads[int(st.draft.bindings[a.target-1].load)]);
            auto &binding=st.draft.bindings[a.target-1];
            if(binding.name[0]) {
                snprintf(buf,sizeof buf,"%02d   %s%s",j+1,ports[a.target-1],a.patterned()?" · 间歇":"");
                label(button_row,55,14,146,buf,pos>=0?bg:ink,&hc16);
                label(button_row,55,37,146,binding.name,pos>=0?bg:sky,&hc16);
            } else label(button_row,pos>=0?55:16,26,146,buf,pos>=0?bg:ink,&hc16);
            snprintf(buf,sizeof(buf),a.patterned()?"总 %u 秒":"运行 %u 秒",a.seconds);
            label(button_row,203,show_steps?14:26,103,buf,pos>=0?bg:muted,&hc16,LV_TEXT_ALIGN_RIGHT);
            if(show_steps) {
                strcpy(buf,"第");
                for(int k=0;k<order.count;k++) if(order.id[k]==j) {
                    if(strlen(buf)>strlen("第")) strcat(buf,uses(j)>3?",":"、");
                    snprintf(buf+strlen(buf),sizeof(buf)-strlen(buf),"%d",k+1);
                }
                strcat(buf,"步");
                if(uses(j)==order.count && order.count>2) snprintf(buf,sizeof buf,"第1至%d步",order.count);
                label(button_row,194,37,112,buf,bg,&hc16,LV_TEXT_ALIGN_RIGHT);
            }
            ++n;
        }
        if(!n) label(b,25,145,628,"请先配置动作",muted);
        if(serial) {
            if(order.count>=3 || (specific && order.count==2)) {
                key(b,24,333,134,(missing(gaps)||joined(gaps))?"请设置等待":"分步等待",gap_panel,false,(missing(gaps)||joined(gaps))?danger:sky);
                if(!specific) {
                    snprintf(buf,sizeof buf,"统一等待  %u 秒",wait);
                    key(b,170,333,211,buf,group_pause,false,sky);
                } else if(!varied() && !missing(gaps)) {
                    snprintf(buf,sizeof buf,"每步之间等 %u 秒",wait);
                    label(b,170,357,211,buf,ink,&hc16);
                }
            } else if(!specific) {
                snprintf(buf,sizeof(buf),"步间等待   %u 秒",wait);
                key(b,24,333,211,buf,group_pause,false,sky);
            }
        }
        int x=!serial?24:(order.count>=3 || (specific && order.count==2))?392:250;
        if(serial && order.count<2) strcpy(buf,"按执行顺序点选至少两项");
        else if(serial && uses(order.id[0])==order.count) {
            snprintf(buf,sizeof buf,"%s 共运行 %d 次",ports[st.draft.commands[order.id[0]].target-1],order.count);
        } else if(serial) {
            strcpy(buf,order.count>4?"":"动作");
            for(int k=0;k<order.count;k++) snprintf(buf+strlen(buf),sizeof(buf)-strlen(buf),"%s%02d",k?(order.count>4?"→":" → "):" ",order.id[k]+1);
        } else snprintf(buf,sizeof(buf),"已选 %d 项",order.count);
        if(serial && !st.message && (varied() || missing(gaps))) {
            // The wait belongs to the transition. Align it with the arrow
            // and retain the endpoint names even when all five waits differ.
            const int width=492;
            int step=width/order.count;
            for(int k=0;k<order.count;k++) {
                const auto port=ports[st.draft.commands[order.id[k]].target-1];
                int start=170+step*k;
                label(b,start,345,step,port,ink,&hc16,LV_TEXT_ALIGN_CENTER);
                if(k+1==order.count) continue;
                label(b,start+step-9,345,18,"→",muted,&hc16,LV_TEXT_ALIGN_CENTER);
                snprintf(buf,sizeof buf,gaps[k]>99?"等%u秒":"等 %u 秒",gaps[k]);
                label(b,start+step/2,369,step,gaps[k]==unset?"待填":!gaps[k]?"0 秒":buf,gaps[k]==unset || !gaps[k]?muted:ink,&hc16,LV_TEXT_ALIGN_CENTER);
            }
        } else label(b,x,357,661-x,st.message?st.message:buf,st.message?danger:muted,&hc16);
        if(order.count) key(b,24,398,136,"清空选择",group_clear);
        key(b,376,398,136,"取消",cancel_pick);
        bool ok=order.count>=(serial?2:1) && (!serial || (!missing(gaps) && !joined(gaps)));
        if(ok) key(b,526,398,136,"确定",accept_pick,true);
    }
};
static GroupPicker group_pick{},editing_steps{};
