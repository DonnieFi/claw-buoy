/* Real state machine and renderer, no board, Gateway, or private settings. */
#include "harbour.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define STAMP 1798641100000ULL
#define BASE "HS1|1798641100000|"
#define FIRST ";1|AUGGIE|WATCH THE TIDE|42336|128000|177"
#define SECOND ";2|SCOUT||0|-|0"
#define THIRD ";3|PIP|PACK THE BUOY|-|-|-"
static const char crew[] = BASE "2|1|0" FIRST SECOND THIRD;
static const char idle[] = BASE "0|0|0";

static void protocol(void)
{
    hs_sample_t s;
    assert(hs_parse(&s, idle) && !s.count && s.stamp_ms == STAMP);
    assert(hs_parse(&s, crew) && s.running == 2 && s.queued == 1 && s.count == 3);
    assert(s.rows[1].tokens == 0 && s.rows[1].window == HS_UNKNOWN);
    assert(s.rows[2].tokens == HS_UNKNOWN && s.rows[2].age_s == HS_UNKNOWN);
    assert(hs_parse(&s, BASE "5|2|6" THIRD) && s.offset == 6 && s.count == 1);
    const char *const bad[] = {
        "", "HS1|", "HS2|1798641100000|0|0|0", BASE "0|0|0;", BASE "1|0|0",
        BASE "1|0|0;1|BOB||0|0|1", BASE "0|0|0" FIRST, BASE "1|0|0" FIRST "x",
        BASE "-1|1|0", BASE "1|0|0;0|A||1|1|1", BASE "0|0|6", BASE "1|0|1" FIRST,
        BASE "1|0|0;1|A|ALERT\nME|0|1|0", BASE "2|0|0" FIRST FIRST,
        BASE "0|1|0;1|TOOLONGNAME||0|1|1", BASE "0|1|0;1|A|123456789012345678901|1|2|3",
        BASE "0|1|0;1|A|SECRET|9999999999999999999999|2|3", BASE "1|0|0;1|||1|2|3",
        BASE "0|1|0;1|BAD||0|1|1.5", BASE "1|0|0;1|BAD||-1|1|2",
        BASE "201|0|0", BASE "0|200|198" FIRST, BASE "200|1|198" FIRST SECOND THIRD,
        "HS1|99999999999999999999999999|0|0|0", "HS1|42|0|0|0",
    };
    for (unsigned i = 0; i < sizeof(bad)/sizeof(bad[0]); ++i) assert(!hs_parse(&s,bad[i]));
    char truncated[HS_MAX_WIRE+2];
    memset(truncated,'0',sizeof(truncated)-1);
    truncated[sizeof(truncated)-1] = 0;
    assert(!hs_parse(&s,truncated) && !hs_parse(&s,NULL));
    for (size_t i = 0; i < strlen(crew); ++i) {
        memcpy(truncated,crew,i);
        truncated[i] = 0;
        assert(!hs_parse(&s,truncated));
    }
}

static void state_machine(void)
{
    hs_watch_t w = {0};
    hs_sample_t s;
    hs_frame_t f;
    assert(hs_parse(&s,crew));
    assert(hs_status(&w,0) == HS_OFFLINE && !hs_accept(&w,&s,0,STAMP));
    hs_link(&w,true);
    assert(hs_status(&w,0) == HS_WAITING);
    assert(!hs_accept(&w,&s,0,STAMP-5001) && !hs_accept(&w,&s,0,STAMP+45000));
    assert(hs_accept(&w,&s,100,STAMP+2000));
    hs_frame(&w,&f,100,0);
    assert(f.status==HS_ACTIVE && f.seats==3 && f.working==2 && f.selected.age_s==179);
    hs_frame(&w,&f,6099,0);
    assert(f.seat==0 && f.selected.age_s==184);
    hs_frame(&w,&f,6100,0);
    assert(f.seat==1 && f.selected.number==2);
    hs_tap(&w,300,90,6200);
    hs_frame(&w,&f,6200,0);
    assert(f.selected.number==3 && f.waving && f.seat>=f.working);
    hs_tap(&w,320,200,6201);
    hs_frame(&w,&f,7450,0);
    assert(!f.waving && f.selected.number==3);
    hs_tap(&w,305,180,8000);
    assert(w.focus==0);
    hs_tap(&w,2,185,8100);
    assert(w.focus==2);
    assert(!hs_accept(&w,&s,42500,0)); /* same packet must not renew the lease */
    assert(hs_status(&w,43099)==HS_ACTIVE);
    hs_frame(&w,&f,43100,0);
    assert(f.status==HS_STALE && !f.seats && !f.selected.number && !f.running);
    hs_link(&w,false);
    hs_link(&w,true);
    assert(!hs_accept(&w,&s,44000,0) && hs_status(&w,44000)==HS_WAITING);
    assert(hs_parse(&s,idle));
    ++s.stamp_ms;
    assert(hs_accept(&w,&s,45000,0) && hs_status(&w,45000)==HS_IDLE);
    hs_tap(&w,160,80,45300);
    hs_frame(&w,&f,45900,-1);
    assert(f.waving && f.status==HS_IDLE && !f.seats);
    assert(hs_status(&w,90000)==HS_STALE);
}

