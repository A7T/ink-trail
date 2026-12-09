#include "ink_game.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint16_t frame[INK_W*INK_H];
static uint8_t bytes[INK_W*INK_H*2];

static void raw_frame(const InkGame *g) {
    ink_render(g,frame);
    for (size_t i=0;i<INK_W*INK_H;i++) {
        bytes[2*i]=(uint8_t)frame[i]; bytes[2*i+1]=(uint8_t)(frame[i]>>8);
    }
    if(fwrite(bytes,sizeof(bytes),1,stdout)!=1) { perror("raw frame"); exit(2); }
}
static unsigned number(const char *value, const char *option) {
    char *end; errno=0;
    unsigned long n=strtoul(value,&end,10);
    if(errno || !*value || *end || n>UINT32_MAX) {
        fprintf(stderr,"Invalid value for %s: %s\n",option,value); exit(2);
    }
    return (unsigned)n;
}
static void snapshot(const InkGame *g,const char *path) {
    FILE *out=fopen(path,"wb");
    if(!out) { perror(path); exit(2); }
    ink_render(g,frame);
    fprintf(out,"P6\n%d %d\n255\n",INK_W,INK_H);
    for(unsigned i=0;i<INK_W*INK_H;i++) {
        unsigned v=frame[i];
        unsigned char rgb[]={ (unsigned char)((v>>11)*255/31),
                              (unsigned char)(((v>>5)&63)*255/63),
                              (unsigned char)((v&31)*255/31) };
        if(fwrite(rgb,3,1,out)!=1) { perror(path); exit(2); }
    }
    if(fclose(out)) { perror(path); exit(2); }
}
static void help(const char *name) {
    fprintf(stderr,
        "Usage: %s [--seed N] [--seconds N] [--start N]\n"
        "          [--fps N] [--snapshot frame.ppm] [--trace state.csv] [--bench]\n"
        "Default: seed 71, 60 continuous seconds at 25 fps, RGB565 little endian to stdout.\n"
        "--start skips N seconds from a fresh session. The world continues through recycling.\n"
        "--snapshot writes one native 240x135 PPM at that point, without video output.\n"
        "Trace goes to a separate CSV; status always goes to stderr.\n"
        "Example: %s --seconds 45 | ffmpeg -f rawvideo -pixel_format rgb565le "
        "-video_size 240x135 -framerate 25 -i - -vf scale=960:540:flags=neighbor preview.mp4\n",
        name,name);
}
int main(int argc,char **argv) {
    unsigned seed=71,seconds=60,start=0,fps=25;
    const char *image_path=NULL,*trace_path=NULL;
    int bench=0;
    for(int i=1;i<argc;i++) {
        const char *o=argv[i];
        if(!strcmp(o,"--help") || !strcmp(o,"-h")) { help(argv[0]); return 0; }
        if(!strcmp(o,"--bench")) { bench=1; continue; }
        if(i+1>=argc) { help(argv[0]); return 2; }
        const char *v=argv[++i];
        if(!strcmp(o,"--seed")) seed=number(v,o);
        else if(!strcmp(o,"--seconds")) seconds=number(v,o);
        else if(!strcmp(o,"--start")) start=number(v,o);
        else if(!strcmp(o,"--fps")) fps=number(v,o);
        else if(!strcmp(o,"--snapshot")) image_path=v;
        else if(!strcmp(o,"--trace")) trace_path=v;
        else { fprintf(stderr,"Unknown option: %s\n",o); return 2; }
    }
    if(!fps || fps>INK_HZ || seconds>3600 || start>3600) {
        fprintf(stderr,"fps must be 1..50; seconds/start 0..3600.\n"); return 2;
    }
    InkGame g; ink_init(&g,seed,0);
    for(unsigned i=0;i<start*INK_HZ;i++) ink_step(&g,0);
    if(image_path) { snapshot(&g,image_path); return 0; }
    if(bench) {
        clock_t begin=clock(); uint32_t checksum=0;
        const unsigned nframes=3000;
        for(unsigned n=0;n<nframes;n++) {
            for(unsigned i=0;i<2;i++) ink_step(&g,0);
            ink_render(&g,frame); checksum=31*checksum+frame[(n*101u)%(INK_W*INK_H)];
        }
        double us=1e6*(clock()-begin)/CLOCKS_PER_SEC/nframes;
        printf("host frame plus two logic ticks: %.1f us/frame; checksum=%08" PRIx32 "\n",us,checksum);
        return 0;
    }
    FILE *trace=NULL;
    if(trace_path) {
        trace=fopen(trace_path,"w");
        if(!trace) { perror(trace_path); return 2; }
        fprintf(trace,"tick,distance,world_x,world_camera,rolls,platform_id,x,y,face,air,hp,coins,kills,encounters_cleared,encounters_generated,left_entries,right_entries,phase,gait_phase,gait_speed,props,hop,hop_prepare,hop_land,hops,hops_left,hops_right\n");
    }
    unsigned emitted=0;
    for(unsigned t=0;t<seconds*INK_HZ;t++) {
        if(((uint64_t)t*fps)%INK_HZ<fps) {
            raw_frame(&g); emitted++;
            if(trace) fprintf(trace,"%"PRIu32",%"PRIu64",%"PRIi64",%"PRIi64",%"PRIu32",%"PRIu32",%d,%d,%d,%u,%u,%"PRIu32",%"PRIu32",%"PRIu32",%"PRIu32",%"PRIu32",%"PRIu32",%u,%u,%u,%u,%u,%u,%u,%"PRIu32",%"PRIu32",%"PRIu32"\n",
                g.tick,g.distance,(int64_t)g.world_origin+g.x,(int64_t)g.world_origin+g.camera,
                g.rolls,g.p[g.on].id,g.x,g.y,g.face,g.air,g.hp,g.coins,g.kills,
                g.encounters_cleared,g.encounters_generated,g.side_left,g.side_right,
                g.phase,g.gait_phase,g.gait_speed,g.nprops,g.hop,g.hop_prepare,g.hop_land,
                g.hops,g.hops_left,g.hops_right);
        }
        ink_step(&g,0);
    }
    if(trace && fclose(trace)) { perror(trace_path); return 2; }
    if(fflush(stdout)) { perror("raw output"); return 2; }
    fprintf(stderr,"Rendered %u frames, seed=%u, distance=%"PRIu64"px, encounters=%"PRIu32", recycles=%"PRIu32", tick=%"PRIu32".\n",
            emitted,seed,g.distance,g.encounters_cleared,g.rolls,g.tick);
    return 0;
}
