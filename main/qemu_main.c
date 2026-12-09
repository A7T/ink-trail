#include "ink_game.h"
#include "ink_assets.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { if (!(condition)) { \
    printf("INK FAIL: %s at line %d\n",#condition,__LINE__); abort(); \
} } while(0)
static void step(InkGame *g,unsigned keys,unsigned n) { while(n--) ink_step(g,keys); }
void app_main(void) {
    static InkGame game;
    static InkPlatform retained[INK_PLATFORMS];
    uint16_t *frame=heap_caps_malloc(INK_W*INK_H*sizeof(uint16_t),MALLOC_CAP_8BIT);
    CHECK(frame);
    uint32_t rendered=0,total_rolls=0,total_encounters=0,left=0,right=0,returns=0,parries=0,evades=0,hops=0;
    uint32_t checksum=UINT32_C(2166136261);
    uint64_t total_distance=0;
    const uint32_t seeds[]={0,71,UINT32_C(0xC1A0)};
    for(unsigned s=0;s<sizeof(seeds)/sizeof(seeds[0]);s++) {
        ink_init(&game,seeds[s],UINT32_MAX);
        CHECK(!game.coins && !game.kills && !game.spirit && !game.rolls && !game.saves);
        CHECK(ink_scene_valid(&game));
        for(unsigned t=0;t<180*INK_HZ;t++) {
            unsigned old_count=game.nplatform;
            uint32_t old_rolls=game.rolls;
            uint64_t old_origin=game.world_origin,old_distance=game.distance;
            int64_t old_x=(int64_t)old_origin+game.x,old_camera=(int64_t)old_origin+game.camera;
            bool was_air=game.air!=0;
            memcpy(retained,game.p,sizeof(retained));
            ink_step(&game,0);
            CHECK(!game.falls && !game.bursts && !game.saves && game.phase!=INK_EXIT);
            CHECK(game.distance>=old_distance && game.nenemy<=INK_ENEMIES);
            CHECK(game.on<game.nplatform && game.hp<=INK_HP && game.nencounter<=INK_ENCOUNTERS);
            CHECK(game.nprops<=INK_PROPS);
            if(game.rolls!=old_rolls) {
                CHECK(game.world_origin>old_origin && ink_scene_valid(&game));
                CHECK(llabs((int64_t)game.world_origin+game.camera-old_camera)<=3);
                if(!was_air && !game.air) CHECK(llabs((int64_t)game.world_origin+game.x-old_x)<=3);
                unsigned preserved=0;
                for(unsigned i=0;i<old_count;i++) for(unsigned j=0;j<game.nplatform;j++) {
                    if(retained[i].id!=game.p[j].id) continue;
                    CHECK((int64_t)old_origin+retained[i].left==(int64_t)game.world_origin+game.p[j].left);
                    CHECK((int64_t)old_origin+retained[i].right==(int64_t)game.world_origin+game.p[j].right);
                    CHECK(retained[i].decor_seed==game.p[j].decor_seed && retained[i].biome==game.p[j].biome);
                    CHECK(retained[i].scenery==game.p[j].scenery);
                    if(game.p[j].scenery!=INK_SCENERY_NONE)
                        CHECK((int64_t)old_origin+retained[i].scenery_x==(int64_t)game.world_origin+game.p[j].scenery_x);
                    preserved++;
                }
                CHECK(preserved>=INK_MAIN-1);
            }
            if(t%257==0 || game.rolls!=old_rolls) {
                unsigned visible[INK_SCENERY_COUNT]={0};
                for(unsigned i=0;i<game.nplatform;i++) {
                    const InkPlatform *p=&game.p[i];
                    if(p->scenery==INK_SCENERY_NONE) continue;
                    CHECK(p->scenery<INK_SCENERY_COUNT && i<INK_MAIN);
                    CHECK(p->scenery_x-INK_SCENERY_WIDTH/2>=p->left+INK_SCENERY_MARGIN);
                    CHECK(p->scenery_x+INK_SCENERY_WIDTH/2<=p->right-INK_SCENERY_MARGIN);
                    int x=p->scenery_x-game.camera;
                    if(x+INK_SCENERY_WIDTH/2>=0 && x-INK_SCENERY_WIDTH/2<INK_W)
                        CHECK(++visible[p->scenery]==1);
                }
                unsigned visible_props[INK_PROP_TYPES]={0};
                for(unsigned i=0;i<game.nprops;i++) {
                    const InkProp *p=&game.props[i];
                    CHECK(p->type<INK_PROP_TYPES && p->platform<game.nplatform);
                    int half=(int)ink_props[p->type].w/2;
                    const InkPlatform *ground=&game.p[p->platform];
                    CHECK(p->x-half>=ground->left && p->x+half<=ground->right);
                    int x=p->x-game.camera;
                    if(x+half>=0 && x-half<INK_W) CHECK(++visible_props[p->type]==1);
                }
                ink_render(&game,frame); rendered++;
                for(unsigned i=0;i<INK_W*INK_H;i+=127)
                    checksum=(checksum^frame[i])*UINT32_C(16777619);
                vTaskDelay(1);
            }
        }
        CHECK(game.distance>5000 && game.rolls>=20 && game.encounters_cleared>=5);
        total_distance+=game.distance; total_rolls+=game.rolls; total_encounters+=game.encounters_cleared;
        left+=game.side_left; right+=game.side_right; returns+=game.rear_returns;
        parries+=game.parries; evades+=game.evades;
        hops+=game.hops;
        printf("INK RUN: seed=%"PRIu32" seconds=180 distance=%"PRIu64"px recycles=%"PRIu32" encounters=%"PRIu32"\n",
               seeds[s],game.distance,game.rolls,game.encounters_cleared);
    }
    CHECK(hops>0);
    ink_init(&game,71,UINT32_MAX);
    CHECK(!game.coins && !game.kills && !game.spirit && !game.rolls && !game.saves);
    while(game.phase!=INK_PLAY) ink_step(&game,0);
    step(&game,INK_RIGHT,200);
    CHECK(!game.air && game.on==0);
    step(&game,0,4); step(&game,INK_RIGHT,3); step(&game,0,3); step(&game,INK_RIGHT,3);
    CHECK(game.air && game.dest==1);
    step(&game,0,25); CHECK(game.on==1 && !game.air);
    ink_init(&game,71,0);
    while(game.phase!=INK_PLAY) ink_step(&game,0);
    game.spirit=INK_SPIRIT;
    int x=game.x;
    step(&game,INK_RIGHT,1); step(&game,3,20);
    CHECK(game.bursts==1 && game.spirit==0 && game.x==x && !game.air);
    game.spirit=INK_SPIRIT; step(&game,INK_RIGHT,8); step(&game,3,8);
    CHECK(game.bursts==1);
    step(&game,0,1); step(&game,3,1); CHECK(game.bursts==2);
    ink_render(&game,frame); rendered++;
    for(unsigned i=0;i<INK_W*INK_H;i++) checksum=(checksum^frame[i])*UINT32_C(16777619);
    printf("INK PASS: 3 continuous runs; total distance=%"PRIu64"px recycles=%"PRIu32" encounters=%"PRIu32"; RAM-only reset, safe jump, chord latch; state=%u B frames=%"PRIu32" RGB565 FNV=%08"PRIx32"\n",
           total_distance,total_rolls,total_encounters,(unsigned)sizeof(game),rendered,checksum);
    printf("INK PERFORMANCE: %"PRIu32" left, %"PRIu32" right entries; %"PRIu32" rear returns; %"PRIu32" parries; %"PRIu32" evades; %"PRIu32" local hops\n",
           left,right,returns,parries,evades,hops);
    free(frame);
}
