/* Thin WebAssembly adapter; the browser does not reimplement the firmware. */
#include "harbour.h"
#include <stddef.h>

#define EXPORT(name) __attribute__((export_name(#name)))

static hs_watch_t watch;
static char input[HS_MAX_WIRE + 1];
static uint16_t screen[320 * 240];

EXPORT(buffer) char *buffer(void) { return input; }

EXPORT(link) void link(int online) { hs_link(&watch, online != 0); }

EXPORT(sample) int sample(double now, double wall)
{
    hs_sample_t snapshot;
    return hs_parse(&snapshot, input) &&
           hs_accept(&watch, &snapshot, (uint64_t)now, (uint64_t)wall);
}

EXPORT(tap) void tap(int x, int y, double now)
{
    hs_tap(&watch, x, y, (uint64_t)now);
}

EXPORT(frame) uint16_t *frame(double now, int minute, int demo)
{
    hs_frame_t view;
    hs_frame(&watch, &view, (uint64_t)now, minute);
    view.demo = demo != 0;
    /* Same four-row flushes as the physical LCD. */
    for (int y = 0; y < 240; y += 4)
        hs_draw(&view, screen + 320*y, 0, y, 320, 4);
    return screen;
}
