#include "ink_game.h"
#include "ink_assets.h"
#include <stddef.h>
#include <stdlib.h>

/* Read-only compositor: LCD and UVC can render concurrently. Art stays in
 * Flash; no heap, frame-sized scratch buffers, or floating point. */
#define RGB(r,g,b) ((uint16_t)((((unsigned)(r)&248u)<<8)|(((unsigned)(g)&252u)<<3)|((unsigned)(b)>>3)))
typedef struct { uint16_t sky,mist,water,ripple,leaf,red,rim; } Palette;
static const Palette pal[4]={
    {RGB(32,44,48),RGB(115,133,134),RGB(31,48,54),RGB(92,121,127),RGB(26,45,45),RGB(158,53,47),RGB(121,140,135)},
    {RGB(26,43,43),RGB(111,129,115),RGB(26,43,43),RGB(96,122,110),RGB(28,49,42),RGB(149,55,46),RGB(118,137,119)},
    {RGB(38,40,45),RGB(128,126,126),RGB(37,43,50),RGB(113,120,128),RGB(43,47,49),RGB(155,49,51),RGB(130,128,124)},
    {RGB(34,46,55),RGB(132,148,154),RGB(36,53,64),RGB(114,140,156),RGB(36,53,61),RGB(145,48,53),RGB(151,166,166)},
};
enum {
    DARK=RGB(11,18,23), STONE=RGB(24,35,38), IVORY=RGB(220,218,194),
    GOLD=RGB(181,133,70), GOLD_LIGHT=RGB(232,194,116), RED=RGB(163,49,44),
    WOOD=RGB(31,30,31), WOOD_RIM=RGB(85,76,67), STEEL=RGB(161,184,181),
    PARRY=RGB(197,229,219)
};
static int mn(int a,int b){return a<b?a:b;}
static int mx(int a,int b){return a>b?a:b;}
static uint32_t hash(uint32_t x){
    x=(x^(x>>16))*UINT32_C(0x7feb352d);
    x=(x^(x>>15))*UINT32_C(0x846ca68b);
    return x^(x>>16);
}
static uint16_t blend(uint16_t a,uint16_t b,unsigned t){
    unsigned r=(((a>>11)*(16-t)+(b>>11)*t)>>4);
    unsigned g=((((a>>5)&63)*(16-t)+((b>>5)&63)*t)>>4);
    unsigned u=(((a&31)*(16-t)+(b&31)*t)>>4);
    return (uint16_t)((r<<11)|(g<<5)|u);
}
static uint16_t blend256(uint16_t a,uint16_t b,unsigned t){
    unsigned r=((a>>11)*(256-t)+(b>>11)*t)>>8;
    unsigned g=(((a>>5)&63)*(256-t)+((b>>5)&63)*t)>>8;
    unsigned u=((a&31)*(256-t)+(b&31)*t)>>8;
    return (uint16_t)((r<<11)|(g<<5)|u);
}
static uint64_t world_camera(const InkGame*g,int camera){
    if(camera<0)return g->world_origin<(uint64_t)(-camera)?0:g->world_origin-(unsigned)(-camera);
    return g->world_origin+(unsigned)camera;
}
/* Biomes blend along traveled world distance, never at a recycled chunk edge.
 * 320 world pixels of mist join consecutive palettes without a scene cut. */
