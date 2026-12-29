static bool hc_prepare(esp_lv_adapter_display_bridge_v9_t *impl,
                       lv_display_t *disp, lv_area_t *current,
                       uint16_t *count, uint8_t *target) {
    if (!disp || disp->inv_p>LV_INV_BUF_SIZE ||
        bridge_color_bytes(impl)!=2 || bridge_h_res(impl)!=1024 || bridge_v_res(impl)!=600 ||
        bridge_rotation(impl)!=ESP_LV_ADAPTER_ROTATE_0 ||
        !display_bridge_v9_diff_capture_current(impl,disp,current,count,false)) return false;
    *target=display_bridge_v9_diff_buffer_index(impl,impl->draw_fb);
    const uint8_t source=display_bridge_v9_diff_buffer_index(impl,impl->disp_fb);
    if (*target>=3 || source>=3 || source==*target) return false;
    const display_bridge_v9_diff_buffer_t *latest=&impl->diff_tracker.buffers[source];
    const display_bridge_v9_diff_buffer_t *old=&impl->diff_tracker.buffers[*target];
    if (!latest->valid || latest->revision!=impl->diff_tracker.revision) return false;
    const lv_area_t all={0,0,1023,599};
    return hc_repair_rows(impl->draw_fb,impl->disp_fb,
                          old->valid ? old->pending : &all,
                          old->valid ? old->pending_count : 1,current,*count);
}
