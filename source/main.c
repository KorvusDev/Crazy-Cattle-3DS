/*
 * Crazy Cattle 3D - port no oficial para Nintendo 3DS (Old/New). Basado en el proyecto Godot descompilado
 * Desyncfy/CrazyCattle3Decomp. Ver README.md.
 *
 * Controles:  Circle Pad / Cruz = acelerar y girar   R = acelerar  L = marcha atras
 *             A = balar (bocina) / reintentar / continuar   START = pausa   Pantalla tactil = menus
 */
#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "audio.h"
#include "game.h"
#include "gfx.h"

#define SAVE_DIR  "sdmc:/3ds/crazycattle3d"
#define SAVE_PATH SAVE_DIR "/save.bin"
#define FOV_DEG   80.0f

typedef enum { ST_MENU, ST_WORLD, ST_OPTIONS, ST_TROPHY, ST_CREDITS, ST_GAME, ST_QUIT } State;

static const char *LEVEL_FILE[3] = {"ireland", "egypt", "sweden"};
static const char *LEVEL_NAME[3] = {"Ireland", "Egypt", "Sweden"};

/* ------------------------------------------------------------------ estado global */
static SaveData sv;
static State state = ST_MENU;
static int sel = 0;
static char err_msg[96];
static Sound snd_hover, snd_press, snd_release, snd_baa, snd_explode, snd_crowd, snd_voltest, snd_credits;
static bool have_hover, have_press;
static Texture art, tex_yes;
static bool art_ok;
static u32 kDown, kHeld, kUp;
static touchPosition tp;
static circlePosition cp, cs;

/* ------------------------------------------------------------------ utilidades */
static void path_gfx(char *out, size_t n, const char *name) { snprintf(out, n, "romfs:/gfx/%s.t3x", name); }

static void save_now(void)
{
    mkdir("sdmc:/3ds", 0777);
    mkdir(SAVE_DIR, 0777);
    save_store(&sv, SAVE_PATH);
}

static void art_load(const char *name)
{
    if (art_ok) tex_free(&art);
    char p[96];
    path_gfx(p, sizeof p, name);
    art_ok = tex_load(&art, p, false, true);
}

static void go(State s)
{
    state = s;
    sel = 0;
    switch (s) {
    case ST_MENU:    art_load("ui_menu"); break;
    case ST_WORLD:   art_load("ui_worldmap"); break;
    case ST_OPTIONS: art_load("ui_options"); break;
    case ST_CREDITS: art_load("ui_credits"); break;
    case ST_TROPHY: {
        char n[16];
        snprintf(n, sizeof n, "ui_%d", sv.beaten > 3 ? 3 : sv.beaten);
        art_load(n);
        break;
    }
    default: break;
    }
}

static void draw_art(void)
{
    gfx_2d_begin(TOP_W, TOP_H);
    if (art_ok) gfx_quad(&art, 0, 0, TOP_W, TOP_H, 0.0f, 0.10f, 1.0f, 0.90f, 0xFFFFFFFF);
}

/* ------------------------------------------------------------------ botones */
typedef struct { int x, y, w, h; const char *label; bool enabled; } Btn;

static bool inside(const Btn *b, const touchPosition *t)
{
    return t->px >= b->x && t->px < b->x + b->w && t->py >= b->y && t->py < b->y + b->h;
}

static int ui_buttons(const Btn *b, int n)
{
    int act = -1, old = sel;
    if (kDown & KEY_DOWN) { do sel = (sel + 1) % n; while (!b[sel].enabled); }
    if (kDown & KEY_UP)   { do sel = (sel + n - 1) % n; while (!b[sel].enabled); }
    if (sel != old && have_hover) audio_play(&snd_hover, 0.6f, 1.0f, 0);
    if ((kDown & KEY_A) && b[sel].enabled) act = sel;
    if (kDown & KEY_TOUCH)
        for (int i = 0; i < n; i++)
            if (b[i].enabled && inside(&b[i], &tp)) { sel = i; act = i; }
    if (act >= 0 && have_press) audio_play(&snd_press, 0.8f, 1.0f, 0);
    return act;
}

static void ui_draw_buttons(const Btn *b, int n)
{
    for (int i = 0; i < n; i++) {
        u32 bg = !b[i].enabled ? 0x30303090 : (i == sel ? 0xE8A020F0 : 0x202850D0);
        gfx_rect(b[i].x - 2, b[i].y - 2, b[i].w + 4, b[i].h + 4, 0x000000A0);
        gfx_rect(b[i].x, b[i].y, b[i].w, b[i].h, bg);
        float tw = gfx_text_width(0.7f, b[i].label);
        gfx_text_shadow(b[i].x + (b[i].w - tw) * 0.5f, b[i].y + (b[i].h - 20) * 0.5f, 0.7f,
                        b[i].enabled ? 0xFFFFFFFF : 0x909090FF, b[i].label);
    }
}

