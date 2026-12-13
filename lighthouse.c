/*
 * Lighthouse - Invict Game Studio
 * Flipper Zero external app (.fap). Build: ufbt launch
 *
 * The sea is dark. Sweep the beam of your lighthouse to find the hidden rocks,
 * and flash the ships away from them.
 *
 * Left/right: turn the beam   OK/up: flash   Back: pause
 * Back on the title screen, or hold Back: quit
 */
#include <furi.h>
#include <gui/gui.h>
#include <input/input.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>
#include <math.h> /* sinf, cosf */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define SCREEN_W 128
#define SCREEN_H 64
#define LAMP_X 64
#define LAMP_Y 52
#define MAX_SHIPS 5
#define MAX_ROCKS 10
#define MAX_FX 8
#define COS2 0.9415f /* cos(14 deg)^2: half width of the beam */
#define BEST_PATH APP_DATA_PATH("best.bin")
#define DEG2RAD 0.017453293f

static const char* const SHIP[] = {"....X......","....XX.....","....XXX....","....X......","XXXXXXXXXXX",".XXXXXXXXX."};
static const char* const ROCK[] = {"..X....",".XXX.X.",".XXXXXX","XXXXXXX","XXXXXXX"};
static const char* const TOWER[] = {"....X....","...XXX...","..XXXXX..","..XoXoX..","..XXXXX..",".XXXXXXX.","...XXX...","...XoX...","...XXX...","..XXXXX..","..XXoXX..","..XXXXX..",".XXXXXXX.","XXXXXXXXX"};
static const uint8_t spr_heart[] = {0x0a,0x1f,0x1f,0x0e,0x04};
static const uint8_t spr_heart0[] = {0x0a,0x15,0x11,0x0a,0x04};

typedef enum { StTitle, StPlay, StPause, StOver } State;
typedef enum { EvTick, EvInput } EvType;
typedef struct {
    EvType type;
    InputEvent input;
} AppEvent;

typedef struct {
    float x, y, ty, v;
    int8_t dir;
    int warn;
    bool alive;
} Ship;

typedef struct {
    int x, y;
} Rock;

typedef struct {
    float x, y;
    int t;
    bool boom;
} Fx;

typedef struct {
    FuriMutex* mutex;
    State st;
    uint32_t tick;
    float ang, charge;
    float ca, sa, len2; /* beam direction and squared length, set by aim() */
    int flash, saved, lives, level, spawn, shake, msg_t, best, nrocks;
    bool fog, new_best, left, right;
    char msg[24];
    Ship ships[MAX_SHIPS];
    Rock rocks[MAX_ROCKS];
    Fx fx[MAX_FX];
    int8_t lx0[SCREEN_H], lx1[SCREEN_H]; /* lit part of each row, lx0 > lx1 means dark */
} Game;

/* ---------- sound ---------- */
static const NotificationSequence seq_flash = {
    &message_note_c7, &message_delay_10, &message_note_g6, &message_delay_10, &message_note_c6,
    &message_delay_10, &message_note_g5, &message_delay_25, &message_sound_off, NULL};
static const NotificationSequence seq_saved = {
    &message_note_a5, &message_delay_50, &message_note_e6, &message_delay_50, &message_sound_off, NULL};
static const NotificationSequence seq_crash = {
    &message_vibro_on, &message_note_c3, &message_delay_100, &message_note_a2, &message_delay_100,
    &message_sound_off, &message_vibro_off, NULL};
static const NotificationSequence seq_level = {
    &message_note_c6, &message_delay_50, &message_note_e6, &message_delay_50, &message_note_g6,
    &message_delay_100, &message_sound_off, NULL};
static const NotificationSequence seq_fog = {&message_note_a3, &message_delay_250, &message_sound_off, NULL};
static const NotificationSequence seq_over = {
    &message_note_g4, &message_delay_100, &message_note_e4, &message_delay_100, &message_note_c4,
    &message_delay_250, &message_sound_off, NULL};
static const NotificationSequence seq_start = {
    &message_note_c5, &message_delay_50, &message_note_g5, &message_delay_50, &message_sound_off, NULL};

static inline float absf(float v) {
    return v < 0 ? -v : v;
}

static inline int iround(float v) {
    return (int)(v + (v >= 0 ? 0.5f : -0.5f));
}

