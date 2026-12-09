#define _POSIX_C_SOURCE 200809L
#include "host_api.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <time.h>

/* Exercise the real module with host RTOS/USB/JPEG boundaries. The fake encoder
 * checks pixel coherence and bounds; this is not a JPEG or hardware speed test. */
#define memcpy test_copy
#include "../../extras/ink_video/ink_video.c"
#undef memcpy

struct TestTask {pthread_t thread;pthread_mutex_t lock;pthread_cond_t ready;unsigned notifications;void (*fn)(void *);void *arg;};
static _Thread_local struct TestTask *self;
static uvc_device_config_t config;
static int fail_alloc,heap_calls,allocated,freed,fail_codec,low_reserve,fail_usb;
static atomic_uint encode_calls,loans,copy_restarts,encode_restarts;
static atomic_bool running,restart_copy,restart_encode;

static void pause_us(unsigned us) {struct timespec s={us/1000000,(long)(us%1000000)*1000};nanosleep(&s,NULL);}
void test_log(const char *tag,const char *fmt,...) {
    va_list a;va_start(a,fmt);printf("%s: ",tag);vprintf(fmt,a);puts("");va_end(a);
}
int64_t esp_timer_get_time(void) {struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return ((int64_t)t.tv_sec*1000000+t.tv_nsec/1000)*20;}
TickType_t xTaskGetTickCount(void) {return (TickType_t)(esp_timer_get_time()/1000);}
void vTaskDelay(TickType_t n) {pause_us(n*50);}
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t t) {(void)t;return 4096;}
static void unlock(void *m) {pthread_mutex_unlock(m);}
unsigned ulTaskNotifyTake(int clear,TickType_t wait) {
    (void)clear;(void)wait;unsigned count;
    pthread_mutex_lock(&self->lock);
    pthread_cleanup_push(unlock,&self->lock);
    while(!self->notifications) pthread_cond_wait(&self->ready,&self->lock);
    count=self->notifications;self->notifications=0;
    pthread_cleanup_pop(0);
    pthread_mutex_unlock(&self->lock);return count;
}
void xTaskNotifyGive(TaskHandle_t t) {pthread_mutex_lock(&t->lock);t->notifications++;pthread_cond_signal(&t->ready);pthread_mutex_unlock(&t->lock);}
static void *task_main(void *a) {self=a;self->fn(self->arg);return NULL;}
int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,unsigned stack,void *arg,unsigned priority,TaskHandle_t *out,int core) {
    (void)name;(void)stack;(void)priority;(void)core;
    struct TestTask *t=calloc(1,sizeof(*t));assert(t);
    pthread_mutex_init(&t->lock,NULL);pthread_cond_init(&t->ready,NULL);t->fn=fn;t->arg=arg;*out=t;
    assert(pthread_create(&t->thread,NULL,task_main,t)==0);return pdPASS;
}
void vTaskDelete(TaskHandle_t t) {pthread_cancel(t->thread);pthread_join(t->thread,NULL);pthread_cond_destroy(&t->ready);pthread_mutex_destroy(&t->lock);free(t);}
void *heap_caps_aligned_alloc(size_t alignment,size_t n,uint32_t caps) {
    (void)caps;if(++heap_calls==fail_alloc) return NULL;
    void *p=NULL;assert(posix_memalign(&p,alignment,n)==0);allocated++;return p;
}
void heap_caps_free(void *p) {if(p){freed++;free(p);}}
size_t heap_caps_get_free_size(uint32_t c) {(void)c;return low_reserve?16384:262144;}
size_t heap_caps_get_minimum_free_size(uint32_t c) {return heap_caps_get_free_size(c);}
size_t heap_caps_get_largest_free_block(uint32_t c) {return heap_caps_get_free_size(c);}
jpeg_error_t jpeg_enc_open(const jpeg_enc_config_t *c,jpeg_enc_handle_t *e) {
    assert(c->width==320 && c->height==240 && c->src_type==JPEG_PIXEL_FORMAT_RGB565_LE);
    if(fail_codec)return 1;
    *e=(void *)(uintptr_t)1;return JPEG_ERR_OK;
}
void jpeg_enc_close(jpeg_enc_handle_t e) {assert(e);}
static void reopen(void) {
    config.stop_cb(NULL);assert(config.fb_get_cb(NULL)==NULL);
    assert(config.start_cb(UVC_FORMAT_JPEG,320,240,8,NULL)==ESP_OK);
}
void *test_copy(void *dst,const void *src,size_t n) {
    if(n==NATIVE_BYTES && atomic_exchange(&restart_copy,false)) {
        memcpy(dst,src,n/2);reopen();atomic_fetch_add(&copy_restarts,1);
        memcpy((char *)dst+n/2,(const char *)src+n/2,n-n/2);return dst;
    }
    return memcpy(dst,src,n);
}
jpeg_error_t jpeg_enc_process(jpeg_enc_handle_t e,const uint8_t *input,int n,uint8_t *out,int cap,int *size) {
    assert(e && n==320*240*2 && cap==48*1024);
    const uint16_t *p=(const uint16_t *)input;uint16_t color=p[30*320];assert(color);
    for(int y=0;y<240;y++)for(int x=0;x<320;x++)assert(p[y*320+x]==(y<30 || y>=210?0:color));
    unsigned iteration=atomic_fetch_add(&encode_calls,1)+1;
    if(atomic_exchange(&restart_encode,false)) {reopen();atomic_fetch_add(&encode_restarts,1);}
    pause_us(iteration%11?1000:14000); /* occasionally slower than one stream period */
    for(int i=0;i<16;i++)out[i]=(uint8_t)(color+i);
    *size=iteration%17?16:cap+1; /* oversized results must never be published */
    return JPEG_ERR_OK;
}
esp_err_t uvc_device_config(int index,const uvc_device_config_t *c) {assert(index==0);config=*c;return ESP_OK;}
esp_err_t uvc_device_init(void) {return fail_usb?ESP_FAIL:ESP_OK;}
static void *host_loop(void *unused) {
    (void)unused;
    while(atomic_load(&running)) {
        uvc_fb_t *f=config.fb_get_cb(NULL);
        if(f) {
            assert(f->len==16 && f->width==320 && f->height==240);
            uint8_t saved[16];memcpy(saved,f->buf,sizeof saved);
            unsigned num=atomic_fetch_add(&loans,1)+1;
            if(num%13==0)reopen();
            pause_us(8000); /* retain the borrowed JPEG across worker/capture runs */
            assert(f->len==16 && memcmp(saved,f->buf,sizeof saved)==0);
            config.fb_return_cb(f,NULL);
        }
        pause_us(1000);
    }
    return NULL;
}
int main(int argc,char **argv) {
    static uint16_t lcd[INK_W*INK_H];
    if(argc>1) {
        if(!strcmp(argv[1],"codec"))fail_codec=1;
        else if(!strcmp(argv[1],"reserve"))low_reserve=1;
        else if(!strcmp(argv[1],"usb"))fail_usb=1;
        else fail_alloc=atoi(argv[1]);
    }
    ink_video_init();
    if(argc>1) {
        assert(!atomic_load(&initialized) && !atomic_load(&active));
        ink_video_publish_frame(lcd);
        if(fail_usb) {assert(freed==0);assert(config.start_cb(UVC_FORMAT_JPEG,320,240,8,NULL)==ESP_ERR_INVALID_STATE);}
        else assert(freed==allocated);
        printf("UVC PASS: init failure %s preserves disabled safe state\n",argv[1]);return 0;
    }
    assert(atomic_load(&initialized));
    ink_video_publish_frame(lcd);assert(capture_state==CAP_EMPTY && !atomic_load(&encode_calls));
    assert(config.start_cb(UVC_FORMAT_JPEG,640,480,8,NULL)==ESP_ERR_INVALID_ARG);
    assert(config.start_cb(UVC_FORMAT_JPEG,320,240,30,NULL)==ESP_ERR_INVALID_ARG);
    assert(config.start_cb(UVC_FORMAT_JPEG,320,240,8,NULL)==ESP_OK);
    atomic_store(&running,true);pthread_t host;assert(pthread_create(&host,NULL,host_loop,NULL)==0);
    for(unsigned t=1;t<=400;t++) {
        for(unsigned i=0;i<INK_W*INK_H;i++)lcd[i]=(uint16_t)t;
        if(t==70)atomic_store(&restart_copy,true);
        if(t==160)atomic_store(&restart_encode,true);
        ink_video_publish_frame(lcd);pause_us(2500);
    }
    atomic_store(&running,false);pthread_join(host,NULL);video_stop(NULL);
    assert(config.fb_get_cb(NULL)==NULL);
    ink_video_publish_frame(lcd);
    assert(atomic_load(&copy_restarts)==1 && atomic_load(&encode_restarts)==1);
    assert(atomic_load(&encode_calls)>20 && atomic_load(&loans)>20);
    printf("UVC PASS: coherent captures, bars/scaling, reconnect during copy/encode, immutable borrowed JPEGs, oversized-frame rejection; encode attempts=%u loans=%u\n",atomic_load(&encode_calls),atomic_load(&loans));
    return 0;
}