/* ------------------------------------------------------------------ MENU / MUNDO / OPCIONES / TROFEOS / CREDITOS */
static void scene_menu(void)
{
    Btn b[3] = {{50, 50, 220, 44, "New Game", true}, {50, 110, 220, 44, "Options", true}, {50, 170, 220, 44, "Exit", true}};
    int a = ui_buttons(b, 3);
    if (a == 0) go(ST_WORLD); else if (a == 1) go(ST_OPTIONS); else if (a == 2) state = ST_QUIT;

    gfx_frame_begin();
    gfx_top_begin(0x000000FF);
    draw_art();
    gfx_text_shadow(6, 214, 0.5f, 0xFFFFFFFF, "Crazy Cattle 3D - 3DS port");
    gfx_bottom_begin(0x101020FF);
    gfx_2d_begin(BOT_W, BOT_H);
    ui_draw_buttons(b, 3);
    if (err_msg[0]) gfx_text_shadow(8, 8, 0.5f, 0xFF6060FF, err_msg);
    gfx_frame_end();
}

static int world_start = -1;     /* nivel elegido en el mapa: lo recoge main() */

static void scene_world(void)
{
    Btn b[5];
    for (int i = 0; i < 3; i++) {
        b[i].x = 40; b[i].y = 22 + i * 52; b[i].w = 220; b[i].h = 44;
        b[i].label = LEVEL_NAME[i]; b[i].enabled = sv.unlocked > i;
    }
    b[3] = (Btn){40, 180, 105, 40, "Trophies", true};
    b[4] = (Btn){155, 180, 105, 40, "Back", true};
    if (!b[sel].enabled) sel = 0;
    int a = ui_buttons(b, 5);
    if (a >= 0 && a < 3) world_start = a;
    else if (a == 3) go(ST_TROPHY);
    else if (a == 4 || (kDown & KEY_B)) go(ST_MENU);

    gfx_frame_begin();
    gfx_top_begin(0x000000FF);
    draw_art();
    gfx_text_shadow(8, 6, 0.8f, 0xFFFFFFFF, "Choose your destination");
    gfx_bottom_begin(0x101020FF);
    gfx_2d_begin(BOT_W, BOT_H);
    ui_draw_buttons(b, 5);
    for (int i = 0; i < 3; i++)
        if (sv.beaten > i && tex_yes.valid) gfx_quad(&tex_yes, 268, 28 + i * 52, 32, 32, 0, 0, 1, 1, 0xFFFFFFFF);
    gfx_frame_end();
}

static float slider_frac(float db) { return (db + 72.0f) / 72.0f; }

static void scene_options(void)
{
    /* 0 nombre, 1 volumen general, 2 musica, 3 volver */
    Btn name_b = {20, 20, 280, 40, NULL, true}, back_b = {110, 190, 100, 40, "Back", true};
    const int sx = 30, sw = 260;
    int slid_y[2] = {100, 150};
    int n = 4;
    if (kDown & KEY_DOWN) sel = (sel + 1) % n;
    if (kDown & KEY_UP)   sel = (sel + n - 1) % n;
    bool edit = false, leave = (kDown & KEY_B) != 0;
    if ((kDown & KEY_A) && sel == 0) edit = true;
    if ((kDown & KEY_A) && sel == 3) leave = true;
    if (sel == 1 || sel == 2) {
        float *v = (sel == 1) ? &sv.master_db : &sv.music_db;
        if (kDown & KEY_LEFT)  *v -= 6.0f;
        if (kDown & KEY_RIGHT) *v += 6.0f;
        *v = *v < -72 ? -72 : (*v > 0 ? 0 : *v);
    }
    if (kDown & KEY_TOUCH) {
        if (inside(&name_b, &tp)) { sel = 0; edit = true; }
        if (inside(&back_b, &tp)) leave = true;
    }
    if (kHeld & KEY_TOUCH)
        for (int i = 0; i < 2; i++)
            if (tp.py >= slid_y[i] - 14 && tp.py <= slid_y[i] + 30 && tp.px >= sx - 6 && tp.px <= sx + sw + 6) {
                float f = (float)(tp.px - sx) / sw;
                f = f < 0 ? 0 : (f > 1 ? 1 : f);
                float *v = i == 0 ? &sv.master_db : &sv.music_db;
                *v = -72.0f + f * 72.0f;
                sel = 1 + i;
            }
    if ((kUp & KEY_TOUCH) && (sel == 1)) audio_play(&snd_voltest, 1.0f, 1.0f, 0);
    audio_set_volumes(sv.master_db, sv.music_db);

    if (edit) {
        SwkbdState kb;
        char buf[32] = {0};
        swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, 20);
        swkbdSetInitialText(&kb, sv.name);
        swkbdSetHintText(&kb, "Player name");
        swkbdSetButton(&kb, SWKBD_BUTTON_LEFT, "Cancel", false);
        swkbdSetButton(&kb, SWKBD_BUTTON_RIGHT, "OK", true);
        if (swkbdInputText(&kb, buf, sizeof buf) == SWKBD_BUTTON_RIGHT && buf[0]) snprintf(sv.name, sizeof sv.name, "%s", buf);
    }
    if (leave) { save_now(); go(ST_MENU); }

    gfx_frame_begin();
    gfx_top_begin(0x000000FF);
    draw_art();
    gfx_bottom_begin(0x101020FF);
    gfx_2d_begin(BOT_W, BOT_H);
    char line[64];
    gfx_rect(name_b.x, name_b.y, name_b.w, name_b.h, sel == 0 ? 0xE8A020F0 : 0x202850D0);
    snprintf(line, sizeof line, "Name: %s", sv.name);
    gfx_text_shadow(name_b.x + 8, name_b.y + 9, 0.65f, 0xFFFFFFFF, line);
    const char *lab[2] = {"Master volume", "Music volume"};
    float vals[2] = {sv.master_db, sv.music_db};
    for (int i = 0; i < 2; i++) {
        gfx_text_shadow(sx, slid_y[i] - 24, 0.6f, sel == 1 + i ? 0xFFD060FF : 0xFFFFFFFF, lab[i]);
        gfx_rect(sx, slid_y[i] + 6, sw, 8, 0x000000B0);
        gfx_rect(sx, slid_y[i] + 6, sw * slider_frac(vals[i]), 8, 0xE8A020FF);
        gfx_rect(sx + sw * slider_frac(vals[i]) - 4, slid_y[i], 8, 20, 0xFFFFFFFF);
    }
    gfx_rect(back_b.x, back_b.y, back_b.w, back_b.h, sel == 3 ? 0xE8A020F0 : 0x202850D0);
    gfx_text_shadow(back_b.x + 22, back_b.y + 9, 0.65f, 0xFFFFFFFF, "Back");
    gfx_frame_end();
}

