#include "ink_game.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void step(InkGame *g,unsigned b,unsigned n) { while(n--) ink_step(g,b); }
static void reach_play(InkGame *g) { while(g->phase!=INK_PLAY) ink_step(g,0); }
static void hero_clear(const InkGame *g);
static void input_test(void) {
    InkGame g; ink_init(&g,71,40); reach_play(&g);
    assert(g.coins==0); /* An old bank is intentionally not inherited. */
    const int left=g.p[0].left+5;
    step(&g,INK_LEFT,40); assert(g.x==left && !g.air);
    step(&g,0,8); assert(g.x==left);
    step(&g,INK_RIGHT,90); assert(g.x==g.p[0].right-5 && !g.air);
    step(&g,0,4); step(&g,INK_RIGHT,3); step(&g,0,3); step(&g,INK_RIGHT,3);
    assert(g.air && g.dest==1 && g.bursts==0);
    step(&g,0,25); assert(g.on==1 && !g.air);

    ink_init(&g,13,0); reach_play(&g);
    g.spirit=100; int x=g.x;
    step(&g,INK_RIGHT,1); step(&g,INK_LEFT|INK_RIGHT,10);
    assert(g.x==x && !g.air && g.bursts==1 && !g.spirit);
    g.spirit=100;
    step(&g,INK_RIGHT,8); step(&g,3,8); assert(g.bursts==1 && g.x==x);
    step(&g,0,1); step(&g,3,1); assert(g.bursts==2);

    ink_init(&g,13,0); reach_play(&g);g.spirit=85;
    step(&g,3,6);g.spirit=100;step(&g,3,6);assert(g.bursts==0);
    step(&g,0,1);step(&g,3,1);assert(g.bursts==1);
}
/* One known duel, isolated from the director's reinforcements. */
static void duel(InkGame *g) {
    ink_init(g,7,0);reach_play(g);
    g->on=1;g->x=g->p[1].left+100;g->y=g->p[1].y;g->invuln=0;
    g->nenemy=1;g->encounter=0;g->encounter_state=INK_FIGHT;
    g->encounters[0].first=0;g->encounters[0].count=1;
    InkEnemy *e=&g->enemy[0];
    *e=(InkEnemy){.x=g->x+17,.home=g->x+17,.platform=1,.kind=INK_ELITE,
        .role=INK_SPEAR,.hp=8,.max_hp=8,.stage=INK_ENGAGED,.mode=INK_RECOVER,
        .timer=200,.face=-1,.encounter=0};
}
static void combat_test(void) {
    InkGame g;duel(&g);
    ink_step(&g,0);assert(g.action==INK_ACT_CUT && g.enemy[0].hp==8);
    step(&g,INK_LEFT,6);
    /* Choosing an attack does not inflict damage; its windup remains facing right. */
    assert(g.enemy[0].hp==8 && g.face==1);
    ink_step(&g,INK_LEFT);assert(g.enemy[0].hp==7 && g.impacts==1);
    step(&g,INK_LEFT,5);assert(g.enemy[0].hp==7);

    duel(&g);g.hp=1;g.enemy[0].mode=INK_WINDUP;g.enemy[0].timer=1;
    step(&g,INK_RIGHT,1);assert(g.phase==INK_REST && g.defeats==1);
    int x=g.x;step(&g,3,INK_REST_TICKS);assert(g.phase==INK_PLAY && g.hp==INK_HP && g.x==x);

    duel(&g);g.enemy[0].mode=INK_WINDUP;g.enemy[0].timer=2;
    g.x=g.enemy[0].x+15; /* The committed left-facing thrust must miss. */
    step(&g,3,2);assert(g.hp==INK_HP && g.enemy[0].face==-1);

    duel(&g);g.enemy[0].x=g.x-15;g.enemy[0].face=1;
    g.enemy[0].mode=INK_WINDUP;g.enemy[0].timer=1;
    g.guard=5;g.action=INK_ACT_CUT;g.action_total=g.action_ticks=19;
    g.face=1;step(&g,0,1);assert(g.hp==INK_HP-1 && !g.parries);

    /* The heavy's long sweep used to hit beyond its visual warning (30px).
       Exercise actual damage on either side of the shared 35px boundary. */
    for(int distance=34;distance<=36;distance+=2){
        duel(&g);
        InkEnemy *e=&g.enemy[0];
        e->role=INK_HEAVY;e->kind=INK_BOSS;e->phase=1;
        e->x=g.x+distance;e->home=e->x;e->face=-1;
        e->mode=INK_WINDUP;e->timer=1;e->windup_total=39;
        step(&g,3,1); /* Manual hold prevents an automatic dodge or guard. */
        assert(e->mode==INK_ACTIVE);
        assert(g.hp==(distance==34?INK_HP-2:INK_HP));
    }
}
static void random_manual_recovery(void) {
    uint32_t r=14517839;
    for(unsigned seed=0;seed<24;seed++){
        InkGame g;ink_init(&g,seed,0);
        for(unsigned t=0;t<2500;t++){
            r^=r<<13;r^=r>>17;r^=r<<5;
            ink_step(&g,((t/35)%4)==3?0:(r>>19)&3);
            assert(g.on<g.nplatform && g.nenemy<=INK_ENEMIES && !g.falls);
            hero_clear(&g);
        }
        unsigned before=g.scene;
        for(unsigned t=0;t<8000 && g.scene==before;t++)ink_step(&g,0);
        assert(g.scene>before && !g.falls);
    }
}

