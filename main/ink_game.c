#include "ink_game.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum { MARGIN=5, JUMP=22, ARC=36, REACH=86, TAKEOVER=42,
       TAP_TICKS=13, CHORD_GRACE=3, HERO_HALF=4, HERO_HEIGHT=25,
       HOP_TICKS=20, HOP_READY=3, HOP_RECOVER=4, HOP_RUN=10 };
static int lo(int a,int b) { return a<b?a:b; }
static int hi(int a,int b) { return a>b?a:b; }
static int limit(int v,int a,int b) { return hi(a,lo(v,b)); }
static int sign(int v) { return (v>0)-(v<0); }
static uint32_t next(uint32_t *r) {
    uint32_t x=*r;
    x^=x<<13; x^=x>>17; x^=x<<5;
    return *r=x;
}
static uint32_t mix(uint32_t x) {
    x=(x^(x>>16))*UINT32_C(0x7feb352d);
    x=(x^(x>>15))*UINT32_C(0x846ca68b);
    return (x^(x>>16))|1u;
}
static int prop_size(unsigned type) {
    return type<4 || type>=18?64:type<8?48:32;
}
static int path_x(int a,int b,int t,int duration,bool hop) {
    /* A low vault lifts before advancing, including a manual jump started
       immediately at a blocking face. The last three ticks plant the feet. */
    if(hop){t=limit(t-3,0,duration-6);duration-=6;}
    return a+(b-a)*t/duration;
}
static int path_y(int a,int b,int t,int duration,int arc) {
    return a+(b-a)*t/duration-(4*arc*t*(duration-t))/(duration*duration);
}
static bool solid_sweep(const InkGame *g,int from_x,int from_y,int x,int y) {
    int left=lo(from_x,x)-HERO_HALF,right=hi(from_x,x)+HERO_HALF;
    int top=lo(from_y,y)-HERO_HEIGHT,bottom=hi(from_y,y);
    for(unsigned i=0;i<g->nprops;i++){
        const InkProp *o=&g->props[i];if(!o->solid)continue;
        int base=g->p[o->platform].y;
        if(right>=o->x-o->half_width && left<=o->x+o->half_width &&
           bottom>base-o->height && top<base)return true;
    }
    return false;
}
static bool arc_safe(const InkGame *g,unsigned a,unsigned b,int x,int end,
                     int duration,int arc,bool hop) {
    int from_y=g->p[a].y,to_y=g->p[b].y;
    if (abs(end-x)>REACH || abs(end-x)<14 || from_y-to_y>32 || to_y-from_y>48) return false;
    if(hop && (a!=b || x<g->p[a].left+MARGIN || x>g->p[a].right-MARGIN ||
               end<g->p[b].left+MARGIN || end>g->p[b].right-MARGIN || abs(end-x)>64))return false;
    int py=from_y,previous_x=x;
    if(solid_sweep(g,x,py,x,py))return false;
    for (int t=1;t<=duration;t++) {
        int px=path_x(x,end,t,duration,hop),y=path_y(from_y,to_y,t,duration,arc);
        if(solid_sweep(g,previous_x,py,px,y))return false;
        for (unsigned i=0;i<g->nplatform;i++) {
            const InkPlatform *p=&g->p[i];
            if (px>=p->left && px<=p->right && y>py && py<=p->y && y>=p->y)
                if (i!=b || t!=duration) return false;
            /* Same-platform vaults must not send the head through a branch
               platform. Ordinary platform jumps retain one-way-top rules. */
            if(hop && i!=a && px+HERO_HALF>=p->left && px-HERO_HALF<=p->right &&
               y-HERO_HEIGHT<p->y && y>p->y)return false;
        }
        py=y;previous_x=px;
    }
    return true;
}
static bool safe(const InkGame *g,unsigned a,unsigned b,int x,int end) {
    return arc_safe(g,a,b,x,end,JUMP,ARC,false);
}
static void calculate_links(InkGame *g) {
    memset(g->links,0,sizeof(g->links));
    for (unsigned a=0;a<g->nplatform;a++) for (unsigned b=0;b<g->nplatform;b++) {
        if (a==b) continue;
        const InkPlatform *p=&g->p[a],*q=&g->p[b];
        if (p->right+REACH<q->left || q->right+REACH<p->left) continue;
        int best=INT_MAX;
        for (int x=p->left+MARGIN;x<=p->right-MARGIN;x+=3) {
            for (int y=q->left+MARGIN+2;y<=q->right-MARGIN-2;y+=4) {
                int d=abs(y-x);
                // Prefer straightforward low-distance arcs, not landings on a lip.
                int score=d+hi(0,11-lo(y-q->left,q->right-y))*3;
                if (score>=best || !safe(g,a,b,x,y)) continue;
                g->links[a][b]=(InkLink){x,y,1}; best=score;
            }
        }
    }
}
static int route(const InkGame *g,unsigned from,unsigned target) {
    uint16_t used=(uint16_t)(1u<<from);
    uint8_t q[INK_PLATFORMS], initial[INK_PLATFORMS]={0};
    unsigned head=0,tail=0;
    if (from==target) return (int)target;
    q[tail++]=(uint8_t)from;
    while (head<tail) {
        unsigned a=q[head++];
        for (unsigned b=0;b<g->nplatform;b++) {
            if ((used&(1u<<b)) || !g->links[a][b].ok) continue;
            used|=(uint16_t)(1u<<b); initial[b]=a==from?(uint8_t)b:initial[a];
            if (b==target) return initial[b];
            q[tail++]=(uint8_t)b;
        }
    }
    return -1;
}
bool ink_scene_valid(const InkGame *g) {
    if (g->nplatform<INK_MAIN || g->nplatform>INK_PLATFORMS || g->nenemy>INK_ENEMIES ||
        !g->nencounter || g->nencounter>INK_ENCOUNTERS || g->encounter>g->nencounter ||
        g->on>=g->nplatform || g->nprops>INK_PROPS) return false;
    unsigned actors=0;
    for(unsigned i=0;i<g->nencounter;i++){
        const InkEncounter *c=&g->encounters[i];
        if(c->platform>=INK_MAIN || c->first!=actors || !c->count || c->count>4 ||
           actors+c->count>g->nenemy || (i<g->encounter && !c->cleared))return false;
        for(unsigned j=c->first;j<c->first+c->count;j++)
            if(g->enemy[j].encounter!=i || g->enemy[j].platform!=c->platform)return false;
        actors+=c->count;
    }
    if(actors!=g->nenemy)return false;
    for(unsigned i=0;i<g->nprops;i++){
        const InkProp *o=&g->props[i];
        if(o->platform>=INK_MAIN || o->type>=INK_PROP_TYPES)return false;
        const InkPlatform *p=&g->p[o->platform];int inset=prop_size(o->type)/2+INK_SCENERY_MARGIN;
        if(p->style==1 || o->x<p->left+inset || o->x>p->right-inset)return false;
        if(o->solid){
            if(o->type<4 || o->type>=14 || !o->half_width || !o->height)return false;
            for(unsigned j=0;j<g->nencounter;j++)if(g->encounters[j].platform==o->platform)return false;
            int run=o->half_width+HERO_HALF+HOP_RUN;
            if(!arc_safe(g,o->platform,o->platform,o->x-run,o->x+run,HOP_TICKS,o->height+13,true) ||
               !arc_safe(g,o->platform,o->platform,o->x+run,o->x-run,HOP_TICKS,o->height+13,true))return false;
        }
        for(unsigned j=0;j<i;j++){
            const InkProp *q=&g->props[j];int gap=abs(o->x-q->x);
            if(o->platform==q->platform || gap<(prop_size(o->type)+prop_size(q->type))/2+18 ||
               (o->type==q->type && gap<INK_PROP_REPEAT_GAP))return false;
        }
        for(unsigned j=0;j<g->nplatform;j++){
            const InkPlatform *q=&g->p[j];
            if(q->scenery!=INK_SCENERY_NONE && abs(o->x-q->scenery_x)<prop_size(o->type)/2+INK_SCENERY_WIDTH/2+18)return false;
        }
    }
    for (unsigned a=0;a<g->nplatform;a++) for (unsigned b=0;b<g->nplatform;b++) {
        if (route(g,a,b)<0) return false;
        const InkLink *e=&g->links[a][b];
        if (e->ok && !safe(g,a,b,e->from,e->to)) return false;
    }
    return true;
}
static void coin_add(InkGame *g,unsigned platform,int x,unsigned value) {
    for (unsigned i=0;i<INK_LOOT;i++) if (!g->loot[i].value) {
        g->loot[i]=(InkLoot){(int16_t)x,(uint8_t)platform,(uint8_t)value};
        return;
    }
}
/* Fixed-capacity rolling world. Terrain and encounters are generated ahead;
   only fully retired offscreen platforms can leave the active window. */
