#pragma once
#include "volume.hpp"
#include "allocation_lock.hpp"
#include "app.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#ifdef _WIN32
#include <wchar.h>
#include <io.h>
#endif
namespace hc {
constexpr int installation_slots=3;
inline bool enabled_plan(const Config &c) {
    for(auto &p:c.rules) if(p.enabled) return true;
    return false;
}
struct Installation {
    Config cfg;
    Zone zone;
    char code[17];
    int64_t stamp;
    Config paused() const {
        Config c=cfg;
        for(auto &p:c.rules) p.enabled=0;
        return c;
    }
    bool valid() const {
        return zone.valid() && (!stamp || (stamp>=1704067200000LL && stamp<4102444800000LL))
            && valid_field(code,sizeof(code),16,false,true) && validate(cfg)==Error::ok && !conflicting_contact(cfg);
    }
};
struct InstallImage {
    uint8_t header[8],stamp[8],zone[4];
    char code[17];
    Record data;
    uint8_t check[4];
    size_t body_size() const {return 37+data.size();}
    static InstallImage encode(const Installation &v) {
        InstallImage out{};
        memcpy(out.header,"H7B22C01",8);
        for(int i=0;i<8;i++) out.stamp[i]=uint8_t(uint64_t(v.stamp)>>(i*8));
        for(int i=0;i<4;i++) out.zone[i]=uint8_t(v.zone.pack()>>(i*8));
        snprintf(out.code,sizeof(out.code),"%.16s",v.code);
        out.data=pack(v.cfg,0);
        if(out.data.size()==extended_size) out.header[7]='2';
        if(out.data.size()==labeled_size) out.header[7]='3';
        if(out.data.size()==named_size) out.header[7]='4';
        if(out.data.size()==input_size) out.header[7]='5';
        if(out.data.size()==gap_size) out.header[7]='6';
        if(out.data.size()==route_size) out.header[7]='7';
        if(out.data.size()==edge_size) out.header[7]='8';
        auto sum=checksum(reinterpret_cast<const uint8_t*>(&out),out.body_size());
        for(int i=0;i<4;i++) out.check[i]=uint8_t(sum>>(8*i));
        return out;
    }
    bool decode(Installation &value) const {
        if(data.size()>edge_size || memcmp(header,data.size()==edge_size?"H7B22C08":data.size()==route_size?"H7B22C07":data.size()==gap_size?"H7B22C06":data.size()==input_size?"H7B22C05":data.size()==named_size?"H7B22C04":data.size()==labeled_size?"H7B22C03":data.size()==extended_size?"H7B22C02":"H7B22C01",8)) return false;
        Installation v{};
        uint64_t time=0;
        uint32_t word=0,sequence=0;
        for(int i=0;i<8;i++) time|=uint64_t(stamp[i])<<(8*i);
        if(time>=4102444800000ULL) return false;
        v.stamp=int64_t(time);
        for(int i=0;i<4;i++) word|=uint32_t(zone[i])<<(8*i);
        memcpy(v.code,code,sizeof(code));
        if(!Zone::unpack(word,v.zone) || !unpack(data,v.cfg,sequence) || sequence || !v.valid()) return false;
        auto canonical=encode(v);
        if(memcmp(&canonical,this,sizeof(canonical))) return false;
        value=v;return true;
    }
};
static_assert(sizeof(InstallImage)==guard_size+41);
enum class CopySlot:uint8_t { empty,good,damaged,error };
enum class InstallationJob:uint8_t { idle,scan,write,verify,listed,saved,checked,failed,changed,full };
struct InstallationBox {
#ifdef _WIN32
    static inline const wchar_t *desktop=nullptr;
    static bool windows_path(wchar_t (&name)[512],int i) {
        int n=swprintf(name,512,L"%ls/HC7CFG%d.BAK",desktop,i+1);
        return n>0 && n<512;
    }
#endif
private:
    // Worker-owned PSRAM on the P4. Neither the presented slots nor the
    // user's draft may be overwritten while rereading a selected backup.
    Installation reread_{};
    InstallImage input_{};
public:
    Installation item[installation_slots]{},draft{};
    CopySlot slot[installation_slots]{};
    int index=0,other=-1;
    uint32_t source=0;
    int state=0;
    InstallationJob step() const {return InstallationJob(__atomic_load_n(&state,__ATOMIC_ACQUIRE));}
    void post(InstallationJob job) {
        if(job==InstallationJob::verify || job==InstallationJob::write || job==InstallationJob::scan)
            source=Journal::epoch();
        __atomic_store_n(&state,int(job),__ATOMIC_RELEASE);
    }
    bool busy() const {
        auto s=step();
        return s==InstallationJob::scan || s==InstallationJob::write || s==InstallationJob::verify;
    }
    static bool path(char (&name)[96],const char *root,int i) {
        if(i<0 || i>=installation_slots) return false;
        int n=snprintf(name,sizeof(name),"%s/HC7CFG%d.BAK",root,i+1);
        return n>0 && n<int(sizeof(name));
    }
    CopySlot read(const char *root,int i,Installation &value) {
        char name[96];
        if(!path(name,root,i)) return CopySlot::error;
#ifdef _WIN32
        wchar_t wide[512];
        if(desktop && !windows_path(wide,i)) return CopySlot::error;
        FILE *fp=desktop?_wfopen(wide,L"rb"):fopen(name,"rb");
#else
        FILE *fp=fopen(name,"rb");
#endif
        if(!fp) return errno==ENOENT?CopySlot::empty:CopySlot::error;
        auto &image=input_;
        // A C01 read after C08 must not include bytes from the longer record.
        memset(image.data.bytes,0,sizeof(image.data.bytes));
        bool exact=fread(&image,1,37,fp)==37;
        size_t n=image.header[7]=='8'?edge_size:image.header[7]=='7'?route_size:image.header[7]=='6'?gap_size:image.header[7]=='5'?input_size:image.header[7]=='4'?named_size:image.header[7]=='3'?labeled_size:image.header[7]=='2'?extended_size:config_size;
        exact=exact && fread(image.data.bytes,1,n,fp)==n && fread(image.check,1,4,fp)==4 && fgetc(fp)==EOF;
        bool bad=ferror(fp);
        if(fclose(fp) || bad) return CopySlot::error;
        return exact && image.decode(value)?CopySlot::good:CopySlot::damaged;
    }
    [[gnu::noinline]] bool create(const char *root) {
        char name[96];
        if(!path(name,root,index) || !draft.valid()) return false;
        auto image=InstallImage::encode(draft);
        AllocationLock allocation;
        if(isolated()) return false;
        [[maybe_unused]] Staging writing;
        int flags=O_WRONLY|O_CREAT|O_EXCL;
#ifdef _WIN32
        flags|=O_BINARY;
        wchar_t wide[512];
        if(desktop && !windows_path(wide,index)) return false;
        int fd=desktop?_wopen(wide,flags,0600):open(name,flags,0600);
#else
        int fd=open(name,flags,0600);
#endif
        if(fd<0) return false;
        bool ok=write(fd,&image,image.body_size())==int(image.body_size()) && write(fd,image.check,4)==4;
#ifdef _WIN32
        if(ok) ok=_commit(fd)==0;
#else
        if(ok) ok=fsync(fd)==0;
#endif
        return close(fd)==0 && ok;
    }
    int backup(const Config &cfg) const {
        for(int i=0;i<installation_slots;i++) if(slot[i]==CopySlot::good && same_config(item[i].cfg,cfg)) return i;
        return -1;
    }
    // Compare decoded metadata and canonical configuration bytes. Keep encoding
    // scratch out of the card read/decode call chain on the storage worker.
    [[gnu::noinline]] static bool same_installation(const Installation &a,const Installation &b) {
        return a.stamp==b.stamp && a.zone.pack()==b.zone.pack() &&
               !strncmp(a.code,b.code,sizeof(a.code)) && same_config(a.cfg,b.cfg);
    }
    bool unchanged(const char *root,int i) {
        if(i<0 || i>=installation_slots || slot[i]!=CopySlot::good) return false;
        if(read(root,i,reread_)!=CopySlot::good) return false;
        return same_installation(reread_,item[i]);
    }
    // SD worker is the sole owner between a request and its release-store completion.
    void process(const char *root,bool writable) {
        auto job=step();
        if(job==InstallationJob::verify) {
            bool ok=!isolated() && source==Journal::epoch() && unchanged(root,index) &&
                (other<0 || unchanged(root,other)) && source==Journal::epoch();
            post(ok?InstallationJob::checked:InstallationJob::changed);return;
        }
        if(job!=InstallationJob::scan && job!=InstallationJob::write) return;
        bool saved=job==InstallationJob::write && writable && !isolated() && source==Journal::epoch() && create(root);
        for(int i=0;i<installation_slots && !isolated();i++) slot[i]=read(root,i,item[i]);
        if(isolated() || source!=Journal::epoch()) {
            for(auto &s:slot) s=CopySlot::error;
            post(InstallationJob::failed);return;
        }
        if(saved) saved=slot[index]==CopySlot::good && same_installation(draft,item[index]);
        post(job==InstallationJob::scan?InstallationJob::listed:!writable?InstallationJob::full:saved?InstallationJob::saved:InstallationJob::failed);
    }
};
inline InstallationBox *installations=nullptr;
}