static int magnitude(int n){return n<0?-n:n;}
static int prop_size(unsigned type){return type<4 || type>=18?64:type<8?48:32;}
static const InkPlatform *platform_id(const InkGame *g,uint32_t id) {
    for(unsigned i=0;i<g->nplatform;i++)if(g->p[i].id==id)return &g->p[i];
    return NULL;
}
static const InkProp *prop_owner(const InkGame *g,uint32_t id) {
    for(unsigned i=0;i<g->nprops;i++)if(g->p[g->props[i].platform].id==id)return &g->props[i];
    return NULL;
}
static void hero_clear(const InkGame *g) {
    for(unsigned i=0;i<g->nprops;i++){
        const InkProp *o=&g->props[i];if(!o->solid)continue;
        int base=g->p[o->platform].y;
        bool overlap=g->x+4>=o->x-o->half_width && g->x-4<=o->x+o->half_width &&
                     g->y>base-o->height && g->y-25<base;
        assert(!overlap);
    }
}
static unsigned props_check(const InkGame *g,unsigned *solids) {
    unsigned seen=0;assert(g->nprops<=INK_PROPS);
    for(unsigned i=0;i<g->nprops;i++){
        const InkProp *o=&g->props[i];assert(o->platform<INK_MAIN && o->type<INK_PROP_TYPES);
        const InkPlatform *p=&g->p[o->platform];int half=prop_size(o->type)/2;
        assert(p->style!=1 && o->x>=p->left+half+6 && o->x<=p->right-half-6);
        seen|=1u<<o->type;
        if(o->solid){
            assert(o->type>=4 && o->type<14);*solids|=1u<<(o->type-4);
            for(unsigned j=0;j<g->nencounter;j++)assert(g->encounters[j].platform!=o->platform);
        }
        for(unsigned j=0;j<i;j++){
            const InkProp *q=&g->props[j];assert(q->platform!=o->platform);
            int gap=magnitude(o->x-q->x);
            assert(gap>=half+prop_size(q->type)/2+18);
            if(o->type==q->type)assert(gap>=INK_PROP_REPEAT_GAP);
        }
        for(unsigned j=0;j<g->nplatform;j++){
            const InkPlatform *q=&g->p[j];
            if(q->scenery!=INK_SCENERY_NONE)assert(magnitude(o->x-q->scenery_x)>=half+INK_SCENERY_WIDTH/2+18);
            if(j>=INK_MAIN)assert(o->x+half<q->left || o->x-half>q->right);
        }
    }
    hero_clear(g);return seen;
}
static void obstacle_input_test(void) {
    unsigned verified=0;
    for(unsigned seed=0;seed<512 && verified!=1023;seed++){
        InkGame base;ink_init(&base,seed,0);reach_play(&base);
        for(unsigned i=0;i<base.nprops;i++){
            const InkProp *candidate=&base.props[i];
            if(!candidate->solid || (verified&(1u<<(candidate->type-4))))continue;
            uint32_t owner=base.p[candidate->platform].id;
            InkGame g=base;
            g.on=candidate->platform;g.x=candidate->x-candidate->half_width-5;g.y=g.p[g.on].y;
            g.camera=g.x>98?g.x-98:0;g.manual=42;
            g.encounter=g.nencounter;g.encounter_state=INK_QUIET;
            for(unsigned j=0;j<g.nencounter;j++)g.encounters[j].cleared=1;
            for(unsigned j=0;j<g.nenemy;j++)g.enemy[j].hp=g.enemy[j].death=0;
            for(unsigned pass=0;pass<2;pass++){
                unsigned key=pass?INK_LEFT:INK_RIGHT;
                step(&g,key,12);hero_clear(&g);
                const InkProp *o=prop_owner(&g,owner);assert(o);
                assert(!g.air && !g.hop_prepare && !g.hop_land);
                assert(g.x==(pass?o->x+o->half_width+5:o->x-o->half_width-5));
                unsigned before=g.hops;
                step(&g,0,4);step(&g,key,3);step(&g,0,3);step(&g,key,3);
                assert(g.hop_prepare || g.air);
                unsigned ticks=0;
                while(g.hop_prepare || g.air || g.hop_land){
                    int x=g.x;unsigned gait=g.gait_phase;uint64_t origin=g.world_origin;
                    ink_step(&g,0);hero_clear(&g);
                    int64_t dx=(int64_t)g.world_origin+g.x-(int64_t)origin-x;
                    assert(dx>=-5 && dx<=5 && g.gait_phase==gait);
                    assert(++ticks<40);
                }
                o=prop_owner(&g,owner);assert(o && g.p[g.on].id==owner);
                assert(g.hops==before+1 && g.y==g.p[g.on].y);
                assert(pass?g.x<o->x-o->half_width-4:g.x>o->x+o->half_width+4);
            }
            assert(g.hops_left==1 && g.hops_right==1);
            /* Release manual control while right against an obstacle face.
               AI must recover without retreating through the prop or waiting
               for the user to press another key. */
            const InkProp *o=prop_owner(&g,owner);assert(o);
            g.x=o->x-o->half_width-5;g.y=g.p[g.on].y;g.manual=8;
            g.pause=g.pose=0;g.beat_at=g.tick+1000;
            for(unsigned t=0;t<90 && g.hops==2;t++){ink_step(&g,0);hero_clear(&g);}
            assert(g.hops==3);
            while(g.hop_prepare || g.air || g.hop_land){ink_step(&g,0);hero_clear(&g);}
            /* Give the normal AI a remaining target on the preceding road.
               Its route to the left takeoff must use the SAME local vault;
               no direct calls to a private movement helper are involved. */
            assert(g.on>0);
            unsigned previous=g.on-1;
            g.encounter=0;g.encounter_state=INK_FIGHT;g.encounter_clock=0;
            g.encounters[0]=(InkEncounter){.platform=(uint8_t)previous,.first=0,.count=1,.style=INK_ENC_DUEL};
            g.nenemy=1;g.target=g.attack_target=-1;g.pause=g.pose=0;
            int target=g.p[previous].right-10;
            g.enemy[0]=(InkEnemy){.x=(int16_t)target,.home=(int16_t)target,.platform=(uint8_t)previous,
                .kind=INK_COMMON,.role=INK_BLADE,.hp=3,.max_hp=3,.stage=INK_ENGAGED,.mode=INK_RECOVER,
                .timer=200,.face=1,.encounter=0};
            for(unsigned t=0;t<60 && g.hops==3;t++){ink_step(&g,0);hero_clear(&g);}
            assert(g.hops==4 && g.hops_left==2);
            while(g.hop_prepare || g.air || g.hop_land){ink_step(&g,0);hero_clear(&g);}
            o=prop_owner(&g,owner);assert(o && g.x<o->x-o->half_width-4);
            verified|=1u<<(candidate->type-4);
        }
    }
    assert(verified==1023);
}
static const InkEnemy *enemy_id(const InkGame *g,uint32_t id) {
    for(unsigned i=0;i<g->nenemy;i++)if(g->enemy[i].id==id)return &g->enemy[i];
    return NULL;
}
/* These are world-space rules, independent of camera position and render order.
   A 64px silhouette can touch a 240px viewport from either side: 320px between
   equal centers excludes even two clipped copies, not just two full sprites. */