static float rndf(float a, float b) {
    return a + (float)(rand() % 1000) / 1000.0f * (b - a);
}

/* ---------- highscore ---------- */
static int best_load(void) {
    int best = 0;
    Storage* s = furi_record_open(RECORD_STORAGE);
    File* f = storage_file_alloc(s);
    /* the game used to be called Firetower: keep a high score saved under that name */
    if(storage_file_open(f, BEST_PATH, FSAM_READ, FSOM_OPEN_EXISTING) ||
       (storage_file_close(f), storage_file_open(f, EXT_PATH("apps_data/firetower/best.bin"), FSAM_READ, FSOM_OPEN_EXISTING))) {
        if(storage_file_read(f, &best, sizeof(best)) != sizeof(best)) best = 0;
    }
    storage_file_close(f);
    storage_file_free(f);
    furi_record_close(RECORD_STORAGE);
    return best;
}

static void best_save(int best) {
    Storage* s = furi_record_open(RECORD_STORAGE);
    File* f = storage_file_alloc(s);
    if(storage_file_open(f, BEST_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS)) storage_file_write(f, &best, sizeof(best));
    storage_file_close(f);
    storage_file_free(f);
    furi_record_close(RECORD_STORAGE);
}

/* ---------- beam ---------- */
/* sin and cos once per frame, not once per pixel */
static void aim(Game* g) {
    float a = g->ang * DEG2RAD, l = g->fog ? 54.0f : 100.0f;
    g->ca = cosf(a);
    g->sa = sinf(a);
    g->len2 = l * l;
}

/* the wedge of the beam, however far away */
static bool in_wedge(const Game* g, float x, float y) {
    float dx = x - LAMP_X, dy = y - LAMP_Y;
    float dot = dx * g->ca - dy * g->sa;
    return dot > 0 && dot * dot >= (dx * dx + dy * dy) * COS2;
}

/* the light you see: the wedge, as far as the lamp reaches */
static bool in_beam(const Game* g, float x, float y) {
    float dx = x - LAMP_X, dy = y - LAMP_Y, d2 = dx * dx + dy * dy;
    if(d2 < 6.0f) return true;
    if(d2 > g->len2) return false;
    return in_wedge(g, x, y);
}

/* the beam is a wedge cut off by a circle, so every row has one lit stretch */
static void compute_lit(Game* g) {
    aim(g);
    for(int y = 0; y < SCREEN_H; y++) {
        int x0 = 1, x1 = 0;
        bool found = false;
        for(int x = 0; x < SCREEN_W; x++) {
            if(in_beam(g, x + 0.5f, y + 0.5f)) {
                if(!found) {
                    x0 = x;
                    found = true;
                }
                x1 = x;
            }
        }
        g->lx0[y] = found ? x0 : 1;
        g->lx1[y] = found ? x1 : 0;
    }
}

static bool lit(Game* g, int x, int y) {
    if(g->flash > 0) return true;
    if(x < 0 || y < 0 || x >= SCREEN_W || y >= SCREEN_H) return false;
    return x >= g->lx0[y] && x <= g->lx1[y];
}

/* ---------- game ---------- */
/* a new rock keeps clear of the other rocks */
static void add_rock(Game* g) {
    if(g->nrocks >= MAX_ROCKS) return;
    for(int t = 0; t < 60; t++) {
        int x = (int)rndf(16, 104), y = (int)rndf(6, 40);
        bool ok = true;
        for(int i = 0; i < g->nrocks; i++)
            if(abs(g->rocks[i].x - x) <= 14 && abs(g->rocks[i].y - y) <= 10) ok = false;
        /* never right in front of a ship */
        for(int i = 0; i < MAX_SHIPS; i++)
            if(g->ships[i].alive && absf(g->ships[i].x - x) <= 40 && absf(g->ships[i].y - y) <= 10) ok = false;
        if(ok) {
            g->rocks[g->nrocks].x = x;
            g->rocks[g->nrocks].y = y;
            g->nrocks++;
            return;
        }
    }
}

static int count_ships(Game* g) {
    int n = 0;
    for(int i = 0; i < MAX_SHIPS; i++)
        if(g->ships[i].alive) n++;
    return n;
}