static void scene_trophy(void)
{
    Btn b[2] = {{60, 70, 200, 44, "World map", true}, {60, 130, 200, 44, "Credits", sv.beaten >= 3}};
    if (!b[sel].enabled) sel = 0;
    int a = ui_buttons(b, 2);
    if (a == 0 || (kDown & KEY_B)) go(ST_WORLD); else if (a == 1) go(ST_CREDITS);
    gfx_frame_begin();
    gfx_top_begin(0x000000FF);
    draw_art();
    gfx_bottom_begin(0x101020FF);
    gfx_2d_begin(BOT_W, BOT_H);
    char t[48];
    snprintf(t, sizeof t, "Levels beaten: %d / 3", sv.beaten > 3 ? 3 : sv.beaten);
    gfx_text_shadow(60, 30, 0.65f, 0xFFFFFFFF, t);
    ui_draw_buttons(b, 2);
    gfx_frame_end();
}

static bool credits_music;
static void scene_credits(void)
{
    Btn b[1] = {{90, 180, 140, 44, "Back", true}};
    int a = ui_buttons(b, 1);
    if (a == 0 || (kDown & KEY_B)) { audio_music(NULL); credits_music = false; go(ST_TROPHY); }
    gfx_frame_begin();
    gfx_top_begin(0x000000FF);
    draw_art();
    gfx_bottom_begin(0x101020FF);
    gfx_2d_begin(BOT_W, BOT_H);
    gfx_text_shadow(40, 60, 0.7f, 0xFFFFFFFF, "Thanks for playing!");
    gfx_text_shadow(40, 95, 0.5f, 0xC0C0FFFF, "Original game: Crazy Cattle 3D");
    gfx_text_shadow(40, 115, 0.5f, 0xC0C0FFFF, "Decomp: Desyncfy");
    ui_draw_buttons(b, 1);
    gfx_frame_end();
}

/* ------------------------------------------------------------------ PARTIDA */
typedef struct {
    LevelData lv;
    Game g;
    Texture t_sheep, t_floor, t_sky, t_fence, t_house, t_rock, t_pyr, t_expl, t_sprite[MAX_STEMS];
    Model m_sheep[3], m_fence, m_house, m_rock, m_pyr, m_floor, m_sky;
    ModelBatch sheep_batch[2];
    Sound music;
    bool music_ok, paused;
    int pause_sel, horn_ch;
    bool hud_dirty, hud_paused, hud_dead;
    int hud_remain, hud_selection;
    u64 last_update;
    bool show_perf;
    u64 perf_since;
    unsigned perf_frames;
    float perf_sim_sum, perf_cpu_sum, perf_gpu_sum;
    char perf_line[96];
    float spec_yaw;
    Camera cam;
    int level;
} World;
static World W;
static bool old_3ds;

