#ifndef INK_VIDEO_H
#define INK_VIDEO_H
#include <stdint.h>

/* Optional: allocation/init failure leaves the LCD game running. Call after
 * its frame/DMA buffers and tasks have already been created. */
void ink_video_init(void);

/* Synchronous bounded copy of a completed LCD frame when capture is due.
 * Does not retain this pointer, wait for the encoder, or re-render the game. */
void ink_video_publish_frame(const uint16_t *rgb565);
#endif
