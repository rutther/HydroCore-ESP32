// Windows-only measurement. The scripted LVGL clock is deliberately
// independent of elapsed host time. QPC covers rendering and copies.
#include <realtimeapiset.h>
struct FrameProbe {
    ULONG64 start_cycles{};
    unsigned copied{},flips{},syncs{};
    static unsigned objects(lv_obj_t *node) {
        unsigned total=1;
        for(unsigned i=0,n=lv_obj_get_child_count(node);i<n;++i)
            total+=objects(lv_obj_get_child(node,i));
        return total;
    }
    LARGE_INTEGER frequency{},start{};
    long long copy_ticks=0;
    unsigned submitted=0,flushes=0;
    FILE *report=nullptr,*areas=nullptr;
    static constexpr int max_flushes=256;
    lv_area_t regions[max_flushes];
    void open() {
        QueryPerformanceFrequency(&frequency);
        report=fopen("timing.csv","w");
        areas=fopen("areas.csv","w");
        if(!report || !areas || !frequency.QuadPart) ExitProcess(110);
        fprintf(report,"frame,pixels,flushes,elapsed_us,copy_us,cycles,copy_bytes,swaps,baselines,objects\n");
        fprintf(areas,"frame,x1,y1,x2,y2\n");
    }
    void begin() {
        submitted=flushes=0;copy_ticks=0;
        copied=fixedBytes; flips=swaps; syncs=baselines;
        if(!QueryProcessCycleTime(GetCurrentProcess(),&start_cycles)) ExitProcess(113);
        QueryPerformanceCounter(&start);
    }
    void add(const lv_area_t &rect,LARGE_INTEGER before) {
        if(!report)return;
        LARGE_INTEGER after;QueryPerformanceCounter(&after);
        copy_ticks+=after.QuadPart-before.QuadPart;
        submitted+=(rect.x2-rect.x1+1)*(rect.y2-rect.y1+1);
        if(flushes>=max_flushes) ExitProcess(111);
        regions[flushes++]=rect;
    }
    void finish(const char *name) {
        if(!report)return;
        LARGE_INTEGER end;QueryPerformanceCounter(&end);
        const double us=1e6/frequency.QuadPart;
        ULONG64 cycles;
        if(!QueryProcessCycleTime(GetCurrentProcess(),&cycles)) ExitProcess(114);
        // Visit the tree after the timed region. Include the top layer.
        auto count=objects(lv_screen_active())+objects(lv_layer_top());
        fprintf(report,"%s,%u,%u,%.2f,%.2f,%llu,%u,%u,%u,%u\n",name,submitted,flushes,
                (end.QuadPart-start.QuadPart)*us,copy_ticks*us,cycles-start_cycles,
                fixedBytes-copied,swaps-flips,baselines-syncs,count);
        for(unsigned i=0;i<flushes;i++) {
            auto &r=regions[i];
            fprintf(areas,"%s,%d,%d,%d,%d\n",name,int(r.x1),int(r.y1),int(r.x2),int(r.y2));
        }
    }
    void close() {
        if(report && (fclose(report) || fclose(areas))) ExitProcess(112);
        report=areas=nullptr;
    }
} frame_probe;
