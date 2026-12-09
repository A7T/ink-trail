#include "ink_game.h"
#include "ink_assets.h"
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    uint32_t before[16];
    uint16_t frame[INK_W*INK_H];
    uint32_t after[16];
} fb;
static uint16_t reference[INK_W*INK_H];

/* Exact pixels catch an apparently stable scene whose props still hover.
   Compare with an identical bare road: every prop must reach the row directly
   above the foreground surface, and the foreground must cover its base. */
static void check_scenery_grounding(void) {
    InkGame g;
    ink_init(&g,71,0);
    g.nplatform=1; g.nenemy=g.nencounter=g.nprops=0; g.encounter=0;
    memset(g.loot,0,sizeof(g.loot));
    g.phase=INK_PLAY; g.phase_ticks=g.shake=g.flash=g.damage=0;
    g.x=210; g.y=105; g.camera=0; g.world_origin=0; g.distance=210;
    g.p[0].left=20; g.p[0].right=219; g.p[0].y=105;
    g.p[0].style=0; g.p[0].biome=0; g.p[0].scenery_x=120;
    g.p[0].scenery=INK_SCENERY_NONE;
    ink_render(&g,reference);
    for(unsigned type=1;type<INK_SCENERY_COUNT;type++) {
        g.p[0].scenery=(uint8_t)type;
        ink_render(&g,fb.frame);
        unsigned touching=0,below=0;
        for(unsigned x=88;x<152;x++) {
            touching+=fb.frame[104*INK_W+x]!=reference[104*INK_W+x];
            for(unsigned y=106;y<INK_H;y++)
                below+=fb.frame[y*INK_W+x]!=reference[y*INK_W+x];
        }
        if(!touching || below) fprintf(stderr,"Scenery grounding failed: type=%u touching=%u below=%u\n",type,touching,below);
        assert(touching && !below);
    }
    /* The ferry atlas includes a boat: it belongs to the water behind a dock,
       with its lowest silhouette anchored at the waterline, not atop stone. */
    g.p[0].style=1; g.p[0].scenery=INK_SCENERY_NONE;
    ink_render(&g,reference);
    g.p[0].scenery=0;
    ink_render(&g,fb.frame);
    unsigned water_contact=0,underwater=0;
    for(unsigned x=88;x<152;x++) {
        water_contact+=fb.frame[117*INK_W+x]!=reference[117*INK_W+x];
        for(unsigned y=119;y<INK_H;y++)
            underwater+=fb.frame[y*INK_W+x]!=reference[y*INK_W+x];
    }
    if(!water_contact || underwater) fprintf(stderr,"Ferry water contact failed: touching=%u underwater=%u\n",water_contact,underwater);
    assert(water_contact && !underwater);
}

/* Props use their compiled alpha contact row, including each animation frame.
   Compare to the same empty platform so a dark sprite cannot pass by accident. */
static void check_prop_grounding(void) {
    InkGame g;
    ink_init(&g,71,0);
    g.nplatform=1;g.nenemy=g.nencounter=g.nprops=0;g.encounter=0;
    memset(g.loot,0,sizeof(g.loot));
    g.phase=INK_PLAY;g.phase_ticks=g.shake=g.flash=g.damage=0;
    g.x=210;g.y=105;g.camera=0;g.world_origin=0;g.distance=210;
    g.p[0].left=20;g.p[0].right=219;g.p[0].y=105;
    g.p[0].style=0;g.p[0].biome=0;g.p[0].scenery=INK_SCENERY_NONE;
    for(unsigned type=0;type<INK_PROP_TYPES;type++)for(unsigned phase=0;phase<6;phase++){
        g.tick=phase*14;
        g.nprops=0;ink_render(&g,reference);
        g.nprops=1;
        g.props[0]=(InkProp){.x=120,.platform=0,.type=(uint8_t)type,.solid=type>=4 && type<14};
        ink_render(&g,fb.frame);
        unsigned touching=0,below=0;
        for(unsigned x=87;x<153;x++){
            touching+=fb.frame[104*INK_W+x]!=reference[104*INK_W+x];
            for(unsigned y=106;y<INK_H;y++)below+=fb.frame[y*INK_W+x]!=reference[y*INK_W+x];
        }
        if(!touching || below)fprintf(stderr,"Prop contact failed: type=%u phase=%u touching=%u below=%u\n",type,phase,touching,below);
        assert(touching && !below);
    }
}

