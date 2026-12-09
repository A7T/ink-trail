#include "calibration.h"
#include "ink_game.h"
#include <inttypes.h>
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/semphr.h"

enum {
    LCD_CS = GPIO_NUM_33,
    LCD_RST = GPIO_NUM_34,
    LCD_DC = GPIO_NUM_35,
    LCD_SCLK = GPIO_NUM_36,
    LCD_MOSI = GPIO_NUM_37,
    LCD_BL = GPIO_NUM_38,
    KEY1 = GPIO_NUM_47,
    KEY3 = GPIO_NUM_48,
};

static bool color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event,
                       void *context)
{
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(context, &wake);
    return wake == pdTRUE;
}

static esp_lcd_panel_handle_t init_panel(SemaphoreHandle_t complete)
{
    const unsigned strip_bytes = INK_W * VIEW_STRIP_ROWS * sizeof(uint16_t);
    ESP_ERROR_CHECK(gpio_set_direction(LCD_BL, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_set_level(LCD_BL, 0));

    const spi_bus_config_t bus = {
        .mosi_io_num = LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = LCD_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = strip_bytes,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io = NULL;
    const esp_lcd_panel_io_spi_config_t io_config = {
        .cs_gpio_num = LCD_CS,
        .dc_gpio_num = LCD_DC,
        .pclk_hz = 20000000,
        .trans_queue_depth = 2,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_config, &io));
    const esp_lcd_panel_io_callbacks_t callbacks = { .on_color_trans_done = color_done };
    ESP_ERROR_CHECK(esp_lcd_panel_io_register_event_callbacks(io, &callbacks, complete));

    esp_lcd_panel_handle_t panel = NULL;
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_config, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    // ST7789 135x240 portrait window, rotated 180 degrees from the panorama firmware.
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, true, false));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 40, 53));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));

    return panel;
}

typedef struct {
    esp_lcd_panel_handle_t panel;
    SemaphoreHandle_t done;
    uint16_t *strip[2], *frame;
} Display;

static const char *TAG="ink_trail";
static Display display;
static InkGame shared;
static portMUX_TYPE game_lock=portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t logic_task;
static uint32_t logic_max_us,recycle_max_us;

#ifdef INK_TRAIL_UVC
#include "ink_video.h"
#endif

