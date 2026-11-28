/* SPDX-License-Identifier: GPL-3.0-only
 * Cherry Rain. World units are approximately one LCD pixel at the tree's
 * center. The camera orbits a single shared-vertex tree mesh. */
#include "cherry_scene.h"

#define WIDTH 240
#define HEIGHT 240
#define COUNT(a) ((unsigned)(sizeof(a)/sizeof((a)[0])))
#define ORBIT_MS 120000u
#ifdef __APPLE__
#define SCENE_POOL
#else
#define SCENE_POOL __attribute__((section(".pool")))
#endif

typedef struct { int16_t x,y,z; uint8_t shade; } WoodVertex;
typedef struct { uint16_t a,b,c; } Face;
typedef struct { int16_t x,y,z,ex,ey,ez; uint8_t branch,wa,wb,radius; } Twig;
typedef struct { int16_t x,y,z; uint8_t branch,weight,tone,size,style; } Flower;
typedef struct { int16_t x,y,z; } World;
typedef struct { uint8_t r,g,b; } Color;
#include "cherry_model.inc"
#include "cherry_hues.inc"

typedef struct { int16_t x,y; uint8_t depth; } Screen; /* x,y in quarter pixels */
typedef struct { unsigned branch; uint32_t start,end; uint8_t strength,origin; } Arrival;
typedef struct { World start; uint32_t when; uint16_t duration,phase; uint8_t leaf,valid,palette; } Petal;
static uint8_t depth_buffer[WIDTH*HEIGHT] SCENE_POOL;
static Screen wood_screen[COUNT(wood_vertices)];
static uint16_t *canvas;
static uint16_t bark[16], sky[4][HEIGHT][4], soil[HEIGHT][4], rain_color[3];
typedef struct { uint16_t bloom[4][8], leaf[4]; } CanopyInk;
static CanopyInk canopy[3];
static const uint8_t branch_palette[8] = {1,2,0,1,0,2,1,0};
static uint16_t last_hue_phase;
static Arrival arrivals[8];
static Petal petals[32];
static uint32_t seen_hit[8], ambient_slot;
static uint8_t write_petal;
static int displacement[8], yaw_sin,yaw_cos;
static uint16_t camera_phase;
/* Sky longitude in turns / 65536, relative to the middle of the screen. */
static int16_t horizon_bearing[WIDTH];
static uint8_t ridges[4][1024];

