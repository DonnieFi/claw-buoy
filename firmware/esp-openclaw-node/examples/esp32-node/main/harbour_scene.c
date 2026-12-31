/* Original 320x240 pixel art. Render into an arbitrary RGB565 rectangle.
 * In particular this never needs a full framebuffer on the ESP32. */
#include "harbour.h"

enum {
    INK = 0x10152b, NIGHT = 0x101b32, PANEL = 0x192942, LINE = 0x304362,
    PAPER = 0xfff3d9, DIM = 0x98b4cb, MINT = 0x64ebc4, GOLD = 0xffca70,
    CORAL = 0xff7968, LILAC = 0xc7a3ff, WATER = 0x255577,
};

typedef struct {
    uint16_t *pixels;
    int left, top, right, bottom, stride;
} canvas_t;

static void box(canvas_t *c, int x, int y, int w, int h, uint32_t rgb)
{
    if (y >= c->bottom || y + h <= c->top || x >= c->right || x + w <= c->left) return;
    int right = x + w, bottom = y + h;
    if (right > c->right) right = c->right;
    if (bottom > c->bottom) bottom = c->bottom;
    if (x < c->left) x = c->left;
    if (y < c->top) y = c->top;
    uint16_t colour = (uint16_t)(((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x7e0) | ((rgb >> 3) & 31));
    for (; y < bottom; ++y) {
        uint16_t *row = c->pixels + (y - c->top) * c->stride + x - c->left;
        for (int i = x; i < right; ++i) *row++ = colour;
    }
}

/* Hand-set 5x7 face: labels use the same small alphabet as the feed. */
static const uint8_t font[91][7] = {
    ['A']={14,17,17,31,17,17,17}, ['B']={30,17,17,30,17,17,30},
    ['C']={15,16,16,16,16,16,15}, ['D']={30,17,17,17,17,17,30},
    ['E']={31,16,16,30,16,16,31}, ['F']={31,16,16,30,16,16,16},
    ['G']={15,16,16,23,17,17,15}, ['H']={17,17,17,31,17,17,17},
    ['I']={31,4,4,4,4,4,31},       ['J']={7,2,2,2,2,18,12},
    ['K']={17,18,20,24,20,18,17}, ['L']={16,16,16,16,16,16,31},
    ['M']={17,27,21,21,17,17,17}, ['N']={17,25,25,21,19,19,17},
    ['O']={14,17,17,17,17,17,14}, ['P']={30,17,17,30,16,16,16},
    ['Q']={14,17,17,17,21,18,13}, ['R']={30,17,17,30,20,18,17},
    ['S']={15,16,16,14,1,1,30},   ['T']={31,4,4,4,4,4,4},
    ['U']={17,17,17,17,17,17,14}, ['V']={17,17,17,17,17,10,4},
    ['W']={17,17,17,21,21,27,17}, ['X']={17,17,10,4,10,17,17},
    ['Y']={17,17,10,4,4,4,4},     ['Z']={31,1,2,4,8,16,31},
    ['0']={14,17,19,21,25,17,14}, ['1']={4,12,4,4,4,4,14},
    ['2']={14,17,1,2,4,8,31},     ['3']={30,1,1,14,1,1,30},
    ['4']={2,6,10,18,31,2,2},     ['5']={31,16,16,30,1,1,30},
    ['6']={14,16,16,30,17,17,14}, ['7']={31,1,2,2,4,8,8},
    ['8']={14,17,17,14,17,17,14}, ['9']={14,17,17,15,1,1,14},
    ['.']={0,0,0,0,0,6,6},        [':']={0,6,6,0,6,6,0},
    ['/']={1,1,2,4,8,16,16},      ['-']={0,0,0,31,0,0,0},
    ['+']={0,4,4,31,4,4,0},       ['#']={10,10,31,10,31,10,10},
};

static int length(const char *s)
{
    int n = 0;
    while (s[n]) ++n;
    return n;
}

static void text(canvas_t *c, int x, int y, const char *s, int scale, uint32_t colour)
{
    if (y + scale * 7 <= c->top || y >= c->bottom) return;
    for (; *s; ++s, x += scale * 6) {
        unsigned ch = (uint8_t)*s;
        if (ch > 'Z' || x >= c->right || x + scale * 5 <= c->left) continue;
        for (int row = 0; row < 7; ++row) {
            int top = y + row * scale;
            if (top >= c->bottom || top + scale <= c->top) continue;
            for (int col = 0; col < 5; ++col)
                if (font[ch][row] & (16 >> col))
                    box(c, x + col * scale, top, scale, scale, colour);
        }
    }
}

static void centre(canvas_t *c, int y, const char *s, int scale, uint32_t colour)
{
    text(c, (320 - (length(s) * 6 - 1) * scale) / 2, y, s, scale, colour);
}

static char *digits(char *p, unsigned n, int minimum)
{
    if (n >= 10 || minimum > 1) p = digits(p, n / 10, minimum - 1);
    *p++ = (char)('0' + n % 10);
    *p = 0;
    return p;
}

static char *compact(char *p, uint32_t n)
{
    if (n == HS_UNKNOWN) {
        *p++ = '-';
        *p++ = '-';
    } else if (n >= 1000000) {
        p = digits(p, n / 1000000, 1);
        *p++ = 'M';
    } else if (n >= 1000) {
        p = digits(p, n / 1000, 1);
        *p++ = 'K';
    } else {
        return digits(p, n, 1);
    }
    *p = 0;
    return p;
}

static void anchor(canvas_t *c, int x, int y)
{
    box(c,x+6,y,8,6,CORAL);
    box(c,x+8,y+2,4,2,NIGHT);
    box(c,x+8,y+6,4,12,CORAL);
    box(c,x+4,y+8,12,2,CORAL);
    box(c,x+4,y+14,12,2,CORAL);
    for (int i = 0; i < 2; ++i) {
        int b = x + i*16;
        box(c,b,y+10,4,4,CORAL);
        box(c,b+(i?-2:2),y+12,4,2,CORAL);
    }
}

static void header(canvas_t *c, const hs_frame_t *f)
{
    box(c,0,0,320,28,NIGHT);
    anchor(c,11,5);
    text(c,39,7,"OPENCLAW",2,PAPER);
    const char *badge = f->demo ? "DEMO" : "LIVE";
    uint32_t tone = f->demo ? GOLD : MINT;
    if (f->status == HS_OFFLINE) { badge = "OFF"; tone = CORAL; }
    if (f->status == HS_STALE) { badge = "STALE"; tone = GOLD; }
    if (f->status == HS_WAITING) { badge = "LINK"; tone = DIM; }
    box(c,156,11,8,6,tone);
    box(c,158,9,4,10,tone);
    text(c,171,7,badge,2,tone);
    char clock[12] = "--:--";
    if (f->minute >= 0 && f->minute < 1440) {
        char *p = digits(clock, (unsigned)f->minute / 60, 2);
        *p++ = ':';
        digits(p, (unsigned)f->minute % 60, 2);
    }
    text(c,250,7,clock,2,PAPER);
}

static void sparkle(canvas_t *c, int x, int y, int size, uint32_t colour)
{
    box(c,x-size,y,size*2+2,2,colour);
    box(c,x,y-size,2,size*2+2,colour);
}

/* Blue hour above the harbour. All motion is tied to the local animation tick,
 * not invented measurements of how quickly an agent is generating tokens. */
static void sky(canvas_t *c, unsigned t, int seats)
{
    static const uint32_t bands[] = {
        0x242653,0x303469,0x41427c,0x56508a,0x725e96,
        0x91689b,0xb9749a,0xde8598,0xf69a8c,0xffb28d,
    };
    for (int i = 0; i < 10; ++i) box(c,0,28+6*i,320,6,bands[i]);
    for (int i = 0; i < 21; ++i) {
        int x = (i * 79 + 11) % 313;
        int y = 31 + (i * 17) % 29;
        unsigned n = (i*5 + t/2) % 17;
        sparkle(c,x,y,n == 0 ? 2 : 0,n < 3 ? PAPER : 0xada4cd);
    }
    int m = seats == 2 ? 159 : 220;
    box(c,m-6,33,12,20,0xffdc9a);
    box(c,m-8,35,16,16,0xffdc9a);
    box(c,m-10,39,20,8,0xffdc9a);
    box(c,m-6,33,10,18,PAPER);
    box(c,m-8,35,14,14,PAPER);
    box(c,m-10,39,18,6,PAPER);
    box(c,m+2,43,4,4,0xffdc9a);
    box(c,m-4,39,2,2,0xffdc9a);
    for (int i = 0; i < 4; ++i) {
        int x = (int)((i*97+t/6+30)%365)-37;
        int y = 54+(i*7)%14;
        box(c,x,y,37,2,0xc989aa);
        box(c,x+8,y-2,20,2,0xbe82a9);
        box(c,x+14,y-4,10,2,0xb97ba6);
        box(c,x+40,y,6,2,0xce8fa7);
    }
    /* Far shore: sloping headlands behind the lit windows. */
    for (int i = 0; i < 40; ++i) {
        int p = i % 14;
        int h = (p < 7 ? p : 14-p) * 2 + 2;
        box(c,i*8,88-h,8,h,0x705682);
    }
    for (int i = 0; i < 28; ++i) {
        int x = i*12-3, h = 4 + (i*7)%12;
        if (i > 21) h += 4;
        box(c,x,88-h,10,h,0x3b3e68);
        box(c,x+2,86-h,6,3,0x3b3e68);
        for (int j = 0; j < h - 3; j += 5)
            box(c,x+2+(j%2)*4,90-h+j,2,2,(i+j)%3 ? 0xf7b37f : 0x8179a6);
    }
    box(c,0,86,320,2,0x253252);
}

static void sea(canvas_t *c, unsigned t)
{
    box(c,0,88,320,25,WATER);
    box(c,0,88,320,5,0x457095);
    box(c,0,93,320,5,0x326989);
    for (int i = 0; i < 56; ++i) {
        int x = (i * 41 + (int)(t % 16) * (i % 2 ? 1 : -1)) % 320;
        box(c,x,89 + (i*13)%22,4 + (i%5)*2,1+(i%2),i%3 ? 0x5094aa : 0x77c7c8);
    }
    for (int i = 0; i < 6; ++i) {
        int dx = (int)((t/2 + i*3) % 5) * 2;
        box(c,19+dx,89+i*4,13-i,2,i%2 ? 0xdb8b84 : GOLD);
        box(c,301-dx,89+i*4,11-i,2,i%2 ? 0x9980a4 : 0xffb278);
    }
}

static void lighthouse(canvas_t *c, unsigned t)
{
    int beam = (int)(t%32);
    if (beam > 16) beam = 32-beam;
    for (int i = 0; i < beam; ++i) {
        int h = 1+i/4;
        box(c,31+i*4,54-h,4,h*2,i < 6 ? 0xffd994 : 0xe6a297);
    }
    box(c,0,82,47,7,0x1b2949);
    box(c,6,78,32,6,0x1b2949);
    box(c,15,74,20,6,0x1b2949);
    box(c,17,59,16,19,INK);
    box(c,19,59,12,19,0xffddb6);
    box(c,27,60,4,18,0xd9948e);
    box(c,19,65,12,6,0xe55556);
    box(c,23,73,4,5,INK);
    box(c,15,57,20,3,INK);
    box(c,18,49,14,8,INK);
    box(c,20,50,10,7,GOLD);
    box(c,22,50,6,7,PAPER);
    box(c,16,47,18,3,INK);
    box(c,19,44,12,3,0xf66a56);
    box(c,22,42,6,2,0xf66a56);
    box(c,24,37,2,5,INK);
    box(c,26,37,6,3,CORAL);
    if (beam > 12) sparkle(c,24,52,4,0xfff4a9);
}

static void pier(canvas_t *c)
{
    box(c,0,112,320,16,INK);
    box(c,0,113,320,3,0xe98f66);
    box(c,0,116,320,5,0xa2514c);
    box(c,0,122,320,4,0x603953);
    for (int i = 0; i < 8; ++i) {
        box(c,i*46+7,113,2,8,0x703d4a);
        box(c,i*46+15,117,10,1,0xcf7157);
        box(c,i*46+35,117,2,2,0x603953);
        box(c,i*46+28,122,2,4,INK);
    }
    for (int i = 0; i < 2; ++i) {
        int x = i ? 307 : 1;
        box(c,x,97,12,28,INK);
        box(c,x+2,99,8,24,0x754854);
        box(c,x+2,99,8,3,0xe09063);
        box(c,x,105,12,3,0xf0c47e);
        box(c,x,109,12,2,0xe2a56e);
    }
}

typedef struct { uint32_t shell, shade, light, blush; } paint_t;
static const paint_t paint[] = {
    {0xf95352,0xb32e4f,0xff9971,0xffae85},
    {0x37cfbc,0x188599,0x99f4d0,0xffb59e},
    {0xae80f3,0x704ba8,0xe0bbff,0xffb1c6},
};

static void sprite(canvas_t *c, int x, int y, const char *const *art, const paint_t *p)
{
    for (int r = 0; art[r]; ++r) {
        int py = y + r*3;
        if (py >= c->bottom) break;
        if (py+3 <= c->top) continue;
        for (int col = 0; art[r][col]; ++col) {
            uint32_t ink;
            switch (art[r][col]) {
            case 'K': ink = INK; break;
            case 'S': ink = p->shade; break;
            case 'L': ink = p->light; break;
            case 'R': ink = p->shell; break;
            default: continue;
            }
            box(c,x+col*3,py,3,3,ink);
        }
    }
}

static void claw(canvas_t *c, int x, int y, const paint_t *p)
{
    static const char *const art[] = {
        "..KK..K.", ".KLK.KRK", "KLRKKRRK", "KLRRRRSK",
        "KRRRRSSK", ".KRSSSK.", "..KKKK..", 0,
    };
    sprite(c,x,y,art,p);
}

static void lobster(canvas_t *c, int x, int seat, unsigned t, bool typing, bool nap, bool wave)
{
    const paint_t *p = &paint[seat];
    static const char *const body[] = {
        ".....KKKKKKKK.....", "...KKLLLLLLLLKK...", "..KLLRRRRRRRRRRK..",
        ".KLLRRRRRRRRRRRSK.", ".KLRRRRRRRRRRRRSK.", "KLRRRRRRRRRRRRRRSK",
        "KLRRRRRRRRRRRRRRSK", "KRRRRRRRRRRRRRRRSK", "KRRRRRRRRRRRRRRRSK",
        "KRRRRRRRRRRRRRRRSK", ".KRRRRRRRRRRRRSSK.", ".KSRRRRRRRRRRSSSK.",
        "..KSSRRRRRRRSSSK..", "...KKSSSSSSSSKK...", ".....KKKKKKKK.....", 0,
    };
    int bob = (t/2 + seat)%2 ? 2 : 0;
    int y = (nap ? 76 : 65) + bob;
    if (wave) y -= 3;
    /* Antennae, black-outlined feet, and a pair of expressive claws. */
    for (int side = -1; side <= 1; side += 2) {
        for (int i = 0; i < 4; ++i) {
            int px = x + side*(7+i*3);
            box(c,px-2,y-i*3,5,5,INK);
            box(c,px-1,y-i*3+1,3,3,p->shell);
        }
        int tip = x+side*18;
        box(c,tip-3,y-13,7,7,INK);
        box(c,tip-2,y-12,5,5,p->light);
        box(c,x+side*13-7,104,14,8,INK);
        box(c,x+side*13-5,106,10,4,p->shade);
    }
    sprite(c,x-27,y,body,p);
    for (int side = -1; side <= 1; side += 2) {
        int eye = x+side*10+2;
        bool shut = (nap && !wave) || (t + 9u*seat)%23 == 1;
        if (shut) {
            box(c,eye-4,y+20,9,3,INK);
            box(c,eye-5,y+18,3,3,INK);
        } else {
            box(c,eye-4,y+14,9,12,INK);
            box(c,eye-2,y+14,4,4,PAPER);
            box(c,eye+1,y+22,2,2,0x8392c0);
        }
        box(c,x+side*17-2,y+26,6,3,p->blush);
    }
    box(c,x-2,y+25,8,3,INK);
    box(c,x-4,y+23,3,3,INK);
    box(c,x+5,y+23,3,3,INK);
    if (seat == 1) { /* Headset */
        box(c,x-20,y,40,4,INK);
        box(c,x-25,y+4,6,12,INK);
        box(c,x+19,y+4,6,12,INK);
        box(c,x-31,y+13,11,17,INK);
        box(c,x-29,y+16,6,11,GOLD);
        box(c,x+22,y+13,9,17,INK);
        box(c,x+24,y+16,5,11,GOLD);
    } else if (seat == 2) { /* Watch cap */
        box(c,x-16,y-5,32,9,INK);
        box(c,x-13,y-3,26,7,0xde7a4c);
        box(c,x-21,y+1,42,7,INK);
        box(c,x-19,y+3,38,4,GOLD);
        box(c,x-4,y-11,8,7,INK);
        box(c,x-2,y-10,4,5,PAPER);
    }
    int up = typing && t%2 ? 3 : 0;
    claw(c,x+15,nap ? 92 : 87+up,p);
    claw(c,x-38,wave ? 65+3*(int)(t%2) : (nap ? 92 : 90-up),p);
}

static void laptop(canvas_t *c, int x, int y, bool work, unsigned t)
{
    box(c,x-13,y+21,54,5,INK);
    box(c,x-11,y+22,49,2,0x8099b8);
    box(c,x,y,40,24,INK);
    box(c,x+2,y+2,36,20,0x527098);
    box(c,x+4,y+4,32,16,NIGHT);
    if (work) {
        box(c,x+7,y+6,10,2,MINT);
        box(c,x+20,y+6,7,2,LILAC);
        box(c,x+10,y+10,5,2,GOLD);
        box(c,x+17,y+10,10,2,MINT);
        box(c,x+10,y+14,5+(int)(t%4)*3,2,0x78beff);
        if (t%2) box(c,x+17+(int)(t%4)*3,y+14,2,3,PAPER);
    } else {
        for (unsigned i = 0; i < 3; ++i)
            box(c,x+12+i*6,y+11,4,3,i == t%3 ? GOLD : 0x71615a);
    }
}

static void mug(canvas_t *c, int x, unsigned t)
{
    box(c,x+11,99,8,10,INK);
    box(c,x+11,101,6,5,PAPER);
    box(c,x,97,14,15,INK);
    box(c,x+2,99,10,11,PAPER);
    box(c,x+2,101,10,3,CORAL);
    for (int i = 0; i < 3; ++i)
        box(c,x+5+2*(int)((i+t/2)%2),93-4*i,3,3,0xd2c5cb);
}

static void heart(canvas_t *c, int x, int y)
{
    box(c,x-8,y,6,4,CORAL);
    box(c,x+2,y,6,4,CORAL);
    box(c,x-10,y+3,20,5,0xff536b);
    box(c,x-6,y+8,12,4,0xff536b);
    box(c,x-3,y+12,6,3,0xf33463);
    box(c,x-6,y+2,3,3,PAPER);
}

static void scene(canvas_t *c, const hs_frame_t *f)
{
    unsigned t = f->tick;
    if (c->top < 88) sky(c,t,f->seats);
    if (c->bottom > 88) sea(c,t);
    if (c->top < 89) lighthouse(c,t);
    if (c->bottom > 97) pier(c);
    int n = f->seats ? f->seats : 1;
    if (n == 1) mug(c,86,t);
    for (int i = 0; i < n; ++i) {
        int cx = (2*i+1)*160/n;
        int x = cx-4;
        bool wave = f->waving && i == f->seat;
        bool work = i < f->working;
        bool nap = f->status == HS_IDLE;
        lobster(c,x,i,t,work,nap,wave);
        if (f->status == HS_ACTIVE) {
            laptop(c,x+9,87,work,t+i);
            if (i == f->seat) {
                uint32_t accent = work ? paint[i].light : GOLD;
                for (int j = 0; j < 4; ++j) box(c,cx-8+j*2,37+j*2,16-j*4,2,accent);
                box(c,cx-25,114,50,3,accent);
            }
        } else {
            box(c,x+19,106,47,6,INK);
            box(c,x+21,107,43,2,0x8397b6);
            if (nap && !wave) {
                text(c,x+20,56-(int)(t%4),"Z",1,PAPER);
                text(c,x+33,41-(int)(t%4),"Z",2,PAPER);
            } else if (!wave) {
                for (int j = 0; j < 3; ++j)
                    box(c,x+32+j*6,61,4,4,t%3 == (unsigned)j ? PAPER : LILAC);
            }
        }
        if (wave) heart(c,x-34,41-(int)(t%3)*2);
    }
}

static void hourglass(canvas_t *c, int x, int y, uint32_t colour)
{
    box(c,x,y,14,2,colour);
    box(c,x,y+14,14,2,colour);
    for (int i = 0; i < 3; ++i) {
        box(c,x+2+2*i,y+2+2*i,10-4*i,2,colour);
        box(c,x+2+2*i,y+12-2*i,10-4*i,2,colour);
    }
}

static void summary(canvas_t *c, const hs_frame_t *f)
{
    char value[8];
    box(c,0,128,320,34,NIGHT);
    uint32_t a = f->running ? MINT : DIM, b = f->queued ? GOLD : DIM;
    for (int i = 0; i < 3; ++i) box(c,12+5*i,146-4*i,3,6+4*i,a);
    digits(value,f->running,1);
    text(c,34,138,value,2,a);
    text(c,46+length(value)*12,138,"RUNNING",2,PAPER);
    box(c,164,137,2,16,LINE);
    hourglass(c,178,137,b);
    digits(value,f->queued,1);
    text(c,200,138,value,2,b);
    text(c,212+length(value)*12,138,"QUEUED",2,PAPER);
}

static void elapsed(canvas_t *c, uint32_t age, bool working)
{
    if (!working) {
        text(c,223,173,"QUEUED",2,GOLD);
        return;
    }
    char s[12];
    if (age == HS_UNKNOWN) {
        text(c,211,173,"RUNNING",2,MINT);
        return;
    }
    if (age < 3600) {
        char *p = digits(s,age / 60,2);
        *p++ = ':';
        digits(p,age % 60,2);
    } else if (age < 86400) {
        char *p = digits(s,age / 3600,2);
        *p++ = 'H';
        digits(p,age / 60 % 60,2);
    } else {
        char *p = digits(s,age / 86400,1);
        *p++ = 'D';
        *p = 0;
    }
    int x = 296-length(s)*12;
    for (int i = 0; i < 4; ++i) box(c,x-16+2*i,173+i*2,2,14-4*i,MINT);
    text(c,x,173,s,2,PAPER);
}

static void context(canvas_t *c, const hs_thread_t *r)
{
    char s[18] = "CTX ";
    char *p = compact(s+4,r->tokens);
    bool known = r->tokens != HS_UNKNOWN && r->window != HS_UNKNOWN;
    if (known) {
        *p++ = '/';
        compact(p,r->window);
    }
    text(c,26,217,s,2,DIM);
    if (known) {
        uint32_t fill = r->tokens >= r->window ? 100 : (uint32_t)(((uint64_t)r->tokens*100)/r->window);
        uint32_t colour = fill >= 90 ? CORAL : fill >= 75 ? GOLD : MINT;
        for (int i = 0; i < 10; ++i) {
            int x = 186+i*11;
            box(c,x,219,9,10,LINE);
            int width = (int)fill - i*10;
            if (width > 0) box(c,x,219,width >= 10 ? 9 : width,10,colour);
        }
    }
}

static void detail(canvas_t *c, const hs_frame_t *f)
{
    const hs_thread_t *r = &f->selected;
    bool working = f->seat < f->working;
    uint32_t tone = working ? paint[f->seat].light : GOLD;
    box(c,0,162,320,78,PANEL);
    box(c,0,162,320,1,LINE);
    text(c,26,173,r->agent,2,tone);
    elapsed(c,r->age_s,working);
    char id[6] = "#";
    digits(id+1,r->number,2);
    if (r->title[0]) {
        text(c,38+12*length(r->agent),173,id,2,DIM);
        text(c,26,195,r->title,2,PAPER);
    } else {
        text(c,26,195,"THREAD",2,PAPER);
        text(c,110,195,id,2,PAPER);
    }
    context(c,r);
    if (f->running + f->queued > 1) {
        for (int i = 0; i < 5; ++i) {
            int dx = i < 3 ? 2-i : i-2;
            box(c,7+dx*3,195+i*3,4,4,DIM);
            box(c,309-dx*3,195+i*3,4,4,DIM);
        }
    }
}

static void quiet(canvas_t *c, hs_status_t status)
{
    const char *title = "ALL QUIET";
    const char *note = "0 RUNNING / 0 QUEUED";
    uint32_t colour = MINT;
    if (status == HS_STALE) {
        title = "FEED STALE";
        note = "LAST DATA OVER 45S OLD";
        colour = GOLD;
    } else if (status == HS_OFFLINE) {
        title = "NO SIGNAL";
        note = "LINK UNAVAILABLE";
        colour = CORAL;
    } else if (status == HS_WAITING) {
        title = "ON STANDBY";
        note = "WAITING FOR CREW DATA";
        colour = DIM;
    }
    box(c,0,128,320,112,NIGHT);
    centre(c,151,title,3,colour);
    centre(c,187,note,2,PAPER);
    for (int i = 0; i < 11; ++i)
        box(c,118+i*8,218+(i%2)*3,8,3,0x3c6482);
}

void hs_draw(const hs_frame_t *f, uint16_t *pixels, int x, int y, int width, int height)
{
    canvas_t canvas = {pixels,x,y,x+width,y+height,width};
    if (y < HS_SCENE_TOP) header(&canvas,f);
    if (y < HS_SCENE_END && y+height > HS_SCENE_TOP) scene(&canvas,f);
    if (y+height > HS_SCENE_END) {
        if (f->status == HS_ACTIVE) {
            if (y < 162) summary(&canvas,f);
            if (y+height > 162) detail(&canvas,f);
        } else {
            quiet(&canvas,f->status);
        }
    }
    if (f->contact) {
        int left = f->touch_x - 9, top = f->touch_y - 9;
        for (int i = 0; i < 4; ++i) {
            int edge = i < 2 ? i*2 : 16-(i-2)*2;
            int inset = i%2 ? 3 : 6;
            box(&canvas,left+inset,top+edge,18-2*inset,2,PAPER);
            box(&canvas,left+edge,top+inset,2,18-2*inset,PAPER);
        }
    }
}