static void atmosphere(const InkGame*g,unsigned*from,unsigned*to,unsigned*amount){
    unsigned position=(unsigned)(g->distance%3200u);
    *from=(unsigned)((g->distance/3200u)&3u);*to=(*from+1)&3u;
    *amount=position>2880u?(position-2880u)*256u/320u:0;
}
static Palette atmosphere_palette(const InkGame*g){
    unsigned a,b,t;atmosphere(g,&a,&b,&t);
    Palette p;
    p.sky=blend256(pal[a].sky,pal[b].sky,t);
    p.mist=blend256(pal[a].mist,pal[b].mist,t);
    p.water=blend256(pal[a].water,pal[b].water,t);
    p.ripple=blend256(pal[a].ripple,pal[b].ripple,t);
    p.leaf=blend256(pal[a].leaf,pal[b].leaf,t);
    p.red=blend256(pal[a].red,pal[b].red,t);
    p.rim=blend256(pal[a].rim,pal[b].rim,t);
    return p;
}
static void pixel(uint16_t*f,int x,int y,uint16_t c){
    if((unsigned)x<INK_W && (unsigned)y<INK_H)f[y*INK_W+x]=c;
}
static void span(uint16_t*f,int x,int y,int n,uint16_t c){
    if((unsigned)y>=INK_H || n<=0)return;
    int end=mn(INK_W,x+n);x=mx(0,x);
    for(;x<end;x++)f[y*INK_W+x]=c;
}
static void box(uint16_t*f,int x,int y,int w,int h,uint16_t c){
    int end=mn(INK_H,y+h);
    for(y=mx(0,y);y<end;y++)span(f,x,y,w,c);
}
static void shade(uint16_t*f,int x,int y,int w,int h,unsigned amount){
    int bottom=mn(INK_H,y+h),right=mn(INK_W,x+w);
    for(y=mx(0,y);y<bottom;y++)for(int xx=mx(0,x);xx<right;xx++)
        f[y*INK_W+xx]=blend(f[y*INK_W+xx],DARK,amount);
}
static void line(uint16_t*f,int x,int y,int xx,int yy,uint16_t c){
    if(mx(x,xx)<0 || mn(x,xx)>=INK_W || mx(y,yy)<0 || mn(y,yy)>=INK_H)return;
    int dx=abs(xx-x),sx=x<xx?1:-1,dy=-abs(yy-y),sy=y<yy?1:-1,err=dx+dy;
    for(;;){
        pixel(f,x,y,c);if(x==xx && y==yy)break;
        int e=err*2;
        if(e>=dy){err+=dy;x+=sx;}
        if(e<=dx){err+=dx;y+=sy;}
    }
}
static void disk(uint16_t*f,int x,int y,int r,uint16_t c){
    for(int j=-r,w=0;j<=r;j++){
        while(w && w*w+j*j>r*r)w--;
        while((w+1)*(w+1)+j*j<=r*r)w++;
        span(f,x-w,y+j,2*w+1,c);
    }
}
/* Normalized cell baseline is bottom-centre. Index zero is transparent.
 * dissolve 0..16 is ordered ink erosion, independent of render scheduling. */
static void sprite(uint16_t*f,const InkBitmap*a,int x,int baseline,int face,unsigned dissolve,unsigned flash){
    if(!a->pixels || !a->w || !a->h)return;
    int left=x-a->w/2,top=baseline-a->h;
    int x0=mx(0,-left),x1=mn(a->w,INK_W-left),y0=mx(0,-top),y1=mn(a->h,INK_H-top);
    for(int y=y0;y<y1;y++){
        const uint8_t*row=a->pixels+y*a->w;
        for(int k=x0;k<x1;k++){
            unsigned ix=face<0?(unsigned)(a->w-1-k):(unsigned)k,index=row[ix];
            if(!index || (dissolve && ((k*13+y*7)&15)<(int)dissolve))continue;
            uint16_t col=a->palette[index];
            if(flash)col=blend(col,IVORY,flash);
            f[(top+y)*INK_W+left+k]=col;
        }
    }
}
static void title(uint16_t*f,unsigned index,int x,int y){
    const InkBitmap*a=&ink_titles[index];sprite(f,a,x,y+a->h,1,0,0);
}
/* Sparse landmarks sit behind the walkable foreground and the actors.
 * Mist tint keeps their large silhouettes from swallowing black enemy robes. */
