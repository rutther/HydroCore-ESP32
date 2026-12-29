// Confirm a scheduling restart on the LVGL thread. Keep no stale Config copy.
// The accepted event repeats validation against the current model.
enum { impact_confirm=22501, impact_back };
static void input_preview(lv_obj_t *p);
struct EditImpact {
    int pending=0;
    uint32_t revision=0;
    bool review(int event,bool confirmed,bool restart) {
        if(confirmed || !restart || live->config_fault || live->decision.stopped || !bus_interruption(0))
            return false;
        pending=event;
        revision=live->config_revision;
        return true;
    }
    void draw(lv_obj_t *root) const {
        // Keep both targets clear of the point that opened this sheet.
        const int extra=pending==save?0:62;
        auto p=modal(root,660,254+extra);
        lv_obj_set_y(p,extra?111:108);
        char msg[156],ids[40];
        if(pending==save) {
            const auto &s=st.draft.sensors[st.index];
            snprintf(msg,sizeof msg,"保存 %s · 地址 %u？",lookup(s.protocol)->name,s.address);
        } else strcpy(msg,"保存开关量输入设置？");
        label(p,24,36,612,msg,ink,&hc20);
        if(extra) input_preview(p);
        label(p,24,92+extra,612,save_impact(msg,sizeof msg),danger,&hc18);
        unsigned enabled=0;
        for(int i=0;i<plans;i++) if(live->config.rules[i].enabled) enabled|=1u<<i;
        snprintf(msg,sizeof msg,"计划 %s 仍启用",numbers(ids,enabled));
        label(p,24,135+extra,612,msg,muted,&hc18);
        key(p,24,181+extra,180,"确认保存",impact_confirm,false,danger);
        key(p,449,181+extra,187,"返回修改",impact_back,true);
    }
};
static EditImpact edit_impact;