static void world_free(void)
{
    /* Esperar a que la GPU termine de leer las mallas del último frame. */
    C3D_FrameBegin(0);
    gfx_frame_end();
    audio_music(NULL);
    snd_free(&W.music);
    Texture *ts[] = {&W.t_sheep, &W.t_floor, &W.t_sky, &W.t_fence, &W.t_house, &W.t_rock, &W.t_pyr, &W.t_expl};
    for (size_t i = 0; i < sizeof ts / sizeof *ts; i++) tex_free(ts[i]);
    for (int i = 0; i < MAX_STEMS; i++) tex_free(&W.t_sprite[i]);
    for (int i = 0; i < 2; i++) model_batch_free(&W.sheep_batch[i]);
    for (int i = 0; i < 3; i++) model_free(&W.m_sheep[i]);
    model_free(&W.m_fence); model_free(&W.m_house); model_free(&W.m_rock); model_free(&W.m_pyr);
    model_free(&W.m_floor); model_free(&W.m_sky);
}

static bool load_tex(Texture *t, const char *name, bool repeat)
{
    char p[96];
    path_gfx(p, sizeof p, name);
    return tex_load(t, p, repeat, true);
}

static bool load_mdl(Model *m, const char *name)
{
    char p[96];
    snprintf(p, sizeof p, "romfs:/models/%s.mdl", name);
    return model_load(m, p);
}

static void world_restart(void)
{
    u64 ticks = svcGetSystemTick();
    game_init(&W.g, W.level, &W.lv, sv.name, (uint32_t)(ticks ^ (ticks >> 32)));
    W.paused = false;
    W.hud_dirty = true;
    W.last_update = 0;
    W.spec_yaw = 0;
    W.horn_ch = -1;
}

static bool world_enter(int level)
{
    memset(&W, 0, sizeof W);
    W.level = level;
    char p[128];
    snprintf(p, sizeof p, "romfs:/levels/%s.lvl", LEVEL_FILE[level]);
    if (!level_load(&W.lv, p)) { snprintf(err_msg, sizeof err_msg, "Cannot load %.80s", p); return false; }

    bool ok = load_tex(&W.t_sheep, "sheep", false) && load_tex(&W.t_floor, W.lv.floor, true) &&
              load_tex(&W.t_sky, W.lv.sky, false) && load_tex(&W.t_fence, "fence", true) &&
              load_tex(&W.t_house, "house", false) && load_tex(&W.t_rock, "rock", false) &&
              load_tex(&W.t_pyr, "pyramid", false) && load_tex(&W.t_expl, "explosion", false);
    for (int i = 0; ok && i < W.lv.nstems; i++) ok = load_tex(&W.t_sprite[i], W.lv.stems[i], false);
    ok = ok && load_mdl(&W.m_sheep[0], "sheep_lod0") && load_mdl(&W.m_sheep[1], "sheep_lod1") &&
         load_mdl(&W.m_sheep[2], "sheep_lod2") && load_mdl(&W.m_fence, "fence") && load_mdl(&W.m_house, "house") &&
         load_mdl(&W.m_rock, "rock") && load_mdl(&W.m_pyr, "pyramid");
    if (!ok) { snprintf(err_msg, sizeof err_msg, "Missing assets: run tools/build_assets.py"); world_free(); return false; }
    if (old_3ds) {
        for (int i = 0; i < 2; i++) model_batch_init(&W.sheep_batch[i], &W.m_sheep[i + 1]);
    }

    model_make_floor(&W.m_floor, FLOOR_CX - FLOOR_HX, FLOOR_CZ - FLOOR_HZ, FLOOR_CX + FLOOR_HX, FLOOR_CZ + FLOOR_HZ, GROUND_Y, 1, 0.05f);
    model_make_sky(&W.m_sky);

    snprintf(p, sizeof p, "romfs:/audio/%s.snd", W.lv.music);
    W.music_ok = snd_load(&W.music, p);
    world_restart();
    if (W.music_ok) audio_music(&W.music);
    err_msg[0] = 0;
    return true;
}

/* matriz 3x4 (filas) de una oveja: T(pos) * Basis * T(offset del modelo) * Ry(180) */
static void sheep_model_matrix(const Sheep *s, float m[12])
{
    float b[9];
    sheep_basis(s, b);
    const float ox = 0.0159f, oy = -0.5218f, oz = 0.9321f;
    m[0] = -b[0]; m[4] = -b[1]; m[8]  = -b[2];
    m[1] =  b[3]; m[5] =  b[4]; m[9]  =  b[5];
    m[2] = -b[6]; m[6] = -b[7]; m[10] = -b[8];
    m[3]  = s->x + b[0] * ox + b[3] * oy + b[6] * oz;
    m[7]  = s->y + b[1] * ox + b[4] * oy + b[7] * oz;
    m[11] = s->z + b[2] * ox + b[5] * oy + b[8] * oz;
}