static void add_ship(Game* g) {
    for(int i = 0; i < MAX_SHIPS; i++) {
        Ship* s = &g->ships[i];
        if(s->alive) continue;
        s->dir = (rand() & 1) ? 1 : -1;
        s->y = s->ty = rndf(5, 40);
        s->x = s->dir > 0 ? -11 : SCREEN_W;
        s->v = rndf(0.22f, 0.32f) + g->level * 0.03f;
        s->warn = 0;
        s->alive = true;
        return;
    }
}

static void game_reset(Game* g) {
    g->ang = 90;
    g->charge = 1;
    g->flash = 0;
    g->saved = 0;
    g->lives = 3;
    g->level = 1;
    g->spawn = 40;
    g->shake = 0;
    g->fog = false;
    g->msg_t = 0;
    g->new_best = false;
    g->nrocks = 0;
    for(int i = 0; i < MAX_SHIPS; i++) g->ships[i].alive = false;
    for(int i = 0; i < MAX_FX; i++) g->fx[i].t = 0;
    for(int i = 0; i < 3; i++) add_rock(g);
}

static void fx_add(Game* g, float x, float y, bool boom) {
    for(int i = 0; i < MAX_FX; i++) {
        if(g->fx[i].t <= 0) {
            g->fx[i].x = x;
            g->fx[i].y = y;
            g->fx[i].t = 24;
            g->fx[i].boom = boom;
            return;
        }
    }
}

static bool overlap(float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh) {
    return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
}

/* a warned ship turns away from the nearest rock ahead of it */
static void steer(Game* g, Ship* s) {
    Rock* near = NULL;
    float nd = 1e9f;
    for(int i = 0; i < g->nrocks; i++) {
        Rock* r = &g->rocks[i];
        bool ahead = s->dir > 0 ? (r->x + 7 > s->x + 2) : (r->x < s->x + 9);
        if(!ahead || absf((r->y + 2) - (s->ty + 3)) >= 9) continue;
        float d = absf(r->x - s->x);
        if(d < nd) {
            nd = d;
            near = r;
        }
    }
    if(!near) return;
    float up = near->y - 9, dn = near->y + 8;
    bool ok_u = up >= 3, ok_d = dn <= 42;
    if(ok_u && ok_d)
        s->ty = absf(up - s->y) <= absf(dn - s->y) ? up : dn;
    else
        s->ty = ok_u ? up : dn;
}

static void game_over(Game* g, NotificationApp* n) {
    g->st = StOver;
    g->tick = 0;
    if(g->saved > g->best) {
        g->best = g->saved;
        g->new_best = true;
        best_save(g->best);
    }
    notification_message(n, &seq_over);
}

static void do_flash(Game* g, NotificationApp* n) {
    if(g->charge < 1.0f) return;
    g->flash = 4;
    g->charge = 0;
    aim(g);
    notification_message(n, &seq_flash);
    for(int i = 0; i < MAX_SHIPS; i++) {
        Ship* s = &g->ships[i];
        /* the flash carries through fog: every ship in the wedge is warned */
        if(s->alive && in_wedge(g, s->x + 5, s->y + 3)) {
            steer(g, s);
            s->warn = 30;
        }
    }
}