static void add_enemy(InkGame *g,unsigned encounter,unsigned role,unsigned kind,
                      unsigned entry,unsigned delay,int x) {
    InkEncounter *c=&g->encounters[encounter];
    if(g->nenemy>=INK_ENEMIES) return;
    unsigned hp=kind==INK_BOSS?12:kind==INK_ELITE?6:3;
    InkEnemy e={0};
    e.x=e.home=(int16_t)x;e.platform=c->platform;
    e.kind=(uint8_t)kind;e.hp=e.max_hp=(uint8_t)hp;
    e.role=(uint8_t)role;e.entry=(uint8_t)entry;
    e.stage=entry==INK_WAITING?INK_ENGAGED:INK_HIDDEN;
    e.delay=(uint8_t)delay;e.wave=delay>=85?1:0;
    e.encounter=(uint8_t)encounter;e.face=-1;e.id=++g->enemy_serial;
    g->enemy[g->nenemy++]=e;c->count++;
}
static void encounter_new(InkGame *g,unsigned platform) {
    if(g->nencounter>=INK_ENCOUNTERS) return;
    unsigned index=g->nencounter++;
    InkEncounter *c=&g->encounters[index];memset(c,0,sizeof(*c));
    c->platform=(uint8_t)platform;c->trigger=g->p[platform].left+76;
    c->first=g->nenemy;c->id=++g->encounters_generated;
    uint32_t r=next(&g->world_rng);
    unsigned style=(r%11<2)?INK_ENC_DUEL:(r%11<4)?INK_ENC_ROADBLOCK:
                   (r%11<7)?INK_ENC_PURSUIT:(r%11<9)?INK_ENC_PINCER:INK_ENC_PATROL;
    if(style==g->last_grammar)style=(style+1)%INK_ENC_HEAVY;
    c->tier=INK_COMMON;
    if(g->boss_gap==0){
        style=INK_ENC_HEAVY;c->tier=INK_BOSS;
        g->boss_gap=(uint8_t)(5+next(&g->world_rng)%5);g->bosses_generated++;
    }else{
        g->boss_gap--;
        if(c->id>2 && (r>>9)%6==0){style=INK_ENC_HEAVY;c->tier=INK_ELITE;}
    }
    c->style=(uint8_t)style;g->last_grammar=(uint8_t)style;
    int x=g->p[platform].left;
    switch(style){
    case INK_ENC_DUEL:
        add_enemy(g,index,(r&64)?INK_SPEAR:INK_BLADE,INK_COMMON,INK_WAITING,0,x+145);
        break;
    case INK_ENC_ROADBLOCK:
        add_enemy(g,index,INK_BLADE,INK_COMMON,INK_WAITING,0,x+139);
        add_enemy(g,index,(r&64)?INK_SPEAR:INK_BLADE,INK_COMMON,INK_FROM_RIGHT,58,x+193);
        break;
    case INK_ENC_PURSUIT:
        add_enemy(g,index,INK_SPEAR,INK_COMMON,INK_WAITING,0,x+151);
        add_enemy(g,index,INK_SKIRMISHER,INK_COMMON,INK_FROM_LEFT,54,x+44);
        add_enemy(g,index,INK_BLADE,INK_COMMON,INK_FROM_LEFT,110,x+29);
        break;
    case INK_ENC_PINCER:
        add_enemy(g,index,INK_BLADE,INK_COMMON,INK_FROM_LEFT,0,x+27);
        add_enemy(g,index,INK_SPEAR,INK_COMMON,INK_FROM_RIGHT,19,x+160);
        add_enemy(g,index,INK_SKIRMISHER,INK_COMMON,INK_WAITING,0,x+187);
        break;
    case INK_ENC_PATROL:
        add_enemy(g,index,INK_BLADE,INK_COMMON,INK_WAITING,0,x+133);
        add_enemy(g,index,INK_SPEAR,INK_COMMON,INK_WAITING,0,x+188);
        if(r&128)add_enemy(g,index,INK_SKIRMISHER,INK_COMMON,INK_FROM_LEFT,111,x+39);
        break;
    default:
        add_enemy(g,index,INK_HEAVY,c->tier,INK_WAITING,0,x+154);
        add_enemy(g,index,INK_BLADE,INK_COMMON,INK_FROM_RIGHT,54,x+202);
        add_enemy(g,index,INK_SKIRMISHER,INK_COMMON,INK_FROM_LEFT,c->tier==INK_BOSS?145:98,x+39);
        break;
    }
}
/* Resolve scenery when terrain is created, never from the current camera.
   The whole conservative 64px footprint stays inside its support. Same-type
   centers remain farther apart than one screen plus both half-widths, so even
   partially visible duplicates cannot coexist. Retired platforms are farther
   behind than this exclusion radius before a new rightmost platform is made. */