static unsigned raw_keys(void) {
    unsigned key1=gpio_get_level(KEY1)==0,key3=gpio_get_level(KEY3)==0;
#ifdef INK_TRAIL_SWAP_KEYS
    return key1*INK_LEFT | key3*INK_RIGHT;
#else
    return key3*INK_LEFT | key1*INK_RIGHT;
#endif
}
static void player_loop(void *arg) {
    (void)arg;
    InkGame g;
    portENTER_CRITICAL(&game_lock);
    g=shared;
    portEXIT_CRITICAL(&game_lock);
    TickType_t deadline=xTaskGetTickCount();
    const TickType_t beat=pdMS_TO_TICKS(1000/INK_HZ);
    unsigned stable=0,candidate=0,count[2]={0};
    for (;;) {
        unsigned raw=raw_keys();
        for(unsigned i=0;i<2;i++){
            unsigned bit=1u<<i;
            if((candidate^raw)&bit){ candidate^=bit; count[i]=1; }
            else if(count[i]<2 && ++count[i]==2){ stable=(stable&~bit)|(candidate&bit); }
        }
        uint32_t previous_rolls=g.rolls;
        int64_t began=esp_timer_get_time();
        ink_step(&g,stable);
        uint32_t elapsed_us=(uint32_t)(esp_timer_get_time()-began);
        portENTER_CRITICAL(&game_lock);
        shared=g;
        if(elapsed_us>logic_max_us)logic_max_us=elapsed_us;
        if(g.rolls!=previous_rolls && elapsed_us>recycle_max_us)recycle_max_us=elapsed_us;
        portEXIT_CRITICAL(&game_lock);
        // Don't replay stale input many times after a scheduling overrun or debug halt.
        if ((TickType_t)(xTaskGetTickCount()-deadline)>beat*2) deadline=xTaskGetTickCount();
        vTaskDelayUntil(&deadline,beat);
    }
}
static void scanout(Display *d) {
    const unsigned rows=VIEW_STRIP_ROWS, words=INK_W*rows;
    unsigned strip=0,in_flight=0;
    for (unsigned row=0;row<INK_H;row+=rows) {
        if (in_flight==2) {
            ESP_ERROR_CHECK(xSemaphoreTake(d->done,pdMS_TO_TICKS(300))==pdTRUE?ESP_OK:ESP_ERR_TIMEOUT);
            in_flight--;
        }
        const uint16_t *p=d->frame+row*INK_W;
        uint16_t *dest=d->strip[strip];
        for(unsigned i=0;i<words;i++) dest[i]=__builtin_bswap16(p[i]);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(d->panel,0,row,INK_W,row+rows,dest));
        strip^=1; in_flight++;
    }
    while(in_flight--)
        ESP_ERROR_CHECK(xSemaphoreTake(d->done,pdMS_TO_TICKS(300))==pdTRUE?ESP_OK:ESP_ERR_TIMEOUT);
}
static void render_loop(void *arg) {
    Display *d=arg; InkGame frame;
    TickType_t deadline=xTaskGetTickCount();
    const TickType_t period=pdMS_TO_TICKS(50);
    int64_t render_sum=0,lcd_sum=0,render_max=0,lcd_max=0,window=esp_timer_get_time();
    unsigned n=0,overruns=0;
    for (;;) {
        int64_t t=esp_timer_get_time();
        portENTER_CRITICAL(&game_lock);
        frame=shared;
        uint32_t logic_peak=logic_max_us,recycle_peak=recycle_max_us;
        portEXIT_CRITICAL(&game_lock);
        ink_render(&frame,d->frame);
#ifdef INK_TRAIL_UVC
        ink_video_publish_frame(d->frame);
#endif
        int64_t draw=esp_timer_get_time();
        scanout(d);
        int64_t finished=esp_timer_get_time();
        render_sum+=draw-t; lcd_sum+=finished-draw;
        if (draw-t>render_max) render_max=draw-t;
        if (finished-draw>lcd_max) lcd_max=finished-draw;
        if (finished-t>50000) overruns++;
        if (++n==200) {
            int64_t elapsed=finished-window;
            ESP_LOGI(TAG,"distance=%"PRIu64"px rolls=%"PRIu32" encounters=%"PRIu32" coins=%"PRIu32" frame=%"PRId64".%"PRId64" fps draw=%"PRId64"us LCD=%"PRId64"us late=%u DMA free=%u",
                frame.distance,frame.rolls,frame.encounters_cleared,frame.coins,INT64_C(200000000)/elapsed,
                (INT64_C(2000000000)/elapsed)%10,render_sum/n,lcd_sum/n,overruns,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA));
            ESP_LOGI(TAG,"max draw=%"PRId64"us LCD=%"PRId64"us; stack free min logic=%u LCD=%u B; DMA low=%u B",
                render_max,lcd_max,(unsigned)uxTaskGetStackHighWaterMark(logic_task),
                (unsigned)uxTaskGetStackHighWaterMark(NULL),
                (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_DMA));
            ESP_LOGI(TAG,"logic max=%u us; world recycle step max=%u us",(unsigned)logic_peak,(unsigned)recycle_peak);
            window=finished; n=overruns=0; render_sum=lcd_sum=render_max=lcd_max=0;
        }
        if ((TickType_t)(xTaskGetTickCount()-deadline)>=period) deadline=xTaskGetTickCount();
        else vTaskDelayUntil(&deadline,period);
        // Always yield, even if a slow transfer consumed an entire display period.
        if ((TickType_t)(xTaskGetTickCount()-deadline)==0 && finished-t>=50000) vTaskDelay(1);
    }
}
void app_main(void) {
    _Static_assert(INK_H%VIEW_STRIP_ROWS==0,"whole DMA strips");
    gpio_config_t keys={
        .pin_bit_mask=(UINT64_C(1)<<KEY1)|(UINT64_C(1)<<KEY3),
        .mode=GPIO_MODE_INPUT,.pull_up_en=GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&keys));
    // A power cycle starts a fresh journey. Gameplay state never reads or writes Flash.
#ifndef INK_TRAIL_CALIBRATION
    ink_init(&shared,esp_random(),0);
#endif
    display.done=xSemaphoreCreateCounting(2,0);
    unsigned frame_size=INK_W*INK_H*sizeof(uint16_t), strip_size=INK_W*VIEW_STRIP_ROWS*sizeof(uint16_t);
    display.frame=heap_caps_malloc(frame_size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!display.frame) display.frame=heap_caps_malloc(frame_size,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    display.strip[0]=heap_caps_malloc(strip_size,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
    display.strip[1]=heap_caps_malloc(strip_size,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
    ESP_ERROR_CHECK(display.done&&display.frame&&display.strip[0]&&display.strip[1]?ESP_OK:ESP_ERR_NO_MEM);
    display.panel=init_panel(display.done);
#ifdef INK_TRAIL_CALIBRATION
    for(unsigned y=0;y<INK_H;y++) for(unsigned x=0;x<INK_W;x++)
        display.frame[y*INK_W+x]=calibration_pixel(x,y);
#else
    ink_render(&shared,display.frame);
#endif
    scanout(&display);
    ESP_ERROR_CHECK(gpio_set_level(LCD_BL,1));
    ESP_LOGI(TAG,"LCD ready: %ux%u; frame=%u B; DMA=%u B; logic=%u B",
             INK_W,INK_H,frame_size,strip_size*2,(unsigned)sizeof(shared));
#ifdef INK_TRAIL_CALIBRATION
    ESP_LOGI(TAG,"Calibration: red top, blue bottom, left green, right white.");
    return;
#endif
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(player_loop,"ink-logic",8192,NULL,8,&logic_task,0)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(render_loop,"ink-lcd",8192,&display,5,NULL,1)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
#ifdef INK_TRAIL_UVC
    // Reserve the playable LCD system first; optional USB cannot take its stacks.
    ink_video_init();
#endif
}