static void game_update(Game* g, NotificationApp* n) {
    g->tick++;
    if(g->shake > 0) g->shake--; /* in every state, or the game-over screen would keep shaking */
    if(g->st == StTitle) {
        g->ang = 90 + 70 * sinf(g->tick / 40.0f);
        return;
    }
    if(g->st != StPlay) return;

    if(g->left && g->ang < 172) g->ang += 2.5f;
    if(g->right && g->ang > 8) g->ang -= 2.5f;
    if(g->flash > 0) g->flash--;
    if(g->charge < 1.0f) {
        g->charge += 1.0f / 40.0f;
        if(g->charge > 1.0f) g->charge = 1.0f;
    }
    if(g->msg_t > 0) g->msg_t--;

    int max_ships = 2 + (g->level >> 1);
    if(max_ships > MAX_SHIPS) max_ships = MAX_SHIPS;
    if(--g->spawn <= 0) {
        if(count_ships(g) < max_ships) {
            add_ship(g);
            int base = 170 - g->level * 14;
            if(base < 60) base = 60;
            g->spawn = base + rand() % 60;
        } else {
            g->spawn = 20;
        }
    }

    for(int i = 0; i < MAX_SHIPS; i++) {
        Ship* s = &g->ships[i];
        if(!s->alive) continue;
        s->x += s->dir * s->v;
        float dy = s->ty - s->y;
        if(dy > 0.3f) dy = 0.3f;
        if(dy < -0.3f) dy = -0.3f;
        s->y += dy;
        if(s->warn > 0) s->warn--;

        for(int k = 0; k < g->nrocks; k++) {
            Rock* r = &g->rocks[k];
            if(overlap(s->x + 1, s->y + 2, 9, 4, r->x + 1, r->y + 1, 5, 4)) {
                s->alive = false;
                g->lives--;
                g->shake = 10;
                fx_add(g, s->x + 5, s->y + 3, true);
                if(g->lives <= 0) {
                    game_over(g, n);
                    return;
                }
                notification_message(n, &seq_crash);
                break;
            }
        }
        if(s->alive && ((s->dir > 0 && s->x > SCREEN_W) || (s->dir < 0 && s->x < -11))) {
            s->alive = false;
            g->saved++;
            fx_add(g, s->dir > 0 ? SCREEN_W - 12 : 2, s->y, false);
            int nl = 1 + g->saved / 6;
            if(nl > g->level) {
                g->level = nl;
                add_rock(g);
                g->fog = g->level >= 3 && (g->level % 2) == 1;
                if(g->fog)
                    snprintf(g->msg, sizeof(g->msg), "FOG ROLLS IN");
                else
                    snprintf(g->msg, sizeof(g->msg), "LEVEL %d", g->level);
                g->msg_t = 70;
                if(g->fog)
                    notification_message(n, &seq_fog);
                else
                    notification_message(n, &seq_level);
            } else {
                notification_message(n, &seq_saved);
            }
        }
    }
    for(int i = 0; i < MAX_FX; i++) {
        if(g->fx[i].t > 0) {
            g->fx[i].t--;
            if(!g->fx[i].boom) g->fx[i].y -= 0.4f;
        }
    }
}

/* ---------- drawing ---------- */
/* a dot that is simply skipped when it falls off the screen */
static void dot(Canvas* c, int x, int y) {
    if(x >= 0 && y >= 0 && x < SCREEN_W && y < SCREEN_H) canvas_draw_dot(c, x, y);
}

/* white text with a black rim: readable on the dark sea and inside the beam */
static void draw_str_rim(Canvas* c, int x, int y, const char* str) {
    canvas_set_color(c, ColorBlack);
    canvas_draw_str_aligned(c, x - 1, y, AlignCenter, AlignTop, str);
    canvas_draw_str_aligned(c, x + 1, y, AlignCenter, AlignTop, str);
    canvas_draw_str_aligned(c, x, y - 1, AlignCenter, AlignTop, str);
    canvas_draw_str_aligned(c, x, y + 1, AlignCenter, AlignTop, str);
    canvas_set_color(c, ColorWhite);
    canvas_draw_str_aligned(c, x, y, AlignCenter, AlignTop, str);
}

/* draw the 'X' pixels of a sprite in black, but only where the sea is lit */
static void draw_lit(Canvas* c, Game* g, const char* const* s, int rows, int x, int y, bool flip) {
    canvas_set_color(c, ColorBlack);
    for(int j = 0; j < rows; j++) {
        int n = strlen(s[j]);
        for(int i = 0; i < n; i++) {
            char ch = flip ? s[j][n - 1 - i] : s[j][i];
            if(ch == 'X' && lit(g, x + i, y + j)) dot(c, x + i, y + j);
        }
    }
}

static bool tower_px(int x, int y) {
    if(x < 0 || x > 8 || y < 0 || y > 13) return false;
    return TOWER[y][x] != '.';
}

