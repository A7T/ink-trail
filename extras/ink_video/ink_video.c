#include "ink_video.h"
#include "ink_game.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_enc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "usb_device_uvc.h"
#include <inttypes.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/time.h>

enum { CAM_W=320, CAM_H=240, CAM_RATE=8, CAM_BYTES=CAM_W*CAM_H*2,
       NATIVE_BYTES=INK_W*INK_H*2, JPEG_CAP=48*1024, PERIOD_US=1000000/CAM_RATE };
enum { CAP_EMPTY, CAP_COPYING, CAP_READY, CAP_READING };
static const char *TAG="ink_uvc";
static atomic_bool initialized, active;
static portMUX_TYPE video_lock=portMUX_INITIALIZER_UNLOCKED;
static uint32_t generation, capture_generation;
static unsigned capture_state;
static int64_t capture_at_us, next_capture_us;
static int ready=-1, loan=-1;
static uvc_fb_t frames[2];
static uint16_t *native,*cam;
static uint8_t *transfer;
static jpeg_enc_handle_t encoder;
static TaskHandle_t worker;

typedef struct {
    uint32_t captured, encoded, handed, replaced, busy, dropped;
    uint32_t max_jpeg, copy_max_us, scale_max_us, encode_max_us;
    uint64_t encode_sum_us;
} VideoMetrics;
static VideoMetrics metrics;

static esp_err_t video_start(uvc_format_t format,int w,int h,int fps,void *ctx) {
    (void)ctx;
    if(!atomic_load(&initialized)) return ESP_ERR_INVALID_STATE;
    if(format!=UVC_FORMAT_JPEG || w!=CAM_W || h!=CAM_H || fps!=CAM_RATE) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&video_lock);
    ++generation; ready=-1; next_capture_us=0;
    if(capture_state==CAP_READY) capture_state=CAP_EMPTY;
    atomic_store(&active,true);
    portEXIT_CRITICAL(&video_lock);
    return ESP_OK;
}
static void video_stop(void *ctx) {
    (void)ctx;
    portENTER_CRITICAL(&video_lock);
    atomic_store(&active,false); ++generation; ready=-1;
    if(capture_state==CAP_READY) capture_state=CAP_EMPTY;
    portEXIT_CRITICAL(&video_lock);
}
static uvc_fb_t *frame_get(void *ctx) {
    (void)ctx;
    uvc_fb_t *f=NULL;
    portENTER_CRITICAL(&video_lock);
    if(ready>=0 && loan<0 && atomic_load(&active)) {
        loan=ready; f=&frames[loan]; metrics.handed++;
    }
    portEXIT_CRITICAL(&video_lock);
    return f;
}
static void frame_return(uvc_fb_t *f,void *ctx) {
    (void)ctx;
    portENTER_CRITICAL(&video_lock);
    if(loan>=0 && f==&frames[loan]) loan=-1;
    portEXIT_CRITICAL(&video_lock);
}

void ink_video_publish_frame(const uint16_t *rgb565) {
    if(!atomic_load(&initialized) || !atomic_load(&active)) return;
    int64_t now=esp_timer_get_time();
    uint32_t epoch;
    portENTER_CRITICAL(&video_lock);
    if(!atomic_load(&active) || now<next_capture_us) {
        portEXIT_CRITICAL(&video_lock);
        return;
    }
    if(capture_state==CAP_READING || capture_state==CAP_COPYING) {
        metrics.busy++;
        portEXIT_CRITICAL(&video_lock);
        return;
    }
    if(capture_state==CAP_READY) metrics.replaced++;
    capture_state=CAP_COPYING;
    epoch=generation;
    // Keep a 125 ms clock against the LCD's 50 ms cadence: resetting to now
    // after every capture would accidentally reduce the stream to 6.67 fps.
    if(!next_capture_us || now-next_capture_us>2*PERIOD_US) next_capture_us=now;
    next_capture_us+=PERIOD_US;
    portEXIT_CRITICAL(&video_lock);

    // The LCD caller owns rgb565 until return; the worker owns native only in
    // CAP_READING. No full-frame copy or pixel loop occurs under a spinlock.
    memcpy(native,rgb565,NATIVE_BYTES);
    uint32_t copy_us=(uint32_t)(esp_timer_get_time()-now);
    bool notify=false;
    portENTER_CRITICAL(&video_lock);
    if(epoch==generation && atomic_load(&active)) {
        capture_generation=epoch; capture_at_us=now;
        capture_state=CAP_READY; metrics.captured++;
        if(copy_us>metrics.copy_max_us) metrics.copy_max_us=copy_us;
        notify=true;
    } else capture_state=CAP_EMPTY;
    portEXIT_CRITICAL(&video_lock);
    if(notify) xTaskNotifyGive(worker);
}

