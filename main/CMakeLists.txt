idf_component_register(SRCS "main.cpp" "core.cpp" "control.cpp" "app.cpp" "storage.cpp" "journal.cpp" "archive.cpp" "trend.cpp" "probe.cpp" "view.cpp"
    "generated/hc16.c" "generated/hc18.c" "generated/hc20.c" "metric_font.c"
    INCLUDE_DIRS "."
    REQUIRES bootloader_support app_update esp_app_format spi_flash esp32_p4_wifi6_touch_lcd_7b lvgl__lvgl esp_driver_gpio esp_driver_sdmmc esp_driver_uart esp_timer nvs_flash esp_hw_support esp_wifi esp_netif esp_http_server esp_event lwip esp_wifi_remote esp_hosted fatfs)
target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
# Reuse the display listener vector. Keep the override local to lv_event.c.
idf_component_get_property(lvgl_target lvgl__lvgl COMPONENT_LIB)
idf_component_get_property(lvgl_dir lvgl__lvgl COMPONENT_DIR)
set(lv_events "${lvgl_dir}/src/misc/lv_event.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${lv_events}")
file(SHA256 "${lv_events}" lv_events_hash)
if(NOT lv_events_hash STREQUAL "1714669d9c090e997ee1ba6fb9d119781fb90b2d23af14cfc8b8691c16fd3012")
    message(FATAL_ERROR "Recheck LVGL event list cleanup and capacity before updating LVGL")
endif()
set_property(SOURCE "${lv_events}" TARGET_DIRECTORY "${lvgl_target}"
    APPEND PROPERTY COMPILE_OPTIONS "-I${lvgl_dir}" "-include" "${CMAKE_CURRENT_LIST_DIR}/hc_lv_events.h")
if(HC7_HEAP_STUDY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE HC7_HEAP_STUDY=1)
endif()
# Hosted owns slot 1 only. Its error path must not tear down the mounted SD card.
idf_component_get_property(hosted_lib espressif__esp_hosted COMPONENT_LIB)
target_compile_definitions(${hosted_lib} PRIVATE sdmmc_host_deinit=hc7b_release_hosted_slot)

# Do not start radio before app_main can inhibit outputs and mount the card.
get_target_property(hosted_sources ${hosted_lib} SOURCES)
if(NOT "${hosted_sources}" MATCHES "esp_hosted_host_init[.]c")
    message(FATAL_ERROR "Check Hosted startup before updating the dependency lock")
endif()
list(FILTER hosted_sources EXCLUDE REGEX "esp_hosted_host_init[.]c$")
set_property(TARGET ${hosted_lib} PROPERTY SOURCES "${hosted_sources}")

# Route only the IDF 5.5.5 SDMMC backend through the boot-lifetime guard.
target_sources(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/sd_gate.c")
idf_component_get_property(fat_target fatfs COMPONENT_LIB)
idf_component_get_property(fat_dir fatfs COMPONENT_DIR)
set(sd_driver "${fat_dir}/diskio/diskio_sdmmc.c")
if(NOT EXISTS "${sd_driver}")
    message(FATAL_ERROR "Revalidate the FatFs SD registration path")
endif()
set_property(SOURCE "${sd_driver}" TARGET_DIRECTORY "${fat_target}"
    APPEND PROPERTY COMPILE_DEFINITIONS "ff_diskio_register=hc_sd_register")
set_property(SOURCE "${fat_dir}/src/ff.c" TARGET_DIRECTORY "${fat_target}"
    APPEND PROPERTY COMPILE_DEFINITIONS "ff_mutex_take=hc_sd_mutex_take")
# Inspect the public file's first allocation under FatFs' own volume lock.
# No patching SDK files and no access to private helpers from other objects.
file(SHA256 "${fat_dir}/src/ff.c" hc_ff_revision)
if(NOT hc_ff_revision STREQUAL "3973d560085df1d27381e4f3281ed174ea22bda2301912bca41574863febd749")
    message(FATAL_ERROR "Recheck validate, get_fat, move_window and unlock_volume before building")
endif()
set_property(SOURCE "${fat_dir}/src/ff.c" TARGET_DIRECTORY "${fat_target}"
    APPEND PROPERTY COMPILE_OPTIONS "-include" "${CMAKE_CURRENT_LIST_DIR}/hc_head_ff.h")

function(hc_pinned src digest)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}")
    file(SHA256 "${src}" found)
    if(NOT found STREQUAL digest)
        message(FATAL_ERROR "Check new memory contract for ${src}")
    endif()
endfunction()
# Compile one bounded line path for the synchronous chart only.
set(curve_src "${lvgl_dir}/src/draw/sw/lv_draw_sw_line.c")
hc_pinned("${curve_src}" "e6bf2a60602f633259b1b15382f696509f814894d8a39321e04896500a3d3f33")
file(READ "${curve_src}" curve_code)
string(REPLACE [==[void lv_draw_sw_line(lv_draw_task_t * t, const lv_draw_line_dsc_t * dsc)
]==] [==[void hc_curve_line(lv_draw_task_t * t, const lv_draw_line_dsc_t * dsc)
]==] curve_code "${curve_code}")
string(REPLACE [==[    lv_opa_t * mask_buf = lv_malloc(mask_buf_size);
]==] [==[    _Alignas(16) uint16_t short_mask[32];
    const int fast = mask_buf_size > 0 && mask_buf_size <= sizeof(short_mask) &&
        dsc->width == 2 && t->target_layer->color_format == LV_COLOR_FORMAT_RGB565;
    lv_opa_t * mask_buf = fast ? (lv_opa_t *)(void *)short_mask : lv_malloc(mask_buf_size);
    if(fast) mask_buf_size = LV_MIN(sizeof(short_mask), lv_area_get_size(&blend_area));
]==] curve_code "${curve_code}")
string(REPLACE [==[    lv_free(mask_buf);

]==] [==[    if(!fast) lv_free(mask_buf);

]==] curve_code "${curve_code}")
string(SHA256 curve_digest "${curve_code}")
if(NOT curve_digest STREQUAL "bd3329dabe7af14f939f6bbcec01fb42035cf5919ac76f7c291164fd4add8649")
    message(FATAL_ERROR "Review the LVGL curve copy")
