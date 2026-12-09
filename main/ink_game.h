#ifndef INK_GAME_H
#define INK_GAME_H
#include <stdbool.h>
#include <stdint.h>

enum { INK_W=240, INK_H=135, INK_HZ=50, INK_LEFT=1, INK_RIGHT=2,
       INK_MAIN=9, INK_PLATFORMS=11, INK_ENEMIES=16, INK_LOOT=28,
       INK_HP=6, INK_SPIRIT=100, INK_ENCOUNTERS=4, INK_ENTRY_TICKS=34,
       INK_ENTER_TICKS=60, INK_EXIT_TICKS=40, INK_REST_TICKS=70, INK_GAIT_PIXELS=32 };
enum { INK_COMMON, INK_ELITE, INK_BOSS };
enum { INK_WAITING, INK_FROM_LEFT, INK_FROM_RIGHT };
enum { INK_HIDDEN, INK_ARRIVING, INK_ENGAGED };
enum { INK_ENTER, INK_PLAY, INK_EXIT, INK_REST };
enum { INK_BLADE, INK_SPEAR, INK_SKIRMISHER, INK_HEAVY };
enum { INK_READY, INK_WINDUP, INK_RECOVER, INK_ACTIVE, INK_STAGGER };
enum { INK_QUIET, INK_CUE, INK_FIGHT, INK_AFTERMATH };
enum { INK_AI_TRAVEL, INK_AI_LISTEN, INK_AI_ASSESS, INK_AI_APPROACH,
       INK_AI_STRIKE, INK_AI_GUARD, INK_AI_EVADE, INK_AI_LOOT, INK_AI_BREATHE };
enum { INK_ACT_NONE, INK_ACT_CUT, INK_ACT_RETURN, INK_ACT_FINISH,
       INK_ACT_COUNTER, INK_ACT_EVADE };
enum { INK_ENC_DUEL, INK_ENC_ROADBLOCK, INK_ENC_PURSUIT, INK_ENC_PINCER,
       INK_ENC_PATROL, INK_ENC_HEAVY, INK_ENC_TYPES };
enum { INK_LANDMARK_COUNT=8, INK_SCENERY_ROADSIDE=8, INK_SCENERY_COUNT=9,
       INK_SCENERY_NONE=255, INK_SCENERY_WIDTH=64, INK_SCENERY_MARGIN=6,
       INK_SCENERY_GAP=112, INK_SCENERY_REPEAT_GAP=320 };
enum { INK_PROPS=20, INK_PROP_TYPES=20, INK_PROP_REPEAT_GAP=320 };
typedef struct {
    int16_t left,right,y,scenery_x;
    uint8_t style,biome,scenery;
    uint32_t id,decor_seed;
} InkPlatform;
typedef struct { int16_t from,to; uint8_t ok; } InkLink;
/* x is the authored bitmap-cell center, not a collision-box corner. Physical
   low obstacles use a much smaller body than the transparent art cell. */
typedef struct {
    int16_t x;
    uint8_t platform,type,solid,half_width,height;
} InkProp;
typedef struct {
    int16_t x,home,entry_x,entry_anchor;
    uint8_t entry,stage,flight;
    uint8_t platform,kind,hp,max_hp,timer,mode,flash,phase;
    int8_t face;
    uint8_t role,wave,delay,death,encounter,windup_total,stride,gait_phase;
    uint32_t id;
} InkEnemy;
typedef struct { int16_t x; uint8_t p,value; } InkLoot;
typedef struct {
    int16_t trigger;
    uint8_t platform,style,first,count,cleared,tier;
    uint32_t id;
} InkEncounter;
typedef struct {
    uint32_t seed, layout_seed, tick, scene, coins, kills, falls, defeats, bursts, saves;
    uint32_t rhythm_rng, pauses, pickups, side_left, side_right, beat_at;
    uint32_t rear_returns, parries, evades, finishers, encounters_cleared, impacts;
    int8_t detour;
    uint8_t pause, pose, nplatform, nenemy, theme, phase, phase_ticks;
    InkPlatform p[INK_PLATFORMS];
    InkLink links[INK_PLATFORMS][INK_PLATFORMS];
    InkEnemy enemy[INK_ENEMIES];
    InkLoot loot[INK_LOOT];
    InkEncounter encounters[INK_ENCOUNTERS];
    InkProp props[INK_PROPS];
    int16_t x,y,camera,jump_x,jump_y,jump_end;
    uint8_t on, dest, air, duration, hp, spirit, attack, attack_cd, invuln, guard, damage;
    uint8_t nprops,jump_arc,hop,hop_prepare,hop_land;
    uint8_t previous,pending,grace,combo,manual,flash,popup,delta,edge_wait,edge_dest;
    int8_t face,last_tap;
    uint32_t last_tap_tick;
    /* action_ticks counts DOWN. Melee impact occurs after 6/5/10/3 ticks
       for cut/return/finisher/counter; totals are 19/18/27/16. */
    uint8_t ai_state,action,action_ticks,action_total,hitstop,shake,chain,moving;
    int8_t target,attack_target,dodge_dir;
    uint8_t target_hold,counter,parry,evade_cd,chain_timer,attack_hit;
    uint8_t encounter,encounter_state,encounter_ticks,cue_side,backtracking;
    uint16_t encounter_clock;
    /* Continuous coordinates survive bounded-window recycling. scene is a
       diagnostic alias for rolls+1, not a chapter or a progression gate. */
    uint64_t world_origin,distance;
    uint32_t world_rng,rolls,generated,encounters_generated,bosses_generated,enemy_serial;
    uint32_t hops,hops_left,hops_right;
    uint8_t nencounter,next_encounter_gap,boss_gap,last_grammar,gait_phase,gait_speed;
    int8_t look_dir;
} InkGame;

void ink_init(InkGame *g, uint32_t seed, uint32_t bank);
void ink_step(InkGame *g, unsigned buttons);
bool ink_scene_valid(const InkGame *g);
/* Shared by the damage rule and its visible ground telegraph. */
int ink_enemy_reach(const InkEnemy *enemy);
void ink_render(const InkGame *g, uint16_t *rgb565);
#endif
