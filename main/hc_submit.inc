/* HC7B isolated display trial. No allocation, no DMA2D on the CPU target.
 * The adapter, DMA interrupt allocation and producer are on CPU0.
 * A failed hand-off must not return a submitted framebuffer to LVGL. */
#include "hc_rows.h"
#include "hc_prepare.h"

static void hc_present(esp_lv_adapter_display_bridge_v9_t *impl,
                       lv_display_t *disp, uint8_t *color_map)
{
    lv_draw_buf_t *buf=disp->buf_act;
    if (xPortGetCoreID()!=0 || xTaskGetCurrentTaskHandle()!=display_bridge_v9_get_notify_task(impl) ||
        !impl->idf_callbacks_registered || !impl->panel || impl->dummy_draw ||
        !buf || buf->data!=color_map || color_map!=impl->draw_fb ||
        buf->header.stride!=2048 || buf->data_size!=1228800 || lv_display_is_double_buffered(disp))
        ESP_ERROR_CHECK(ESP_ERR_INVALID_STATE);
    if (!lv_display_flush_is_last(disp)) {
        display_manager_flush_ready(disp);
        return;
    }
    lv_area_t current[LV_INV_BUF_SIZE];
    uint16_t count=0;
    uint8_t target=UINT8_MAX;
    if (disp!=lv_refr_get_disp_refreshing() || !hc_prepare(impl,disp,current,&count,&target))
        ESP_ERROR_CHECK(ESP_ERR_INVALID_STATE);
    /* The pinned DPI driver does C2M on the whole submitted frame. */
    esp_err_t ret=display_bridge_v9_blit_full_frame(impl,impl->draw_fb,true);
    if (ret!=ESP_OK) {
        vTaskDelay(1);
        ESP_ERROR_CHECK(display_bridge_v9_blit_full_frame(impl,impl->draw_fb,true));
    }
    display_bridge_pipeline_mark_buf_busy(&impl->pipeline,impl->disp_fb);
    struct display_pipeline_buf *next=display_bridge_pipeline_take_free_buf(&impl->pipeline);
    const TickType_t start=xTaskGetTickCount();
    while(!next) {
        if ((TickType_t)(xTaskGetTickCount()-start)>=pdMS_TO_TICKS(500))
            ESP_ERROR_CHECK(ESP_ERR_TIMEOUT);
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(20)+1);
        next=display_bridge_pipeline_take_free_buf(&impl->pipeline);
    }
    if (next->buffer==impl->draw_fb || display_bridge_v9_diff_buffer_index(impl,next->buffer)>=3)
        ESP_ERROR_CHECK(ESP_ERR_INVALID_STATE);
    impl->disp_fb=impl->draw_fb;
    impl->draw_fb=next->buffer;
    display_bridge_v9_diff_commit(impl,target,current,count);
    buf->data=(uint8_t*)impl->draw_fb;
    buf->unaligned_data=impl->draw_fb;
    display_manager_flush_ready(disp);
}
