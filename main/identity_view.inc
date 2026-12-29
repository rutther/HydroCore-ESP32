enum {id_open=800,id_cancel,id_save,id_erase,id_clear,id_space,id_pinyin,id_upper,id_prev,id_next,
    id_field=810,id_candidate=820,id_key=840};
static SaveIdentity save_identity;
#include "pinyin.hpp"
struct NameForm {
    bool open,pinyin,upper,pending;
    int field,page,channel,plan,input_id;
    bool naming() const {return plan || channel || input_id;}
    char duplicate[112];
    char sound[7];
    Identity value;
    const char *error;
    char *input(int k) {return k==0?value.title:k==1?value.location:value.code;}
    const PinyinEntry *matches() const {return find_pinyin(sound);}
    void clear() {sound[0]=0;page=0;}
    void emit(const char *v) {
        char *field_value=input(field);
        size_t n=strlen(field_value);
        size_t max=field==0?sizeof(value.title):field==1?sizeof(value.location):sizeof(value.code);
        if(n+strlen(v)<max) {
            strcpy(field_value+n,v);
            if(valid_field(field_value,max,naming()?6:field==1?20:16,false,field==2)) {clear();return;}
            field_value[n]=0;
        }
        error=naming()?"名称最多 6 字":field==1?"位置最多 20 字":"最多 16 字";
    }
};
static NameForm form{};
// Both cases have static lifetime. The renderer and the edit event always
// use the same character, even when switching fields rebuilds the keyboard.
struct Alphabet {
    char labels[2][40][2]{};
    constexpr Alphabet(){
        constexpr char keys[]="1234567890qwertyuiopasdfghjkl-zxcvbnm._/";
        static_assert(sizeof(keys)==41);
        for(int i=0;i<40;i++){
            const char c=keys[i];
            labels[0][i][0]=c;
            labels[1][i][0]=c>='a' && c<='z'?char(c-'a'+'A'):c;
        }
    }
};
static const char *input_letter(int k) {
    static constexpr Alphabet alphabet{};
    return alphabet.labels[form.upper][k];
}
// Positions are fixed in both alphabets and Pinyin. Avoid a separate
// heap-allocated local style and property array on each of the 40 keys.
struct LetterPositions {
    lv_style_const_prop_t props[40][4]{};
    constexpr LetterPositions() {
        for(int k=0;k<40;k++) {
            props[k][0]=LV_STYLE_CONST_X(22+78*(k%10));
            props[k][1]=LV_STYLE_CONST_Y(250+60*(k/10));
            props[k][2]=LV_STYLE_CONST_WIDTH(71);
            props[k][3]=LV_STYLE_CONST_PROPS_END;
        }
    }
};
static constexpr LetterPositions letter_positions{};
struct LetterStyles {
    lv_style_t data[40]{};
    constexpr LetterStyles() {
        for(int k=0;k<40;k++) {
            LV_STYLE_CONST_INIT(item,letter_positions.props[k]);
            data[k]=item;
        }
    }
};
static constexpr LetterStyles letter_styles{};
static lv_obj_t *choices;
static bool refresh_choices;
static void draw_choices(lv_obj_t *p) {
    auto &u=form;
    if(u.sound[0]) {
        label(p,22,31,113,u.sound,sky);
        auto list=u.matches();
        int count=list?list->count:0;
        if(!count) {
            const char *hint="输入拼音后选字";
            const bool blocked=u.error && !strcmp(u.error,"请先选字或退格");
            if(blocked) {
                bool prefix=find_pinyin(u.sound,true)!=nullptr;
                hint=prefix?"请补全拼音，选字后再继续":"没有候选字，请退格修改";
            }
            label(p,154,31,blocked?608:388,hint,blocked?danger:muted,&hc16);
        }
        for(int i=0;i<9 && u.page+i<count;i++) {
            char word[4]{};if(!list->candidate(u.page+i,word)) continue;
            auto b=key(p,138+i*68,7,62,word,id_candidate+i,false,ink,&hc20);
            lv_obj_set_style_radius(b,9,0);
        }
        if(u.page) key(p,755,7,93,"上页",id_prev);
        if(count>u.page+9) key(p,858,7,99,"下页",id_next);
    } else if(u.naming() && u.error) label(p,23,31,910,u.error,danger,&hc20);
    else label(p,23,31,902,u.field==2?"设备编号  ·  字母与数字":u.pinyin?"拼音  ·  逐字输入":u.upper?"大写字母":"小写字母",muted,&hc16);
}
static lv_obj_t *name_notice,*name_alert;
static bool notice_changed;
static void draw_name_notice(lv_obj_t *p) {
    auto &u=form;
    name_notice=nullptr;
    const bool incomplete=u.sound[0] && !u.matches() && u.error && !strcmp(u.error,"请先选字或退格");
    if(u.error && !incomplete && (!u.naming() || u.sound[0])) name_notice=label(p,24,517,u.naming()?880:358,u.error,danger,u.naming()?&hc20:&hc18);
    else if(live->simulated) name_notice=label(p,24,517,u.naming()?880:358,"离线模拟 · 无硬件连接",sky,&hc16);
}
static void identity_editor(lv_obj_t *root) {
    auto p=modal(root,980,564);
    auto &u=form;
    const char *names[]={"设备名称","安装位置","设备编号"};
    if(u.naming()) {
        char title[94];
        if(u.input_id) snprintf(title,sizeof title,"DI%d    /    输入名称",u.input_id);
        else if(u.plan) snprintf(title,sizeof title,"计划 %02d    /    计划名称",u.plan);
        else {
            auto &binding=st.draft.bindings[u.channel-1];
            snprintf(title,sizeof title,"%s    /    %s    /    执行器名称",ports[u.channel-1],loads[int(binding.load)]);
        }
        label(p,24,44,664,title,ink,&hc20);
        auto row=box(p,23,86,708,68,button,10);
        label(row,18,34,542,*u.value.title?u.value.title:"输入名称",*u.value.title?ink:muted,&hc20);
        label(row,567,34,117,"最多 6 字",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        box(row,16,62,676,2,sky);
    } else for(int i=0;i<3;i++) {
        auto row=box(p,22,12+i*54,710,48,i==u.field?button:bg,8,id_field+i);
        label(row,10,24,128,names[i],i==u.field?sky:muted);
        const char *s=u.input(i);
        label(row,148,24,549,*s?s:"未填写",*s?ink:muted,&hc20);
        if(i==u.field) box(row,143,44,546,2,sky);
    }
    key(p,753,12,205,u.naming()?"取消改名":"取消",id_cancel);
    key(p,753,66,205,u.naming()?"使用名称":u.pending?"保存中":"保存",id_save,true);
    key(p,753,120,205,u.naming()?"清空名称":"清空当前项",id_clear,false,danger);
    choices=box(p,0,176,980,62,panel);
    draw_choices(choices);
    for(int k=0;k<40;k++) {
        auto b=key_label(p,id_key+k);
        lv_obj_add_style(b,&letter_styles.data[k],0);
        tap_style(b,id_key+k,false);
        lv_label_set_long_mode(b,LV_LABEL_LONG_CLIP);
        lv_label_set_text_static(b,input_letter(k));
    }
    key(p,807,250,150,"退格",id_erase);
    key(p,807,310,150,"大写",id_upper,u.upper);
    key(p,807,370,150,"空格",id_space);
    if(u.field!=2) key(p,807,430,150,"拼音",id_pinyin,u.pinyin);
    draw_name_notice(p);
}
static void identity_event(int id) {
    auto &u=form;
    if(u.pending) return;
    u.error=nullptr;
    if(id==plan_name_id && st.tab==4 && st.mode==1 && st.item>=0 && st.item<plans) {
        u={};u.plan=st.item+1;u.open=true;u.pinyin=true;
        strcpy(u.value.title,st.draft.rules[st.item].name);return;
    }
    if(id==field_name_id && st.tab==1 && st.section==3 && st.mode==1 && st.item>=0 && st.item<channels) {
        u={};u.channel=st.item+1;u.open=true;u.pinyin=true;
        strcpy(u.value.title,st.draft.bindings[st.item].name);return;
    }
    if(id==id_open) {u={};u.open=true;u.pinyin=true;u.value=live->identity;return;}
    if(id==id_cancel) {u={};return;}
    if(id==id_clear) {u.input(u.field)[0]=0;u.clear();return;}
    if(id==id_erase) {
        auto v=u.sound[0]?u.sound:u.input(u.field);
        auto n=strlen(v);
        if(n) {do {--n;} while(n && (v[n]&0xc0)==0x80);v[n]=0;}
        u.page=0;return;
    }
    if(id==id_next) {u.page+=9;return;}
    if(id==id_prev) {u.page-=9;return;}
    if(id>=id_candidate && id<id_candidate+9) {
        char word[4]{};
        auto list=u.matches();
        if(list && list->candidate(u.page+id-id_candidate,word)) u.emit(word);
        return;
    }
    if(id>=id_key && id<id_key+40) {
        const char *v=input_letter(id-id_key);
        if(u.pinyin && v[0]>='a' && v[0]<='z') {
            auto n=strlen(u.sound);
            if(n>=6) {u.error="拼音过长，请退格";return;}
            u.sound[n]=v[0];u.sound[n+1]=0;u.page=0;return;
        }
        if(!u.sound[0]) {u.emit(v);return;}
    }
    if(*u.sound) {u.error="请先选字或退格";return;}
    if(id>=id_field && id<id_field+3) {
        u.field=id-id_field;u.pinyin=u.field!=2;u.upper=u.field==2;return;
    }
    if(id==id_upper) {u.upper=!u.upper;u.pinyin=false;return;}
    if(id==id_pinyin) {u.pinyin=!u.pinyin;u.upper=false;return;}
    if(id==id_space) {u.emit(" ");return;}
    if(id==id_save) {
        if(u.naming()) {
            const char *v=u.value.title;
            if(*v && (v[0]==' ' || v[strlen(v)-1]==' ')) {u.error="名称首尾不能有空格";return;}
            if(u.plan && reserved_plan_label(v)) {u.error="请填写用途，不能只填编号";return;}
            for(int i=0;u.plan && *v && i<plans;i++) if(i!=u.plan-1 && same_label(v,st.draft.rules[i].name)) {
                snprintf(u.duplicate,sizeof u.duplicate,"名称「%.18s」已用于计划 %02d，请换一个名称",v,i+1);
                u.error=u.duplicate;return;
            }
            if(terminal_label(v)) {u.error="请用设备名称，不能只填端子编号";return;}
            for(int i=0;u.channel && i<channels;i++) if(*v && i!=u.channel-1 && same_label(v,st.draft.bindings[i].name)) {
                snprintf(u.duplicate,sizeof u.duplicate,"名称「%.18s」已用于 %s，请换一个名称",v,ports[i]);
                u.error=u.duplicate;return;
            }
            if(u.input_id && *v && (same_label(v,tank_ui.names[2-u.input_id]) || same_label(v,"DI1") || same_label(v,"DI2"))) {
                u.error="请使用不同的用途名称";return;
            }
            auto &name=u.input_id?tank_ui.names[u.input_id-1]:u.plan?st.draft.rules[u.plan-1].name:st.draft.bindings[u.channel-1].name;
            if(!valid_field(v,sizeof(name),6,false)) {u.error="名称最多 6 字";return;}
            memset(name,0,sizeof name);strcpy(name,v);
            u={};st.message=nullptr;return;
        }
        if(!valid_identity(u.value)) {u.error="请填写设备名称";return;}
        if(!save_identity || !save_identity(u.value)) {u.error="保存未开始";return;}
        u.pending=true;
    }
}

static bool compose_letter(int id) {
    if(!choices || !form.open || form.pending || !form.pinyin || id<id_key || id>=id_key+40) return false;
    const auto c=input_letter(id-id_key)[0];
    return c>='a' && c<='z';
}
// A held save or erase could acquire a different meaning after an edit.
// Fall back to normal tree replacement for such contacts. Suggestion
// buttons are themselves replaced even for an incremental update.
static bool held_edit_control() {
    auto panel_obj=lv_obj_get_parent(choices);
    const uint32_t count=lv_obj_get_child_count(panel_obj);
    for(uint32_t i=0;i<count;i++) {
        auto key=lv_obj_get_child(panel_obj,i);
        if(!lv_obj_has_state(key,LV_STATE_PRESSED)) continue;
        if(!lv_obj_check_type(key,&text_key_type) ||
           !compose_letter(int(reinterpret_cast<intptr_t>(lv_obj_get_user_data(key)))))return true;
    }
    return false;
}
// No mutation of the widget tree inside a touch event. Only the three
// input paths leave all except suggestions and the notice unchanged.
static void edit_name(int id,bool clean) {
    const bool narrow=clean && choices && form.open && !form.pending &&
        ((form.sound[0] && (id==id_save || id==id_erase || id==id_next || id==id_prev)) ||
         compose_letter(id));
    notice_changed=(refresh_choices && notice_changed) || form.error!=nullptr;
    identity_event(id);
    if(narrow && form.open && !form.pending) {
        refresh_choices=true;
        st.dirty=false;
    }
}