static void scale(void) {
    // Native 16:9 composition stays intact. The QVGA host frame has black bars.
    for(unsigned y=0;y<180;y++) {
        const uint16_t *in=native+(y*3/4)*INK_W;
        uint16_t *out=cam+(y+30)*CAM_W;
        for(unsigned x=0;x<CAM_W;x++) out[x]=in[x*3/4];
    }
}

static void report_metrics(int64_t *window) {
    int64_t now=esp_timer_get_time();
    if(now-*window<10000000) return;
    portENTER_CRITICAL(&video_lock);
    VideoMetrics m=metrics;
    metrics=(VideoMetrics){0};
    portEXIT_CRITICAL(&video_lock);
    ESP_LOGI(TAG,"window=%"PRId64"ms capture=%"PRIu32" encode=%"PRIu32" handed=%"PRIu32
        " replace=%"PRIu32" busy=%"PRIu32" drop=%"PRIu32" JPEG max=%"PRIu32" B",
        (now-*window)/1000,m.captured,m.encoded,m.handed,m.replaced,m.busy,m.dropped,m.max_jpeg);
    ESP_LOGI(TAG,"copy max=%"PRIu32"us scale max=%"PRIu32"us JPEG avg=%"PRIu64"us max=%"PRIu32
        "us; internal free=%u low=%u largest=%u B; stack min=%u B",
        m.copy_max_us,m.scale_max_us,m.encoded?m.encode_sum_us/m.encoded:UINT64_C(0),m.encode_max_us,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)uxTaskGetStackHighWaterMark(NULL));
    *window=now;
}

static void video_worker(void *opaque) {
    (void)opaque;
    const TickType_t period=pdMS_TO_TICKS(1000/CAM_RATE);
    int64_t metrics_window=esp_timer_get_time();
    for(;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        TickType_t before=xTaskGetTickCount();
        int slot=-1;
        uint32_t epoch;
        int64_t stamp;
        portENTER_CRITICAL(&video_lock);
        epoch=capture_generation; stamp=capture_at_us;
        if(capture_state==CAP_READY && atomic_load(&active) && epoch==generation) {
            for(int i=0;i<2;i++) if(i!=loan && i!=ready) {slot=i;break;}
            if(slot>=0) capture_state=CAP_READING;
            else {capture_state=CAP_EMPTY; metrics.dropped++;}
        }
        portEXIT_CRITICAL(&video_lock);
        if(slot>=0) {
            int64_t scale_begin=esp_timer_get_time();
            scale();
            uint32_t scale_us=(uint32_t)(esp_timer_get_time()-scale_begin);
            portENTER_CRITICAL(&video_lock);
            capture_state=CAP_EMPTY;
            bool valid=epoch==generation && atomic_load(&active);
            if(scale_us>metrics.scale_max_us) metrics.scale_max_us=scale_us;
            portEXIT_CRITICAL(&video_lock);
            if(valid) {
                int size=0;
                int64_t encode_begin=esp_timer_get_time();
                jpeg_error_t status=jpeg_enc_process(encoder,(const uint8_t *)cam,CAM_BYTES,
                                                       frames[slot].buf,JPEG_CAP,&size);
                uint32_t encode_us=(uint32_t)(esp_timer_get_time()-encode_begin);
                bool encoded=status==JPEG_ERR_OK && size>0 && size<=JPEG_CAP;
                if(encoded) {
                    frames[slot].len=(size_t)size;
                    frames[slot].timestamp=(struct timeval){.tv_sec=stamp/1000000,.tv_usec=stamp%1000000};
                }
                portENTER_CRITICAL(&video_lock);
                if(encoded && epoch==generation && atomic_load(&active)) {
                    ready=slot; metrics.encoded++; metrics.encode_sum_us+=encode_us;
                    if((unsigned)size>metrics.max_jpeg) metrics.max_jpeg=(unsigned)size;
                    if(encode_us>metrics.encode_max_us) metrics.encode_max_us=encode_us;
                } else metrics.dropped++;
                portEXIT_CRITICAL(&video_lock);
            }
        }
        report_metrics(&metrics_window);
        TickType_t elapsed=xTaskGetTickCount()-before;
        // No stale-frame catch-up loop; LCD and 50 Hz gameplay keep priority.
        vTaskDelay(elapsed<period?period-elapsed:1);
    }
}