static void draw_tower(Canvas* c, Game* g, int ox, int oy) {
    int bx = 60 + ox, by = 50 + oy;
    canvas_set_color(c, ColorBlack);
    for(int y = -1; y < 14; y++) /* the rim; the row below the tower is off screen */
        for(int x = -1; x <= 9; x++)
            if(!tower_px(x, y) && (tower_px(x - 1, y) || tower_px(x + 1, y) || tower_px(x, y - 1) || tower_px(x, y + 1)))
                dot(c, bx + x, by + y);
    for(int y = 0; y < 14; y++) {
        for(int x = 0; x < 9; x++) {
            char ch = TOWER[y][x];
            if(ch == '.') continue;
            canvas_set_color(c, ch == 'X' ? ColorWhite : ColorBlack);
            dot(c, bx + x, by + y);
        }
    }
    canvas_set_color(c, ColorWhite);
    dot(c, LAMP_X + ox, LAMP_Y + oy);
    if(g->flash > 0) {
        canvas_set_color(c, ColorBlack);
        canvas_draw_frame(c, LAMP_X - 2 + ox, LAMP_Y - 2 + oy, 5, 5);
    }
}

static void draw_sea(Canvas* c, Game* g, int ox, int oy) {
    canvas_set_color(c, ColorBlack);
    for(int y = 4; y < 48; y += 6)
        for(int x = 0; x < SCREEN_W; x++)
            if(((x + y * 3 + (int)(g->tick >> 2)) % 19) == 0 && lit(g, x, y)) {
                dot(c, x + ox, y + oy);
                dot(c, x + 1 + ox, y - 1 + oy);
                dot(c, x + 2 + ox, y + oy);
            }
}

static void draw_world(Canvas* c, Game* g, bool demo, int ox, int oy) {
    /* darkness everywhere outside the beam */
    canvas_set_color(c, ColorBlack);
    if(g->flash <= 0) {
        for(int y = 0; y < SCREEN_H; y++) {
            /* boxes of one row high: much quicker on the Flipper than lines */
            if(g->lx0[y] > g->lx1[y]) {
                canvas_draw_box(c, 0, y, SCREEN_W, 1);
            } else {
                if(g->lx0[y] > 0) canvas_draw_box(c, 0, y, g->lx0[y], 1);
                if(g->lx1[y] < SCREEN_W - 1) canvas_draw_box(c, g->lx1[y] + 1, y, SCREEN_W - 1 - g->lx1[y], 1);
            }
        }
    }
    draw_sea(c, g, ox, oy);

    static const Rock demo_rocks[3] = {{30, 20}, {88, 30}, {58, 12}};
    const Rock* rs = demo ? demo_rocks : g->rocks;
    int nr = demo ? 3 : g->nrocks;
    for(int i = 0; i < nr; i++) draw_lit(c, g, ROCK, 5, rs[i].x + ox, rs[i].y + oy, false);

    /* title screen: one ship sails by, 0.35 px per frame */
    Ship demo_ship = {.x = (float)((g->tick * 35u) % ((SCREEN_W + 24) * 100u)) / 100.0f - 12.0f, .y = 36, .dir = 1, .warn = 0, .alive = true};
    int ns = demo ? 1 : MAX_SHIPS;
    for(int i = 0; i < ns; i++) {
        Ship* s = demo ? &demo_ship : &g->ships[i];
        if(!s->alive) continue;
        bool fl = s->dir < 0;
        int x = iround(s->x) + ox, y = iround(s->y) + oy;
        draw_lit(c, g, SHIP, 6, x, y, fl);
        int bx = fl ? x : x + 10, by = y + 3;
        if(!lit(g, bx, by) && ((g->tick >> 3) & 1) == 0) {
            canvas_set_color(c, ColorWhite);
            dot(c, bx, by);
        }
        if(s->warn > 0 && ((s->warn >> 2) & 1)) {
            /* a "!" above a warned ship, dot by dot so it may hang over the edge of the screen */
            canvas_set_color(c, ColorXOR);
            for(int k = 0; k < 5; k++)
                if(k != 3) dot(c, x + 5, y - 7 + k);
        }
    }

    for(int i = 0; i < MAX_FX; i++) {
        Fx* f = &g->fx[i];
        if(f->t <= 0) continue;
        canvas_set_color(c, ColorXOR);
        if(f->boom) {
            float r = (24 - f->t) / 2.0f;
            for(int k = 0; k < 12; k++) {
                float a = k * 0.5235988f;
                dot(c, (int)(f->x + cosf(a) * r) + ox, (int)(f->y + sinf(a) * r * 0.7f) + oy);
            }
        } else {
            canvas_set_font(c, FontSecondary);
            draw_str_rim(c, (int)f->x + 5 + ox, (int)f->y + oy, "+1");
            canvas_set_color(c, ColorXOR);
        }
    }
    draw_tower(c, g, ox, oy);
}