static unsigned scenery_check(const InkGame *g) {
    unsigned seen=0;
    for(unsigned i=0;i<g->nplatform;i++){
        const InkPlatform *p=&g->p[i];
        if(p->scenery==INK_SCENERY_NONE)continue;
        assert(i<INK_MAIN && p->scenery<INK_SCENERY_COUNT);
        if(p->scenery==0)assert(p->style==1 && p->biome==0);
        else assert(p->style!=1);
        if(p->scenery<INK_LANDMARK_COUNT)assert(p->scenery/2==(p->biome&3u));
        else assert(p->scenery==INK_SCENERY_ROADSIDE && p->style==3);
        const int inset=INK_SCENERY_WIDTH/2+INK_SCENERY_MARGIN;
        assert(p->scenery_x>=p->left+inset && p->scenery_x<=p->right-inset);
        assert(p->scenery_x==p->left+inset || p->scenery_x==p->right-inset);
        seen|=1u<<p->scenery;
        if(p->scenery_x==p->left+inset)seen|=1u<<INK_SCENERY_COUNT;
        if(p->scenery_x==p->right-inset)seen|=1u<<(INK_SCENERY_COUNT+1);
        for(unsigned j=0;j<i;j++){
            const InkPlatform *q=&g->p[j];
            if(q->scenery==INK_SCENERY_NONE)continue;
            int gap=magnitude(p->scenery_x-q->scenery_x);
            assert(gap>=INK_SCENERY_GAP);
            if(p->scenery==q->scenery){
                assert(gap>=INK_SCENERY_REPEAT_GAP);
                assert(gap>INK_W+INK_SCENERY_WIDTH);
            }
        }
    }
    return seen;
}
static void gait_test(void) {
    InkGame g;ink_init(&g,71,999);reach_play(&g);
    for(unsigned i=0;i<24;i++){
        int x=g.x;unsigned phase=g.gait_phase;ink_step(&g,INK_RIGHT);
        unsigned dx=(unsigned)magnitude(g.x-x);
        assert(g.gait_phase==(phase+dx)%INK_GAIT_PIXELS);
        assert(g.gait_speed==dx);
    }
    unsigned stopped=g.gait_phase;step(&g,3,12);
    assert(g.gait_phase==stopped && !g.gait_speed);
    g.hitstop=4;step(&g,0,4);assert(g.gait_phase==stopped && !g.gait_speed);
    step(&g,INK_RIGHT,90);step(&g,0,4);
    step(&g,INK_RIGHT,3);step(&g,0,3);step(&g,INK_RIGHT,3);
    assert(g.air);stopped=g.gait_phase;
    while(g.air){ink_step(&g,0);assert(g.gait_phase==stopped && !g.gait_speed);}
    /* A restart drops every session outcome, irrespective of an obsolete bank. */
    InkGame fresh;ink_init(&fresh,71,0);ink_init(&g,71,UINT32_MAX);
    assert(!memcmp(&g,&fresh,sizeof(g)));
}
static void continuity(const InkGame *old,const InkGame *g) {
    int64_t dx=(int64_t)(g->world_origin+(unsigned)g->x)-(int64_t)(old->world_origin+(unsigned)old->x);
    int64_t dc=(int64_t)(g->world_origin+(unsigned)g->camera)-(int64_t)(old->world_origin+(unsigned)old->camera);
    assert(dx>=-5 && dx<=5 && dc>=-3 && dc<=3);
    assert(g->distance>=old->distance && g->phase!=INK_EXIT);
    assert(g->generated==INK_MAIN+g->rolls && g->scene==g->rolls+1);
    if(g->rolls==old->rolls)return;
    assert(g->rolls==old->rolls+1 && g->world_origin>old->world_origin);
    for(unsigned i=0;i<old->nplatform;i++){
        const InkPlatform *p=&old->p[i],*q=platform_id(g,p->id);
        if(q){
            assert(old->world_origin+(unsigned)p->left==g->world_origin+(unsigned)q->left);
            assert(old->world_origin+(unsigned)p->right==g->world_origin+(unsigned)q->right);
            assert(p->y==q->y && p->style==q->style && p->biome==q->biome && p->decor_seed==q->decor_seed);
            assert(p->scenery==q->scenery);
            if(p->scenery!=INK_SCENERY_NONE)
                assert((int64_t)old->world_origin+p->scenery_x==(int64_t)g->world_origin+q->scenery_x);
        }else assert(p->right-old->camera<-52);
    }
    for(unsigned i=0;i<old->nenemy;i++){
        const InkEnemy *p=&old->enemy[i],*q=enemy_id(g,p->id);
        if(!q)assert(!p->hp && p->death<=1);
        else {
            assert(old->p[p->platform].id==g->p[q->platform].id);
            if(p->stage!=INK_HIDDEN && q->stage==p->stage){
                int64_t delta=(int64_t)g->world_origin+q->x-(int64_t)old->world_origin-p->x;
                assert(delta>=-18 && delta<=18);
            }
        }
    }
    for(unsigned i=0;i<old->nprops;i++){
        const InkProp *p=&old->props[i];uint32_t id=old->p[p->platform].id;
        const InkProp *q=prop_owner(g,id);
        if(q){
            assert(p->type==q->type && p->solid==q->solid && p->height==q->height && p->half_width==q->half_width);
            assert((int64_t)old->world_origin+p->x==(int64_t)g->world_origin+q->x);
        }else assert(!platform_id(g,id));
    }
}

