/* Harbour Shift: the ESP32 and the browser run this same small state machine. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define HS_ROWS 6
#define HS_MAX_THREADS 200
#define HS_MAX_WIRE 512
#define HS_FRESH_MS 45000
#define HS_ROTATE_MS 6000
#define HS_TICK_MS 250
#define HS_UNKNOWN UINT32_MAX
#define HS_SCENE_TOP 28
#define HS_SCENE_END 128

typedef struct {
    char agent[11];
    char title[21];
    uint32_t tokens, window, age_s;
    uint8_t number;
} hs_thread_t;

typedef struct {
    uint64_t stamp_ms;          /* Gateway sample, not transport receipt */
    uint16_t running, queued;
    uint8_t offset, count;
    hs_thread_t rows[HS_ROWS];  /* running first, then queued */
} hs_sample_t;

typedef enum { HS_OFFLINE, HS_WAITING, HS_STALE, HS_IDLE, HS_ACTIVE } hs_status_t;

typedef struct {
    hs_sample_t sample;
    uint64_t received_ms, expires_ms, rotate_ms, wave_until_ms;
    bool connected, valid;
    uint8_t focus;
} hs_watch_t;

/* Frozen during a partial LVGL refresh, even if a new snapshot arrives. */
typedef struct {
    hs_status_t status;
    hs_thread_t selected;
    uint16_t running, queued;
    int minute;                 /* local minutes after midnight, -1 if unknown */
    uint32_t tick;
    uint8_t seat, seats, working;
    bool waving, demo, contact;
    int16_t touch_x, touch_y;
} hs_frame_t;

bool hs_parse(hs_sample_t *out, const char *wire);
void hs_link(hs_watch_t *watch, bool connected);
bool hs_accept(hs_watch_t *watch, const hs_sample_t *sample, uint64_t now_ms, uint64_t wall_ms);
hs_status_t hs_status(const hs_watch_t *watch, uint64_t now_ms);
void hs_tap(hs_watch_t *watch, int x, int y, uint64_t now_ms);
void hs_frame(hs_watch_t *watch, hs_frame_t *frame, uint64_t now_ms, int minute);
void hs_draw(const hs_frame_t *frame, uint16_t *pixels, int x, int y, int width, int height);