static unsigned check_visible_scenery(const InkGame *g) {
    unsigned seen[INK_SCENERY_COUNT]={0},visible=0;
    for(unsigned i=0;i<g->nplatform;i++) {
        const InkPlatform *p=&g->p[i];
        if(p->scenery==INK_SCENERY_NONE) continue;
        assert(p->scenery<INK_SCENERY_COUNT && i<INK_MAIN);
        assert(p->scenery!=0 || (p->style==1 && p->biome==0));
        assert(p->scenery==0 || p->scenery>=INK_LANDMARK_COUNT || p->style!=1);
        assert(p->scenery_x-INK_SCENERY_WIDTH/2>=p->left+INK_SCENERY_MARGIN);
        assert(p->scenery_x+INK_SCENERY_WIDTH/2<=p->right-INK_SCENERY_MARGIN);
        int x=p->scenery_x-g->camera;
        if(x+INK_SCENERY_WIDTH/2<0 || x-INK_SCENERY_WIDTH/2>=INK_W) continue;
        assert(++seen[p->scenery]==1);
        visible++;
    }
    return visible;
}

static unsigned check_visible_props(const InkGame*g){
    unsigned seen[INK_PROP_TYPES]={0},visible=0;
    assert(g->nprops<=INK_PROPS);
    for(unsigned i=0;i<g->nprops;i++){
        const InkProp*prop=&g->props[i];
        assert(prop->type<INK_PROP_TYPES && prop->platform<g->nplatform);
        const InkBitmap*art=&ink_props[prop->type];
        const InkPlatform*p=&g->p[prop->platform];
        assert(prop->x-art->w/2>=p->left+INK_SCENERY_MARGIN);
        assert(prop->x+art->w/2<=p->right-INK_SCENERY_MARGIN);
        int x=prop->x-g->camera;
        if(x+art->w/2<0 || x-art->w/2>=INK_W)continue;
        assert(++seen[prop->type]==1);
        visible++;
    }
    return visible;
}