endif()
set(curve_copy "${CMAKE_CURRENT_BINARY_DIR}/hc_curve.c")
file(WRITE "${curve_copy}" "${curve_code}")
target_sources(${lvgl_target} PRIVATE "${curve_copy}")
set_property(SOURCE "${curve_copy}" TARGET_DIRECTORY "${lvgl_target}"
             APPEND PROPERTY COMPILE_OPTIONS "-I${lvgl_dir}/src/draw/sw" "-fstack-usage")

idf_component_get_property(driver espressif__esp_lvgl_adapter COMPONENT_LIB)
idf_component_get_property(driver_dir espressif__esp_lvgl_adapter COMPONENT_DIR)
hc_pinned("$ENV{IDF_PATH}/components/esp_lcd/dsi/esp_lcd_panel_dpi.c" "edddb51773bbbfb8275212ce01fc7fee1fbb2bc134b7eb393843bbc2c7da3cb1")

set(unit "${driver_dir}/src/display/display_manager.c")
hc_pinned("${unit}" "f058caf78a25003c60f7a86751cb25ae94606563c424cbe841fd024163a5ece7")
file(READ "${unit}" contents)
string(REPLACE [==[    case ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_DIRECT:
        return ESP_LV_ADAPTER_DISPLAY_RENDER_MODE_DIRECT;]==] [==[    case ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL:
    case ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_DIRECT:
        return ESP_LV_ADAPTER_DISPLAY_RENDER_MODE_DIRECT;]==] contents "${contents}")
