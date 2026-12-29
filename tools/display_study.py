"""Build-only overlay. Never change installed IDF or the managed components."""
import hashlib,json,re
from pathlib import Path

BSP="waveshare__esp32_p4_wifi6_touch_lcd_7b"
ADAPTER="espressif__esp_lvgl_adapter"
BOARD="esp32_p4_wifi6_touch_lcd_7b.c"
BRIDGE="src/display/bridge/v9/lvgl_ppa_accel_v9.c"
MANAGER="src/display/display_manager.c"
pins={BSP+"/"+BOARD:"5beee7df9078450bb465388c1e8cc3e1b3909b478671cdcd40f4d465af66832e",
      ADAPTER+"/"+BRIDGE:"3b163b322ec30395354300a7f2e379c6f4560f757cf1ff40a66051267c9ebb8c",
      ADAPTER+"/"+MANAGER:"f058caf78a25003c60f7a86751cb25ae94606563c424cbe841fd024163a5ece7"}
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def require(cond,msg):
    if not cond:raise ValueError(msg)
def change(text,old,new):
    require(text.count(old)==1,"Review changed source: "+old)
    return text.replace(old,new)
def inspect(base):
    for rel,expected in pins.items():
        require(sha(base/rel)==expected,'Review component before building: '+rel)
def stage(work,source,variant):
    inspect(source)
    units=2 if variant=="A" else 1
    on=variant=="C"
    main=work/"main"
    defaults=work/"sdkconfig.defaults"
    config=change(defaults.read_text("utf8"),"CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=2",f"CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT={units}")
    defaults.write_text(config,"utf8")
    board=(source/BSP/BOARD).read_text("utf8")
    board=change(board,".enable_ppa_accel = false,",f".enable_ppa_accel = {str(on).lower()},")
    (main/"study_board.c").write_text(board,"utf8")
    bridge=(source/ADAPTER/BRIDGE).read_text("utf8")
    counters="""
static unsigned hc7_ppa[12];
static void hc7_count(int n){__atomic_fetch_add(hc7_ppa+n,1u,__ATOMIC_RELAXED);}
unsigned hc7_ppa_read(int n){return __atomic_load_n(hc7_ppa+n,__ATOMIC_RELAXED);}
"""
    bridge=change(bridge,"static bool s_handler_registered = false;","static bool s_handler_registered = false;"+counters)
    bridge=change(bridge,"lv_draw_sw_register_blend_handler(&s_custom_handler);","lv_draw_sw_register_blend_handler(&s_custom_handler); hc7_count(0);")
    for idx,call in enumerate(("ppa_do_blend(s_blend_handle, &cfg)","ppa_do_fill(s_fill_handle, &cfg)"),1):
        line="ESP_ERROR_CHECK("+call+");"
        require(bridge.count(line)==2,call)
        bridge=bridge.replace(line,line+f" hc7_count({idx});",1)
    marker="static void lv_draw_ppa_v9_handler(lv_draw_task_t *t, const lv_draw_sw_blend_dsc_t *dsc)\n{"
    start=bridge.index(marker)
    end=bridge.index("\n}",start)
    handler=bridge[start:end]
    fallback="lv_draw_ppa_v9_sw_fallback(t, dsc);"
    parts=handler.split(fallback)
    require(len(parts)==10,"Review RGB565 fallback reasons")
    handler=parts[0]+''.join(f"{fallback} hc7_count({i});"+s for i,s in enumerate(parts[1:],3))
    (main/"study_ppa.c").write_text(bridge[:start]+handler+bridge[end:],"utf8")
    bench=main/"bench.inc"
    log='''extern "C" unsigned hc7_ppa_read(int);
static void snapshot_record() {
    ESP_LOGI(tag,"HC7_DRAW variant=@VAR@ units=%d adapter=@FLAG@ registered=%u blend=%u fill=%u layer=%u mask=%u small=%u align=%u bounds=%u format=%u stride=%u offset=%u alpha=%u END",
        int(LV_DRAW_SW_DRAW_UNIT_CNT),hc7_ppa_read(0),hc7_ppa_read(1),hc7_ppa_read(2),hc7_ppa_read(3),
        hc7_ppa_read(4),hc7_ppa_read(5),hc7_ppa_read(6),hc7_ppa_read(7),hc7_ppa_read(8),hc7_ppa_read(9),
        hc7_ppa_read(10),hc7_ppa_read(11));'''
    bench.write_text(change(bench.read_text("utf8"),"static void snapshot_record() {",
                            log.replace("@VAR@",variant).replace("@FLAG@",str(int(on)))),"utf8")
    cmake=main/"CMakeLists.txt"
    extra="""
function(study_overlay id filename replacement)
    idf_component_get_property(target ${id} COMPONENT_LIB)
    get_target_property(all ${target} SOURCES)
    set(found 0)
    set(new "")
    foreach(path IN LISTS all)
        get_filename_component(name "${path}" NAME)
        if("${name}" STREQUAL "${filename}")
            math(EXPR found "${found}+1")
            list(APPEND new "${CMAKE_CURRENT_LIST_DIR}/${replacement}")
        else()
            list(APPEND new "${path}")
        endif()
    endforeach()
    if(NOT found EQUAL 1)
        message(FATAL_ERROR "Missing study source: ${filename}")
    endif()
    set_property(TARGET ${target} PROPERTY SOURCES "${new}")
endfunction()
study_overlay(waveshare__esp32_p4_wifi6_touch_lcd_7b esp32_p4_wifi6_touch_lcd_7b.c study_board.c)
study_overlay(espressif__esp_lvgl_adapter lvgl_ppa_accel_v9.c study_ppa.c)
"""
    cmake.write_text(cmake.read_text("utf8")+extra,"utf8")
    patched=[defaults,cmake,bench,main/"study_board.c",main/"study_ppa.c"]
    metadata=dict(variant=variant,units=units,adapter=on,physical_run=False,source=pins,
                  inputs={p.relative_to(work).as_posix():sha(p) for p in patched},
                  overlay=sha(Path(__file__)))
    (work/"display.json").write_text(json.dumps(metadata,indent=2),"utf8")

def verify(work,config,link,variant):
    inspect(work/"managed_components")
    settings=config.read_text("utf8").splitlines()
    require("CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT="+("2" if variant=="A" else "1") in settings,"Software unit mismatch")
    require("# CONFIG_LV_USE_PPA is not set" in settings,"Native PPA must be off")
    for obj in ["study_board.c.obj","study_ppa.c.obj","hc7_ppa_read"]:
        require(obj in link,"Not linked: "+obj)
    for obj in [BOARD+".obj",Path(BRIDGE).name+".obj"]:
        require(obj not in link,"Conflicting source: "+obj)
    config=(work/"display.json").read_text("utf8")
    for path,checksum in json.loads(config)["inputs"].items():
        require(sha(work/path)==checksum,"Stale overlay: "+path)