static void draw_cb(Canvas* c, void* ctx) {
    Game* g = ctx;
    if(furi_mutex_acquire(g->mutex, 25) != FuriStatusOk) return;
    char buf[40];
    canvas_clear(c);
    bool demo = g->st == StTitle;
    int ox = 0, oy = 0;
    if(g->shake > 0) {
        ox = rand() % 3 - 1;
        oy = rand() % 3 - 1;
    }
    draw_world(c, g, demo, ox, oy);

    if(demo) {
        canvas_set_font(c, FontPrimary);
        draw_str_rim(c, 64, 4, "LIGHTHOUSE");
        canvas_set_font(c, FontSecondary);
        if(((g->tick >> 4) & 1) == 0) draw_str_rim(c, 64, 20, "Press OK");
        snprintf(buf, sizeof(buf), "Best %d", g->best);
        draw_str_rim(c, 64, 30, buf);
        furi_mutex_release(g->mutex);
        return;
    }

    /* HUD on black strips */
    canvas_set_font(c, FontSecondary);
    canvas_set_color(c, ColorBlack);
    canvas_draw_box(c, 0, 0, 23, 7);
    canvas_set_color(c, ColorWhite);
    for(int i = 0; i < 3; i++) canvas_draw_xbm(c, 1 + i * 7, 1, 5, 5, i < g->lives ? spr_heart : spr_heart0);
    snprintf(buf, sizeof(buf), "%d", g->saved);
    int sw = canvas_string_width(c, buf);
    canvas_set_color(c, ColorBlack);
    canvas_draw_box(c, SCREEN_W - sw - 3, 0, sw + 3, 9);
    canvas_set_color(c, ColorWhite);
    canvas_draw_str_aligned(c, SCREEN_W - 1, 1, AlignRight, AlignTop, buf);

    canvas_set_color(c, ColorBlack);
    canvas_draw_box(c, 0, 55, 42, 9);
    canvas_set_color(c, ColorWhite);
    canvas_draw_str(c, 1, 63, "LAMP");
    canvas_draw_frame(c, 22, 57, 19, 6);
    canvas_draw_box(c, 23, 58, (int)(g->charge * 17), 4);
    snprintf(buf, sizeof(buf), "Lv%d", g->level);
    sw = canvas_string_width(c, buf);
    canvas_set_color(c, ColorBlack);
    canvas_draw_box(c, SCREEN_W - sw - 3, 55, sw + 3, 9);
    canvas_set_color(c, ColorWhite);
    canvas_draw_str_aligned(c, SCREEN_W - 1, 64, AlignRight, AlignBottom, buf);

    if(g->msg_t > 0 && ((g->msg_t >> 2) & 1)) draw_str_rim(c, 64, 10, g->msg);

    if(g->st == StPause) {
        canvas_set_color(c, ColorWhite);
        canvas_draw_box(c, 28, 18, 72, 24);
        canvas_set_color(c, ColorBlack);
        canvas_draw_frame(c, 28, 18, 72, 24);
        canvas_set_font(c, FontPrimary);
        canvas_draw_str_aligned(c, 64, 21, AlignCenter, AlignTop, "PAUSE");
        canvas_set_font(c, FontSecondary);
        canvas_draw_str_aligned(c, 64, 32, AlignCenter, AlignTop, "OK = resume");
    } else if(g->st == StOver) {
        canvas_set_color(c, ColorWhite);
        canvas_draw_box(c, 16, 6, 96, 48);
        canvas_set_color(c, ColorBlack);
        canvas_draw_frame(c, 16, 6, 96, 48);
        canvas_draw_frame(c, 18, 8, 92, 44);
        canvas_set_font(c, FontPrimary);
        canvas_draw_str_aligned(c, 64, 11, AlignCenter, AlignTop, "GAME OVER");
        canvas_set_font(c, FontSecondary);
        snprintf(buf, sizeof(buf), "Ships saved %d", g->saved);
        canvas_draw_str_aligned(c, 64, 24, AlignCenter, AlignTop, buf);
        snprintf(buf, sizeof(buf), "Best %d", g->best);
        canvas_draw_str_aligned(c, 64, 32, AlignCenter, AlignTop, buf);
        if(g->new_best && ((g->tick >> 3) & 1))
            canvas_draw_str_aligned(c, 64, 41, AlignCenter, AlignTop, "New record!");
        else if(!g->new_best)
            canvas_draw_str_aligned(c, 64, 41, AlignCenter, AlignTop, "OK = again");
    }
    furi_mutex_release(g->mutex);
}

