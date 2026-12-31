#include "harbour.h"

/* One bounded ASCII string inside display.update. No per-row heap allocations
 * on the WROOM, and no transcript, session key or credentials in the protocol.
 * HS1|epochMs|running|queued|offset;number|agent|label|tokens|window|ageSeconds
 * The final three values may be "-" (unknown). */
static bool number(const char **at, uint64_t max, uint64_t *out)
{
    const char *p = *at;
    uint64_t n = 0;
    if (*p < '0' || *p > '9') return false;
    do {
        n = n * 10 + (unsigned)(*p++ - '0');
        if (n > max) return false; /* max <= 4102444800000; no overflow */
    } while (*p >= '0' && *p <= '9');
    *out = n;
    *at = p;
    return true;
}

static bool field(const char **at, char *out, unsigned capacity)
{
    const char *p = *at;
    while (*p && *p != '|') {
        char c = *p++;
        if (--capacity == 0 || !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == ' ' || c == '-' || c == '.' || c == '/' || c == '+' || c == ':')) return false;
        *out++ = c;
    }
    if (*p != '|') return false;
    *out = 0;
    *at = p + 1;
    return true;
}

static bool metric(const char **at, uint32_t *out)
{
    if (**at == '-') {
        ++*at;
        *out = HS_UNKNOWN;
        return true;
    }
    uint64_t n;
    if (!number(at, 999999999, &n)) return false;
    *out = (uint32_t)n;
    return true;
}

bool hs_parse(hs_sample_t *out, const char *wire)
{
    if (!wire) return false;
    unsigned size = 0;
    while (wire[size]) if (++size > HS_MAX_WIRE) return false;
    if (size < 4 || wire[0] != 'H' || wire[1] != 'S' || wire[2] != '1' || wire[3] != '|') return false;
    const char *p = wire + 4;
    uint64_t jobs, waiting, start;
    *out = (hs_sample_t){0};
    if (!number(&p, 4102444800000ULL, &out->stamp_ms) || out->stamp_ms < 1700000000000ULL ||
        *p++ != '|' || !number(&p, HS_MAX_THREADS, &jobs) ||
        *p++ != '|' || !number(&p, HS_MAX_THREADS, &waiting) ||
        *p++ != '|' || !number(&p, HS_MAX_THREADS, &start)) return false;
    unsigned total = (unsigned)(jobs + waiting);
    if (total > HS_MAX_THREADS || start % HS_ROWS || (start && start >= total)) return false;
    out->running = (uint16_t)jobs;
    out->queued = (uint16_t)waiting;
    out->offset = (uint8_t)start;
    out->count = total - start < HS_ROWS ? (uint8_t)(total - start) : HS_ROWS;

    for (unsigned i = 0; i < out->count; ++i) {
        hs_thread_t *row = &out->rows[i];
        uint64_t id;
        if (*p++ != ';' || !number(&p, HS_MAX_THREADS, &id) || !id ||
            *p++ != '|' || !field(&p, row->agent, sizeof(row->agent)) || !row->agent[0] ||
            !field(&p, row->title, sizeof(row->title)) || !metric(&p, &row->tokens) ||
            *p++ != '|' || !metric(&p, &row->window) || !row->window ||
            *p++ != '|' || !metric(&p, &row->age_s)) return false;
        for (unsigned j = 0; j < i; ++j) if (out->rows[j].number == id) return false;
        row->number = (uint8_t)id;
    }
    return *p == 0;
}

void hs_link(hs_watch_t *w, bool connected)
{
    w->connected = connected;
    if (!connected) {
        w->valid = false;
        w->wave_until_ms = 0;
        /* Keep the watermark across reconnects. Retried packets aren't new. */
    }
}

bool hs_accept(hs_watch_t *w, const hs_sample_t *s, uint64_t now, uint64_t wall)
{
    if (!w->connected || s->stamp_ms <= w->sample.stamp_ms) return false;
    if (wall && (s->stamp_ms > wall + 5000 || wall >= s->stamp_ms + HS_FRESH_MS)) return false;
    unsigned previous = w->valid && hs_status(w, now) == HS_ACTIVE ?
                        w->sample.rows[w->focus].number : 0;
    unsigned next = 0;
    while (next < s->count && s->rows[next].number != previous) ++next;
    if (next == s->count) {
        next = 0;
        w->rotate_ms = now + HS_ROTATE_MS;
        w->wave_until_ms = 0;
    }
    w->focus = (uint8_t)next;
    w->sample = *s;
    w->received_ms = now;
    uint64_t delay = wall > s->stamp_ms ? wall - s->stamp_ms : 0;
    w->expires_ms = now + HS_FRESH_MS - delay;
    for (unsigned i = 0; i < s->count; ++i)
        if (w->sample.rows[i].age_s != HS_UNKNOWN)
            w->sample.rows[i].age_s += (uint32_t)(delay / 1000);
    w->valid = true;
    return true;
}

hs_status_t hs_status(const hs_watch_t *w, uint64_t now)
{
    if (!w->connected) return HS_OFFLINE;
    if (!w->valid) return HS_WAITING;
    if (now >= w->expires_ms) return HS_STALE;
    return w->sample.count ? HS_ACTIVE : HS_IDLE;
}

static unsigned seats(const hs_watch_t *w)
{
    unsigned n = w->sample.count - (w->focus / 3) * 3;
    return n < 3 ? n : 3;
}

void hs_tap(hs_watch_t *w, int x, int y, uint64_t now)
{
    if (x < 0 || x >= 320 || y < 0 || y >= 240) return;
    hs_status_t state = hs_status(w, now);
    if (state == HS_ACTIVE) {
        unsigned count = w->sample.count;
        if (y < HS_SCENE_END) {
            w->focus = (uint8_t)((w->focus / 3) * 3 + x * seats(w) / 320);
        } else {
            w->focus = (uint8_t)((w->focus + (x < 160 ? count - 1 : 1)) % count);
        }
        w->rotate_ms = now + HS_ROTATE_MS;
    }
    if (state == HS_ACTIVE || state == HS_IDLE) w->wave_until_ms = now + 1250;
}

void hs_frame(hs_watch_t *w, hs_frame_t *f, uint64_t now, int minute)
{
    *f = (hs_frame_t){
        .status = hs_status(w, now),
        .tick = (uint32_t)(now / HS_TICK_MS),
        .minute = minute,
        .waving = now < w->wave_until_ms,
    };
    if (f->status != HS_ACTIVE) return;
    if (now >= w->rotate_ms) {
        w->focus = (uint8_t)((w->focus + 1) % w->sample.count);
        w->rotate_ms = now + HS_ROTATE_MS;
    }
    f->running = w->sample.running;
    f->queued = w->sample.queued;
    f->selected = w->sample.rows[w->focus];
    if (f->selected.age_s != HS_UNKNOWN) f->selected.age_s += (uint32_t)((now - w->received_ms) / 1000);
    f->seat = w->focus % 3;
    f->seats = (uint8_t)seats(w);
    unsigned first = w->sample.offset + (w->focus / 3) * 3;
    for (unsigned i = 0; i < f->seats; ++i) if (first + i < f->running) ++f->working;
}