static void update_camera(void)
{
    Camera *c = &W.cam;
    const Sheep *p = &W.g.s[0];
    if (p->alive) {
        float b[9];
        sheep_basis(p, b);
        /* camara hija del cuerpo: (0, 2.5566, -2.082), ejes: x=(-1,0,0) y=(0,.9185,.3953) z=(0,.3953,-.9185) */
        for (int k = 0; k < 3; k++) {
            c->axes[0 + k] = -b[k];
            c->axes[3 + k] = 0.9185f * b[3 + k] + 0.3953f * b[6 + k];
            c->axes[6 + k] = 0.3953f * b[3 + k] - 0.9185f * b[6 + k];
            c->eye[k] = ((k == 0) ? p->x : (k == 1) ? p->y : p->z) + 2.5566f * b[3 + k] - 2.082f * b[6 + k];
        }
    } else {                      /* camara libre fija del original: (0, 2.04, 0) mirando hacia (+x, -z) */
        float cy = cosf(W.spec_yaw), sy = sinf(W.spec_yaw);
        static const float ax[9] = {0.474721f, -0.00219674f, 0.880134f,
                                    -0.000639931f, 0.999996f, 0.00284107f,
                                    -0.880136f, -0.00191194f, 0.474717f};
        for (int a = 0; a < 3; a++) {
            c->axes[a * 3 + 0] = cy * ax[a * 3 + 0] + sy * ax[a * 3 + 2];
            c->axes[a * 3 + 1] = ax[a * 3 + 1];
            c->axes[a * 3 + 2] = -sy * ax[a * 3 + 0] + cy * ax[a * 3 + 2];
        }
        c->eye[0] = 0; c->eye[1] = 2.03773f; c->eye[2] = 0;
    }
}

static void handle_events(void)
{
    Game *g = &W.g;
    const float *right = W.cam.axes;
    for (int i = 0; i < g->nev; i++) {
        const GameEvent *e = &g->ev[i];
        switch (e->type) {
        case EV_BLEAT:
            if (e->sheep == 0) {
                audio_stop(W.horn_ch);
                W.horn_ch = audio_play(&snd_baa, 1.0f, e->pitch, 0);
            } else {
                float dx = e->x - W.cam.eye[0], dz = e->z - W.cam.eye[2], d = sqrtf(dx * dx + dz * dz);
                if (d < 31.0f) audio_play(&snd_baa, (1.0f - d / 31.0f) * 0.6f, e->pitch, (dx * right[0] + dz * right[2]) / (d + 1.0f));
            }
            break;
        case EV_EXPLODE: {
            float dx = e->x - W.cam.eye[0], dz = e->z - W.cam.eye[2], d = sqrtf(dx * dx + dz * dz);
            float v = e->sheep == 0 ? 1.0f : (1.0f - d / 70.0f);
            if (v > 0.02f) audio_play(&snd_explode, v, 1.0f, e->sheep == 0 ? 0 : (dx * right[0] + dz * right[2]) / (d + 1.0f));
            break;
        }
        case EV_WIN:
            audio_play(&snd_crowd, 1.0f, 1.0f, 0);
            if (progress_unlock(&sv, W.level)) save_now();
            break;
        case EV_HORN_OFF: audio_stop(W.horn_ch); W.horn_ch = -1; break;
        default: break;
        }
    }
    game_clear_events(g);
}