/* ---------- callbacks ---------- */
static void input_cb(InputEvent* e, void* ctx) {
    FuriMessageQueue* q = ctx;
    AppEvent ev = {.type = EvInput, .input = *e};
    furi_message_queue_put(q, &ev, 0);
}

static void timer_cb(void* ctx) {
    FuriMessageQueue* q = ctx;
    AppEvent ev = {.type = EvTick};
    furi_message_queue_put(q, &ev, 0);
}

/* ---------- main ---------- */
int32_t lighthouse_app(void* p) {
    UNUSED(p);
    srand(furi_get_tick());

    Game* g = malloc(sizeof(Game));
    memset(g, 0, sizeof(Game));
    g->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    game_reset(g);
    g->st = StTitle;
    g->best = best_load();

    FuriMessageQueue* q = furi_message_queue_alloc(8, sizeof(AppEvent));
    ViewPort* vp = view_port_alloc();
    view_port_draw_callback_set(vp, draw_cb, g);
    view_port_input_callback_set(vp, input_cb, q);
    Gui* gui = furi_record_open(RECORD_GUI);
    gui_add_view_port(gui, vp, GuiLayerFullscreen);
    NotificationApp* notif = furi_record_open(RECORD_NOTIFICATION);
    notification_message(notif, &sequence_display_backlight_enforce_on);

    FuriTimer* timer = furi_timer_alloc(timer_cb, FuriTimerTypePeriodic, q);
    furi_timer_start(timer, furi_kernel_get_tick_frequency() / 30);

    bool running = true;
    AppEvent ev;
    while(running) {
        if(furi_message_queue_get(q, &ev, FuriWaitForever) != FuriStatusOk) continue;
        furi_mutex_acquire(g->mutex, FuriWaitForever);
        if(ev.type == EvTick) {
            game_update(g, notif);
            compute_lit(g);
        } else {
            InputEvent* e = &ev.input;
            if(e->key == InputKeyLeft && (e->type == InputTypePress || e->type == InputTypeRelease))
                g->left = (e->type == InputTypePress);
            if(e->key == InputKeyRight && (e->type == InputTypePress || e->type == InputTypeRelease))
                g->right = (e->type == InputTypePress);

            if(e->key == InputKeyBack && e->type == InputTypeLong) {
                running = false;
            } else if(e->type == InputTypePress) {
                switch(g->st) {
                case StTitle:
                    if(e->key == InputKeyOk) {
                        game_reset(g);
                        g->st = StPlay;
                        notification_message(notif, &seq_start);
                    }
                    break;
                case StPlay:
                    if(e->key == InputKeyOk || e->key == InputKeyUp) do_flash(g, notif);
                    break;
                case StPause:
                    if(e->key == InputKeyOk) g->st = StPlay;
                    break;
                case StOver:
                    if(e->key == InputKeyOk && g->tick > 20) {
                        game_reset(g);
                        g->st = StPlay;
                        notification_message(notif, &seq_start);
                    }
                    break;
                }
            } else if(e->type == InputTypeShort && e->key == InputKeyBack) {
                if(g->st == StTitle)
                    running = false;
                else if(g->st == StPlay)
                    g->st = StPause;
                else if(g->st == StPause)
                    g->st = StPlay;
                else if(g->st == StOver)
                    g->st = StTitle;
            }
        }
        furi_mutex_release(g->mutex);
        view_port_update(vp);
    }

    furi_timer_stop(timer);
    furi_timer_free(timer);
    notification_message(notif, &sequence_display_backlight_enforce_auto);
    furi_record_close(RECORD_NOTIFICATION);
    gui_remove_view_port(gui, vp);
    view_port_free(vp);
    furi_record_close(RECORD_GUI);
    furi_message_queue_free(q);
    furi_mutex_free(g->mutex);
    free(g);
    return 0;
}