static int bounded(int n,int lo,int hi) { return n<lo?lo:n>hi?hi:n; }
static int minval(int a,int b) {return a<b?a:b;}
static int maxval(int a,int b) {return a>b?a:b;}
static int wave(uint32_t phase)
{
    unsigned entry=(phase>>8)&255u, frac=phase&255u;
    return sine_table[entry]+((sine_table[entry+1]-sine_table[entry])*(int)frac>>8);
}
static uint16_t wire(int r,int g,int b)
{
    uint16_t value=(uint16_t)((bounded(r,0,255)>>3)<<11 |
                              (bounded(g,0,255)>>2)<<5 | (bounded(b,0,255)>>3));
    return (uint16_t)(value>>8 | value<<8);
}
static uint16_t mix(Color a,Color b,int k,int d)
{
    return wire(a.r+((b.r-a.r)*k>>8)+d,a.g+((b.g-a.g)*k>>8)+d/2,
                a.b+((b.b-a.b)*k>>8)+d);
}
static void update_canopy(uint32_t now)
{
    /* 4096 positions at 16 ms each. The phase also wraps continuously at
     * uint32_t rollover. Only these small palettes change between frames. */
    unsigned phase=(now>>4)&4095u;
    if (phase==last_hue_phase) return;
    last_hue_phase=(uint16_t)phase;
    int spread=(16384-wave((phase<<4)+16384u))>>9;
    for (int group=0;group<3;++group) {
        unsigned local=(unsigned)((int)phase+(group-1)*spread)&4095u;
        unsigned a=local>>8,b=(a+1)&15u,k=local&255u;
        for (unsigned tone=0;tone<9;++tone) {
            const Color from=canopy_hues[a][tone],to=canopy_hues[b][tone];
            Color hue={
                (uint8_t)((from.r*(256u-k)+to.r*k+128u)>>8),
                (uint8_t)((from.g*(256u-k)+to.g*k+128u)>>8),
                (uint8_t)((from.b*(256u-k)+to.b*k+128u)>>8)
            };
            for (int fog=0;fog<4;++fog) {
                if (tone==8)
                    canopy[group].leaf[fog]=mix(hue,(Color){114,130,123},(3-fog)*27,0);
                else
                    canopy[group].bloom[fog][tone]=mix(hue,(Color){115,114,131},(3-fog)*19,0);
            }
        }
    }
}
static uint32_t hash32(uint32_t n)
{
    n ^= n>>16; n *= 0x7feb352du; n ^= n>>15; n *= 0x846ca68bu; return n^(n>>16);
}
static Screen project(int x,int y,int z)
{
    /* A perspective camera elevated nine degrees and aimed at the lower canopy. */
    int vx=(x*yaw_cos-z*yaw_sin)>>14, vz=(x*yaw_sin+z*yaw_cos)>>14;
    int h=y-316;
    int vy=(253*h-40*vz)>>8, forward=(253*vz+40*h)>>8;
    int focal=2176, denominator=focal-forward;
    Screen out={(int16_t)(476+vx*focal/denominator),(int16_t)(496-vy*focal/denominator),
                (uint8_t)bounded(129+(forward>>2),1,254)};
    return out;
}
static void pixel(int x,int y,int depth,uint16_t color)
{
    if ((unsigned)x>=WIDTH || (unsigned)y>=HEIGHT) return;
    int index=y*WIDTH+x;
    if(depth>=depth_buffer[index]) {
        depth_buffer[index]=(uint8_t)depth;
        canvas[index]=color;
    }
}
static int dither_phase(int x,int y)
{
    static const uint8_t threshold[16]={0,1,3,2,2,3,1,0,3,2,0,1,1,0,2,3};
    return threshold[(y&3)*4+(x&3)];
}
static void init_horizon_bearings(void)
{
    /* At the camera's elevation, a horizontal ray has forward depth
     * 253/256 of its horizontal range. Invert the perspective projection
     * once per screen column so sky and scene use the same field of view. */
    for (int x=0; x<WIDTH; ++x) {
        int offset=x-119;
        int distance=offset<0?-offset:offset;
        unsigned lo=0, hi=8192;
        while (lo<hi) {
            unsigned mid=(lo+hi)/2u;
            if (wave(mid)*544 < distance*253*wave(mid+16384u)/256) lo=mid+1u;
            else hi=mid;
        }
        horizon_bearing[x]=(int16_t)(offset<0?-(int)lo:(int)lo);
    }
}

static int ridge_height(unsigned layer, uint16_t bearing)
{
    unsigned col=bearing>>6, frac=bearing&63u;
    return (int)((ridges[layer][col]*(64u-frac)+ridges[layer][(col+1u)&1023u]*frac+32u)>>6);
}

