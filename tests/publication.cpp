// Host only, in a new empty temporary directory with HC7LOG/.
#include <stdio.h>
#include <errno.h>
#include <assert.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif
#include "segment_lock.hpp"
#include "archive.hpp"
#include "volume.hpp"
static unsigned writers;
static bool offline;
extern "C" uint32_t hc_sd_failure(){return offline;}
extern "C" void hc_sd_abort(){offline=true;}
extern "C" void hc_sd_staging(bool on){if(on) ++writers;else {assert(writers);--writers;}}
enum Issue {none,no_move,old_error,missing_target,wrong_kind,wrong_size,missing_part,short_part,
            balanced,epoch_change,old_visible,part_error,empty_part,list_error,early_end,repeat,odd_name,extra_file,close_error,
            late_old,late_target,temp_file,temp_missing,temp_error};
static Issue issue;
static unsigned removed,renamed,reads,hit,locked,visits,cleaned;
static unsigned fail_close,closed_files;
static unsigned total_stat,damage_part;
static hc::CopyControl *accept_stop,*stat_stop;
static FILE *dest;
static unsigned proof_fault,proof_reads,proof_closes;
static unsigned after_cleanup,serviced,unsafe_gap;
static hc::CopyControl *during;
static FILE *output(int fd,const char *mode) {
    dest=fdopen(fd,mode);
    return dest;
}
static int release(FILE *f) {
    bool output_file=f==dest;
    if(output_file)dest=nullptr;
    int r=fclose(f);
    if(renamed && !output_file && proof_fault){
        ++proof_closes;
        if(proof_fault==3) return EOF;
        if(proof_fault==4) hc::Journal::discontinuity();
    }
    if(output_file && accept_stop) {assert(accept_stop->claim(hc::CopyControl::stop));accept_stop=nullptr;}
    if(output_file && ++closed_files==fail_close) {++hit;errno=EIO;return EOF;}
    return r;
}
static bool held;
struct ProbeLock {
    ProbeLock(){assert(!held);held=true;}
    ~ProbeLock(){
        if(after_cleanup==7 && cleaned && !offline) ++unsafe_gap;
        held=false;
    }
};
static dirent *next_entry(DIR *dir) {
    if(renamed) {locked+=held;++visits;}
    auto e=readdir(dir);
    if(!renamed || !e || !strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) return e;
    if(issue==list_error){++hit;errno=EIO;return nullptr;}
    if(issue==early_end){++hit;errno=0;return nullptr;}
    if(issue==repeat && !strcmp(e->d_name,"00000002.CSV")){++hit;strcpy(e->d_name,"00000001.CSV");}
    if(issue==odd_name){++hit;e->d_name[0]='X';}
    return e;
}
static int close_list(DIR *d) {
    int r=closedir(d);
    if(renamed && issue==close_error){++hit;return -1;}
    return r;
}
static char old[208],target[208];
static int publish(const char*a,const char*b) {
    ++renamed;
    strcpy(old,a);strcpy(target,b);
    if(issue==no_move){++hit;return 0;}
    int rc=rename(a,b);
    if(!rc && damage_part) {
        char path[240];
        if(strstr(b,".CSV")) snprintf(path,sizeof path,"%s",b);
        else snprintf(path,sizeof path,"%s/%08u.CSV",b,damage_part);
        FILE *out=fopen(path,"r+b");assert(out);
        assert(fseek(out,-4,SEEK_END)==0);
        int before=getc(out);
        assert(before!=EOF && fseek(out,-1,SEEK_CUR)==0 && putc(before^1,out)!=EOF);
        assert(!fclose(out));++hit;
    }
    if(!rc && issue==extra_file) {
        char path[234];snprintf(path,sizeof path,"%s/00000000.CSV",b);
        FILE *f=fopen(path,"wb");assert(f && !fclose(f));++hit;
    }
    return rc;
}
static int inspect_file(const char*path,struct stat*info){
    ++total_stat;
    if(stat_stop){assert(stat_stop->claim(hc::CopyControl::stop));stat_stop=nullptr;errno=EIO;return -1;}
    int rc=stat(path,info);
    if(!renamed) return rc;
    ++reads;
    if(cleaned && strstr(path,".TMP")) {assert(held && !writers);}
    else locked+=held;
    if(cleaned && after_cleanup>=7 && strstr(path,".TMP")) {
        ++hit;
        if(after_cleanup==7 || (after_cleanup==11 && hit==2)) {info->st_mode=S_IFDIR;return 0;}
        if(after_cleanup>=9){errno=(after_cleanup==9 && hit==2)?ENOENT:ETIMEDOUT;return -1;}
        errno=EIO;return -1;
    }
    if(strstr(path,".TMP") && !strcmp(strstr(path,".TMP"),".TMP") && issue>=temp_file) {
        ++hit;
        if(issue==temp_file){info->st_mode=0;return 0;}
        errno=issue==temp_missing?ENOENT:EIO;
        return -1;
    }
    if(!strcmp(path,old)) {
        if(visits && issue==late_old){++hit;return 0;}
        if(issue==old_error){++hit;errno=EIO;return -1;}
        if(issue==old_visible){++hit;return 0;}
    }
    if(!strcmp(path,target)) {
        if(cleaned && after_cleanup) {
            assert(!held);
            ++hit;
            if(after_cleanup==1){errno=ENOENT;return -1;}
            if(after_cleanup==2){errno=EIO;return -1;}
            if(after_cleanup==3) info->st_mode=0;
            if(after_cleanup==4) ++info->st_size;
            if(after_cleanup==5) hc::Journal::discontinuity();
            if(after_cleanup==6) {
                FILE *g=fopen(path,"r+b");assert(g);
                assert(fputc('!',g)=='!' && !fclose(g));
            }
        }
        if(visits && issue==late_target){++hit;errno=ENOENT;return -1;}
        if(issue==missing_target){++hit;errno=ENOENT;return -1;}
        if(issue==wrong_kind){++hit;info->st_mode=0;}
        if(issue==wrong_size){++hit;++info->st_size;}
        if(issue==epoch_change){++hit;hc::Journal::discontinuity();}
    }
    if(strstr(path,"/00000001.CSV") && issue==balanced){++hit;info->st_size+=11;}
    if(strstr(path,"/00000002.CSV")) {
        if(issue==missing_part || issue==part_error){++hit;errno=issue==part_error?EIO:ENOENT;return -1;}
        if(issue==short_part){++hit;--info->st_size;}
        if(issue==balanced){++hit;info->st_size-=11;}
        if(issue==empty_part){++hit;info->st_size=0;}
    }
    return rc;
}
static int removal(const char *path) {++removed;return remove(path);}
static int drop_folder(const char *path) {
    assert(writers==1);
    ++cleaned;
#ifdef _WIN32
    return _rmdir(path);
#else
    return rmdir(path);
#endif
}
#ifdef _WIN32
#define _rmdir drop_folder
#else
#define rmdir drop_folder
#endif
static size_t checked_read(void *buf,size_t unit,size_t length,FILE *f){
    if(renamed) assert(!writers);
    auto got=fread(buf,unit,length,f);
    if(renamed && proof_fault){
        assert(!held && unit==1 && got);
        ++proof_reads;
        hc::CopyStatus status{};status.state=hc::FileState::writing;
        assert(during && during->snapshot(status).finishing && !during->claim(hc::CopyControl::stop));
        if(proof_fault==1) return got-1;
        if(proof_fault==5) hc::Journal::discontinuity();
    }
    return got;
}
static int tail_byte(FILE *f) {
    int c=fgetc(f);
    return renamed && proof_fault==2?'x':c;
}
static int stream_fault(FILE *f) {
    return (renamed && proof_fault==6) || ferror(f);
}
#define ferror stream_fault
#define fread checked_read
#define fgetc tail_byte
#define SegmentLock ProbeLock
#define fdopen output
#define fclose release
#define readdir next_entry
#define closedir close_list
#define rename publish
#define remove removal
#define stat(path,info) inspect_file(path,info)
#include "archive.cpp"
#undef SegmentLock
#undef ferror
#undef fread
#undef fgetc
#undef fdopen
#undef fclose
#undef readdir
#undef closedir
#undef stat
#undef remove
#undef rename
using namespace hc;
int main(){
    FILE*f=fopen("HC7LOG/00000001.HC7","wb");assert(f);
    constexpr unsigned samples=9;
    for(unsigned i=1;i<=samples;++i){
        Snapshot s{};s.sensor={Protocol::ph,9,1,0,3,10};
        s.end_ms=i*10000;s.window.start_ms=s.end_ms-10000;
        s.window.good=1;s.window.sum[0]=s.window.low[0]=s.window.high[0]=s.window.last[0]=7;
        auto entry=encode_entry({1,1704153600000LL+s.end_ms,s,TimeBasis::network});
        assert(fwrite(&entry,sizeof entry,1,f)==1);
    }
    assert(!fclose(f));
    unsigned scenarios=0,errors=0;
    setbuf(stdout,nullptr);
    for(unsigned limit=1;limit<=12;limit=limit==1?4:limit*3){
        for(int k=0;k<=int(temp_error);++k){
            issue=Issue(k);
            if(limit>samples && (issue==missing_part||issue==short_part||issue==balanced||(issue>=part_error && issue<temp_file)))continue;
            if((issue==wrong_size || issue>=temp_file) && limit<=samples)continue;
            cleaned=removed=renamed=reads=hit=visits=locked=0;
            unsigned id=0xA0000+(++scenarios);
            auto status=copy_csv(".",{},id,nullptr,limit);
            bool good=issue==none?
                status.state==FileState::done && status.parts==(samples+limit-1)/limit && status.rows==samples && !status.residue:
                status.state==FileState::unconfirmed && status.uncertain_id==id && !status.parts && !status.rows &&
                !*status.name && status.residue && hit>0;
            good=good && !removed && renamed==1 && !locked && !held;
            good=good && status.accepts_copy()==(issue!=close_error);
            good=good && cleaned==unsigned(issue==none && limit>samples);
            if(issue==none) good=good && reads==(status.parts>1?status.parts+4:8);
            printf("%s id=%u limit=%u issue=%d status=%d reads=%u list=%u locked=%u hit=%u removed=%u\n",
                good?"PASS":"FAIL",id,limit,k,int(status.state),reads,visits,locked,hit,removed);
            if(!good)++errors;
        }
    }
    issue=none;
    const unsigned stops[]={1,2,9};
    const unsigned affected[]={0,1,2,9};
    for(unsigned part:affected){
        unsigned id=0xB1000+part;
        damage_part=part?part:1;
        closed_files=hit=renamed=cleaned=removed=0;
        auto status=copy_csv(".",{},id,nullptr,part?1:12);
        bool ok=hit==1 && renamed==1 && !removed && cleaned==unsigned(!part) && status.state==FileState::unconfirmed &&
                status.uncertain_id==id && !*status.name && !status.parts && !status.rows && status.residue;
        printf("%s byte id=%u part=%u state=%d hit=%u cleaned=%u\n",ok?"PASS":"FAIL",id,part,int(status.state),hit,cleaned);
        if(!ok)++errors;
    }
    damage_part=0;
    for(unsigned k=1;k<=7;k++){
        proof_fault=k;
        proof_reads=proof_closes=closed_files=renamed=cleaned=removed=0;
        unsigned id=0xD0000+k;
        CopyControl job{};job.reset();during=&job;
        auto status=copy_csv(".",{},id,nullptr,12,&job);
        bool ok=proof_reads && proof_closes==1 && !removed && !held;
        if(k==7) ok=ok && status.state==FileState::done && status.rows==samples && cleaned==1;
        else ok=ok && status.state==FileState::unconfirmed && status.uncertain_id==id && cleaned==1 &&
            !*status.name && !status.parts && !status.rows && status.residue && status.close_fault==(k==3);
        if(!ok)++errors;
        printf("%s verify %u reads=%u close=%u state=%d\n",ok?"PASS":"FAIL",k,proof_reads,proof_closes,int(status.state));
        during=nullptr;
    }
    proof_fault=0;
    for(unsigned k=1;k<=11;++k) {
        after_cleanup=k;
        hit=closed_files=renamed=cleaned=removed=0;
        unsigned id=0xD0100+k;
        auto status=copy_csv(".",{},id,nullptr,12);
        bool ok=hit==(k>=9?2u:1u) && cleaned==1 && !held && !removed && !writers && offline==(k>=7 && k!=9) && !unsafe_gap &&
                status.state==FileState::unconfirmed && status.uncertain_id==id &&
                !*status.name && !status.rows && !status.parts && status.residue;
        printf("%s final lookup %u state=%d gap=%u\n",ok?"PASS":"FAIL",k,int(status.state),unsafe_gap);
        unsafe_gap=0;
        offline=false; // Next case simulates a different boot.
        if(!ok) ++errors;
    }
    after_cleanup=0;
    {
        // Python zlib.crc32(bytes(range(256))*8193). Different block
        // boundaries for output, verification and cooperative servicing.
        CopyControl job{};job.reset();during=&job;
        Destination d;d.job=&job;d.parts=1;d.sizes[0]={};
        d.file=fopen("LARGE.CSV","wb");assert(d.file);
        uint8_t bytes[256];for(unsigned i=0;i<256;i++) bytes[i]=uint8_t(i);
        for(unsigned n=0;n<8193;n++) assert(d.write((const char*)bytes,sizeof bytes));
        assert(d.close(true) && d.sizes[0].crc==0x4d86be0e && d.total_bytes==2097408);
        job.service=[](){
            CopyStatus s{};s.state=FileState::writing;
            auto now=during->snapshot(s);++serviced;
            assert(now.finishing && !held && !during->claim(CopyControl::stop));
            assert(now.checked_percent==serviced*65536u*100/2097408);
        };
        assert(job.claim(CopyControl::publish) && d.verify("LARGE.CSV") && serviced==32);
        CopyStatus s{};s.state=FileState::writing;
        assert(job.snapshot(s).checked_percent==99);
        job.reset();assert(!job.snapshot(s).checked_percent && !job.snapshot(s).finishing);
        during=nullptr;
        printf("PASS verified 2097408 bytes, independent checksum, %u service calls, reset\n",serviced);
    }
    for(unsigned k:stops) {
        unsigned id=0xB0000+k;
        fail_close=k;
        closed_files=hit=renamed=cleaned=removed=0;
        auto status=copy_csv(".",{},id,nullptr,1);
        bool good=hit==1 && !renamed && !removed && !cleaned && !status.accepts_copy() && status.state==FileState::unconfirmed &&
                  status.uncertain_id==id && !status.parts && !status.rows && status.residue;
        printf("%s close=%u hit=%u state=%d removed=%u cleaned=%u\n",good?"PASS":"FAIL",k,hit,int(status.state),removed,cleaned);
        if(!good)++errors;
    }
    for(unsigned mode=0;mode<7;mode++) {
        static CopyControl job;job.reset();
        if(!mode) assert(job.claim(CopyControl::stop));
        if(mode==1) accept_stop=&job;
        fail_close=mode==2?1:0;closed_files=hit=renamed=cleaned=removed=total_stat=0;
        static CopySpace outcome;
        outcome=mode==4?CopySpace::low:mode==5?CopySpace::unknown:CopySpace::ready;
        if(mode==6) stat_stop=&job;
        auto pause=[](){
            assert(job.claim(CopyControl::stop));
            return outcome;
        };
        auto status=copy_csv(".",{},0xC0000+mode,mode>=2?+pause:nullptr,1,&job);
        bool good=!renamed && job.stopped();
        if(mode==2) good=good && !status.accepts_copy() && status.state==FileState::unconfirmed && !removed && !cleaned;
        else if(mode==6) good=good && !closed_files && total_stat==1 && status.state==FileState::cancelled;
        else good=good && status.state==FileState::cancelled && status.accepts_copy() &&
                  (mode?(closed_files==1 && removed==1 && cleaned==1):(!closed_files && !removed && !cleaned && !total_stat));
        printf("%s cancel=%u status=%u closes=%u stat=%u removed=%u cleaned=%u\n",good?"PASS":"FAIL",mode,int(status.state),closed_files,total_stat,removed,cleaned);
        if(!good) ++errors;
    }
    CopyStatus ui{},bad{};bad.state=FileState::unconfirmed;bad.uncertain_id=1;ui.replace(bad);
    assert(ui.accepts_copy());
    ui.replace({});ui.state=FileState::writing;bad.uncertain_id=2;ui.replace(bad);
    if(ui.accepts_copy() || ui.earlier_id!=1 || ui.uncertain_id!=2) {puts("FAIL new destination allowed after two uncertain results");++errors;}
    printf("publication paths=%u errors=%u\n",scenarios,errors);
    return errors?1:0;
}