void ink_video_init(void) {
    const uint32_t external=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    native=heap_caps_aligned_alloc(16,NATIVE_BYTES,external);
    cam=heap_caps_aligned_alloc(16,CAM_BYTES,external);
    transfer=heap_caps_aligned_alloc(16,JPEG_CAP,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    for(int i=0;i<2;i++) frames[i]=(uvc_fb_t){
        .buf=heap_caps_aligned_alloc(16,JPEG_CAP,external),
        .width=CAM_W,.height=CAM_H,.format=UVC_FORMAT_JPEG
    };
    if(!native || !cam || !transfer || !frames[0].buf || !frames[1].buf) goto unavailable;
    memset(cam,0,CAM_BYTES);
    jpeg_enc_config_t cfg=DEFAULT_JPEG_ENC_CONFIG();
    cfg.width=CAM_W; cfg.height=CAM_H;
    cfg.src_type=JPEG_PIXEL_FORMAT_RGB565_LE;
    cfg.quality=54;
    if(jpeg_enc_open(&cfg,&encoder)!=JPEG_ERR_OK) goto unavailable;
    if(xTaskCreatePinnedToCore(video_worker,"ink-uvc-jpeg",8192,NULL,2,&worker,0)!=pdPASS) goto unavailable;
    // The driver needs two 4 KiB stacks and control objects. Leave a reserve
    // after our allocations; the LCD/game buffers and stacks already exist.
    if(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024 ||
       heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<8*1024) goto unavailable;
    uvc_device_config_t video={
        .uvc_buffer=transfer,.uvc_buffer_size=JPEG_CAP,
        .start_cb=video_start,.stop_cb=video_stop,.fb_get_cb=frame_get,.fb_return_cb=frame_return,
    };
    if(uvc_device_config(0,&video)!=ESP_OK) goto unavailable;
    atomic_store(&initialized,true);
    if(uvc_device_init()!=ESP_OK) {
        // A partially initialized driver may retain these pointers. Disable
        // capture but keep backing memory alive rather than risking UAF.
        atomic_store(&initialized,false); video_stop(NULL);
        ESP_LOGW(TAG,"USB initialization failed; LCD remains enabled");
        return;
    }
    ESP_LOGI(TAG,"MJPEG %dx%d @ %d target fps; captures completed LCD frames; USB opens encoding",
             CAM_W,CAM_H,CAM_RATE);
    ESP_LOGI(TAG,"UVC buffers: PSRAM=%u B internal transfer=%u B; internal free=%u B",
             NATIVE_BYTES+CAM_BYTES+2*JPEG_CAP,JPEG_CAP,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    return;
unavailable:
    if(worker) {vTaskDelete(worker);worker=NULL;}
    if(encoder) {jpeg_enc_close(encoder);encoder=NULL;}
    heap_caps_free(native);heap_caps_free(cam);heap_caps_free(transfer);
    heap_caps_free(frames[0].buf);heap_caps_free(frames[1].buf);
    native=cam=NULL;transfer=NULL;frames[0].buf=frames[1].buf=NULL;
    ESP_LOGW(TAG,"UVC disabled: PSRAM/internal reserve/JPEG init unavailable; LCD remains enabled");
}
