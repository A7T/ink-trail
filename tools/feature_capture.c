/* Capture naturally encountered features with the exact shared game renderer.
 * No map, actor, time, palette or camera state is injected into the game. */
#include "ink_game.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t frame[INK_W*INK_H];
static void save(const InkGame*g,const char*directory,const char*group,unsigned index){
    char path[1024];
    if(snprintf(path,sizeof(path),"%s/%s-%u.ppm",directory,group,index)>=(int)sizeof(path))exit(2);
    FILE*out=fopen(path,"wb");if(!out){perror(path);exit(2);}
    ink_render(g,frame);fprintf(out,"P6\n%d %d\n255\n",INK_W,INK_H);
    for(unsigned i=0;i<INK_W*INK_H;i++){
        unsigned p=frame[i];unsigned char rgb[]={(unsigned char)((p>>11)*255/31),
            (unsigned char)(((p>>5)&63)*255/63),(unsigned char)((p&31)*255/31)};
        if(fwrite(rgb,3,1,out)!=1){perror(path);exit(2);}
    }
    if(fclose(out)){perror(path);exit(2);}
}
static void ticks(FILE*out,const char*name,const uint32_t*values,unsigned n){
    fprintf(out,"\"%s\":[",name);
    for(unsigned i=0;i<n;i++){
        if(i)fputc(',',out);
        if(values[i]==UINT32_MAX)fputs("null",out);else fprintf(out,"%"PRIu32,values[i]);
    }
    fputc(']',out);
}
int main(int argc,char**argv){
    if(argc!=2){fprintf(stderr,"Usage: %s existing-output-directory\n",argv[0]);return 2;}
    const char*outdir=argv[1];
    InkGame g;ink_init(&g,71,0);
    uint32_t biome[4],props[INK_PROP_TYPES],hop[6];
    for(unsigned i=0;i<4;i++)biome[i]=UINT32_MAX;
    for(unsigned i=0;i<INK_PROP_TYPES;i++)props[i]=UINT32_MAX;
    for(unsigned i=0;i<6;i++)hop[i]=UINT32_MAX;
    unsigned hop_started=0;
    for(unsigned t=0;t<INK_HZ*1200u;t++){
        if(g.phase==INK_PLAY){
            unsigned visible=0;
            for(unsigned i=0;i<g.nprops;i++){
                const InkProp*p=&g.props[i];int x=p->x-g.camera;
                int half=p->type<4 || p->type>=18?32:p->type<8?24:16;
                if(x-half<12 || x+half>=INK_W-12)continue;
                visible++;
                if(props[p->type]==UINT32_MAX){
                    props[p->type]=g.tick;save(&g,outdir,"prop",p->type);
                }
            }
            unsigned theme=(unsigned)((g.distance/3200u)&3u),within=(unsigned)(g.distance%3200u);
            if(visible && !g.air && within>=320u && within<2400u && biome[theme]==UINT32_MAX){
                biome[theme]=g.tick;save(&g,outdir,"biome",theme);
            }
            int pose=-1;
            if(g.hop_prepare){
                if(!hop_started)hop_started=1;
                if(hop_started==1)pose=0;
            }else if(hop_started==1 && g.hop && g.air){
                unsigned phase=(unsigned)g.air*100u/g.duration;
                pose=phase<25u?1:phase<73u?2:3;
            }else if(hop_started==1 && g.hop_land)pose=g.hop_land>=3?4:5;
            if(pose>=0 && hop[pose]==UINT32_MAX){
                hop[pose]=g.tick;save(&g,outdir,"hop",(unsigned)pose);
                if(pose==5)hop_started=2;
            }
        }
        ink_step(&g,0);
    }
    char path[1024];
    if(snprintf(path,sizeof(path),"%s/features.json",outdir)>=(int)sizeof(path))return 2;
    FILE*meta=fopen(path,"w");if(!meta){perror(path);return 2;}
    fprintf(meta,"{\"seed\":71,\"hz\":%d,\"natural_simulation_seconds\":1200,",INK_HZ);
    ticks(meta,"biome_ticks",biome,4);fputc(',',meta);
    ticks(meta,"prop_ticks",props,INK_PROP_TYPES);fputc(',',meta);
    ticks(meta,"hop_ticks",hop,6);
    fprintf(meta,",\"hops\":%"PRIu32",\"distance\":%"PRIu64",\"falls\":%"PRIu32"}\n",g.hops,g.distance,g.falls);
    if(fclose(meta))return 2;
    for(unsigned i=0;i<6;i++)if(hop[i]==UINT32_MAX){fprintf(stderr,"Missing natural hop pose %u\n",i);return 1;}
    for(unsigned i=0;i<4;i++)if(biome[i]==UINT32_MAX){fprintf(stderr,"Missing natural biome %u\n",i);return 1;}
    printf("Captured actual continuous seed71 frames; hop ticks %"PRIu32"..%"PRIu32", finalhops=%"PRIu32", distance=%"PRIu64"px, falls=%"PRIu32".\n",
           hop[0],hop[5],g.hops,g.distance,g.falls);
    return 0;
}
