#ifndef UVC_TEST_HOST_API_H
#define UVC_TEST_HOST_API_H
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/time.h>
typedef int esp_err_t;
enum { ESP_OK=0, ESP_ERR_INVALID_STATE=1, ESP_ERR_INVALID_ARG=2, ESP_FAIL=3 };
enum { MALLOC_CAP_SPIRAM=1, MALLOC_CAP_8BIT=2, MALLOC_CAP_INTERNAL=4 };
typedef uint32_t TickType_t;
typedef struct TestTask *TaskHandle_t;
typedef pthread_mutex_t portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define portENTER_CRITICAL(lock) assert(pthread_mutex_lock(lock)==0)
#define portEXIT_CRITICAL(lock) assert(pthread_mutex_unlock(lock)==0)
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define ESP_LOGI test_log
#define ESP_LOGW test_log
void test_log(const char *,const char *,...);
int64_t esp_timer_get_time(void);
void *heap_caps_aligned_alloc(size_t,size_t,uint32_t);
void heap_caps_free(void *);
size_t heap_caps_get_free_size(uint32_t);
size_t heap_caps_get_minimum_free_size(uint32_t);
size_t heap_caps_get_largest_free_block(uint32_t);
TickType_t xTaskGetTickCount(void);
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t);
void vTaskDelay(TickType_t);
void vTaskDelete(TaskHandle_t);
unsigned ulTaskNotifyTake(int,TickType_t);
void xTaskNotifyGive(TaskHandle_t);
int xTaskCreatePinnedToCore(void (*)(void *),const char *,unsigned,void *,unsigned,TaskHandle_t *,int);
typedef void *jpeg_enc_handle_t;
typedef int jpeg_error_t;
enum { JPEG_ERR_OK=0, JPEG_PIXEL_FORMAT_RGB565_LE=1 };
typedef struct {int width,height,src_type,quality;} jpeg_enc_config_t;
#define DEFAULT_JPEG_ENC_CONFIG() ((jpeg_enc_config_t){320,240,0,60})
jpeg_error_t jpeg_enc_open(const jpeg_enc_config_t *,jpeg_enc_handle_t *);
void jpeg_enc_close(jpeg_enc_handle_t);
jpeg_error_t jpeg_enc_process(jpeg_enc_handle_t,const uint8_t *,int,uint8_t *,int,int *);
typedef enum { UVC_FORMAT_JPEG=1 } uvc_format_t;
typedef struct {uint8_t *buf;size_t len,width,height;uvc_format_t format;struct timeval timestamp;} uvc_fb_t;
typedef struct {
    uint8_t *uvc_buffer;unsigned uvc_buffer_size;
    esp_err_t (*start_cb)(uvc_format_t,int,int,int,void *);
    void (*stop_cb)(void *);
    uvc_fb_t *(*fb_get_cb)(void *);
    void (*fb_return_cb)(uvc_fb_t *,void *);
} uvc_device_config_t;
esp_err_t uvc_device_config(int,const uvc_device_config_t *);
esp_err_t uvc_device_init(void);
void *test_copy(void *,const void *,size_t);
#endif