static void landmark(uint16_t*f,unsigned type,int x,int surface,const Palette*p){
    const InkBitmap*a=&ink_landmarks[type];
    const InkLandmarkBase*base=&ink_landmark_bases[type];
    /* The measured lowest opaque row meets the supporting surface. The later
       foreground pass covers that row, embedding the base instead of floating. */
    int left=x-a->w/2,top=surface-base->contact_y;
    int x0=mx(0,-left),x1=mn(a->w,INK_W-left),y0=mx(0,-top),y1=mn(a->h,INK_H-top);
    for(int y=y0;y<y1;y++){
        const uint8_t*row=a->pixels+y*a->w;
        for(int k=x0;k<x1;k++)if(row[k]){
            uint16_t col=blend(a->palette[row[k]],p->mist,4);
            if(y>=(int)base->contact_y-2)col=blend(col,DARK,4);
            f[(top+y)*INK_W+left+k]=col;
        }
    }
}
static void landmark_contact(uint16_t*f,unsigned type,int x,int surface,const Palette*p){
    const InkBitmap*a=&ink_landmarks[type];
    const InkLandmarkBase*base=&ink_landmark_bases[type];
    int l=x-a->w/2+base->left,r=x-a->w/2+base->right;
    /* One row of contact shade sits ON the terrain, never across a gap.
       Placement reserves the entire 64px cell inside this platform. */
    span(f,l-1,surface,r-l+3,blend(DARK,p->water,4));
}
static void prop_art(const InkGame*g,const InkProp*prop,const InkBitmap**art,
                     const InkLandmarkBase**base){
    if(prop->type>=18){
        /* A stable platform identity supplies phase, never the compacted array
           slot or camera. Ping-pong avoids a branch snapping back at the seam. */
        static const uint8_t cycle[6]={0,1,2,3,2,1};
        unsigned phase=cycle[(g->tick/14u+hash(g->p[prop->platform].id))%6u];
        *art=&ink_prop_sway[prop->type-18][phase];
        *base=&ink_prop_sway_bases[prop->type-18][phase];
    }else{
        *art=&ink_props[prop->type];*base=&ink_prop_bases[prop->type];
    }
}
static void environment_prop(const InkGame*g,uint16_t*f,const InkProp*prop,int camera,const Palette*p){
    if(prop->type>=INK_PROP_TYPES || prop->platform>=g->nplatform)return;
    const InkBitmap*a;const InkLandmarkBase*base;prop_art(g,prop,&a,&base);
    int x=prop->x-camera,surface=g->p[prop->platform].y;
    int left=x-a->w/2,top=surface-base->contact_y;
    int x0=mx(0,-left),x1=mn(a->w,INK_W-left),y0=mx(0,-top),y1=mn(a->h,INK_H-top);
    if(x0>=x1 || y0>=y1)return;
    for(int y=y0;y<y1;y++){
        const uint8_t*row=a->pixels+y*a->w;
        for(int k=x0;k<x1;k++)if(row[k]){
            uint16_t col=blend(a->palette[row[k]],p->mist,prop->solid?1:3);
            if(y>=(int)base->contact_y-1)col=blend(col,DARK,4);
            f[(top+y)*INK_W+left+k]=col;
        }
    }
    if(prop->type<4 || prop->type>=18){
        /* A few detached blossoms tie the still trunk to the weather. Their
           motion is pure state-derived drawing, with no particle allocations. */
        uint32_t seed=hash(g->p[prop->platform].id*193u+prop->type*17u);
        for(unsigned i=0;i<3;i++){
            uint32_t h=hash(seed+i*713u);unsigned age=(g->tick+(h>>7))%180u;
            if(age>=85u)continue;
            int px=x+(int)(h%19u)-9+(int)age/9;
            int py=surface-37+(int)age/3;
            uint16_t color=blend(p->red,IVORY,4+(i&1u)*2u);
            pixel(f,px,py,color);
            if(!(i&1u))pixel(f,px+1,py,blend(color,p->mist,7));
        }
    }
}
static void prop_contact(const InkGame*g,uint16_t*f,const InkProp*prop,int camera,const Palette*p){
    if(prop->type>=INK_PROP_TYPES || prop->platform>=g->nplatform)return;
    const InkBitmap*a;const InkLandmarkBase*base;prop_art(g,prop,&a,&base);
    int left=prop->x-camera-a->w/2;
    span(f,left+base->left-1,g->p[prop->platform].y,
         base->right-base->left+3,blend(DARK,p->water,4));
}
static void rain(const InkGame*g,uint16_t*f,const Palette*p,int camera,bool front){
    unsigned count=front?12:28;
    unsigned from,to,mix;atmosphere(g,&from,&to,&mix);
    unsigned snow=from==3?256-mix:to==3?mix:0;
    unsigned shift=(unsigned)((world_camera(g,camera)/(front?2u:6u))%269u);
    for(unsigned i=0;i<count;i++){
        uint32_t h=hash(g->seed+i*0x317u+(front?1993u:0u));
        bool flake=(h&255u)<snow;
        unsigned speed=front?4+(i&1):2+(i&1),motion=g->tick*speed;
        if(flake)motion=g->tick*(front?2u:1u);
        int x=(int)((h%269u+motion/3u+269u-shift)%269u)-12;
        int y=(int)(((h>>9)+motion)%149u)-8;
        uint16_t c=blend(p->mist,STEEL,front?5:2);
        if(flake){
            int drift=(int)((g->tick/13+i)%9);drift=drift>4?8-drift:drift;
            pixel(f,x+drift,y,c);
            if(front && (i&3)==0)pixel(f,x+drift+1,y,c);
        }else line(f,x,y,x-2,y+(front?7:4),c);
        if(front && y>115 && (i&3)==0)span(f,x-2,y,5,c);
    }
}
static unsigned panorama_shift(const InkBitmap*a,uint64_t camera,uint64_t start){
    unsigned width=a->w-INK_W;
    if(!width || camera<=start)return 0;
    /* The mist transition starts before a finite source panorama runs out.
       Its successor is already visible at crop zero before the old biome ends.
       This keeps apparent travel direction and avoids wrapping painted edges. */
    uint64_t local=camera-start;
    return local>=2880u?width:(unsigned)local*width/2880u;
}
static void background(const InkGame*g,uint16_t*f,const Palette*p,int camera){
    unsigned from,to,mix;atmosphere(g,&from,&to,&mix);
    const InkBitmap*a=&ink_backgrounds[from],*b=&ink_backgrounds[to];
    uint64_t world=world_camera(g,camera);
    uint64_t start=(g->distance/3200u)*3200u;
    if(a->pixels && a->w>=INK_W && a->h){
        unsigned shift=panorama_shift(a,world,start);
        bool fade=mix && b->pixels && b->w>=INK_W && b->h;
        unsigned next=fade?panorama_shift(b,world,start+3200u):0;
        for(int y=0;y<INK_H;y++){
            const uint8_t*row=a->pixels+(y*a->h/INK_H)*a->w+shift;
            uint16_t*dest=f+y*INK_W;
            if(fade){
                const uint8_t*other=b->pixels+(y*b->h/INK_H)*b->w+next;
                for(int x=0;x<INK_W;x++)dest[x]=blend256(a->palette[row[x]],b->palette[other[x]],mix);
            }else for(int x=0;x<INK_W;x++)dest[x]=a->palette[row[x]];
        }
    }else for(int y=0;y<INK_H;y++)span(f,0,y,INK_W,blend(p->sky,p->mist,(unsigned)mn(y,100)/9));
    for(int y=118;y<INK_H;y++)span(f,0,y,INK_W,blend(p->water,p->sky,(unsigned)(y-118)/3));
    for(unsigned i=0;i<18;i++){
        uint32_t h=hash(g->seed+i*619u);
        unsigned move=(unsigned)((world/3u)%307u)+g->tick/10;
        int x=(int)((h%307+307-move%307)%307)-35,y=119+(int)((h>>11)%15);
        span(f,x,y,3+(int)((h>>17)%19),blend(p->ripple,p->water,10+(i&3)));
    }
    rain(g,f,p,camera,false);
}
static void reeds(uint16_t*f,int x,int y,int n,uint16_t c,uint32_t seed){
    for(int i=0;i<n;i++){
        uint32_t h=hash(seed+(unsigned)i);
        int dx=(int)(h%13)-6,ht=3+(int)((h>>8)%11),bend=(int)((h>>16)%7)-3;
        line(f,x+dx,y,x+dx+bend,y-ht,c);
        if(ht>9)line(f,x+dx+bend,y-ht,x+dx+bend+2,y-ht-2,c);
    }
}
static void bamboo(uint16_t*f,int x,int y,uint16_t c,uint32_t seed){
    for(int i=0;i<3;i++){
        uint32_t h=hash(seed+(unsigned)i);
        int dx=i*6,ht=25+(int)(h%20),bend=(int)((h>>12)%9)-4;
        line(f,x+dx,y,x+dx+bend,y-ht,c);line(f,x+dx+1,y,x+dx+bend+1,y-ht,c);
        for(int j=7;j<ht;j+=8){
            int a=x+dx+bend*j/ht,b=y-j,d=((h>>(j/2))&1u)?1:-1;
            line(f,a,b,a+8*d,b-6,c);line(f,a+3*d,b-3,a+11*d,b-2,c);line(f,a+5*d,b-6,a+9*d,b-8,c);
        }
    }
}
static void bridge(uint16_t*f,int l,int r,int y,bool high,const Palette*p){
    if(r<0 || l>=INK_W)return;
    int height=high?19:35;
    box(f,l,y,r-l+1,7,WOOD);span(f,l,y,r-l+1,blend(p->rim,WOOD,5));span(f,l,y+6,r-l+1,DARK);
    for(int x=l+3;x<r;x+=9){span(f,x,y+1,1,DARK);if((x-l)%27==3)span(f,x+1,y+2,5,WOOD_RIM);}
    /* Far rail below knee height preserves the fighting silhouettes. */
    span(f,l,y-5,r-l+1,WOOD_RIM);span(f,l,y-4,r-l+1,WOOD);
    for(int x=l+7;x<r-3;x+=29){line(f,x,y-8,x,y+7,WOOD_RIM);span(f,x-1,y-8,3,blend(p->rim,WOOD,8));}
    for(int x=l+11;x<r-5;x+=45){box(f,x,y+7,4,height,DARK);line(f,x,y+19,x+13,y+7,WOOD);line(f,x+3,y+8,x+3,y+height,WOOD_RIM);}
}
static void stone(uint16_t*f,int l,int r,int y,int style,uint32_t seed,const Palette*p){
    if(r<0 || l>=INK_W)return;
    for(int j=0;j<INK_H-y;j++){
        int a=l+(j>5?mn(7,j/5):0),b=r-(j>7?mn(13,j/3):0);
        span(f,a,y+j,b-a+1,j==0?p->rim:j<4?STONE:DARK);
    }
    for(int x=l+5;x<r-4;x+=11){
        uint32_t h=hash(seed+(unsigned)(x-l));
        if((h&3)!=0)span(f,x,y+1,4+(int)(h%7),blend(p->rim,STONE,11));
        if(h&8)line(f,x,y+4,x-2,y+9,blend(STONE,p->water,3));
        if((h&7)==0)reeds(f,x,y-1,4,p->leaf,h);
    }
    for(int j=8;j<27;j+=9){int a=l+4+(int)(hash(seed+(unsigned)j)%9);span(f,a,y+j,mn(r-a-3,28),STONE);}
    if(style==2)bamboo(f,l+17,y,p->leaf,seed);
}
static void lantern(uint16_t*f,int x,int y,uint16_t red){
    line(f,x,y-9,x,y-3,WOOD_RIM);disk(f,x,y,5,blend(red,DARK,10));disk(f,x,y,3,red);
    span(f,x-2,y-4,5,DARK);span(f,x-2,y+4,5,DARK);box(f,x-1,y-2,1,3,GOLD);
    pixel(f,x,y+5,GOLD);pixel(f,x-1,y,blend(GOLD,red,9));
}
static void roadside(uint16_t*f,int x,int y,const Palette*p,unsigned tick){
    line(f,x,y-34,x,y,DARK);line(f,x,y-34,x+11,y-34,WOOD_RIM);lantern(f,x+10,y-22,p->red);
    int bend=(int)((tick/10)&1);
    for(int j=0;j<12;j++){
        int left=x-15+j/5;span(f,left,y-32+j+bend,12-j/3,blend(p->red,DARK,8));
        if((j&3)==1)pixel(f,left+4,y-32+j+bend,blend(IVORY,p->red,11));
    }
}
static void arc(uint16_t*f,int x,int y,int d,int size,uint16_t c,bool low){
    static const int8_t path[6][2]={{4,-27},{11,-26},{18,-22},{22,-16},{22,-10},{20,-5}};
    for(unsigned i=0;i<5;i++){
        int a=path[i][0]*size/22,b=path[i+1][0]*size/22;
        int ay=low?-30-path[i][1]:path[i][1],by=low?-30-path[i+1][1]:path[i+1][1];
        line(f,x+a*d,y+ay,x+b*d,y+by,c);
    }
}
static void sparks(uint16_t*f,int x,int y,unsigned age,uint16_t c){
    int t=(int)age+1;
    line(f,x-2-t,y-2-t,x-1-t/2,y-1-t/2,c);line(f,x+2+t,y-3-t/2,x+1+t/2,y-2,c);
    line(f,x+t,y+2+t/2,x+t/2,y+1,c);pixel(f,x-3-t,y+2+t,c);
    if(age<3){span(f,x-3,y,7,IVORY);line(f,x,y-4,x,y+3,IVORY);}
}
static void shadow(uint16_t*f,int x,int y,int w,const Palette*p){
    span(f,x-w,y,w*2+1,blend(DARK,p->water,4));span(f,x-w+3,y+1,mx(1,w*2-5),blend(DARK,p->water,7));
}
static void player(uint16_t*f,const InkGame*g,const Palette*p,int camera){
    int x=g->x-camera,y=g->y,d=g->face?g->face:1;
    if(g->phase==INK_REST){sprite(f,&ink_hero_detail[5],x,y,d,2,0);return;}
    unsigned frame=0,age=0,impact=6;bool striking=false;
    const InkBitmap *detail=NULL;
    if(g->action && g->action!=INK_ACT_EVADE){
        age=g->action_total-g->action_ticks;
        impact=g->action==INK_ACT_RETURN?5:g->action==INK_ACT_FINISH?10:g->action==INK_ACT_COUNTER?3:6;
        frame=age<impact?3:age<impact+4?4:5;striking=age>=impact && age<impact+6;
    }else if(g->hop_prepare)detail=&ink_hero_hop[0];
    else if(g->air && g->hop){
        unsigned progress=(unsigned)g->air*100u/(unsigned)mx(1,g->duration);
        detail=&ink_hero_hop[progress<25?1:progress<73?2:3];
    }else if(g->air)detail=&ink_hero_detail[2];
    else if(g->hop_land)detail=&ink_hero_hop[g->hop_land>=3?4:5];
    else if(g->guard || g->ai_state==INK_AI_GUARD)detail=&ink_hero_detail[0];
    else if(g->action==INK_ACT_EVADE || g->ai_state==INK_AI_EVADE)detail=&ink_hero_detail[3];
    else if(g->pose==3)detail=&ink_hero_detail[1];
    else if(g->pose==1 || g->pose==2)detail=&ink_hero_detail[4];
    else if(g->moving)detail=&ink_hero_walk[(unsigned)g->gait_phase*8u/INK_GAIT_PIXELS];
    if(!g->air)shadow(f,x,y,8,p);
    else if(g->hop && g->on<g->nplatform){
        int ground=g->p[g->on].y;
        shadow(f,x,ground,mx(3,7-(ground-y)/7),p);
    }
    unsigned hitflash=g->damage && ((g->tick&3)<2)?7:0;
    if(g->damage>8 && !g->action)detail=&ink_hero_detail[5];
    /* Foot contact lives inside the authored gait; moving the whole bitmap
       vertically would lift the planted foot and reintroduce skating. */
    sprite(f,detail?detail:&ink_hero_frames[frame],x,y,d,0,hitflash);
    if(!detail || detail==&ink_hero_detail[0] || detail==&ink_hero_detail[4]){
        int scarf_y=y-23,flutter=(int)((g->tick/9)&3)-1;
        line(f,x-4*d,scarf_y,x-10*d,scarf_y-1+flutter,p->red);
        line(f,x-10*d,scarf_y-1+flutter,x-15*d,scarf_y-3+flutter,p->red);
    }
    unsigned contact=g->gait_phase%(INK_GAIT_PIXELS/2u);
    if(g->moving && !g->air && !g->action && contact<4){
        /* Root displacement and this contact correction cancel: water marks
           stay planted for the initial part of the stance. */
        int foot=x+d*(8-(int)contact);
        span(f,foot-2,y,4,blend(p->ripple,p->water,8));
        pixel(f,foot-2,y-1-(int)contact/2,p->rim);
    }
    if(g->hop_land){
        int spread=3+(4-(int)g->hop_land)*2;
        span(f,x-spread,y,3,blend(p->ripple,p->water,5));
        span(f,x+spread-2,y,3,blend(p->ripple,p->water,5));
    }
    if(striking){
        int extent=g->action==INK_ACT_FINISH?28:22;bool low=g->action==INK_ACT_RETURN;
        uint16_t c=age<impact+3?IVORY:blend(STEEL,p->sky,8);arc(f,x,y,d,extent,c,low);
        if(age<impact+2)arc(f,x-d,y-1,d,extent-1,STEEL,low);
        if(g->action==INK_ACT_FINISH)arc(f,x-3*d,y+1,d,extent+2,p->red,false);
    }
    if(g->parry){int at=x+13*d;sparks(f,at,y-18,(9-mn(9,g->parry))/2,PARRY);line(f,at-2*d,y-24,at+3*d,y-12,PARRY);}
    if(g->action==INK_ACT_EVADE)for(int j=0;j<3;j++)line(f,x-d*(10+4*j),y-9-j*5,x-d*(18+4*j),y-10-j*5,p->rim);
}
static unsigned foe_frame(const InkEnemy*e){
    if(!e->hp || e->mode==INK_STAGGER)return 3;
    if(e->mode==INK_WINDUP)return 1;
    if(e->mode==INK_ACTIVE)return 2;
    return 0;
}
static void foe(uint16_t*f,const InkGame*g,const InkEnemy*e,const Palette*p,int camera){
    if(e->stage==INK_HIDDEN || (!e->hp && !e->death))return;
    int x=e->x-camera,y=g->p[e->platform].y,d=e->face?e->face:1;
    if(x<-55 || x>INK_W+55)return;
    unsigned role=e->role<4?e->role:0;const InkBitmap*a=&ink_enemy_frames[role][foe_frame(e)];
    if(e->hp && e->stage==INK_ENGAGED && e->mode==INK_READY && e->stride)
        a=&ink_enemy_walk[role][(unsigned)e->gait_phase*2u/INK_GAIT_PIXELS];
    if(e->stage==INK_ARRIVING && e->hp){
        int t=e->flight,rem=INK_ENTRY_TICKS-t;y-=t*rem/12+rem/3;
        for(int j=0;j<3;j++){int back=e->entry==INK_FROM_LEFT?-1:1;line(f,x+back*(8+j*5),y-12-j*3,x+back*(17+j*5),y-14-j*3,blend(p->rim,p->sky,8+j*2));}
    }else if(e->hp)shadow(f,x,y,role==INK_HEAVY?10:7,p);
    if(!e->hp){
        unsigned elapsed=22-mn(22,e->death);sprite(f,a,x+(int)(elapsed/5)*d,y+(int)(elapsed/6),d,mn(16,elapsed),elapsed<3?8:0);
        for(unsigned j=0;j<7;j++){uint32_t h=hash(e->id*431u+j*87u);int dx=(int)(h%13)-6;pixel(f,x+dx*(int)(elapsed+4)/8,y-8-(int)j-(int)elapsed/2,j&1?p->red:p->rim);}
        return;
    }
    sprite(f,a,x,y,d,0,e->flash>4?9:0);
    int range=ink_enemy_reach(e);
    if(e->mode==INK_WINDUP){
        unsigned total=(unsigned)mx(1,e->windup_total),elapsed=total-(unsigned)mn((int)total,e->timer);
        int length=range*(int)elapsed/(int)total;
        /* The complete danger extent is visible from the first windup frame;
           the brighter advancing line communicates time, not extra reach. */
        for(int q=5;q<=range;q+=4)pixel(f,x+d*q,y+1,blend(p->red,p->rim,5));
        for(int q=5;q<=length;q+=4)for(int n=0;n<3 && q+n<=range;n++)pixel(f,x+d*(q+n),y+1,p->red);
        uint16_t c=e->timer<7?GOLD_LIGHT:p->red;
        pixel(f,x+d*range,y,c);pixel(f,x+d*range,y+1,c);
        int wx=x+d*(role==INK_SPEAR?19:10),wy=y-(role==INK_HEAVY?29:23);pixel(f,wx,wy,c);
        if(e->timer<8){line(f,wx-2,wy,wx+2,wy,c);line(f,wx,wy-2,wx,wy+2,c);pixel(f,x+d*range,y,c);}
    }else if(e->mode==INK_ACTIVE){
        if(role==INK_SPEAR){line(f,x+8*d,y-16,x+range*d,y-16,IVORY);line(f,x+(range-5)*d,y-18,x+range*d,y-16,p->red);}
        else arc(f,x,y,d,range,p->red,false);
    }
    if(e->flash && e->flash<9)sparks(f,x-d*5,y-17,9-e->flash,e->kind==INK_BOSS?GOLD:IVORY);
    if(e->kind!=INK_COMMON && e->stage==INK_ENGAGED){int top=y-(role==INK_HEAVY?44:36);box(f,x-11,top,23,2,DARK);span(f,x-10,top,21*e->hp/mx(1,e->max_hp),p->red);}
}
static const uint16_t digits[10]={31599,11415,29671,29647,23497,31183,31215,29257,31727,31695};
static void number(uint16_t*f,int x,int y,uint32_t n,uint16_t c){
    char s[10];unsigned k=0;do{s[k++]=(char)(n%10);n/=10;}while(n && k<10);
    while(k){uint16_t d=digits[(unsigned char)s[--k]];for(int j=0;j<5;j++)for(int i=0;i<3;i++)if(d&(1u<<(14-j*3-i)))pixel(f,x+i,y+j,c);x+=4;}
}
static void coin(uint16_t*f,int x,int y,unsigned tick){
    int w=((tick/6)%4==0)?1:2;box(f,x-w-1,y-1,w*2+3,4,DARK);
    span(f,x-w,y-2,w*2+1,GOLD);span(f,x-w,y-1,w*2+1,GOLD_LIGHT);box(f,x-w,y,w*2+1,3,GOLD);pixel(f,x,y+1,WOOD);
}
static void side_cue(uint16_t*f,const InkGame*g,const Palette*p){
    if(g->encounter_state!=INK_CUE)return;
    if(g->encounter<g->nencounter && g->encounters[g->encounter].tier==INK_BOSS){
        title(f,5,INK_W/2,25);span(f,110,42,20,p->red);
    }
    for(int k=0;k<2;k++){
        if(!(g->cue_side&(1u<<k)))continue;
        int x=k?INK_W-4:3,d=k?-1:1;uint16_t c=(g->tick&8)?p->red:blend(p->red,p->mist,3);
        line(f,x,57,x+5*d,61,c);line(f,x+5*d,61,x,65,c);line(f,x,60,x+2*d,61,IVORY);
    }
}
static void hud(uint16_t*f,const InkGame*g,const Palette*p){
    shade(f,4,4,46,14,11);
    for(int i=0;i<INK_HP;i++){int x=8+i*6;line(f,x,7,x-1,10,i<g->hp?p->red:STONE);line(f,x+1,7,x,10,i<g->hp?p->red:STONE);}
    span(f,7,14,35,STONE);span(f,7,14,g->spirit*35/100,g->spirit==100?GOLD_LIGHT:GOLD);
    if(g->spirit==100){pixel(f,45,12,GOLD_LIGHT);pixel(f,45,15,GOLD_LIGHT);}
    if(g->manual)pixel(f,46,7,IVORY);
    shade(f,182,4,54,11,10);coin(f,188,9,3);number(f,195,7,g->coins,GOLD_LIGHT);
    if(g->popup){int y=22+(int)g->popup/10;span(f,207,y+2,3,GOLD_LIGHT);pixel(f,208,y+1,GOLD_LIGHT);pixel(f,208,y+3,GOLD_LIGHT);number(f,213,y,g->delta,GOLD_LIGHT);}
}
static void transition(uint16_t*f,const InkGame*g,const Palette*p){
    /* Boot identity and recovery are small world overlays. Recycling terrain
       never presents a chapter card, exit gate, wipe, or black frame. */
    if(g->phase!=INK_ENTER && g->phase!=INK_REST)return;
    shade(f,97,22,46,26,8);
    title(f,g->phase==INK_REST?6:0,INK_W/2,25);
    span(f,111,45,18,p->red);
}
void ink_render(const InkGame*g,uint16_t*f){
    Palette environment=atmosphere_palette(g);const Palette*p=&environment;int camera=g->camera;
    if(g->shake){static const int8_t offset[6]={0,-2,1,-1,2,0};camera+=offset[g->shake%6];}
    background(g,f,p,camera);
    for(unsigned i=0;i<g->nplatform;i++){
        const InkPlatform*b=&g->p[i];
        if(b->scenery==INK_SCENERY_NONE)continue;
        int x=b->scenery_x-camera;
        if(x<-INK_SCENERY_WIDTH/2 || x>=INK_W+INK_SCENERY_WIDTH/2)continue;
        if(b->scenery<INK_LANDMARK_COUNT)
            /* The ferry includes a boat: use the visible water plane, behind
               a bridge, rather than perching its hull on a stone platform. */
            landmark(f,b->scenery,x,b->scenery==0?118:b->y,p);
        else if(b->scenery==INK_SCENERY_ROADSIDE)
            roadside(f,x,b->y,&pal[b->biome&3],g->tick);
    }
    for(unsigned i=0;i<g->nprops;i++)environment_prop(g,f,&g->props[i],camera,p);
    for(unsigned i=0;i<g->nplatform;i++){
        const InkPlatform*b=&g->p[i];int l=b->left-camera,r=b->right-camera;
        const Palette*ground=&pal[b->biome&3];
        if(b->style==1)bridge(f,l,r,b->y,i>=INK_MAIN,ground);
        else stone(f,l,r,b->y,b->style,b->decor_seed,ground);
        if(b->scenery>0 && b->scenery<INK_LANDMARK_COUNT)
            landmark_contact(f,b->scenery,b->scenery_x-camera,b->y,ground);
    }
    for(unsigned i=0;i<g->nprops;i++)prop_contact(g,f,&g->props[i],camera,p);
    for(unsigned i=0;i<INK_LOOT;i++){
        const InkLoot*c=&g->loot[i];
        if(c->value){
            unsigned phase=hash((uint32_t)world_camera(g,c->x)^g->p[c->p].id);
            coin(f,c->x-camera,g->p[c->p].y-7-(int)((g->tick/7+phase)&1),g->tick+phase);
        }
    }
    for(unsigned i=0;i<g->nenemy;i++)foe(f,g,&g->enemy[i],p,camera);
    player(f,g,p,camera);rain(g,f,p,camera,true);side_cue(f,g,p);
    if(g->flash){
        int x=g->x-camera,y=g->y-14,size=24+(24-g->flash)*11;
        for(int i=0;i<3;i++){line(f,x-size,y+12+i*16,x+size,y-24+i*16,i&1?p->red:IVORY);if(g->flash>17)line(f,x-size,y+13+i*16,x+size,y-23+i*16,STEEL);}
        if(g->flash>13)title(f,7,INK_W/2,31);
    }
    if(g->damage){span(f,0,0,INK_W,p->red);span(f,0,INK_H-1,INK_W,p->red);box(f,0,0,1,INK_H,p->red);box(f,INK_W-1,0,1,INK_H,p->red);}
    transition(f,g,p);hud(f,g,p);
}
