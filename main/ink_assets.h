#ifndef INK_ASSETS_H
#define INK_ASSETS_H
#include <stdint.h>
typedef struct {
    uint16_t w, h;
    const uint8_t *pixels;
    const uint16_t *palette;
} InkBitmap;
/* Opaque panorama; sprite/title palette index 0 is transparent. */
extern const InkBitmap ink_backgrounds[4];
extern const InkBitmap ink_landmarks[8];
/* Measured from the compiled alpha, independent of any source image padding.
 * contact_y is the lowest opaque row; left/right bound the bottom four rows. */
typedef struct { uint8_t contact_y,left,right; } InkLandmarkBase;
extern const InkLandmarkBase ink_landmark_bases[8];
/* Twenty roadside designs; IDs match InkProp.type. The final two designs
 * reference the first of four fixed-root branch animation frames. */
extern const InkBitmap ink_props[20];
extern const InkBitmap ink_prop_sway[2][4];
extern const InkLandmarkBase ink_prop_bases[20];
extern const InkLandmarkBase ink_prop_sway_bases[2][4];
/* idle, walk A, walk B, windup, strike, recover, guard, airborne */
extern const InkBitmap ink_hero_frames[8];
/* Contact, down, passing, up; repeat for opposite leg. Distance-driven cycle. */
extern const InkBitmap ink_hero_walk[8];
/* anticipate, liftoff, tuck, extend, contact, settle; shared authored root. */
extern const InkBitmap ink_hero_hop[6];
/* guard, pickup, leap, evade, sheathe/listen, hurt */
extern const InkBitmap ink_hero_detail[6];
/* blade, spear, skirmisher, heavy × idle, windup, strike, hurt */
extern const InkBitmap ink_enemy_frames[4][4];
extern const InkBitmap ink_enemy_walk[4][2];
/* 墨径, 渡雨, 竹关, 荒寺, 霜桥, 破阵, 息雨, 墨势 */
extern const InkBitmap ink_titles[8];
extern const uint32_t ink_asset_bytes;
#endif