static void draw_world_3d(void)
{
    const Game *g = &W.g;
    const float *eye = W.cam.eye;
    const float lod1_dist = old_3ds ? 16.0f : 55.0f;
    static float sheep_transforms[2][MAX_SHEEP][12];
    int sheep_count[2] = {0};
    static const float ident[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

    gfx_3d_begin(&W.cam, FOV_DEG);
    gfx_bind(&W.t_sky);
    gfx_draw_sky(&W.m_sky);

    gfx_set_cull(false);
    gfx_bind(&W.t_floor);
    gfx_draw_model(&W.m_floor, ident, 1, 1, 1, 1);

    for (int i = 0; i < W.lv.nprops; i++) {
        const Prop *p = &W.lv.props[i];
        float m[12] = {p->m[0], p->m[1], p->m[2], p->m[9],
                       p->m[3], p->m[4], p->m[5], p->m[10],
                       p->m[6], p->m[7], p->m[8], p->m[11]};
        const Model *mm; const Texture *tt;
        switch (p->model) {
        case 0: mm = &W.m_fence; tt = &W.t_fence; break;
        case 1: mm = &W.m_house; tt = &W.t_house; break;
        case 2: mm = &W.m_rock;  tt = &W.t_rock;  break;
        default: mm = &W.m_pyr;  tt = &W.t_pyr;   break;
        }
        gfx_bind(tt);
        gfx_draw_model(mm, m, 1, 1, 1, 1);
    }

    /* billboards (hierba / palmeras): un solo dibujo por textura, con alpha test */
    gfx_set_alpha_test(true);
    for (int st = 0; st < W.lv.nstems && st < 2; st++) {
        const Texture *t = &W.t_sprite[st];
        gfx_sprites_begin();
        for (int i = 0; i < W.lv.nsprites; i++) {
            const SpriteDef *s = &W.lv.sprites[i];
            if ((int)s->tex != st) continue;
            float dx = s->x - eye[0], dy = s->y - eye[1], dz = s->z - eye[2];
            float d2 = dx * dx + dy * dy + dz * dz;
            if (s->vis > 0 && d2 > s->vis * s->vis) continue;
            float w = t->w * s->px * s->sx, h = t->h * s->px * s->sy;
            if (!gfx_visible_sphere(dx, dy, dz, 0.5f * (fabsf(w) + fabsf(h)))) continue;
            gfx_sprites_add(s->x, s->y, s->z, w, h);
        }
        gfx_sprites_flush(t);
    }
    gfx_set_alpha_test(false);

    /* ovejas con LOD por distancia */
    gfx_set_cull(true);
    gfx_bind(&W.t_sheep);
    for (int i = 0; i < g->n; i++) {
        const Sheep *s = &g->s[i];
        if (!s->alive) continue;
        float dx = s->x - eye[0], dy = s->y - eye[1], dz = s->z - eye[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 >= 120.0f * 120.0f || !gfx_visible_sphere(dx, dy, dz, 3.0f)) continue;
        int lod = (i == 0 || (!old_3ds && d2 < 22.0f * 22.0f)) ? 0 : (d2 < lod1_dist * lod1_dist ? 1 : 2);
        if (lod > 0 && W.sheep_batch[lod - 1].vertices) {
            int batch = lod - 1;
            sheep_model_matrix(s, sheep_transforms[batch][sheep_count[batch]++]);
        } else {
            float m[12];
            sheep_model_matrix(s, m);
            gfx_draw_model(&W.m_sheep[lod], m, 1, 1, 1, 1);
        }
    }
    for (int i = 0; i < 2; i++)
        gfx_draw_model_batch(&W.sheep_batch[i], sheep_transforms[i], sheep_count[i]);

    /* explosiones */
    gfx_set_cull(false);
    gfx_set_blend(true);
    gfx_bind(&W.t_expl);
    for (int i = 0; i < g->n; i++) {
        const Sheep *s = &g->s[i];
        if (s->expl_t < 0) continue;
        int k = (int)(s->expl_t * 20.0f);
        if (k < 1 || k > 17) continue;
        if (!gfx_visible_sphere(s->ex - eye[0], 2.5f - eye[1], s->ez - eye[2], 5.2f)) continue;
        int f = k - 1, col = f % 9, row = f / 9;
        float u0 = (col * 56.0f + 0.5f) / 512.0f, u1 = ((col + 1) * 56.0f - 0.5f) / 512.0f;
        float v0 = 1.0f - (row * 80.0f + 0.5f) / 256.0f, v1 = 1.0f - ((row + 1) * 80.0f - 0.5f) / 256.0f;
        gfx_draw_atlas_billboard(s->ex, 2.5f, s->ez, 6.0f, 8.46f, u0, v0, u1, v1, true);
    }
    gfx_set_blend(false);
}

static void draw_hud_top(void)
{
    const Game *g = &W.g;
    gfx_2d_begin(TOP_W, TOP_H);
    char t[64];
    snprintf(t, sizeof t, "%d remain.", g->remain);
    gfx_text_shadow(8, 206, 0.8f, 0xFFFFFFFF, t);
    gfx_text_shadow(8, 4, 0.5f, 0xFFE060FF, g->elim_msg);

    /* numeros de oveja cercanos (Label3D del original) */
    int shown = 0;
    for (int i = 1; i < g->n && shown < 14; i++) {
        const Sheep *s = &g->s[i];
        if (!s->alive) continue;
        float dx = s->x - W.cam.eye[0], dz = s->z - W.cam.eye[2];
        if (dx * dx + dz * dz > 45.0f * 45.0f) continue;
        float sx, sy;
        if (!gfx_project(s->x, 2.4f, s->z, &sx, &sy)) continue;
        if (sx < 0 || sx > TOP_W || sy < 0 || sy > TOP_H) continue;
        snprintf(t, sizeof t, "%d", s->number);
        gfx_text(sx - gfx_text_width(0.45f, t) * 0.5f, sy, 0.45f, 0x80F0FFFF, t);
        shown++;
    }

    if (g->win) {
        gfx_rect(0, 70, TOP_W, 100, 0x000000A0);
        gfx_text_shadow(130, 82, 1.2f, 0x60FF60FF, "YOU WIN!");
        gfx_text_shadow(110, 135, 0.6f, 0xFFFFFFFF, "Press A to continue");
    } else if (g->player_dead) {
        gfx_rect(0, 70, TOP_W, 100, 0x000000A0);
        gfx_text_shadow(40, 82, 0.9f, 0xFF6060FF, "You have been eliminated");
        gfx_text_shadow(105, 135, 0.6f, 0xFFFFFFFF, "Press A to try again");
    }
}

static int pause_buttons(Btn *b)
{
    b[0] = (Btn){60, 40, 200, 44, "Resume", true};
    b[1] = (Btn){60, 100, 200, 44, "Restart", true};
    b[2] = (Btn){60, 160, 200, 44, "Quit to menu", true};
    return 3;
}

static void update_performance(u64 now, float sim_ms)
{
    if (!W.show_perf) return;
    if (now < W.perf_since) W.perf_since = now;
    W.perf_frames++;
    W.perf_sim_sum += sim_ms;
    W.perf_cpu_sum += C3D_GetProcessingTime();
    W.perf_gpu_sum += C3D_GetDrawingTime();
    u64 elapsed = now - W.perf_since;
    if (elapsed < 500) return;
    float n = (float)W.perf_frames;
    snprintf(W.perf_line, sizeof W.perf_line, "%.1f FPS (3DS) | Sim %.1f | CPU %.1f | GPU %.1f ms",
             1000.0f * n / (float)elapsed, W.perf_sim_sum / n,
             W.perf_cpu_sum / n, W.perf_gpu_sum / n);
    W.perf_since = now;
    W.perf_frames = 0;
    W.perf_sim_sum = W.perf_cpu_sum = W.perf_gpu_sum = 0;
    W.hud_dirty = true;
}

static void draw_hud_bottom(void)
{
    const Game *g = &W.g;
    bool changed = W.paused ? W.hud_selection != W.pause_sel :
                             W.hud_remain != g->remain || W.hud_dead != g->player_dead;
    if (!W.hud_dirty && W.hud_paused == W.paused && !changed) return;

    W.hud_dirty = false;
    W.hud_paused = W.paused;
    W.hud_selection = W.pause_sel;
    W.hud_remain = g->remain;
    W.hud_dead = g->player_dead;

    gfx_bottom_begin(0x101820FF);
    gfx_2d_begin(BOT_W, BOT_H);
    if (W.paused) {
        Btn b[3];
        int n = pause_buttons(b);
        int tmp = sel; sel = W.pause_sel;
        ui_draw_buttons(b, n);
        sel = tmp;
        gfx_text_shadow(120, 8, 0.8f, 0xFFFFFFFF, "PAUSED");
    } else {
        char t[64];
        gfx_text_shadow(12, 10, 0.8f, 0xFFE060FF, LEVEL_NAME[W.level]);
        snprintf(t, sizeof t, "Sheep remaining: %d", g->remain);
        gfx_text_shadow(12, 50, 0.6f, 0xFFFFFFFF, t);
        gfx_text_shadow(12, 100, 0.5f, 0xC0C0C0FF, "Circle Pad / D-Pad: drive");
        gfx_text_shadow(12, 120, 0.5f, 0xC0C0C0FF, "R / L: forward / reverse");
        gfx_text_shadow(12, 140, 0.5f, 0xC0C0C0FF, "A: baa!    START: pause");
        if (g->player_dead) gfx_text_shadow(12, 190, 0.6f, 0xFF6060FF, "Spectating");
        if (W.show_perf) gfx_text_shadow(12, 211, 0.42f, 0xFFFFFFFF, W.perf_line);
    }
}

static void scene_game(void)
{
    Game *g = &W.g;
    PlayerInput in = {0};
    bool leave = false;
    bool simulated = false;
    u64 now = osGetTime();
    float dt = W.last_update && now >= W.last_update ? (float)(now - W.last_update) / 1000.0f : 0.0f;
    W.last_update = now;
    dt = fminf(dt, 0.1f);

    if (kDown & KEY_SELECT) {
        W.show_perf = !W.show_perf;
        W.perf_since = now;
        W.perf_frames = 0;
        W.perf_sim_sum = W.perf_cpu_sum = W.perf_gpu_sum = 0;
        snprintf(W.perf_line, sizeof W.perf_line, "Measuring...");
        W.hud_dirty = true;
    }
    if (kDown & KEY_START) W.paused = !W.paused;

    if (W.paused) {
        Btn b[3];
        int n = pause_buttons(b);
        int tmp = sel; sel = W.pause_sel;
        int a = ui_buttons(b, n);
        W.pause_sel = sel; sel = tmp;
        if (a == 0) W.paused = false;
        else if (a == 1) world_restart();
        else if (a == 2) leave = true;
    } else {
        /* Circle Pad (o C-Stick de la New 3DS): rango +-156, zona muerta 15 % */
        float sx = cp.dx / 156.0f, sy = cp.dy / 156.0f;
        float cx = cs.dx / 156.0f, cy = cs.dy / 156.0f;
        if (fabsf(cx) > fabsf(sx)) sx = cx;
        if (fabsf(cy) > fabsf(sy)) sy = cy;
        if (sx > 1) sx = 1; else if (sx < -1) sx = -1;
        if (sy > 1) sy = 1; else if (sy < -1) sy = -1;
        if (fabsf(sx) < 0.15f) sx = 0;
        if (fabsf(sy) < 0.15f) sy = 0;
        if (kHeld & KEY_DLEFT)  sx -= 1;
        if (kHeld & KEY_DRIGHT) sx += 1;
        if (kHeld & KEY_DUP)    sy += 1;
        if (kHeld & KEY_DDOWN)  sy -= 1;
        if (kHeld & KEY_R) sy += 1;
        if (kHeld & KEY_L) sy -= 1;
        in.steer_axis = sx;           /* + = derecha */
        in.throttle_axis = sy;
        in.horn_pressed = (kDown & KEY_A) != 0;
        in.horn_released = (kUp & KEY_A) != 0;
        if (kDown & KEY_A) {
            if (g->win) leave = true;
            else if (g->player_dead) { world_restart(); g = &W.g; }
        }
        if (!g->s[0].alive) {         /* camara libre: Circle Pad gira la vista */
            W.spec_yaw += -sx * 1.2f * dt;
        }
        game_update(g, W.last_update ? dt : 0.0f, &in);
        simulated = true;
    }
    update_camera();
    if (simulated) handle_events();
    float sim_ms = W.show_perf ? (float)(osGetTime() - now) : 0.0f;
    gfx_frame_begin();
    update_performance(osGetTime(), sim_ms);
    gfx_top_begin(0x7FA8D8FF);
    draw_world_3d();
    draw_hud_top();

    draw_hud_bottom();
    gfx_frame_end();

    if (leave) {
        world_free();
        go(ST_WORLD);
    }
}

/* ------------------------------------------------------------------ main */
static void load_common_sounds(void)
{
    have_hover = snd_load(&snd_hover, "romfs:/audio/uihover.snd");
    have_press = snd_load(&snd_press, "romfs:/audio/uipress.snd");
    snd_load(&snd_release, "romfs:/audio/uirelease.snd");
    snd_load(&snd_baa, "romfs:/audio/baa.snd");
    snd_load(&snd_explode, "romfs:/audio/explode.snd");
    snd_load(&snd_crowd, "romfs:/audio/crowd.snd");
    snd_load(&snd_voltest, "romfs:/audio/volumetest.snd");
    snd_load(&snd_credits, "romfs:/audio/credits.snd");
}

int main(void)
{
    bool is_new = false;
    APT_CheckNew3DS(&is_new);
    old_3ds = !is_new;
    if (is_new) osSetSpeedupEnable(true);
    Result romfs_result = romfsInit();
    if (R_FAILED(romfs_result)) {
        gfxInitDefault();
        consoleInit(GFX_TOP, NULL);
        printf("Cannot mount game assets (RomFS).\nError: 0x%08lX\n\nPress START to exit.\n",
               (unsigned long)(u32)romfs_result);
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_START) break;
            gspWaitForVBlank();
        }
        gfxExit();
        return 1;
    }
    if (!gfx_init()) { gfxInitDefault(); consoleInit(GFX_TOP, NULL); printf("gfx init failed\n"); while (aptMainLoop()) { gspWaitForVBlank(); gfxSwapBuffers(); } return 1; }
    audio_init();
    gfx_font_load();
    tex_load(&tex_yes, "romfs:/gfx/ui_yes.t3x", false, true);
    load_common_sounds();
    save_load(&sv, SAVE_PATH);
    audio_set_volumes(sv.master_db, sv.music_db);
    go(ST_MENU);

    while (aptMainLoop() && state != ST_QUIT) {
        hidScanInput();
        kDown = hidKeysDown(); kHeld = hidKeysHeld(); kUp = hidKeysUp();
        hidCircleRead(&cp);
        if (!old_3ds) hidCstickRead(&cs);
        if (kHeld & KEY_TOUCH) hidTouchRead(&tp);

        switch (state) {
        case ST_MENU:    scene_menu(); break;
        case ST_WORLD:
            scene_world();
            if (world_start >= 0) {
                int lv = world_start;
                world_start = -1;
                if (world_enter(lv)) { state = ST_GAME; if (art_ok) { tex_free(&art); art_ok = false; } }
                else go(ST_MENU);
            }
            break;
        case ST_OPTIONS: scene_options(); break;
        case ST_TROPHY:  scene_trophy(); break;
        case ST_CREDITS:
            if (!credits_music) { credits_music = true; audio_music(&snd_credits); }
            scene_credits();
            break;
        case ST_GAME:    scene_game(); break;
        default: break;
        }
    }

    if (state == ST_GAME) world_free();
    save_now();
    snd_free(&snd_hover); snd_free(&snd_press); snd_free(&snd_release); snd_free(&snd_baa);
    snd_free(&snd_explode); snd_free(&snd_crowd); snd_free(&snd_voltest); snd_free(&snd_credits);
    tex_free(&tex_yes);
    if (art_ok) tex_free(&art);
    audio_exit();
    gfx_exit();
    romfsExit();
    return 0;
}