string(REPLACE [==[    if (!display_manager_rebind_panel_draw_buffers(node)) {]==] [==[    if (cfg->base.tear_avoid_mode == ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL) return ESP_ERR_NOT_SUPPORTED; /* Fixed running panel only */
    if (!display_manager_rebind_panel_draw_buffers(node)) {]==] contents "${contents}")
string(REPLACE [==[    size_t color_size = lv_color_format_get_size(color_format); /* Used for panel FB fetch */]==] [==[    size_t color_size = lv_color_format_get_size(color_format); /* Used for panel FB fetch */
    if (pub->tear_avoid_mode==ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL) {
        bool have_panel_fb=display_manager_fetch_panel_frame_buffers(node,3,color_size);
        if (!have_panel_fb || cfg->frame_buffer_count!=3 ||
            profile->rotation!=ESP_LV_ADAPTER_ROTATE_0 ||
            profile->interface!=ESP_LV_ADAPTER_PANEL_IF_MIPI_DSI ||
            profile->hor_res!=1024 || profile->ver_res!=600 ||
            color_format!=LV_COLOR_FORMAT_RGB565 || cfg->frame_buffer_size!=1228800 ||
            mode!=ESP_LV_ADAPTER_DISPLAY_RENDER_MODE_DIRECT) return false;
        for (int i=0; i<3; ++i) {
            const uintptr_t addr=(uintptr_t)cfg->frame_buffers[i];
            if (!addr || (addr & 127U)) return false;
            for (int j=0;j<i;++j) {
                const uintptr_t other=(uintptr_t)cfg->frame_buffers[j];
                if ((addr>other ? addr-other : other-addr)<1228800) return false;
            }
        }
        return display_manager_use_panel_buffers(node,1024U*600U,1,-1);
    }
]==] contents "${contents}")
string(SHA256 actual "${contents}")
if(NOT actual STREQUAL "08490186e1e59b70936e08366e9df136010c11e6e9358f0a41ee487f6629fce6")
    message(FATAL_ERROR "Unexpected display adapter input")
endif()
set(private "${CMAKE_CURRENT_BINARY_DIR}/hc_display_manager.c")
file(WRITE "${private}" "${contents}")
get_target_property(existing ${driver} SOURCES)
set(replaced 0)
set(newlist "")
foreach(path IN LISTS existing)
    get_filename_component(name "${path}" NAME)
    if(name STREQUAL "display_manager.c")
        math(EXPR replaced "${replaced}+1")
        list(APPEND newlist "${private}")
    else()
        list(APPEND newlist "${path}")
    endif()
endforeach()
if(NOT replaced EQUAL 1)
    message(FATAL_ERROR "Expected one adapter source")
endif()
set_property(TARGET ${driver} PROPERTY SOURCES "${newlist}")
get_filename_component(parent "${unit}" DIRECTORY)
set_property(SOURCE "${private}" TARGET_DIRECTORY "${driver}" APPEND PROPERTY COMPILE_OPTIONS "-I${parent}" "-I${CMAKE_CURRENT_LIST_DIR}" "-fstack-usage")

set(unit "${driver_dir}/src/display/bridge/v9/lvgl_bridge_v9.c")
hc_pinned("${unit}" "424e7ef240aee67da6a42f9f065bcdc1114393ab7ea38e4f7e449edfcb33f2ed")
file(READ "${unit}" contents)
string(REPLACE [==[    case ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL:
    case ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_PARTIAL:
        display_bridge_v9_flush_triple_diff(impl, disp, flush_area, color_map);]==] [==[    case ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL:
        hc_present(impl,disp,color_map);
        break;
    case ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_PARTIAL:
        display_bridge_v9_flush_triple_diff(impl, disp, flush_area, color_map);]==] contents "${contents}")
string(REPLACE [==[ * @brief Main flush entry point]==] [==[ * @brief Main flush entry point
 */
#include "hc_submit.inc"
/**]==] contents "${contents}")
string(REPLACE [==[    return display_bridge_v9_handle_frame_buf_complete(impl);
}
#endif /* CONFIG_SOC_MIPI_DSI_SUPPORTED */]==] [==[    if (impl->cfg.base.tear_avoid_mode==ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL &&
        xPortGetCoreID()!=0) return false;
    return display_bridge_v9_handle_frame_buf_complete(impl);
}
#endif /* CONFIG_SOC_MIPI_DSI_SUPPORTED */]==] contents "${contents}")
string(REPLACE [==[    display_bridge_v9_register_vsync(impl);

    return &impl->base;]==] [==[    display_bridge_v9_register_vsync(impl);
    if (impl->cfg.base.tear_avoid_mode==ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL &&
        (!impl->idf_callbacks_registered || impl->draw_fb!=cfg->draw_buf_primary))
        ESP_ERROR_CHECK(ESP_ERR_INVALID_STATE);
    return &impl->base;]==] contents "${contents}")
string(SHA256 actual "${contents}")
if(NOT actual STREQUAL "8ddc404188a25a0792b83ee15a597a9dc6384bd61524471bdb13972ef3e4d087")
    message(FATAL_ERROR "Unexpected display adapter input")
endif()
set(private "${CMAKE_CURRENT_BINARY_DIR}/hc_lvgl_bridge_v9.c")
file(WRITE "${private}" "${contents}")
get_target_property(existing ${driver} SOURCES)
set(replaced 0)
set(newlist "")
foreach(path IN LISTS existing)
    get_filename_component(name "${path}" NAME)
    if(name STREQUAL "lvgl_bridge_v9.c")
        math(EXPR replaced "${replaced}+1")
        list(APPEND newlist "${private}")
    else()
        list(APPEND newlist "${path}")
    endif()
endforeach()
if(NOT replaced EQUAL 1)
    message(FATAL_ERROR "Expected one adapter source")
endif()
set_property(TARGET ${driver} PROPERTY SOURCES "${newlist}")
get_filename_component(parent "${unit}" DIRECTORY)
set_property(SOURCE "${private}" TARGET_DIRECTORY "${driver}" APPEND PROPERTY COMPILE_OPTIONS "-I${parent}" "-I${CMAKE_CURRENT_LIST_DIR}" "-fstack-usage")


# Offline receive and storage tests only
idf_component_get_property(bus_dir esp_driver_sdmmc COMPONENT_DIR)
idf_component_get_property(bus_lib esp_driver_sdmmc COMPONENT_LIB)
set(bus_impl "${bus_dir}/src/sdmmc_transaction.c")
hc_pinned("${bus_impl}" "e899ce7de54bcebd2087523ba4d07a4151fd803232fdfbc926e850cdbd2d99a7")
hc_pinned("$ENV{IDF_PATH}/components/sdmmc/sdmmc_cmd.c" "537f533d8a526dca326d924ebbabeba391e727974d8db44d2b65da1044b77134")
file(READ "${bus_impl}" tx)
set(old [=[        ret = esp_cache_msync((void *)cmdinfo->data, cache_sync_len, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
        if (ret != ESP_OK) {
            goto out;
        }]=])
set(new [=[        const esp_err_t sync_ret = esp_cache_msync((void *)cmdinfo->data, cache_sync_len, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
        if (ret == ESP_OK) {
            ret = sync_ret;
        }]=])
string(REPLACE "${old}" "${new}" tx_fixed "${tx}")
if(tx_fixed STREQUAL tx)
    message(FATAL_ERROR "Expected one transaction cleanup")
endif()
set(tx_copy "${CMAKE_CURRENT_BINARY_DIR}/hc_sdmmc_transaction.c")
file(WRITE "${tx_copy}" "${tx_fixed}")
set_property(SOURCE "${bus_impl}" TARGET_DIRECTORY "${bus_lib}" PROPERTY HEADER_FILE_ONLY TRUE)
target_sources(${bus_lib} PRIVATE "${tx_copy}")
set_property(SOURCE "${tx_copy}" TARGET_DIRECTORY "${bus_lib}" APPEND PROPERTY COMPILE_OPTIONS "-I${bus_dir}/src")


# Offline 199 experiment, 5.5.5 only. Preserve the result of the final readiness check.
idf_component_get_property(cmd_dir sdmmc COMPONENT_DIR)
idf_component_get_property(cmd_lib sdmmc COMPONENT_LIB)
set(cmd_impl "${cmd_dir}/sdmmc_cmd.c")
hc_pinned("${cmd_impl}" "537f533d8a526dca326d924ebbabeba391e727974d8db44d2b65da1044b77134")
hc_pinned("${cmd_dir}/sdmmc_common.c" "b0017e52f57a3150a3ca25d1d4a440543417b9adb86cfff57b7417643e07c07a")
file(READ "${cmd_impl}" cmd_text)
set(before "        switch (sdmmc_wait_for_idle(card, status)) {")
set(after "        err = sdmmc_wait_for_idle(card, status);\n        switch (err) {")
string(REPLACE "${before}" "${after}" cmd_fixed "${cmd_text}")
if(cmd_fixed STREQUAL cmd_text)
    message(FATAL_ERROR "Check sector status propagation")
endif()
string(REPLACE [=[            *actual_size /= 2;]=] [=[            if (block_size == 512 && *actual_size > 512 && *actual_size < 1024) {
                *actual_size = 512;
            } else {
                *actual_size /= 2;
            }]=] cmd_fixed "${cmd_fixed}")
set(cmd_copy "${CMAKE_CURRENT_BINARY_DIR}/hc_sdmmc_cmd.c")
file(WRITE "${cmd_copy}" "${cmd_fixed}")
set_property(SOURCE "${cmd_impl}" TARGET_DIRECTORY "${cmd_lib}" PROPERTY HEADER_FILE_ONLY TRUE)
target_sources(${cmd_lib} PRIVATE "${cmd_copy}")

idf_component_get_property(h_dir espressif__esp_hosted COMPONENT_DIR)
idf_component_get_property(h_target espressif__esp_hosted COMPONENT_LIB)
set(rx_source "${h_dir}/host/drivers/transport/sdio/sdio_drv.c")
hc_pinned("${rx_source}" "9868f97b7c68e5d8f1a3ac904dc6922b8ba0cc160c28c6a1402cd5c4147a652a")
hc_pinned("${h_dir}/host/port/src/os_wrapper.c" "0fcb795dbb1a09ab99f38d2bd266fe8f0f99d48f7a9628480c45465fa07f78ea")
hc_pinned("${h_dir}/host/port/include/os_wrapper.h" "70c60a1cb7235b48453c8d9011de9095909445faa29099fa16e035c1ab96f55c")

hc_pinned("${h_dir}/host/port/src/sdio_wrapper.c" "797ed447ac1bb88adabb24cf1d25fc5b3bf078fec8f4c622b0f411369ffd6eef")
hc_pinned("${h_dir}/host/api/include/esp_hosted_config.h" "7d20d5434bac1f2300a33f3feafcc7238b786ca435690e857af90f67010bb590")
hc_pinned("$ENV{IDF_PATH}/components/esp_driver_sdmmc/src/sdmmc_transaction.c" "e899ce7de54bcebd2087523ba4d07a4151fd803232fdfbc926e850cdbd2d99a7")
hc_pinned("$ENV{IDF_PATH}/components/esp_driver_sdmmc/src/sdmmc_host.c" "0edd819c04fbfa44c56f1464258f873ada5f8f5c3fd4983fd5d83e6d08ab2484")
hc_pinned("$ENV{IDF_PATH}/components/sdmmc/sdmmc_io.c" "a1733acab469e698006dc409d5953e1635c1a5f15156f05610b9cb3a8dab97fa")
file(READ "${rx_source}" text)
string(REPLACE "*buf = (uint8_t *)MEM_ALLOC(len);" "*buf = (uint8_t *)hc_grow_slot(len);" copy "${text}")
if(NOT copy MATCHES "hc_grow_slot" OR NOT copy MATCHES "sdio_read_task")
    message(FATAL_ERROR "Unexpected streaming source")
endif()
if(copy STREQUAL text)
    message(FATAL_ERROR "Missing stream slot allocation")
endif()
set(stream_end [=[double_buf.buffer[index].buf_size);
	}
	return *buf;]=])
set(projected_end [=[double_buf.buffer[index].buf_size);
	}
	return hc_payload(*buf);]=])
string(REPLACE "${stream_end}" "${projected_end}" copy "${copy}")
string(REPLACE "buf = double_buf.buffer[double_buf.read_index].buf;"
               "buf = hc_payload(double_buf.buffer[double_buf.read_index].buf);" copy "${copy}")
string(REGEX MATCHALL "hc_payload\\(" paired "${copy}")
list(LENGTH paired pair_count)
if(NOT pair_count EQUAL 2)
    message(FATAL_ERROR "Both receive consumers must project the same address")
endif()
# Keep the lock created before the first worker. Replacing it here
# loses the original handle and can change locks during a transfer.
set(late_lock [=[#if defined(USE_DRIVER_LOCK)
	// initialise mutex for bus locking
	sdio_bus_lock = g_h.funcs->_h_create_mutex();
	assert(sdio_bus_lock);
#endif]=])
string(REPLACE "${late_lock}" "" copy "${copy}")
string(REGEX MATCHALL "sdio_bus_lock = g_h.funcs->_h_create_mutex" creations "${copy}")
list(LENGTH creations lock_count)
string(FIND "${copy}" "sdio_bus_lock = g_h.funcs->_h_create_mutex" lock_start)
string(FIND "${copy}" "sdio_rx_buf_thread = g_h.funcs->_h_thread_create" worker_start)
if(NOT lock_count EQUAL 1 OR lock_start LESS 0 OR worker_start LESS_EQUAL lock_start)
    message(FATAL_ERROR "SDIO mutex must be allocated once before worker creation")
endif()
set(hc_rx_start "static uint8_t * sdio_rx_get_buffer(uint32_t len)")
string(REPLACE "${hc_rx_start}" "#include \"retry.inc\"\n${hc_rx_start}" copy "${copy}")
string(REGEX MATCHALL "hc_grow_slot" hc_calls "${copy}")
list(LENGTH hc_calls hc_count)
if(NOT hc_count EQUAL 1 OR NOT copy MATCHES "retry.inc")
    message(FATAL_ERROR "Unexpected receive path")
endif()
# The streaming profile is pinned above. Reset the preference before startup.
# The reader selects it when a large buffer is first needed. Leave the packet and interrupt paths at -O2.
string(REPLACE "void transport_init_internal(void)\n{"
               "__attribute__((optimize(\"Os\"))) void transport_init_internal(void)\n{" copy "${copy}")
string(REPLACE "int write_index;" "uint8_t write_index;\n\tuint8_t hc_external;" copy "${copy}")
string(FIND "${copy}" "memset(&double_buf, 0, sizeof(double_buf_t));" hc_init)
string(FIND "${copy}" "sdio_rx_buf_thread = g_h.funcs->_h_thread_create" hc_worker)
if(hc_init LESS 0 OR hc_init GREATER_EQUAL hc_worker)
    message(FATAL_ERROR "Missing initialization before SDIO worker")
endif()
# Preserve the owner of each temporary receive packet. Never feed external RAM to the TX pool.
string(REPLACE [=[sdio_push_pkt_to_queue(uint8_t * rxbuff, uint16_t len, uint16_t offset)]=] [=[sdio_push_pkt_to_queue(uint8_t * rxbuff, uint16_t len, uint16_t offset, void (*dispose)(void *))]=] copy "${copy}")
string(REPLACE [=[buf_handle.free_buf_handle    = sdio_buffer_free;]=] [=[buf_handle.free_buf_handle    = dispose;]=] copy "${copy}")
string(REPLACE [=[sdio_push_pkt_to_queue(buf, len, offset)]=] [=[sdio_push_pkt_to_queue(buf, len, offset, sdio_buffer_free)]=] copy "${copy}")
string(REPLACE [=[g_h.funcs->_h_queue_item(from_slave_queue[pkt_prio], &buf_handle, HOSTED_BLOCK_MAX);]=] [=[if (g_h.funcs->_h_queue_item(from_slave_queue[pkt_prio], &buf_handle, HOSTED_BLOCK_MAX)) {
        dispose(rxbuff);
        return ESP_FAIL;
    }]=] copy "${copy}")
string(REPLACE [=[/* Allocate rx buffer */
		pkt_rxbuff = sdio_buffer_alloc(MEMSET_REQUIRED);
		assert(pkt_rxbuff);

		packet_size = len + offset;
		if (packet_size > buf_len)]=] [=[packet_size = len + offset;
        if (packet_size > buf_len || packet_size > MAX_SDIO_BUFFER_SIZE)]=] copy "${copy}")
string(REPLACE [=[memcpy(pkt_rxbuff, buf, packet_size);

		if (sdio_push_pkt_to_queue(pkt_rxbuff, len, offset)) {
			ESP_LOGI(TAG, "Failed to push a packet to queue from stream");
		}]=] [=[// The stream is already in memory. This copy is never used for SDIO DMA.
        void (*dispose)(void *) = sdio_buffer_free;
        pkt_rxbuff = sdio_buffer_alloc(MEMSET_REQUIRED);
        if (!pkt_rxbuff) {
            pkt_rxbuff = heap_caps_aligned_calloc(128, 1, MAX_SDIO_BUFFER_SIZE,
                                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!pkt_rxbuff) {
                return ESP_ERR_NO_MEM;
            }
            dispose = heap_caps_free;
        }
        memcpy(pkt_rxbuff, buf, packet_size);
        if (sdio_push_pkt_to_queue(pkt_rxbuff, len, offset, dispose)) {
            return ESP_FAIL;
        }]=] copy "${copy}")
# The worker reports one specific failure per stream when splitting fails.
string(REPLACE [=[ESP_LOGE(TAG, "Dropping packet(s) from stream");
			return ESP_FAIL;]=] [=[return ESP_ERR_INVALID_RESPONSE;]=] copy "${copy}")
string(REPLACE [=[ESP_LOGE(TAG, "packet size too big for remaining stream data");
			return ESP_FAIL;]=] [=[return ESP_ERR_INVALID_SIZE;]=] copy "${copy}")
string(REPLACE [=[if (sdio_push_data_to_queue(buf, len))
			ESP_LOGE(TAG, "Failed to push data to rx queue");]=] [=[esp_err_t rc = sdio_push_data_to_queue(buf, len);
        if (rc != ESP_OK) {
            const char *reason = rc == ESP_ERR_INVALID_RESPONSE ? "invalid packet header or checksum" :
                                 rc == ESP_ERR_INVALID_SIZE ? "incomplete packet in stream" :
                                 rc == ESP_ERR_NO_MEM ? "receive buffers exhausted" : "receive queue unavailable";
            ESP_LOGE(TAG, "Dropped RX data (%lu byte stream): %s", (unsigned long)len, reason);
        }]=] copy "${copy}")
string(REPLACE [=[sendbuf = sdio_buffer_alloc(MEMSET_REQUIRED);
			assert(sendbuf);
			free_func = sdio_buffer_free;]=] [=[sendbuf = sdio_buffer_alloc(MEMSET_REQUIRED);
            free_func = sdio_buffer_free;
            if (!sendbuf) {
                // Only the SDIO TX worker owns this temporary, never the shared pool.
                _Static_assert(H_SDIO_TX_BLOCK_ONLY_XFER && ESP_BLOCK_SIZE == 512 &&
                               MAX_SDIO_BUFFER_SIZE == 1536, "Review SDIO DMA block sizing");
                sendbuf = heap_caps_aligned_calloc(128, 1, MAX_SDIO_BUFFER_SIZE,
                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_DMA);
                free_func = heap_caps_free;
            }]=] copy "${copy}")
# An empty wake owns no message. The transmitted length may exclude the HCI type byte.
string(REPLACE [=[uint8_t tx_needed = 1;]=] [=[]=] copy "${copy}")
string(REPLACE [=[tx_needed = 0;]=] [=[continue;]=] copy "${copy}")
string(REPLACE [=[if (tx_needed)
			len = buf_handle.payload_len;]=] [=[len = buf_handle.payload_len;]=] copy "${copy}")
string(REPLACE [=[if (len && !buf_handle.payload_zcopy)]=] [=[if (!buf_handle.payload_zcopy)]=] copy "${copy}")
string(REPLACE [=[g_h.funcs->_h_queue_item(to_slave_queue[pkt_prio], &buf_handle, HOSTED_BLOCK_MAX);]=] [=[if (g_h.funcs->_h_queue_item(to_slave_queue[pkt_prio], &buf_handle, HOSTED_BLOCK_MAX)) {
        H_FREE_PTR_WITH_FUNC(free_func, wbuffer);
        ESP_LOGE(TAG, "TX queue rejected interface %u", (unsigned)iface_type);
        return ESP_FAIL;
    }]=] copy "${copy}")
# Only the pinned streaming build reaches this packet splitter.
# A Wi-Fi netif consumes a malloc payload on success, even on immediate drop.
string(REPLACE [=[static esp_err_t sdio_push_pkt_to_queue(uint8_t * rxbuff,]=] [=[#if !H_SDIO_HOST_STREAMING_MODE || CONFIG_ESP_NETIF_RECEIVE_REPORT_ERRORS || CONFIG_LWIP_L2_TO_L3_COPY
#error Review network RX ownership before enabling this configuration.
#endif
static esp_err_t sdio_push_pkt_to_queue(const struct esp_payload_header *h, uint8_t * rxbuff,]=] copy "${copy}")
string(REPLACE [=[	struct esp_payload_header *h= NULL;
	interface_buffer_handle_t buf_handle;

	h = (struct esp_payload_header *)rxbuff;]=] [=[	interface_buffer_handle_t buf_handle;]=] copy "${copy}")
string(REPLACE [=[// The stream is already in memory. This copy is never used for SDIO DMA.
        void (*dispose)(void *) = sdio_buffer_free;
        pkt_rxbuff = sdio_buffer_alloc(MEMSET_REQUIRED);
        if (!pkt_rxbuff) {
            pkt_rxbuff = heap_caps_aligned_calloc(128, 1, MAX_SDIO_BUFFER_SIZE,
                                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!pkt_rxbuff) {
                return ESP_ERR_NO_MEM;
            }
            dispose = heap_caps_free;
        }
        memcpy(pkt_rxbuff, buf, packet_size);
        if (sdio_push_pkt_to_queue(pkt_rxbuff, len, offset, dispose)) {
]=] [=[// Read metadata before the stream rotates. No queue entry borrows stream memory.
        const struct esp_payload_header *hdr = (const void *)buf;
        void (*dispose)(void *) = sdio_buffer_free;
        if (hdr->if_type == ESP_STA_IF || hdr->if_type == ESP_AP_IF) {
            pkt_rxbuff = heap_caps_malloc_prefer(len, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (!pkt_rxbuff) return ESP_ERR_NO_MEM;
            dispose = heap_caps_free;
            memcpy(pkt_rxbuff, buf + offset, len);
            offset = 0;
        } else {
            pkt_rxbuff = sdio_buffer_alloc(MEMSET_REQUIRED);
            if (!pkt_rxbuff) {
                pkt_rxbuff = heap_caps_aligned_calloc(128, 1, MAX_SDIO_BUFFER_SIZE,
                                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (!pkt_rxbuff) {
                    return ESP_ERR_NO_MEM;
                }
                dispose = heap_caps_free;
            }
            memcpy(pkt_rxbuff, buf, packet_size);
        }
        if (sdio_push_pkt_to_queue(hdr, pkt_rxbuff, len, offset, dispose)) {
]=] copy "${copy}")
string(REPLACE [=[#if 1
			if (chan_arr[buf_handle->if_type] && chan_arr[buf_handle->if_type]->rx) {
				/* TODO : Need to abstract heap_caps_malloc */
				uint8_t * copy_payload = (uint8_t *)g_h.funcs->_h_malloc(buf_handle->payload_len);
				assert(copy_payload);
				assert(buf_handle->payload_len);
				assert(buf_handle->payload);
				memcpy(copy_payload, buf_handle->payload, buf_handle->payload_len);
				H_FREE_PTR_WITH_FUNC(buf_handle->free_buf_handle, buf_handle->priv_buffer_handle);

				ret = chan_arr[buf_handle->if_type]->rx(chan_arr[buf_handle->if_type]->api_chan,
						copy_payload, copy_payload, buf_handle->payload_len);
				if (unlikely(ret))
					HOSTED_FREE(copy_payload);
			}
#else
			if (chan_arr[buf_handle->if_type] && chan_arr[buf_handle->if_type]->rx) {
				chan_arr[buf_handle->if_type]->rx(chan_arr[buf_handle->if_type]->api_chan,
						buf_handle->payload, NULL, buf_handle->payload_len);
			}
#endif]=] [=[            transport_channel_t *channel = chan_arr[buf_handle->if_type];
            if (channel && channel->rx) {
                ret = channel->rx(channel->api_chan, buf_handle->payload,
                                  buf_handle->priv_buffer_handle, buf_handle->payload_len);
                // No access to payload after transfer. Rejection retains local ownership.
                if (ret == ESP_OK) buf_handle->priv_buffer_handle = NULL;
            }]=] copy "${copy}")
hc_pinned("${h_dir}/host/drivers/mempool/mempool.c" "f44d782f74a5f0518343d11dd50fdef127e899844268cb8d26a98f4ea5fe656b")
hc_pinned("${h_dir}/host/drivers/mempool/mempool.h" "7d7df69c4f990ec5c3add0a5dcf879cc115bcd761a746fedad7864ce59ffd5a2")
hc_pinned("${h_dir}/host/port/include/os_wrapper.h" "70c60a1cb7235b48453c8d9011de9095909445faa29099fa16e035c1ab96f55c")
idf_component_get_property(h_remote espressif__esp_wifi_remote COMPONENT_DIR)
hc_pinned("${h_remote}/esp_wifi_remote_net.c" "c0c2bb6a876063d0d9c1659ac7ebbbaf47f202d860c98d555e4b1fea0d2421df")
string(REPLACE [=[#if !H_SDIO_HOST_STREAMING_MODE ||]=] [=[#if H_SDIO_HOST_RX_MODE != H_SDIO_HOST_STREAMING_MODE || H_MEM_STATS ||]=] copy "${copy}")
string(REPLACE [=[#include "sdio_drv.h"]=] [=[#include "esp_hosted_config.h"
#include "sdio_drv.h"]=] copy "${copy}")
string(REPLACE [=[// extract packets from the stream]=] [=[// The pinned pool has no backing slab. Each idle block is a standalone
// heap allocation. Remove at most one per frame, and never allocate under lock.
static uint8_t *hc_net_payload(size_t len)
{
    struct mempool *mp = buf_mp_g;
    struct mempool_entry *idle;
    g_h.funcs->_h_lock_mempool(mp->spinlock);
    idle = SLIST_FIRST(&mp->head);
    if (idle) SLIST_REMOVE_HEAD(&mp->head, entries);
    g_h.funcs->_h_unlock_mempool(mp->spinlock);
    const unsigned ext = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    if (!idle)
        return heap_caps_malloc_prefer(len, 2, ext, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint8_t *p = heap_caps_malloc(len, ext);
    if (!p) return (uint8_t *)idle;
    heap_caps_free(idle);
    return p;
}

// extract packets from the stream]=] copy "${copy}")
string(REPLACE [=[heap_caps_malloc_prefer(len, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)]=] [=[hc_net_payload(len)]=] copy "${copy}")
string(REPLACE [=[// The pinned pool has no backing slab.]=] [=[enum { HC_RX_NO_WIFI_MEMORY = -2 };
// The pinned pool has no backing slab.]=] copy "${copy}")
string(REPLACE [=[ESP_LOGE(TAG, "TX queue rejected interface %u", (unsigned)iface_type);]=] [=[ESP_LOGE(TAG, "SDIO TX queue rejected interface %u, %u bytes before notification", (unsigned)iface_type, (unsigned)wlen);]=] copy "${copy}")
string(REPLACE [=[if (!pkt_rxbuff) return ESP_ERR_NO_MEM;]=] [=[if (!pkt_rxbuff) return HC_RX_NO_WIFI_MEMORY;]=] copy "${copy}")
string(REPLACE [=[rc == ESP_ERR_NO_MEM ? "receive buffers exhausted" : "receive queue unavailable";]=] [=[rc == HC_RX_NO_WIFI_MEMORY ? "no RX payload for Wi-Fi after pool and heap fallback" :
                                 rc == ESP_ERR_NO_MEM ? "no RX block for control packet" : "receive queue unavailable";]=] copy "${copy}")
set(rx_copy "${CMAKE_CURRENT_BINARY_DIR}/hc_sdio_drv.c")
file(WRITE "${rx_copy}" "${copy}")
set_property(SOURCE "${rx_source}" TARGET_DIRECTORY "${h_target}" PROPERTY HEADER_FILE_ONLY TRUE)
target_sources(${h_target} PRIVATE "${rx_copy}")
set_property(SOURCE "${rx_copy}" TARGET_DIRECTORY "${h_target}"
    APPEND PROPERTY COMPILE_OPTIONS "-include" "${CMAKE_CURRENT_LIST_DIR}/slot.h" "-I${CMAKE_CURRENT_LIST_DIR}")



# STA/AP allocate before queueing, unlike RPC. Preserve per-channel ownership.
set(w_source "${h_dir}/host/drivers/transport/transport_drv.c")
hc_pinned("${w_source}" "a864382a1b5c2a585bc2a2dccca61dcd25b0533367ccd62e6e895d202ba9a413")
file(READ "${w_source}" wifi)
string(REPLACE [=[static esp_err_t transport_drv_sta_tx(void *h, void *buffer, size_t len)]=] [=[#include "esp_heap_caps.h"
static esp_err_t hc_wifi_send(uint8_t iface, void *buffer, size_t len,
                              void (*dispose)(void *))
{
    _Static_assert(MAX_TRANSPORT_BUFFER_SIZE == 1536 && H_ESP_PAYLOAD_HEADER_OFFSET == 12,
                   "Recheck wireless frame layout");
    if (len > MAX_TRANSPORT_BUFFER_SIZE - H_ESP_PAYLOAD_HEADER_OFFSET)
        return ESP_ERR_INVALID_ARG;
    uint8_t *frame = mempool_alloc(chan_arr[iface]->memp, MAX_TRANSPORT_BUFFER_SIZE, true);
    if (!frame) {
        frame = heap_caps_aligned_calloc(128, 1, MAX_TRANSPORT_BUFFER_SIZE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_DMA);
        if (!frame)
            return ESP_ERR_NO_MEM;
        dispose = heap_caps_free;
    }
    g_h.funcs->_h_memcpy(frame + H_ESP_PAYLOAD_HEADER_OFFSET, buffer, len);
    return esp_hosted_tx(iface, 0, frame, len, H_BUFF_ZEROCOPY, dispose);
}

static esp_err_t transport_drv_sta_tx(void *h, void *buffer, size_t len)]=] wifi "${wifi}")
string(REPLACE [=[static esp_err_t transport_drv_sta_tx(void *h, void *buffer, size_t len)
{
	void * copy_buff = NULL;

	if (!buffer || !len)
		return ESP_OK;

	if (unlikely(wifi_tx_throttling)) {
	#if ESP_PKT_STATS
		pkt_stats.sta_tx_in_drop++;
	#endif
		errno = -ENOBUFS;
		//return ESP_ERR_NO_BUFFS;
#if defined(ESP_ERR_ESP_NETIF_TX_FAILED)
		return ESP_ERR_ESP_NETIF_TX_FAILED;
#else
		return ESP_ERR_ESP_NETIF_NO_MEM;
#endif
	}

	assert(h && h==chan_arr[ESP_STA_IF]->api_chan);

	/*  Prepare transport buffer directly consumable */
	copy_buff = mempool_alloc(((struct mempool*)chan_arr[ESP_STA_IF]->memp), MAX_TRANSPORT_BUFFER_SIZE, true);
	assert(copy_buff);
	g_h.funcs->_h_memcpy(copy_buff+H_ESP_PAYLOAD_HEADER_OFFSET, buffer, len);

	return esp_hosted_tx(ESP_STA_IF, 0, copy_buff, len, H_BUFF_ZEROCOPY, transport_sta_free_cb);]=] [=[static esp_err_t transport_drv_sta_tx(void *h, void *buffer, size_t len)
{
	if (!buffer || !len)
		return ESP_OK;

	if (unlikely(wifi_tx_throttling)) {
	#if ESP_PKT_STATS
		pkt_stats.sta_tx_in_drop++;
	#endif
		errno = -ENOBUFS;
		//return ESP_ERR_NO_BUFFS;
#if defined(ESP_ERR_ESP_NETIF_TX_FAILED)
		return ESP_ERR_ESP_NETIF_TX_FAILED;
#else
		return ESP_ERR_ESP_NETIF_NO_MEM;
#endif
	}

	assert(h && h==chan_arr[ESP_STA_IF]->api_chan);

	return hc_wifi_send(ESP_STA_IF, buffer, len, transport_sta_free_cb);]=] wifi "${wifi}")
string(REPLACE [=[static esp_err_t transport_drv_ap_tx(void *h, void *buffer, size_t len)
{
	void * copy_buff = NULL;

	if (!buffer || !len)
		return ESP_OK;

	assert(h && h==chan_arr[ESP_AP_IF]->api_chan);

	/*  Prepare transport buffer directly consumable */
	copy_buff = mempool_alloc(((struct mempool*)chan_arr[ESP_AP_IF]->memp), MAX_TRANSPORT_BUFFER_SIZE, true);
	assert(copy_buff);
	g_h.funcs->_h_memcpy(copy_buff+H_ESP_PAYLOAD_HEADER_OFFSET, buffer, len);

	return esp_hosted_tx(ESP_AP_IF, 0, copy_buff, len, H_BUFF_ZEROCOPY, transport_ap_free_cb);]=] [=[static esp_err_t transport_drv_ap_tx(void *h, void *buffer, size_t len)
{
	if (!buffer || !len)
		return ESP_OK;

	assert(h && h==chan_arr[ESP_AP_IF]->api_chan);

	return hc_wifi_send(ESP_AP_IF, buffer, len, transport_ap_free_cb);]=] wifi "${wifi}")
set(w_copy "${CMAKE_CURRENT_BINARY_DIR}/hc_transport_drv.c")
file(WRITE "${w_copy}" "${wifi}")
set_property(SOURCE "${w_source}" TARGET_DIRECTORY "${h_target}" PROPERTY HEADER_FILE_ONLY TRUE)
target_sources(${h_target} PRIVATE "${w_copy}")

# Limit external-first placement to large outgoing payloads. Keep allocator
# metadata, wrappers and network settings unchanged. Fail closed on IDF drift.
idf_component_get_property(ip_dir lwip COMPONENT_DIR)
idf_component_get_property(ip_lib lwip COMPONENT_LIB)
set(pbuf_src "${ip_dir}/lwip/src/core/pbuf.c")
hc_pinned("${pbuf_src}" "951b1723eb1f919ca5cb408f19b00fcb9d464948a126631217ec96412dd1cc77")
hc_pinned("${ip_dir}/lwip/src/core/mem.c" "23644c0a3fdd12a75247ecb6870c908f03a6816507cefd23157cb1ee9e9cc125")
hc_pinned("${ip_dir}/port/include/lwipopts.h" "76789b103cd6e8ac209b2524f2faa6275598889b302fb2c45879c4dd1d40e175")
file(READ "${pbuf_src}" hc_ip)
string(REPLACE [=[#include "lwip/opt.h"]=] [=[#include "lwip/opt.h"
#include "esp_heap_caps.h"
#if !MEM_LIBC_MALLOC || (LWIP_STATS && MEM_STATS) || !CONFIG_SPIRAM_USE_MALLOC || CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP
#error Review mem_free compatibility, statistics prefix and network buffer policy.
#endif]=] hc_ip "${hc_ip}")
string(REPLACE [=[p = (struct pbuf *)mem_malloc(alloc_len);]=] [=[/* Keep queue metadata and small control payloads on the default path.
       * Larger transport segments can consume the whole send window. */
      if (layer == PBUF_TRANSPORT &&
          length >= (TCP_SND_BUF + TCP_SND_QUEUELEN - 1u) / TCP_SND_QUEUELEN) {
        p = heap_caps_malloc_prefer(alloc_len, 2,
                                     MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM,
                                     MALLOC_CAP_DEFAULT | MALLOC_CAP_INTERNAL);
      } else {
        p = (struct pbuf *)mem_malloc(alloc_len);
      }]=] hc_ip "${hc_ip}")
# The signed compatibility entry duplicates the complete positive
# branch of the unsigned entry at -O2. Share it via a tail call.
string(REPLACE [=[u8_t
pbuf_add_header_force(struct pbuf *p,]=] [=[__attribute__((noinline)) u8_t
pbuf_add_header_force(struct pbuf *p,]=] hc_ip "${hc_ip}")
string(REPLACE [=[return pbuf_header_impl(p, header_size_increment, 1);]=] [=[if (header_size_increment < 0) {
    return pbuf_remove_header(p, (size_t) -header_size_increment);
  }
  return pbuf_add_header_force(p, (size_t)header_size_increment);]=] hc_ip "${hc_ip}")
set(hc_pbuf "${CMAKE_CURRENT_BINARY_DIR}/hc_pbuf.c")
file(WRITE "${hc_pbuf}" "${hc_ip}")
set_property(SOURCE "${pbuf_src}" TARGET_DIRECTORY "${ip_lib}" PROPERTY HEADER_FILE_ONLY TRUE)
target_sources(${ip_lib} PRIVATE "${hc_pbuf}")