/* A change of coordinate origin cannot change the picture of the same world. */
static void check_rebase(const InkGame *g) {
    const int shift=97;
    InkGame rebased=*g;
    rebased.world_origin+=(unsigned)shift;
    rebased.x-=shift; rebased.camera-=shift;
    rebased.jump_x-=shift; rebased.jump_end-=shift;
    for(unsigned i=0;i<rebased.nplatform;i++) {
        rebased.p[i].left-=shift; rebased.p[i].right-=shift;
        if(rebased.p[i].scenery!=INK_SCENERY_NONE) rebased.p[i].scenery_x-=shift;
        for(unsigned j=0;j<rebased.nplatform;j++) if(rebased.links[i][j].ok) {
            rebased.links[i][j].from-=shift; rebased.links[i][j].to-=shift;
        }
    }
    for(unsigned i=0;i<rebased.nenemy;i++) {
        rebased.enemy[i].x-=shift; rebased.enemy[i].home-=shift;
        rebased.enemy[i].entry_x-=shift; rebased.enemy[i].entry_anchor-=shift;
    }
    for(unsigned i=0;i<INK_LOOT;i++) if(rebased.loot[i].value) rebased.loot[i].x-=shift;
    for(unsigned i=0;i<rebased.nprops;i++)rebased.props[i].x-=shift;
    for(unsigned i=0;i<rebased.nencounter;i++) rebased.encounters[i].trigger-=shift;
    ink_render(g,reference);
    ink_render(&rebased,fb.frame);
    if(memcmp(reference,fb.frame,sizeof(reference))) {
        unsigned different=0;
        for(unsigned i=0;i<INK_W*INK_H;i++) different+=reference[i]!=fb.frame[i];
        fprintf(stderr,"Render rebase mismatch: seed=%"PRIu32" tick=%"PRIu32" rolls=%"PRIu32" camera=%d changed=%u pixels\n",
                g->seed,g->tick,g->rolls,g->camera,different);
        assert(0 && "coordinate rebasing changed the image");
    }
}
/* Exclude overlap, where changing painter order is expected to change pixels. */
static bool isolated_coin(const InkGame *g,unsigned at) {
    const InkLoot *a=&g->loot[at];
    for(unsigned i=0;i<INK_LOOT;i++) if(i!=at && g->loot[i].value) {
        const InkLoot *b=&g->loot[i];
        if(abs(a->x-b->x)<=16 && abs(g->p[a->p].y-g->p[b->p].y)<=16) return false;
    }
    return true;
}
/* Retiring one coin may compact its array; that cannot change another coin's bob. */
static bool check_loot_order(const InkGame *g) {
    int visible=-1,other=-1;
    for(unsigned i=0;i<INK_LOOT;i++) if(g->loot[i].value && isolated_coin(g,i)) {
        int x=g->loot[i].x-g->camera;
        if(x>=4 && x<INK_W-4) { visible=(int)i; break; }
    }
    if(visible<0) return false;
    for(unsigned i=0;i<INK_LOOT;i++) if(g->loot[i].value && (int)i!=visible && isolated_coin(g,i)) {
        other=(int)i; break;
    }
    if(other<0) return false;
    InkGame shuffled=*g;
    InkLoot coin=shuffled.loot[visible];
    shuffled.loot[visible]=shuffled.loot[other]; shuffled.loot[other]=coin;
    ink_render(g,reference); ink_render(&shuffled,fb.frame);
    if(memcmp(reference,fb.frame,sizeof(reference))) {
        fprintf(stderr,"Coin slot mismatch: seed=%"PRIu32" tick=%"PRIu32" slots=%d,%d\n",
                g->seed,g->tick,visible,other);
        assert(0 && "coin array slot changed the image");
    }
    return true;
}
int main(void) {
    unsigned rendered=0,jumped=0,recycle_frames=0,rebase_checks=0,loot_checks=0,scenery_samples=0,prop_samples=0;
    uint32_t rng=UINT32_C(147839),hash=1;
    InkGame g,before;
    for(unsigned i=0;i<16;i++) fb.before[i]=fb.after[i]=UINT32_C(0xACED55AA);
    check_scenery_grounding();
    check_prop_grounding();
    for(unsigned seed=0;seed<24;seed++) {
        ink_init(&g,seed,UINT32_C(12345));
        assert(g.coins==0 && g.kills==0 && g.spirit==0 && g.rolls==0 && g.saves==0);
        for(unsigned t=0;t<18000;t++) {
            rng^=rng<<13; rng^=rng>>17; rng^=rng<<5;
            uint32_t rolls=g.rolls;
            uint64_t distance=g.distance;
            ink_step(&g,t<2400 && ((t/30)%3)!=2?(rng>>10)&3:0);
            jumped+=g.air==1;
            assert(g.on<g.nplatform && g.nenemy<=INK_ENEMIES && g.nencounter<=INK_ENCOUNTERS);
            assert(g.hp<=INK_HP && g.spirit<=INK_SPIRIT && g.phase!=INK_EXIT);
            assert(g.distance>=distance && g.saves==0);
            bool recycled=g.rolls!=rolls;
            if(!recycled && t%10) continue;
            before=g;
            scenery_samples+=check_visible_scenery(&g);
            prop_samples+=check_visible_props(&g);
            ink_render(&g,fb.frame);
            assert(!memcmp(&before,&g,sizeof(g)));
            for(unsigned k=0;k<16;k++) {
                assert(fb.before[k]==UINT32_C(0xACED55AA));
                assert(fb.after[k]==UINT32_C(0xACED55AA));
            }
            for(unsigned k=0;k<INK_W*INK_H;k+=193) hash=hash*31+fb.frame[k];
            rendered++;
            recycle_frames+=recycled;
            if(g.camera>=113 && (recycled || t%1000==0)) {
                check_rebase(&g); rebase_checks++;
            }
            if(t%100==0) loot_checks+=check_loot_order(&g);
        }
        assert(g.distance>5000 && g.rolls>=20 && g.encounters_cleared>=5 && g.falls==0);
    }
    assert(recycle_frames>100 && rebase_checks>20 && loot_checks>5);
    printf("PASS: %u RGB565 frames with mixed manual input and continuous-world recovery; %u jump starts; frame hash=%08"PRIx32".\n",
           rendered,jumped,hash);
    printf("PASS: %u frames at actual recycling boundaries; %u byte-identical render origin changes.\n",recycle_frames,rebase_checks);
    printf("PASS: %u byte-identical visible coin slot permutations.\n",loot_checks);
    printf("PASS: %u visible scenery samples; no duplicate type per view, full support footprint in platform; 8 ground props and ferry waterline contact.\n",scenery_samples);
    printf("PASS: %u visible environment prop samples;20 designs and all branch phases touch terrain, no duplicate design per view.\n",prop_samples);
    puts("PASS: framebuffer boundary canaries, immutable rendering, fixed object bounds, fresh-session reset.");
}