static void background(void)
{
    int y;
    /* A point beyond the trunk has negative world z in the opening view.
     * project() moves that point right as the camera turns toward the trunk. */
    unsigned moon_phase=(uint16_t)(1460u+camera_phase);
    int moon_cos=wave(moon_phase+16384u);
    int moon_x=moon_cos>8192 ? 119+wave(moon_phase)*544/((253*moon_cos+128)>>8) : -100;
    for(y=0;y<HEIGHT;++y) {
        const uint16_t *row=sky[0][y];
        for(int x=0;x<WIDTH;++x) {
            int phase=dither_phase(x,y);
            canvas[y*WIDTH+x]=row[phase];
        }
    }
    for(int x=0;x<WIDTH;++x) {
        uint16_t bearing=(uint16_t)(horizon_bearing[x]-camera_phase);
        int h0=ridge_height(0,bearing),h1=ridge_height(1,bearing);
        int h2=ridge_height(2,bearing),ground=ridge_height(3,bearing);
        for(y=h0;y<ground;++y) {
            int layer=y<h1?1:y<h2?2:3;
            canvas[y*WIDTH+x]=sky[layer][y][dither_phase(x,y)];
        }
        for(y=ground;y<HEIGHT;++y) {
            canvas[y*WIDTH+x]=soil[y][dither_phase(x,y)];
        }
    }
    for(int dy=-12;dy<=12;++dy) for(int dx=-12;dx<=12;++dx) {
        int x=moon_x+dx,y=42+dy,d2=dx*dx+dy*dy;
        if((unsigned)x>=WIDTH || d2>144) continue;
        int edge=d2>125?54:96;
        /* A faint veil crosses the lower crescent of the disk. */
        if(dy>4 && dy<8) edge-=19;
        canvas[y*WIDTH+x]=mix((Color){82,105,116},(Color){238,222,195},edge,0);
    }
}
static int edge(int ax,int ay,int bx,int by,int px,int py)
{
    return (bx-ax)*(py-ay)-(by-ay)*(px-ax);
}
static void wood(void)
{
    for(unsigned i=0;i<COUNT(wood_vertices);++i) {
        const WoodVertex *v=&wood_vertices[i];
        wood_screen[i]=project(v->x,v->y,v->z);
    }
    for(unsigned i=0;i<COUNT(wood_faces);++i) {
        const Face *f=&wood_faces[i];
        const Screen a=wood_screen[f->a],b=wood_screen[f->b],c=wood_screen[f->c];
        int area=edge(a.x,a.y,c.x,c.y,b.x,b.y);
        if(area<=0) continue;
        int minx=(minval(a.x,minval(b.x,c.x))+1)>>2, maxx=(maxval(a.x,maxval(b.x,c.x))-2)>>2;
        int miny=(minval(a.y,minval(b.y,c.y))+1)>>2, maxy=(maxval(a.y,maxval(b.y,c.y))-2)>>2;
        minx=maxval(minx,0); maxx=minval(maxx,WIDTH-1);
        miny=maxval(miny,0); maxy=minval(maxy,HEIGHT-1);
        int sa=wood_vertices[f->a].shade,sb=wood_vertices[f->b].shade,sc=wood_vertices[f->c].shade;
        for(int y=miny;y<=maxy;++y) for(int x=minx;x<=maxx;++x) {
            int px=x*4+2,py=y*4+2;
            int wa=edge(b.x,b.y,a.x,a.y,px,py); /* opposite c */
            int wb=edge(c.x,c.y,b.x,b.y,px,py); /* opposite a */
            int wc=area-wa-wb;
            if(wa<0 || wb<0 || wc<0) continue;
            int d=a.depth+(wa*((int)c.depth-a.depth)+wc*((int)b.depth-a.depth))/area;
            int s=bounded(sa+(wa*(sc-sa)+wc*(sb-sa))/area,0,15);
            pixel(x,y,d,bark[s]);
        }
    }
}
static void line(Screen a,Screen b,uint16_t color,int fat)
{
    int dx=b.x-a.x,dy=b.y-a.y;
    int n=(maxval(dx<0?-dx:dx,dy<0?-dy:dy)+3)>>2;
    if(!n)n=1;
    int sx=(int)a.x*256,sy=(int)a.y*256, sd=(int)a.depth*256;
    int ix=dx*256/n,iy=dy*256/n,id=((int)b.depth-a.depth)*256/n;
    for(int k=0;k<=n;++k) {
        int x=(sx+512)>>10,y=(sy+512)>>10,d=sd>>8;
        pixel(x,y,d,color);
        if(fat) pixel(x,y+1,d,color);
        sx+=ix;sy+=iy;sd+=id;
    }
}
static void spray(void)
{
    for(unsigned i=0;i<COUNT(twigs);++i) {
        const Twig *t=&twigs[i]; int offset=displacement[t->branch];
        Screen a=project(t->x,t->y+((offset*t->wa)>>8),t->z);
        Screen b=project(t->ex,t->ey+((offset*t->wb)>>8),t->ez);
        line(a,b,bark[t->radius>8?4:8],t->radius>=11);
    }
    for(unsigned i=0;i<COUNT(flowers);++i) {
        const Flower *f=&flowers[i];
        Screen p=project(f->x,f->y+((displacement[f->branch]*f->weight)>>8),f->z);
        int x=(p.x+2)>>2,y=(p.y+2)>>2,depth=p.depth;
        int fog=bounded((depth-46)>>5,0,3);
        const CanopyInk *colors=&canopy[branch_palette[f->branch]];
        uint16_t ink=colors->bloom[fog][f->tone];
        if(f->style==8) {
            int dir=(i&1)?1:-1;
            pixel(x-1,y+dir,depth,colors->leaf[fog]);pixel(x,y,depth,colors->leaf[fog]);pixel(x+1,y,depth,colors->leaf[fog]);
            continue;
        }
        int r=f->size;
        int side=(f->style&1u)?1:-1;
        pixel(x,y,depth,ink);
        if(r>9) pixel(x+side,y,depth,ink);
        if(r>11) pixel(x,y-1,depth,ink);
        if(r>14) pixel(x-side,y,depth,ink);
        if(r>15) pixel(x,y+1,depth,ink);
        if(r>17) {
            pixel(x+side,y-1,depth,ink);
            if(f->style<2) pixel(x-side,y+1,depth,ink);
            else pixel(x+side,y+1,depth,ink);
        }
        if(r>19 && f->style==2) {
            pixel(x-1,y-1,depth,colors->bloom[fog][minval(f->tone+1,7)]);
            pixel(x+2,y-1,depth,ink);
            pixel(x,y,depth,colors->bloom[fog][f->tone?f->tone-1:0]);
        }
    }
}
static World ground_bits[170];
static World grass[180];
static uint8_t ground_kind[COUNT(ground_bits)];
static void meadow(void)
{
    /* Attached to the ground plane, so petals, shadow and roots turn together. */
    Screen center=project(-28,0,14);
    int cx=center.x>>2,cy=center.y>>2;
    for(int dy=-3;dy<=3;++dy) for(int dx=-29;dx<=29;++dx)
        if(dx*dx+dy*dy*84<770)
            pixel(cx+dx,cy+dy,1,dy*dy*84+dx*dx<430?wire(91,110,96):wire(103,121,102));
    for(unsigned i=0;i<COUNT(grass);++i) {
        World w=grass[i]; Screen p=project(w.x,0,w.z);
        int x=p.x>>2,y=p.y>>2;
        if(y<184 || (unsigned)x>=WIDTH || (unsigned)y>=HEIGHT) continue;
        uint16_t blade=(i%5==0)?wire(143,155,130):wire(117,137,114);
        pixel(x,y,p.depth,blade);
        if(i%3==1) pixel(x+1,y-1,p.depth,blade);
        if(i%7==0) pixel(x-1,y-1,p.depth,blade);
    }
    for(unsigned i=0;i<COUNT(ground_bits);++i) {
        World w=ground_bits[i]; Screen p=project(w.x,0,w.z);
        int x=p.x>>2,y=p.y>>2,k=ground_kind[i];
        if(y<180 || y>216) continue;
        const CanopyInk *colors=&canopy[i%3u];
        uint16_t color=k>5?colors->leaf[1]:colors->bloom[0][k+1];
        pixel(x,y,p.depth,color);
        if((i&3)==0) pixel(x+1,y,p.depth,color);
    }
}
static void new_petal(unsigned branch,uint32_t when,unsigned seed,int leaf)
{
    uint32_t h=hash32(seed);
    Petal *p=&petals[write_petal++%COUNT(petals)];
    p->start=canopy_targets[branch];p->palette=branch_palette[branch];
    p->when=when;p->phase=(uint16_t)h;
    p->duration=(uint16_t)((leaf?5900:3800)+(h>>19)%2700);
    p->leaf=(uint8_t)leaf;p->valid=1;
}
static void falling(uint32_t now)
{
    for(unsigned i=0;i<COUNT(petals);++i) {
        Petal *p=&petals[i];
        if(!p->valid)continue;
        uint32_t age=now-p->when;
        if(age>(uint32_t)p->duration+9500) { p->valid=0; continue; }
        int k=age>=p->duration?1024:(int)(age*1024/p->duration);
        int arch=wave((unsigned)k*32)>>5;
        int drift=wave(p->phase+k*(p->leaf?78u:104u))>>7;
        int x=p->start.x+(k*(p->leaf?84:46)>>10)+(arch*drift>>11);
        int z=p->start.z+(k*16>>10)+(arch*(wave(p->phase+k*58u)>>8)>>10);
        int y=p->start.y-(p->start.y*k>>10);
        Screen s=project(x,y,z);
        int sx=(s.x+2)>>2,sy=(s.y+2)>>2,wing=wave(p->phase+k*103u);
        const CanopyInk *colors=&canopy[p->palette];
        uint16_t color=p->leaf?colors->leaf[3]:colors->bloom[3][7];
        pixel(sx,sy,s.depth,color);pixel(sx+1,sy,s.depth,color);
        if(k==1024 || wing>0) pixel(sx-1,sy+(k<1024 && wing>9000),s.depth,color);
        if(p->leaf) {pixel(sx+2,sy,s.depth,color);pixel(sx,sy-1,s.depth,color);}
        else if(wing>4800 && k<1024) pixel(sx,sy-1,s.depth,color);
    }
}
static void rain_drops(uint32_t now,const uint32_t hits[8],const uint8_t strengths[8],int rain)
{
    for(unsigned i=0;i<COUNT(arrivals);++i) {
        const Arrival *a=&arrivals[i];
        uint32_t elapsed=now-a->start,duration=a->end-a->start;
        if(!a->strength || !duration || elapsed>=duration)continue;
        int progress=(int)(elapsed*1024/duration);
        World w=canopy_targets[a->branch];
        World from = {w.x + (228*4-w.y)/18, 228*4, w.z};
        if (a->origin) from = canopy_targets[a->origin-1u];
        int sideways = 1024-progress;
        int vertical = 1024-(progress*progress>>10);
        int x = w.x + (from.x-w.x)*sideways/1024;
        int y = w.y + (from.y-w.y)*vertical/1024;
        int z = w.z + (from.z-w.z)*sideways/1024;
        Screen low=project(x,y,z);
        Screen high=project(x+(from.x-w.x)/32,y+8+progress/95,z+(from.z-w.z)/32);
        line(high,low,rain_color[2],0);
    }
    for(unsigned i=0;i<8;++i) {
        uint32_t age=now-hits[i];
        if(!hits[i] || !strengths[i] || age>300)continue;
        World w=canopy_targets[i];
        for(unsigned j=0;j<3;++j) {
            int dir=(int)j-1;
            int dx=dir*(4+(int)age/16);
            int dy=(int)age*(300-(int)age)/1900;
            Screen s=project(w.x+dx,(w.y+displacement[i])+dy,w.z+((int)j-1)*4);
            pixel(s.x>>2,s.y>>2,s.depth+1,rain_color[2]);
        }
    }
    /* A few dim threads of rain in the air. They have no impact or voice. */
    for(int i=0;i<rain/16;++i) {
        uint32_t h=hash32((unsigned)i+213);
        int x=(int)(h%242),y=(int)((now/(6u+(h&3u))+((h>>9)&255u))%210u)-12;
        if(y<0) continue;
        for(int j=0;j<3;++j) pixel(x,y+j,2,rain_color[0]);
    }
}
void cherry_scene_set_drop(unsigned slot,unsigned branch,uint32_t start,uint32_t end,uint8_t strength,uint8_t origin)
{
    if(slot>=4) return;
    arrivals[slot]=(Arrival){branch&7u,start,end,strength,origin<=8u?origin:0u};
}
void cherry_scene_drops(const uint32_t due[8])
{
    for(unsigned i=0;i<8;++i)
        arrivals[i]=(Arrival){i,due[i]-560u,due[i],(uint8_t)(due[i]?80:0),0};
}
void cherry_scene_init(void)
{
    last_hue_phase=UINT16_MAX;
    update_canopy(0);
    for(unsigned i=0;i<16;++i) bark[i]=wire(wood_colors[i].r,wood_colors[i].g,wood_colors[i].b);
    const int dith[4]={0,4,6,2};
    for(int y=0;y<HEIGHT;++y) for(int j=0;j<4;++j) {
        int level=bounded(y*256/167,0,256);
        sky[0][y][j]=mix((Color){48,70,84},(Color){193,198,183},level,dith[j]);
        for(int k=1;k<4;++k) {
            Color near=k==1?(Color){150,164,161}:k==2?(Color){140,157,151}:(Color){125,146,136};
            sky[k][y][j]=mix(near,(Color){181,190,171},bounded((y-116)*2,0,115),dith[j]);
        }
    }
    init_horizon_bearings();
    for(int u=0;u<1024;++u) for(int k=0;k<4;++k) {
        int h=k==3?186:127+k*15;
        int a=wave((unsigned)(u*(k==3?576:960)+k*6200))>>11;
        int b=wave((unsigned)(u*(k==3?1088:2496)+k*5800))>>(k==3?13:12);
        int c=wave((unsigned)(u*6080+k*12000))>>(k==3?15:14);
        ridges[k][u]=(uint8_t)(h+a+b+c);
    }
    for(int y=0;y<HEIGHT;++y) for(int j=0;j<4;++j)
        soil[y][j]=mix((Color){133,149,127},(Color){114,132,111},bounded((y-179)*4,0,256),dith[j]);
    rain_color[0]=wire(157,179,180);rain_color[1]=wire(196,210,204);rain_color[2]=wire(222,232,223);
    for(unsigned i=0;i<COUNT(grass);++i) {
        uint32_t h=hash32(i+728u);
        grass[i]=(World){(int16_t)(((int)(h%387)-193)*4),0,
                         (int16_t)(((int)((h>>12)%369)-184)*4)};
    }
    for(unsigned i=0;i<COUNT(ground_bits);++i) {
        uint32_t h=hash32(i+51),g=hash32(h);int radius=(int)((h>>18)%74);
        int x=-9*4+((wave(g)*radius)>>12),z=4*4+((wave(g+16384)*radius)>>12);
        ground_bits[i]=(World){(int16_t)x,0,(int16_t)z};
        ground_kind[i]=(uint8_t)(h%8);
    }
    for(unsigned i=0;i<COUNT(petals);++i) petals[i].valid=0;
    for(unsigned i=0;i<8;++i) {seen_hit[i]=0;arrivals[i].strength=0;}
    write_petal=0;ambient_slot=0;
}
void cherry_scene_draw(uint16_t *pixels,uint32_t now,const uint32_t hits[8],
                       const uint8_t strengths[8],int rain)
{
    canvas=pixels;
    update_canopy(now);
    uint32_t phase=(now%ORBIT_MS)*8192u/15000u;
    camera_phase=(uint16_t)phase;
    yaw_sin=wave(phase);yaw_cos=wave(phase+16384);
    for(unsigned i=0;i<8;++i) {
        displacement[i]=wave(now*6u+i*6700u)>>12;
        if(!hits[i] || !strengths[i])continue;
        uint32_t age=now-hits[i];
        if(age<950) {
            int amplitude=10+strengths[i]/5,remaining=950-(int)age;
            int damp=remaining*remaining/950;
            displacement[i]-=((wave(age*137u)*amplitude>>14)*damp)/950;
        }
        if(hits[i]!=seen_hit[i]) {
            seen_hit[i]=hits[i];
            if(age<1800) new_petal(i,hits[i],hits[i]^i,0);
        }
    }
    /* Independent leaf clock: landing is solely visual. */
    uint32_t slot=now/7450u+(now%7450u>=2400u);
    if(slot!=ambient_slot) {
        ambient_slot=slot;
        if(slot) new_petal(hash32(slot)&7u,slot*7450u-5050u,slot+63u,1);
    }
    for(unsigned i=0;i<sizeof(depth_buffer);++i) depth_buffer[i]=0;
    background();meadow();wood();spray();rain_drops(now,hits,strengths,bounded(rain,0,100));falling(now);
}