static void changing_roster(void)
{
    hs_sample_t s;
    hs_watch_t w = {0};
    hs_frame_t f;
    hs_link(&w,true);
    assert(hs_parse(&s,crew) && hs_accept(&w,&s,0,0));
    hs_tap(&w,150,79,1000);
    assert(hs_parse(&s,BASE "1|1|0" SECOND THIRD));
    ++s.stamp_ms;
    assert(hs_accept(&w,&s,2000,0));
    hs_frame(&w,&f,2000,0);
    assert(f.selected.number==2 && f.seat==0 && f.working==1 && f.seats==2);
    assert(hs_parse(&s,BASE "3|3|0" FIRST SECOND THIRD ";4|D||-|-|-;5|E||-|-|-;6|F||-|-|-"));
    s.stamp_ms+=2;
    assert(hs_accept(&w,&s,3000,0));
    hs_tap(&w,300,90,3000);
    hs_tap(&w,290,222,3100);
    hs_frame(&w,&f,3100,0);
    assert(f.seat==0 && f.working==0 && f.selected.number==4);
    assert(hs_parse(&s,BASE "7|1|6;7|G||-|-|-;8|H||-|-|-"));
    s.stamp_ms+=3;
    assert(hs_accept(&w,&s,4000,0));
    hs_frame(&w,&f,4000,0);
    assert(f.seats==2 && f.working==1 && f.selected.number==7);
}

static void compare_tiles(const hs_frame_t *f, int width, int height)
{
    static uint16_t full[320*240], tile[320*9+2];
    hs_draw(f,full,0,0,320,240);
    for (int y=0; y<240; y+=height) {
        for (int x=0; x<320; x+=width) {
            int w=x+width>320?320-x:width, h=y+height>240?240-y:height;
            memset(tile,0x5a,sizeof(tile));
            hs_draw(f,tile+1,x,y,w,h);
            assert(tile[0]==0x5a5a && tile[1+w*h]==0x5a5a);
            for (int i=0; i<h; ++i)
                assert(!memcmp(tile+1+i*w,full+(y+i)*320+x,(size_t)w*sizeof(uint16_t)));
        }
    }
}

static void lcd(void)
{
    hs_sample_t s;
    hs_watch_t w={0};
    hs_frame_t f;
    hs_link(&w,true);
    assert(hs_parse(&s,crew) && hs_accept(&w,&s,0,0));
    for (unsigned t=0;t<20000;t+=250) {
        hs_frame(&w,&f,t,1439);
        compare_tiles(&f,320,4);
    }
    for (int i=HS_OFFLINE; i<=HS_ACTIVE; ++i) {
        f.status=(hs_status_t)i;
        f.contact=true;
        f.touch_x=i*79; f.touch_y=i*59;
        f.waving=true;
        if (i!=HS_ACTIVE) { f.seats=0; f.seat=0; f.working=0; }
        compare_tiles(&f,37,9);
    }
    assert(hs_parse(&s,BASE "0|200|198;199|ABCDEFGHIJ|12345678901234567890|999999999|1|-;200|A||-|-|-"));
    ++s.stamp_ms;
    assert(hs_accept(&w,&s,20000,0));
    hs_frame(&w,&f,20000,-1);
    assert(f.working==0 && f.seats==2);
    compare_tiles(&f,29,7);
}

int main(void)
{
    protocol();
    state_machine();
    changing_roster();
    lcd();
    printf("PASS: Harbour Shift parser, focus, freshness, reconnect, RGB565 tiling (watch %zu B; frame %zu B)\n",
           sizeof(hs_watch_t),sizeof(hs_frame_t));
    return 0;
}