static bool scenery_room(const InkGame *g,unsigned at,unsigned type,int x) {
    const InkPlatform *p=&g->p[at];
    int inset=INK_SCENERY_WIDTH/2+INK_SCENERY_MARGIN;
    if(x<p->left+inset || x>p->right-inset)return false;
    for(unsigned i=0;i<at;i++){
        const InkPlatform *q=&g->p[i];
        if(q->scenery==INK_SCENERY_NONE)continue;
        int gap=abs(x-q->scenery_x);
        if(gap<INK_SCENERY_GAP || (q->scenery==type && gap<INK_SCENERY_REPEAT_GAP))return false;
    }
    for(unsigned i=0;i<g->nprops;i++){
        const InkProp *o=&g->props[i];
        if(abs(x-o->x)<INK_SCENERY_WIDTH/2+prop_size(o->type)/2+18)return false;
    }
    return true;
}
static void scenery_new(InkGame *g,unsigned at) {
    InkPlatform *p=&g->p[at];
    p->scenery=INK_SCENERY_NONE;p->scenery_x=0;
    /* The ferry/boat composite belongs below a rain-region bridge, at the
       waterline. Other landmarks require stone; no tree or shrine on a deck. */
    if(p->style==1 && p->biome!=0)return;
    int inset=INK_SCENERY_WIDTH/2+INK_SCENERY_MARGIN;
    int anchors[2]={p->left+inset,p->right-inset};
    unsigned first=(p->decor_seed&16u)?0:1;
    if((p->decor_seed&3u)==1u){
        unsigned type=(p->biome&3u)*2u+((p->decor_seed>>3)&1u);
        for(unsigned side=0;side<2;side++){
            int x=anchors[(first+side)&1u];
            for(unsigned variant=0;variant<2;variant++){
                unsigned choice=type^variant;
                bool supported=choice==0?(p->biome==0 && p->style==1):p->style!=1;
                if(!supported)continue;
                if(scenery_room(g,at,choice,x)){
                    p->scenery=(uint8_t)choice;p->scenery_x=(int16_t)x;return;
                }
            }
        }
    }
    if(p->style==3)for(unsigned side=0;side<2;side++){
        int x=anchors[(first+side)&1u];
        if(scenery_room(g,at,INK_SCENERY_ROADSIDE,x)){
            p->scenery=INK_SCENERY_ROADSIDE;p->scenery_x=(int16_t)x;return;
        }
    }
}
static void platform_new(InkGame *g,unsigned at,int left) {
    uint32_t r=next(&g->world_rng);
    bool fight=g->generated && !g->next_encounter_gap && g->nencounter<INK_ENCOUNTERS;
    if(fight)g->next_encounter_gap=(uint8_t)(1+(r>>18)%3);
    else if(g->next_encounter_gap)g->next_encounter_gap--;
    int length=fight?226+(int)(r%49):104+(int)(r%61);
    int prev=at?g->p[at-1].y:105;
    int y=limit(prev+(int)((r>>7)%15)-7,90,109);
    InkPlatform p={0};
    p.left=(int16_t)left;p.right=(int16_t)(left+length);p.y=(int16_t)y;
    p.style=(uint8_t)((r>>12)%4);p.id=g->generated++;
    p.biome=(uint8_t)(((g->world_origin+(unsigned)left)/3200)%4);
    p.decor_seed=mix(g->seed^p.id*UINT32_C(0x9e3779b9));g->p[at]=p;
    scenery_new(g,at);
    if(fight)encounter_new(g,at);
    else if((r>>23)%3==0)coin_add(g,at,left+length/2,1+(r>>25)%2);
}
static void optional_new(InkGame *g,unsigned ground) {
    const InkPlatform p=g->p[ground];
    if(g->nplatform>=INK_PLATFORMS || p.right-p.left<110)return;
    /* Side paths live on quiet ground, outside the fight composition. */
    for(unsigned i=0;i<g->nencounter;i++)if(g->encounters[i].platform==ground)return;
    if((p.decor_seed>>11)%3!=0)return;
    unsigned n=g->nplatform++;
    InkPlatform q={0};q.left=p.left+31;q.right=p.left+83;q.y=p.y-24;
    q.style=1;q.biome=p.biome;q.scenery=INK_SCENERY_NONE;q.id=p.id|UINT32_C(0x80000000);
    q.decor_seed=mix(p.decor_seed^UINT32_C(0x11f22395));g->p[n]=q;
    calculate_links(g);
    if(route(g,ground,n)<0 || route(g,n,ground)<0){
        --g->nplatform;memset(&g->p[n],0,sizeof(g->p[n]));calculate_links(g);
    }else{
        coin_add(g,n,q.left+16,3);coin_add(g,n,q.right-12,2);
    }
}
static bool prop_room(const InkGame *g,unsigned at,unsigned type,int x) {
    const InkPlatform *p=&g->p[at];int half=prop_size(type)/2;
    if(p->style==1 || x<p->left+half+INK_SCENERY_MARGIN || x>p->right-half-INK_SCENERY_MARGIN)return false;
    for(unsigned i=0;i<g->nplatform;i++){
        const InkPlatform *q=&g->p[i];
        if(q->scenery!=INK_SCENERY_NONE && abs(x-q->scenery_x)<half+INK_SCENERY_WIDTH/2+18)return false;
        /* Keep new silhouettes away from optional raised decks. Their trunks
           and canopies should not be cut by an unrelated platform. */
        if(i>=INK_MAIN && x+half>=q->left && x-half<=q->right)return false;
    }
    for(unsigned i=0;i<g->nprops;i++){
        const InkProp *o=&g->props[i];int gap=abs(x-o->x);
        if(o->platform==at || gap<half+prop_size(o->type)/2+18 ||
           (o->type==type && gap<INK_PROP_REPEAT_GAP))return false;
    }
    return true;
}
static bool prop_solid_safe(InkGame *g) {
    const InkProp *o=&g->props[g->nprops-1];
    int run=o->half_width+HERO_HALF+HOP_RUN;
    if(!arc_safe(g,o->platform,o->platform,o->x-run,o->x+run,HOP_TICKS,o->height+13,true) ||
       !arc_safe(g,o->platform,o->platform,o->x+run,o->x-run,HOP_TICKS,o->height+13,true))return false;
    /* Every old graph edge remains legal. A low object cannot silently eat an
       incoming landing or a takeoff point used to reach an optional path. */
    for(unsigned a=0;a<g->nplatform;a++)for(unsigned b=0;b<g->nplatform;b++){
        const InkLink *e=&g->links[a][b];
        if(e->ok && !safe(g,a,b,e->from,e->to))return false;
    }
    return true;
}
static void props_new(InkGame *g,unsigned at) {
    const InkPlatform *p=&g->p[at];uint32_t r=mix(p->decor_seed^UINT32_C(0x48b1097d));
    if(g->nprops>=INK_PROPS || p->style==1 || (r&3u)==0)return;
    bool quiet=true;
    for(unsigned i=0;i<g->nencounter;i++)if(g->encounters[i].platform==at)quiet=false;
    unsigned type=(r>>4)%INK_PROP_TYPES;
    /* Reeds dominate bamboo stretches; sparse plum silhouettes prefer the
       rain and frost palette. Variant selection does not consume world RNG. */
    if(p->biome==1 && type<4)type=14+(r>>10)%4;
    if(p->biome==2 && type<4)type=8+(r>>10)%6;
    bool solid=quiet && p->id>0 && (r>>20)%5<3;
    if(solid)type=4+(r>>9)%10;
    int candidates[3]={(p->left+p->right)/2,p->left+prop_size(type)/2+INK_SCENERY_MARGIN,
                       p->right-prop_size(type)/2-INK_SCENERY_MARGIN};
    for(unsigned attempt=0;attempt<(solid?1u:3u);attempt++){
        int x=candidates[attempt];if(!prop_room(g,at,type,x))continue;
        InkProp o={.x=(int16_t)x,.platform=(uint8_t)at,.type=(uint8_t)type,.solid=(uint8_t)solid};
        if(solid){
            /* Dimensions follow the compiled art: stumps span 34-36 pixels
               and stand 8-11px high; rock bodies span 21-24px and stand5-7px. */
            static const uint8_t widths[10]={17,17,18,18,12,11,11,12,11,11};
            static const uint8_t heights[10]={12,10,12,9,8,8,8,7,8,6};
            o.half_width=widths[type-4];o.height=heights[type-4];
        }
        g->props[g->nprops++]=o;
        if(solid && !prop_solid_safe(g)){
            memset(&g->props[--g->nprops],0,sizeof(g->props[0]));return;
        }
        if(solid)for(unsigned i=0;i<INK_LOOT;i++){
            InkLoot *c=&g->loot[i];
            if(c->value && c->p==at && abs(c->x-x)<=o.half_width+HERO_HALF+10)
                c->x=(int16_t)(x+o.half_width+HERO_HALF+15);
        }
        return;
    }
}
static void world_make(InkGame *g) {
    g->layout_seed=mix(g->seed);g->world_rng=mix(g->seed^UINT32_C(0x5b94d20f));
    g->rhythm_rng=mix(g->seed^UINT32_C(0xa8db79f3));
    g->beat_at=130+next(&g->rhythm_rng)%70;g->detour=-1;
    g->nplatform=INK_MAIN;g->next_encounter_gap=1;g->last_grammar=255;
    g->boss_gap=(uint8_t)(5+next(&g->world_rng)%5);
    int x=0;
    for(unsigned i=0;i<INK_MAIN;i++){
        platform_new(g,i,x);x=g->p[i].right+28+(int)(next(&g->world_rng)%17);
    }
    calculate_links(g);
    for(unsigned i=1;i<INK_MAIN && g->nplatform<INK_PLATFORMS;i++)optional_new(g,i);
    for(unsigned i=0;i<INK_MAIN;i++)props_new(g,i);
    g->x=23;g->y=g->p[0].y;g->on=g->air=g->camera=0;
    g->face=g->look_dir=1;g->hp=INK_HP;g->invuln=24;
    g->phase=INK_ENTER;g->phase_ticks=INK_ENTER_TICKS;
    g->target=g->attack_target=-1;g->ai_state=INK_AI_TRAVEL;g->distance=23;
}
void ink_init(InkGame *g,uint32_t seed,uint32_t bank) {
    /* This object is a play session. Power loss intentionally starts afresh. */
    (void)bank;memset(g,0,sizeof(*g));g->seed=seed;g->scene=1;world_make(g);
}
static void stream_world(InkGame *g) {
    if(g->p[0].right>=g->camera-56 || g->on==0 || (g->air && g->dest==0))return;
    for(unsigned i=0;i<g->nenemy;i++)if(g->enemy[i].platform==0 && (g->enemy[i].hp || g->enemy[i].death))return;
    if(g->nencounter && g->encounters[0].platform==0 && !g->encounters[0].cleared)return;
    int8_t map[INK_PLATFORMS];memset(map,-1,sizeof(map));
    for(unsigned i=1;i<INK_MAIN;i++)map[i]=(int8_t)(i-1);
    unsigned n=INK_MAIN;
    for(unsigned i=INK_MAIN;i<g->nplatform;i++){
        if(g->p[i].right>=g->p[1].left)map[i]=(int8_t)n++;
        else if(g->on==i || (g->air && g->dest==i))return;
    }
    int shift=g->p[1].left;
    /* Compact old encounter/enemy prefixes only after they are retired. */
    if(g->nencounter && g->encounters[0].platform==0){
        unsigned removed=g->encounters[0].count;
        memmove(g->enemy,g->enemy+removed,(g->nenemy-removed)*sizeof(g->enemy[0]));
        g->nenemy-=(uint8_t)removed;memset(g->enemy+g->nenemy,0,removed*sizeof(g->enemy[0]));
        for(unsigned i=0;i<g->nenemy;i++)g->enemy[i].encounter--;
        g->target=g->target>=(int)removed?(int8_t)(g->target-(int)removed):-1;
        g->attack_target=g->attack_target>=(int)removed?(int8_t)(g->attack_target-(int)removed):-1;
        memmove(g->encounters,g->encounters+1,(g->nencounter-1)*sizeof(g->encounters[0]));
        --g->nencounter;memset(g->encounters+g->nencounter,0,sizeof(g->encounters[0]));
        for(unsigned i=0;i<g->nencounter;i++)g->encounters[i].first-=(uint8_t)removed;
        if(g->encounter)g->encounter--;
    }
    for(unsigned i=1;i<g->nplatform;i++)if(map[i]>=0){
        InkPlatform p=g->p[i];p.left-=shift;p.right-=shift;
        if(p.scenery!=INK_SCENERY_NONE)p.scenery_x-=shift;
        g->p[(unsigned)map[i]]=p;
    }
    for(unsigned i=n;i<INK_PLATFORMS;i++)memset(&g->p[i],0,sizeof(g->p[i]));
    g->nplatform=(uint8_t)n;
    g->on=(uint8_t)map[g->on];if(g->air || g->hop_prepare || g->hop_land)g->dest=(uint8_t)map[g->dest];
    g->edge_dest=map[g->edge_dest]>=0?(uint8_t)map[g->edge_dest]:g->on;
    if(g->detour>=0)g->detour=map[(unsigned)g->detour];
    g->x-=shift;g->camera-=shift;g->jump_x-=shift;g->jump_end-=shift;
    for(unsigned i=0;i<g->nenemy;i++){
        InkEnemy *e=&g->enemy[i];e->platform=(uint8_t)map[e->platform];
        e->x-=shift;e->home-=shift;e->entry_x-=shift;e->entry_anchor-=shift;
    }
    for(unsigned i=0;i<g->nencounter;i++){
        InkEncounter *c=&g->encounters[i];c->platform=(uint8_t)map[c->platform];c->trigger-=shift;
    }
    for(unsigned i=0;i<INK_LOOT;i++){
        InkLoot *c=&g->loot[i];if(!c->value)continue;
        if(map[c->p]<0)memset(c,0,sizeof(*c));
        else{c->p=(uint8_t)map[c->p];c->x-=shift;}
    }
    unsigned kept=0;
    for(unsigned i=0;i<g->nprops;i++){
        InkProp o=g->props[i];if(map[o.platform]<0)continue;
        o.platform=(uint8_t)map[o.platform];o.x-=shift;g->props[kept++]=o;
    }
    memset(g->props+kept,0,(INK_PROPS-kept)*sizeof(g->props[0]));g->nprops=(uint8_t)kept;
    g->world_origin+=(unsigned)shift;g->rolls++;g->scene=g->rolls+1;
    int left=g->p[INK_MAIN-2].right+28+(int)(next(&g->world_rng)%17);
    platform_new(g,INK_MAIN-1,left);calculate_links(g);optional_new(g,INK_MAIN-1);props_new(g,INK_MAIN-1);
}
static void takeoff(InkGame *g,unsigned to) {
    InkLink e=g->links[g->on][to];
    g->jump_x=g->x; g->jump_y=g->y; g->jump_end=e.to;
    g->face=(int8_t)sign(e.to-g->x); g->air=1; g->dest=(uint8_t)to;
    g->duration=JUMP;g->jump_arc=ARC;g->hop=g->hop_prepare=g->hop_land=0;g->edge_wait=0;
}
static int walk_limit(const InkGame *g,unsigned platform,int x,int wanted) {
    int dir=sign(wanted-x);
    for(unsigned i=0;i<g->nprops;i++){
        const InkProp *o=&g->props[i];if(!o->solid || o->platform!=platform)continue;
        int left=o->x-o->half_width-HERO_HALF-1,right=o->x+o->half_width+HERO_HALF+1;
        if(dir>0 && x<o->x && wanted>left)wanted=left;
        if(dir<0 && x>o->x && wanted<right)wanted=right;
    }
    return wanted;
}
static void move_toward(InkGame *g,int target,int speed) {
    int dx=target-g->x;
    if (dx) {
        g->face=(int8_t)sign(dx);
        int old=g->x;g->x=(int16_t)walk_limit(g,g->on,g->x,g->x+limit(dx,-speed,speed));
        g->moving=g->x!=old;
    }
}
static int blocking_prop(const InkGame *g,int target) {
    int dir=sign(target-g->x),best=INT_MAX,found=-1;
    for(unsigned i=0;i<g->nprops;i++){
        const InkProp *o=&g->props[i];if(!o->solid || o->platform!=g->on)continue;
        int distance=dir*(o->x-g->x);
        if(distance<=0 || distance>best)continue;
        if(dir*(target-o->x)<-o->half_width-HERO_HALF)continue;
        found=(int)i;best=distance;
    }
    return found;
}
static bool begin_hop(InkGame *g,unsigned index,int dir) {
    const InkProp *o=&g->props[index];
    int end=o->x+dir*(o->half_width+HERO_HALF+HOP_RUN),arc=o->height+13;
    if(!arc_safe(g,g->on,g->on,g->x,end,HOP_TICKS,arc,true))return false;
    g->jump_x=g->x;g->jump_y=g->y;g->jump_end=(int16_t)end;
    g->dest=g->on;g->duration=HOP_TICKS;g->jump_arc=(uint8_t)arc;
    g->hop=1;g->hop_prepare=HOP_READY;g->hop_land=0;g->face=(int8_t)dir;
    g->edge_wait=g->pause=g->pose=0;g->ai_state=INK_AI_TRAVEL;
    g->hops++;if(dir<0)g->hops_left++;else g->hops_right++;
    return true;
}
static void local_move(InkGame *g,int target,int speed) {
    int at=blocking_prop(g,target);
    if(at<0){move_toward(g,target,speed);return;}
    const InkProp *o=&g->props[at];int dir=sign(target-g->x);
    int start=o->x-dir*(o->half_width+HERO_HALF+HOP_RUN);
    if(dir*(start-g->x)>0)move_toward(g,start,speed);
    if(dir*(start-g->x)<=0)begin_hop(g,(unsigned)at,dir);
}
static void defeat(InkGame *g,InkEnemy *e) {
    if (!e->hp) return;
    e->hp=0; e->flash=7; e->death=22; e->mode=INK_STAGGER; g->kills++;
    if (g->spirit<INK_SPIRIT) g->spirit=(uint8_t)lo(INK_SPIRIT,g->spirit+(e->kind==INK_COMMON?13:27));
    coin_add(g,e->platform,e->x,e->kind==INK_BOSS?9:e->kind==INK_ELITE?4:2);
}
static void hurt(InkGame *g,InkEnemy *e,unsigned damage,bool interrupt) {
    if (e->hp<=damage) defeat(g,e);
    else {
        e->hp-=(uint8_t)damage; e->flash=7;
        if(interrupt || (e->role==INK_BLADE && e->kind==INK_COMMON && e->mode!=INK_ACTIVE)){
            e->mode=INK_STAGGER; e->timer=11;
        }
    }
}
static void burst(InkGame *g) {
    g->spirit=0; g->bursts++; g->flash=24; g->invuln=28; g->shake=9; g->hitstop=4;
    for (unsigned i=0;i<g->nenemy;i++) {
        InkEnemy *e=&g->enemy[i];
        if (!e->hp || e->stage==INK_HIDDEN || e->encounter!=g->encounter) continue;
        if (e->kind==INK_COMMON) defeat(g,e);
        else { hurt(g,e,3,true); e->mode=INK_RECOVER; e->timer=38; }
    }
    g->spirit=0;
}
static int input(InkGame *g,unsigned b) {
    const unsigned rise=b&~g->previous; g->previous=(uint8_t)b;
    if (b==3) {
        if (!g->combo && g->spirit==INK_SPIRIT && g->phase==INK_PLAY) burst(g);
        g->combo=1; g->pending=g->grace=0; g->last_tap=0; g->manual=TAKEOVER;
        return 0;
    }
    if (g->combo) { if(b==0) g->combo=0; return 0; }
    if (rise) { g->pending=(uint8_t)rise; g->grace=CHORD_GRACE; }
    if (g->grace && --g->grace==0) {
        int key=g->pending==INK_RIGHT?1:-1;
        g->pending=0; g->manual=TAKEOVER;
        bool twice=g->last_tap==key && g->tick-g->last_tap_tick<=TAP_TICKS;
        g->last_tap=(int8_t)(twice?0:key); g->last_tap_tick=g->tick;
        return twice?2*key:0;
    }
    return 0;
}
static void navigate(InkGame *g,unsigned target,int end) {
    int speed=g->encounter_state==INK_FIGHT?2:1;
    if(g->on==target){ g->edge_wait=0; local_move(g,end,speed); return; }
    int dest=route(g,g->on,target);
    /* A disconnected graph is an invariant failure, never an invisible teleport. */
    if (dest<0) { g->falls++; return; }
    int from=g->links[g->on][dest].from;
    local_move(g,from,speed);
    if(g->hop_prepare)return;
    if (g->x==from) {
        if (g->edge_dest!=(uint8_t)dest) { g->edge_wait=0; g->edge_dest=(uint8_t)dest; }
        if (++g->edge_wait>=6) takeoff(g,(unsigned)dest);
    } else g->edge_wait=0;
}
static bool active_enemy(const InkGame *g,const InkEnemy *e) {
    return e->hp && e->encounter==g->encounter && e->stage==INK_ENGAGED;
}
int ink_enemy_reach(const InkEnemy *e) {
    return e->role==INK_HEAVY?(e->phase%3==1?35:27):e->role==INK_SPEAR?29:20;
}
static int target_enemy(InkGame *g) {
    int target=-1,best=INT_MAX;
    for(unsigned i=0;i<g->nenemy;i++){
        const InkEnemy *e=&g->enemy[i];
        if(!active_enemy(g,e)) continue;
        int d=abs(e->x-g->x),score=d+(e->platform==g->on?0:180);
        if(e->platform==g->on && e->x>=g->x)score-=8;
        if(e->platform==g->on && e->x<g->x && d<13)score-=14;
        if(e->mode==INK_WINDUP && e->timer<=10 && d<=ink_enemy_reach(e)+4) score-=34;
        if((int)i==g->target && g->target_hold) score-=23;
        if(e->mode==INK_STAGGER || e->mode==INK_RECOVER) score-=7;
        if(score<best){best=score;target=(int)i;}
    }
    if(target!=g->target){
        g->target=(int8_t)target; g->target_hold=25;
        bool back=target>=0 && g->enemy[target].x<g->x-24;
        if(back) g->rear_returns++;
        g->backtracking=(uint8_t)back;
    }
    return target;
}
static void arrive_one(InkGame *g,InkEnemy *e) {
    const InkPlatform *p=&g->p[e->platform];
    int anchor=limit(g->x,p->left+64,p->right-64);
    e->entry_anchor=(int16_t)anchor;
    /* Reserve an actual side of the arena. Arrival arcs never cross their anchor. */
    e->home=(int16_t)(e->entry==INK_FROM_LEFT?anchor-52:anchor+63);
    e->entry_x=(int16_t)(e->entry==INK_FROM_LEFT?lo(g->camera-18,e->home-28):hi(g->camera+INK_W+18,e->home+28));
    e->x=e->entry_x; e->stage=INK_ARRIVING; e->flight=0;
    e->face=(int8_t)sign(e->home-e->entry_x);
    if(e->entry==INK_FROM_LEFT) g->side_left++; else g->side_right++;
}
static void director(InkGame *g) {
    if(g->encounter>=g->nencounter) return;
    InkEncounter *c=&g->encounters[g->encounter];
    if(g->encounter_state==INK_QUIET){
        if(!g->air && g->x>=c->trigger && g->on<INK_MAIN && g->on>=c->platform){
            g->encounter_state=INK_CUE; g->encounter_ticks=30; g->encounter_clock=0;
            g->pause=g->pose=0; g->cue_side=0;
            for(unsigned i=c->first;i<c->first+c->count;i++){
                if(g->enemy[i].entry==INK_FROM_LEFT) g->cue_side|=1;
                if(g->enemy[i].entry==INK_FROM_RIGHT) g->cue_side|=2;
            }
        }
        return;
    }
    if(g->encounter_state==INK_CUE){
        if(g->encounter_ticks && --g->encounter_ticks==0) g->encounter_state=INK_FIGHT;
        return;
    }
    if(g->encounter_state==INK_AFTERMATH){
        if(g->encounter_ticks && --g->encounter_ticks==0){
            c->cleared=1; g->encounter++; g->encounters_cleared++;
            g->encounter_state=INK_QUIET; g->cue_side=0;
            g->hp=(uint8_t)lo(INK_HP,g->hp+1);
            g->beat_at=g->tick+85+next(&g->rhythm_rng)%80;
            g->target=-1; g->backtracking=0;
        }
        return;
    }
    bool remaining=false;
    for(unsigned i=c->first;i<c->first+c->count;i++){
        InkEnemy *e=&g->enemy[i];
        if(!e->hp) continue;
        remaining=true;
        if(e->stage==INK_HIDDEN && g->encounter_clock>=e->delay) arrive_one(g,e);
        else if(e->stage==INK_ARRIVING){
            unsigned t=++e->flight;
            e->x=(int16_t)(e->entry_x+(e->home-e->entry_x)*(int)t/INK_ENTRY_TICKS);
            if(t>=INK_ENTRY_TICKS){e->stage=INK_ENGAGED;e->mode=INK_RECOVER;e->timer=13;}
        }
    }
    if(g->encounter_clock<UINT16_MAX) g->encounter_clock++;
    if(!remaining){
        g->encounter_state=INK_AFTERMATH; g->encounter_ticks=48;
        g->pause=22; g->pose=2; g->ai_state=INK_AI_BREATHE;
        g->target=-1; g->attack_target=-1;
    }
}
static void begin_attack(InkGame *g,int target) {
    InkEnemy *e=&g->enemy[target];
    g->face=(int8_t)(e->x==g->x?g->face:sign(e->x-g->x));
    g->action=g->counter?INK_ACT_COUNTER:g->chain==2?INK_ACT_FINISH:g->chain==1?INK_ACT_RETURN:INK_ACT_CUT;
    static const uint8_t total[]={0,19,18,27,16,12};
    g->action_total=g->action_ticks=total[g->action];
    g->attack=g->action_ticks; g->attack_target=(int8_t)target; g->attack_hit=0;
    g->counter=0; g->pause=g->pose=0; g->ai_state=INK_AI_STRIKE;
    if(g->action==INK_ACT_FINISH){g->chain=0;g->finishers++;}else g->chain=(uint8_t)((g->chain+1)%3);
    g->chain_timer=62;
}
static void action_step(InkGame *g) {
    if(!g->action_ticks){g->action=INK_ACT_NONE;g->attack=0;return;}
    unsigned elapsed=g->action_total-g->action_ticks;
    if(g->action==INK_ACT_EVADE){
        if(elapsed<8){
            const InkPlatform *p=&g->p[g->on];
            int old=g->x;
            int wanted=limit(g->x+3*g->dodge_dir,p->left+MARGIN,p->right-MARGIN);
            g->x=(int16_t)walk_limit(g,g->on,g->x,wanted);
            g->moving=g->x!=old;
        }
    } else {
        static const uint8_t impact[]={0,6,5,10,3};
        if(!g->attack_hit && elapsed>=impact[g->action]){
            g->attack_hit=1;
            bool strong=g->action==INK_ACT_FINISH || g->action==INK_ACT_COUNTER;
            int reach=strong?27:22;
            unsigned hit=0;
            for(unsigned k=0;k<g->nenemy;k++){
                unsigned i=(g->attack_target>=0 && k==0)?(unsigned)g->attack_target:
                           (g->attack_target>=0 && k<=(unsigned)g->attack_target)?k-1:k;
                InkEnemy *e=&g->enemy[i];
                if(!active_enemy(g,e) || e->platform!=g->on) continue;
                int dx=e->x-g->x;
                if(abs(dx)>reach || (abs(dx)>3 && sign(dx)!=g->face)) continue;
                hurt(g,e,strong?2:1,strong); hit++;
                if(g->action!=INK_ACT_FINISH) break;
            }
            if(hit){g->hitstop=strong?4:2;g->shake=strong?7:3;g->impacts+=hit;}
        }
    }
    if(--g->action_ticks==0){
        g->action=INK_ACT_NONE;g->attack=0;g->attack_cd=4;
    } else g->attack=g->action==INK_ACT_EVADE?0:g->action_ticks;
}
static void hero_damage(InkGame *g,const InkEnemy *e,unsigned damage,bool manual) {
    int dx=e->x-g->x;
    bool front=abs(dx)<=3 || sign(dx)==g->face;
    bool guard=!manual && front && g->guard && g->action==INK_ACT_NONE;
    if(guard && !(e->role==INK_HEAVY && e->phase%3==1)){
        g->parry=11; g->counter=38; g->invuln=9; g->parries++;
        g->shake=3;g->hitstop=2;
    } else {
        g->hp=(uint8_t)hi(0,g->hp-(int)damage);g->invuln=34;g->damage=13;g->shake=6;
        g->action=g->action_ticks=g->attack=0;g->chain=0;g->chain_timer=0;
    }
}
static void enemies_step(InkGame *g,bool manual) {
    if(g->encounter_state!=INK_FIGHT) return;
    unsigned committed=0;
    for(unsigned i=0;i<g->nenemy;i++) if(active_enemy(g,&g->enemy[i]) &&
       (g->enemy[i].mode==INK_WINDUP || g->enemy[i].mode==INK_ACTIVE)) committed++;
    for(unsigned i=0;i<g->nenemy;i++){
        InkEnemy *e=&g->enemy[i];
        if(!active_enemy(g,e) || e->platform!=g->on) continue;
        int dx=g->x-e->x,d=abs(dx),range=ink_enemy_reach(e);
        if(e->mode==INK_WINDUP){
            /* Attack direction is committed at tell start, including heavy sweeps. */
            if(e->timer && --e->timer==0){
                e->mode=INK_ACTIVE;e->timer=5;
                bool facing=d<=3 || sign(dx)==e->face;
                if(!g->air && !g->invuln && d<=range && facing)
                    hero_damage(g,e,e->kind==INK_BOSS && e->phase%3==1?2:1,manual);
            }
        } else if(e->mode==INK_ACTIVE){
            if(e->timer && --e->timer==0){e->mode=INK_RECOVER;e->timer=e->role==INK_HEAVY?35:25;e->phase++;}
        } else if(e->mode==INK_RECOVER || e->mode==INK_STAGGER){
            if(e->timer && --e->timer==0) e->mode=INK_READY;
        } else {
            e->face=(int8_t)(dx?sign(dx):e->face);
            if(d<=range && committed<2 && !g->air){
                e->mode=INK_WINDUP;
                e->windup_total=e->role==INK_HEAVY?(e->phase%3==1?39:28):e->role==INK_SPEAR?27:e->role==INK_SKIRMISHER?22:25;
                e->timer=e->windup_total;committed++;
            } else if((g->tick+i)%3==0 && d>range){
                /* Holds a place in the composition; the hero must close distance.
                   Rear arrivals cannot slide through the hero to a front slot. */
                int leash=e->role==INK_SPEAR?8:e->role==INK_SKIRMISHER?15:25;
                const InkPlatform *p=&g->p[e->platform];
                int left=hi(p->left+10,e->home-leash),right=lo(p->right-10,e->home+leash);
                int wanted=walk_limit(g,e->platform,e->x,limit(e->x+e->face,left,right));
                bool crowded=false;
                for(unsigned j=0;j<g->nenemy;j++){
                    const InkEnemy *other=&g->enemy[j];
                    if(i!=j && active_enemy(g,other) && other->platform==e->platform && abs(other->x-wanted)<12) crowded=true;
                }
                if(!crowded && wanted!=e->x){e->x=(int16_t)wanted;e->stride=4;e->gait_phase=(uint8_t)((e->gait_phase+1)%INK_GAIT_PIXELS);}
            }
        }
    }
}
static bool defend(InkGame *g,bool manual) {
    if(manual || g->action!=INK_ACT_NONE) return false;
    int threat=-1,time=256;
    for(unsigned i=0;i<g->nenemy;i++){
        const InkEnemy *e=&g->enemy[i];
        if(!active_enemy(g,e) || e->platform!=g->on || e->mode!=INK_WINDUP) continue;
        int d=abs(e->x-g->x);
        if(d<=ink_enemy_reach(e)+3 && e->timer<time){threat=(int)i;time=e->timer;}
    }
    if(threat<0 || time>12) return false;
    const InkEnemy *e=&g->enemy[threat];
    g->face=(int8_t)(e->x==g->x?g->face:sign(e->x-g->x));
    if(e->role==INK_HEAVY && !g->evade_cd){
        g->action=INK_ACT_EVADE;g->action_ticks=g->action_total=12;
        g->dodge_dir=(int8_t)-g->face;g->evade_cd=48;g->evades++;
        g->ai_state=INK_AI_EVADE;g->pause=g->pose=0;
        return true;
    }
    if(time<=7){g->guard=3;g->ai_state=INK_AI_GUARD;return true;}
    return false;
}
static void fight_walk(InkGame *g,int target,bool manual) {
    if(g->action!=INK_ACT_NONE) return;
    if(defend(g,manual)) return;
    if(target<0){g->ai_state=INK_AI_ASSESS;return;}
    const InkEnemy *e=&g->enemy[target];
    int d=abs(e->x-g->x);
    if(e->platform==g->on && d<=21){
        if(!g->attack_cd && (!manual || d<=3 || sign(e->x-g->x)==g->face)) begin_attack(g,target);
    } else if(!manual){g->ai_state=INK_AI_APPROACH;navigate(g,e->platform,e->x);}
}
static void travel(InkGame *g) {
    unsigned platform=INK_MAIN-1;
    int end=g->p[platform].right-MARGIN;
    if(g->encounter<g->nencounter){
        platform=g->encounters[g->encounter].platform;
        end=g->encounters[g->encounter].trigger;
    }
    g->ai_state=INK_AI_TRAVEL;navigate(g,platform,end);
}
static void rhythm(InkGame *g) {
    if(g->pause){
        g->ai_state=g->pose==3?INK_AI_LOOT:g->pose==2?INK_AI_BREATHE:INK_AI_LISTEN;
        if(--g->pause==0)g->pose=0;
        return;
    }
    int coin=-1,best=INT_MAX;
    for(unsigned i=0;i<INK_LOOT;i++){
        const InkLoot *c=&g->loot[i];if(!c->value)continue;
        int d=abs(c->x-g->x);
        int w=c->p==g->on?d:(c->p>=INK_MAIN && g->detour==c->p)?d+130:INT_MAX;
        if(w<best && (d<42 || (c->p>=INK_MAIN && g->detour==c->p))){coin=(int)i;best=w;}
    }
    if(g->encounter_state==INK_QUIET && (int32_t)(g->tick-g->beat_at)>=0){
        uint32_t r=next(&g->rhythm_rng);g->beat_at=g->tick+160+r%170;
        if((r&7)<3){
            g->pause=(uint8_t)(14+(r>>7)%20);g->pose=(r&8)?1:2;
            if(g->pose==1 && (r&16))g->face=-g->face;
            g->pauses++;return;
        }
        if(g->detour<0 && (r&16)){
            for(unsigned i=INK_MAIN;i<g->nplatform;i++){
                int center=(g->p[i].left+g->p[i].right)/2;
                if(abs(center-g->x)<85){
                    for(unsigned j=0;j<INK_LOOT;j++) if(g->loot[j].value && g->loot[j].p==i){g->detour=(int8_t)i;break;}
                }
            }
        }
    }
    if(coin>=0){const InkLoot *c=&g->loot[coin];g->ai_state=INK_AI_LOOT;navigate(g,c->p,c->x);return;}
    if(g->detour>=0){
        bool has=false;for(unsigned i=0;i<INK_LOOT;i++)has|=g->loot[i].value && g->loot[i].p==g->detour;
        if(!has)g->detour=-1;
    }
    if(g->encounter_state==INK_AFTERMATH){g->ai_state=INK_AI_BREATHE;return;}
    travel(g);
}
static void manual_walk(InkGame *g,unsigned b,int tap) {
    g->edge_wait=0;int key=b==INK_RIGHT?1:b==INK_LEFT?-1:0;
    if(tap){
        int dir=sign(tap),best=23,to=-1;
        int obstacle=blocking_prop(g,g->x+dir*REACH);
        if(obstacle>=0){
            const InkProp *o=&g->props[obstacle];
            if(abs(o->x-g->x)<=o->half_width+HERO_HALF+HOP_RUN+4 && begin_hop(g,(unsigned)obstacle,dir))return;
        }
        for(unsigned i=0;i<g->nplatform;i++){
            InkLink l=g->links[g->on][i];int d=abs(l.from-g->x);
            if(l.ok && d<best && sign(l.to-l.from)==dir && safe(g,g->on,i,g->x,l.to)){to=(int)i;best=d;}
        }
        if(to>=0){takeoff(g,(unsigned)to);return;}
    }
    if(key){
        const InkPlatform p=g->p[g->on];g->face=(int8_t)key;
        int old=g->x,wanted=limit(g->x+2*key,p.left+MARGIN,p.right-MARGIN);
        g->x=(int16_t)walk_limit(g,g->on,g->x,wanted);g->moving=g->x!=old;
    }
}
static void pickup(InkGame *g,bool manual) {
    /* Loot is a deliberate aftermath beat, never a combat interruption. */
    if(g->encounter_state==INK_FIGHT || g->encounter_state==INK_CUE || g->action!=INK_ACT_NONE) return;
    for(unsigned i=0;i<INK_LOOT;i++){
        InkLoot *c=&g->loot[i];
        if(c->value && c->p==g->on && abs(g->x-c->x)<=10){
            g->coins=(UINT32_MAX-g->coins<c->value)?UINT32_MAX:g->coins+c->value;
            if(!g->popup)g->delta=0;
            g->delta=(uint8_t)lo(99,g->delta+c->value);g->popup=36;c->value=0;g->pickups++;
            if(!manual){g->pause=10;g->pose=3;g->ai_state=INK_AI_LOOT;}
        }
    }
}
static void camera_step(InkGame *g) {
    /* Keep directional look-ahead through a pause; a listening head-turn alone
       should not swing the camera. Fight framing still includes both sides. */
    int want=g->x-(g->look_dir<0?142:98);
    if((g->encounter_state==INK_FIGHT || g->encounter_state==INK_CUE) && g->encounter<g->nencounter){
        int left=g->x,right=g->x;
        for(unsigned i=0;i<g->nenemy;i++){
            const InkEnemy *e=&g->enemy[i];
            if(!e->hp || e->encounter!=g->encounter || e->stage==INK_HIDDEN)continue;
            int ex=e->stage==INK_ARRIVING?e->home:e->x;
            if(abs(ex-g->x)<160){left=lo(left,ex);right=hi(right,ex);}
        }
        want=(left+right)/2-INK_W/2;
    }
    want=limit(want,0,g->p[INK_MAIN-1].right-INK_W+14);
    g->camera+=(int16_t)limit(want-g->camera,-3,3);
}
void ink_step(InkGame *g,unsigned buttons) {
    int old_x=g->x;bool was_air=g->air!=0;
    g->tick++;g->moving=0;g->gait_speed=0;
    if(g->manual)g->manual--;
    if(g->flash)g->flash--;
    if(g->damage)g->damage--;
    if(g->popup)g->popup--;
    if(g->shake)g->shake--;
    if(g->parry)g->parry--;
    int tap=input(g,buttons&3);
    if((buttons&3) && !g->grace && !g->combo)g->manual=TAKEOVER;
    if(g->phase!=INK_PLAY){
        if(g->phase_ticks && --g->phase_ticks==0){
            if(g->phase==INK_REST){
                g->hp=INK_HP;g->invuln=90;g->phase=INK_PLAY;
                g->action=g->action_ticks=g->attack=0;
            } else g->phase=INK_PLAY;
        }
        return;
    }
    if(g->hitstop){g->hitstop--;return;}
    if(g->invuln)g->invuln--;
    if(g->attack_cd)g->attack_cd--;
    if(g->guard)g->guard--;
    if(g->target_hold)g->target_hold--;
    if(g->counter)g->counter--;
    if(g->evade_cd)g->evade_cd--;
    if(g->chain_timer && --g->chain_timer==0)g->chain=0;
    for(unsigned i=0;i<g->nenemy;i++){
        if(g->enemy[i].flash)g->enemy[i].flash--;
        if(g->enemy[i].death)g->enemy[i].death--;
        if(g->enemy[i].stride)g->enemy[i].stride--;
    }
    director(g);
    bool manual=g->manual || buttons || g->combo || g->grace;
    if(g->air){
        int t=g->air;g->x=(int16_t)path_x(g->jump_x,g->jump_end,t,g->duration,g->hop!=0);
        g->y=(int16_t)path_y(g->jump_y,g->p[g->dest].y,t,g->duration,g->jump_arc);
        if(t==g->duration){g->on=g->dest;g->air=0;if(g->hop)g->hop_land=HOP_RECOVER;}else g->air++;
        g->ai_state=INK_AI_TRAVEL;
    } else if(g->hop_prepare){
        if(--g->hop_prepare==0)g->air=1;
        g->ai_state=INK_AI_TRAVEL;
    } else if(g->hop_land){
        if(--g->hop_land==0)g->hop=0;
        g->ai_state=INK_AI_TRAVEL;
    } else {
        action_step(g);
        if(g->action!=INK_ACT_NONE){g->ai_state=g->action==INK_ACT_EVADE?INK_AI_EVADE:INK_AI_STRIKE;}
        else if(manual){
            g->pause=g->pose=0;
            if(!g->grace && !g->combo)manual_walk(g,buttons&3,tap);
            if(!g->air && !g->hop_prepare && g->encounter_state==INK_FIGHT)fight_walk(g,target_enemy(g),true);
        } else if(g->encounter_state==INK_CUE){
            g->ai_state=INK_AI_ASSESS;g->pose=1;
            if(g->encounter_ticks<12)g->face=1;
        } else if(g->encounter_state==INK_FIGHT){
            g->pose=g->pause=0;fight_walk(g,target_enemy(g),false);
        } else rhythm(g);
        if(!g->air && !g->hop_prepare && g->phase==INK_PLAY)pickup(g,manual);
    }
    if(g->phase==INK_PLAY)enemies_step(g,manual);
    if(!g->hp){
        g->defeats++;g->phase=INK_REST;g->phase_ticks=INK_REST_TICKS;
        g->action=g->action_ticks=g->attack=0;
        for(unsigned i=0;i<g->nenemy;i++){g->enemy[i].mode=INK_RECOVER;g->enemy[i].timer=30;}
    }
    if(!g->air && !was_air && g->moving && g->action==INK_ACT_NONE){
        unsigned walked=(unsigned)abs(g->x-old_x);
        g->gait_phase=(uint8_t)((g->gait_phase+walked)%INK_GAIT_PIXELS);
        g->gait_speed=(uint8_t)lo(2,(int)walked);
        if(walked)g->look_dir=g->face;
    }
    uint64_t at=g->world_origin+(unsigned)g->x;
    if(at>g->distance)g->distance=at;
    g->theme=(uint8_t)((g->distance/3200)%4);
    camera_step(g);stream_world(g);
}