static void directional_target_test(void) {
    InkGame g;duel(&g);
    g.nenemy=2;g.encounters[0].count=2;
    g.enemy[1]=g.enemy[0];g.enemy[1].id++;
    g.enemy[0].x=g.x+28;g.enemy[0].home=g.enemy[0].x;
    g.enemy[1].x=g.x-28;g.enemy[1].home=g.enemy[1].x;
    ink_step(&g,0);assert(g.target==0 && g.face==1);
    duel(&g);g.nenemy=2;g.encounters[0].count=2;
    g.enemy[1]=g.enemy[0];g.enemy[1].id++;
    g.enemy[0].x=g.x+28;g.enemy[0].home=g.enemy[0].x;
    g.enemy[1].x=g.x-8;g.enemy[1].home=g.enemy[1].x;
    ink_step(&g,0);assert(g.target==1 && g.face==-1);
}
static void long_clock_test(void) {
    InkGame g;ink_init(&g,49568,0);reach_play(&g);
    uint32_t shift=UINT32_MAX-g.tick-50;
    g.tick+=shift;g.beat_at+=shift;g.last_tap_tick+=shift;
    const uint64_t base=UINT64_C(0x100010000);
    g.world_origin=base;g.distance+=base;
    for(unsigned i=0;i<6000;i++){
        InkGame old=g;ink_step(&g,0);continuity(&old,&g);
        if(g.rolls!=old.rolls)assert(ink_scene_valid(&g));
    }
    assert(g.tick<6000 && g.world_origin>base && g.distance>base+3500);
    assert(!g.falls && !g.bursts);
}
int main(void) {
    input_test();combat_test();gait_test();directional_target_test();obstacle_input_test();random_manual_recovery();long_clock_test();
    InkGame a,b;ink_init(&a,123,0);ink_init(&b,123,UINT32_MAX);
    for(int j=0;j<25000;j++){ink_step(&a,0);ink_step(&b,0);}
    assert(!memcmp(&a,&b,sizeof(a)));assert(sizeof(InkGame)<3072);
    unsigned total=0,optional_picks=0,backward_steps=0,return_after_front=0;
    unsigned deaths=0,parries=0,evades=0,finishes=0,impacts=0,left=0,right=0;
    unsigned grammars=0,gaps=0,boss_intervals=0,scenery_seen=0,scenery_checks=0;
    unsigned props_seen=0,solid_types=0,hops=0,hops_left=0,hops_right=0;
    uint64_t progress=0;uint32_t shortest=UINT32_MAX,longest=0,loot=0,pauses=0;
    const unsigned seeds=24,roll_goal=128;
    for(uint32_t seed=0;seed<seeds;seed++){
        InkGame g;ink_init(&g,seed,0);uint32_t last=0,last_id=0,last_boss=0;
        assert(ink_scene_valid(&g));scenery_seen|=scenery_check(&g);scenery_checks++;
        props_seen|=props_check(&g,&solid_types);
        while(g.rolls<roll_goal){
            if(g.tick-last>12000){
                fprintf(stderr,"stalled seed=%u rolls=%u encounter=%u/%u state=%u platform=%u x=%d target=%d action=%u\n",
                        seed,g.rolls,g.encounter,g.nencounter,g.encounter_state,g.on,g.x,g.target,g.action);
                return 1;
            }
            InkGame old=g;unsigned picks=g.pickups;ink_step(&g,0);continuity(&old,&g);
            hero_clear(&g);
            if(g.pickups>picks && g.on>=INK_MAIN)optional_picks++;
            if(g.encounter_state==INK_FIGHT && g.target>=0 && g.moving && g.face<0 && !g.air){
                const InkEnemy *e=&g.enemy[g.target];
                if(e->entry==INK_FROM_LEFT && e->x<g.x){
                    backward_steps++;
                    const InkEncounter *c=&g.encounters[g.encounter];
                    if(c->style==INK_ENC_PURSUIT && !g.enemy[c->first].hp)return_after_front++;
                }
            }
            unsigned committed=0;
            for(unsigned i=0;i<g.nenemy;i++){
                const InkEnemy *e=&g.enemy[i];
                assert(e->platform<g.nplatform);
                if(e->hp && e->encounter==g.encounter && e->stage==INK_ENGAGED &&
                   (e->mode==INK_WINDUP || e->mode==INK_ACTIVE))committed++;
                if(e->stage!=INK_ARRIVING)continue;
                assert(e->entry!=INK_WAITING && e->flight<INK_ENTRY_TICKS);
                if(e->entry==INK_FROM_LEFT){
                    assert(e->home<e->entry_anchor && e->x<=e->home && e->x<g.x);
                    assert(e->home>=g.p[e->platform].left+5);
                }else{
                    assert(e->home>e->entry_anchor && e->x>=e->home && e->x>g.x);
                    assert(e->home<=g.p[e->platform].right-1);
                }
            }
            assert(committed<=2);
            for(unsigned i=0;i<g.nencounter;i++){
                const InkEncounter *c=&g.encounters[i];grammars|=1u<<c->style;
                if(i && g.encounters[i-1].id+1==c->id){
                    unsigned gap=g.p[c->platform].id-g.p[g.encounters[i-1].platform].id;
                    if(gap<16)gaps|=1u<<gap;
                }
                if(c->id<=last_id)continue;
                last_id=c->id;
                if(c->tier==INK_BOSS){
                    if(last_boss){unsigned gap=c->id-last_boss;assert(gap>=6 && gap<=10);boss_intervals|=1u<<gap;}
                    last_boss=c->id;
                }
            }
            if(g.rolls!=old.rolls){
                assert(ink_scene_valid(&g));uint32_t elapsed=g.tick-last;last=g.tick;
                scenery_seen|=scenery_check(&g);scenery_checks++;
                props_seen|=props_check(&g,&solid_types);
                if(elapsed<shortest)shortest=elapsed;
                if(elapsed>longest)longest=elapsed;
            }
        }
        assert(!g.falls && !g.bursts && g.encounters_cleared>=30 && g.kills>=70);
        assert(g.side_left>0 && g.side_right>0 && g.rear_returns>0 && g.bosses_generated>=3);
        assert(g.parries>0 && g.evades>0 && g.finishers>0);
        total+=g.rolls;loot+=g.coins;pauses+=g.pauses;progress+=g.distance;
        deaths+=g.defeats;parries+=g.parries;evades+=g.evades;finishes+=g.finishers;impacts+=g.impacts;
        left+=g.side_left;right+=g.side_right;
        hops+=g.hops;hops_left+=g.hops_left;hops_right+=g.hops_right;
    }
    assert(grammars==(1u<<INK_ENC_TYPES)-1 && (gaps&(1u<<2)) && (gaps&(1u<<3)) && (gaps&(1u<<4)));
    assert((boss_intervals&(boss_intervals-1))!=0); /* No fixed every-N procession. */
    assert(optional_picks>0 && backward_steps>1000 && return_after_front>1000);
    assert(scenery_seen==(1u<<(INK_SCENERY_COUNT+2))-1);
    assert(props_seen==(1u<<INK_PROP_TYPES)-1 && solid_types==1023 && hops_right>100);
    printf("PASS: %u recycled platforms across %u seeds x %u rolls, deterministic endless world; state=%zu B.\n",total,seeds,roll_goal,sizeof(InkGame));
    printf("PASS: %llu aggregate furthest-world px; screen/world continuity and stable decoration/actor IDs; no live eviction, falls, stalls, exit transitions or automatic bursts.\n",(unsigned long long)progress);
    printf("PASS: all %u encounter grammars, variable quiet gaps and 6-10 encounter boss intervals; %u defeats, %u coins, %u pauses; recycle gaps %.2f-%.2fs.\n",INK_ENC_TYPES,deaths,loot,pauses,(double)shortest/INK_HZ,(double)longest/INK_HZ);
    printf("PASS: %u left/%u right arrivals; %u backward pursuit steps (%u after front cleared); %u parries,%u evades,%u finishers,%u impacts; %u optional pickups.\n",left,right,backward_steps,return_after_front,parries,evades,finishes,impacts,optional_picks);
    printf("PASS: distance-driven %upx gait cycle; no walking phase during halt, jump or hitstop; power-cycle initialization ignores old bank. Combat timing/range, directional targets, 32-bit tick wrap with >4Gi-pixel world origin, input and24 random-manual recoveries verified.\n",INK_GAIT_PIXELS);
    printf("PASS: %u scenery windows; all %u prop types and both edge anchors; supported full footprints (ferry at waterfront, others on stone), >=%upx spacing, >=%upx same-type spacing; placement survives recycling unchanged.\n",scenery_checks,INK_SCENERY_COUNT,INK_SCENERY_GAP,INK_SCENERY_REPEAT_GAP);
    printf("PASS: all %u added environment designs and all10 solid stump/rock variants; %u natural automatic short hops (%u left/%u right), no actor penetration; every solid variant passes manual doubletap both ways, blocked-face AI takeover and AI return toward a preceding-platform target. New/old silhouettes never overlap and identical designs stay >=%upx apart through recycling.\n",INK_PROP_TYPES,hops,hops_left,hops_right,INK_PROP_REPEAT_GAP);
}
