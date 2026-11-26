/* game.c - ver game.h */
#include "game.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PHYS_HZ       40
#define PHYS_DT       (1.0f / PHYS_HZ)     /* menos CPU en la Old 3DS */
#define MAX_SUBSTEPS  4            /* permite recuperar hasta 100 ms de simulación por frame */
#define AI_PERIOD     2            /* la IA "piensa" cada 2 pasos de fisica (20 Hz), repartida por oveja */
#define GRID_N        96
#define GRID_CS       8.0f
#define GRID_OX       (-320.0f)
#define GRID_OZ       (-460.0f)

/* ------------------------------------------------------------------ utilidades */
static float frand(Game *g)           /* [0,1) xorshift32 */
{
    uint32_t x = g->rng ? g->rng : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    g->rng = x;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}
static float frand_range(Game *g, float a, float b) { return a + (b - a) * frand(g); }
static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

static void push_event(Game *g, EventType t, int sheep, float pitch, float x, float z)
{
    if (g->nev >= MAX_EVENTS) return;
    GameEvent *e = &g->ev[g->nev++];
    e->type = t; e->sheep = sheep; e->pitch = pitch; e->x = x; e->z = z;
}
void game_clear_events(Game *g) { g->nev = 0; }

/* ------------------------------------------------------------------ nivel */
static bool rd(void *dst, size_t sz, size_t n, FILE *f) { return fread(dst, sz, n, f) == n; }

bool level_load(LevelData *lv, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    memset(lv, 0, sizeof *lv);
    char magic[4];
    bool ok = rd(magic, 1, 4, f) && memcmp(magic, "CCL1", 4) == 0 &&
              rd(lv->floor, 1, 32, f) && rd(lv->sky, 1, 32, f) && rd(lv->music, 1, 32, f) &&
              rd(&lv->player, sizeof(float), 3, f);
    uint32_t n = 0;
    if (ok) ok = rd(&n, 4, 1, f) && n <= MAX_SHEEP - 1;
    if (ok) { lv->nsheep = (int)n; ok = rd(lv->sheep, sizeof(Spawn), n, f); }
    if (ok) ok = rd(&n, 4, 1, f) && n <= MAX_PROPS;
    if (ok) {
        lv->nprops = (int)n;
        for (int i = 0; ok && i < lv->nprops; i++)
            ok = rd(&lv->props[i].model, 4, 1, f) && rd(lv->props[i].m, sizeof(float), 12, f);
    }
    if (ok) ok = rd(&n, 4, 1, f) && n <= MAX_STEMS;
    if (ok) { lv->nstems = (int)n; for (int i = 0; ok && i < lv->nstems; i++) ok = rd(lv->stems[i], 1, 32, f); }
    if (ok) ok = rd(&n, 4, 1, f) && n <= MAX_SPRITES;
    if (ok) {
        lv->nsprites = (int)n;
        for (int i = 0; ok && i < lv->nsprites; i++) {
            SpriteDef *s = &lv->sprites[i];
            ok = rd(&s->x, 4, 7, f) && rd(&s->tex, 4, 1, f);
        }
    }
    fclose(f);
    lv->floor[31] = lv->sky[31] = lv->music[31] = 0;
    return ok;
}

/* ------------------------------------------------------------------ guardado */
void save_defaults(SaveData *sv)
{
    memset(sv, 0, sizeof *sv);
    sv->unlocked = 1;
    sv->beaten = 0;
    snprintf(sv->name, sizeof sv->name, "%s", "Nardo Polo");
    sv->master_db = 0.0f;
    sv->music_db = 0.0f;
}

bool save_load(SaveData *sv, const char *path)
{
    save_defaults(sv);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char magic[4];
    int32_t unlocked, beaten;
    char name[32];
    float mv, mu;
    bool ok = rd(magic, 1, 4, f) && memcmp(magic, "CCS1", 4) == 0 && rd(&unlocked, 4, 1, f) &&
              rd(&beaten, 4, 1, f) && rd(name, 1, 32, f) && rd(&mv, 4, 1, f) && rd(&mu, 4, 1, f);
    fclose(f);
    if (!ok) return false;
    sv->unlocked = (int)clampf((float)unlocked, 1, 4);
    sv->beaten = (int)clampf((float)beaten, 0, 3);
    name[31] = 0;
    snprintf(sv->name, sizeof sv->name, "%s", name);
    sv->master_db = clampf(mv, -72.0f, 0.0f);
    sv->music_db = clampf(mu, -72.0f, 0.0f);
    return true;
}

bool save_store(const SaveData *sv, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    int32_t unlocked = sv->unlocked, beaten = sv->beaten;
    char name[32] = {0};
    size_t nl = 0;
    while (nl < 31 && sv->name[nl]) nl++;
    memcpy(name, sv->name, nl);
    fwrite("CCS1", 1, 4, f);
    fwrite(&unlocked, 4, 1, f);
    fwrite(&beaten, 4, 1, f);
    fwrite(name, 1, 32, f);
    fwrite(&sv->master_db, 4, 1, f);
    fwrite(&sv->music_db, 4, 1, f);
    fclose(f);
    return true;
}

/* vehicle_body_3d.gd: unlockshit() */
bool progress_unlock(SaveData *sv, int level)
{
    if (level == 0 && sv->unlocked == 1) { sv->beaten = 1; sv->unlocked = 2; return true; }
    if (level == 1 && sv->unlocked == 2) { sv->beaten = 2; sv->unlocked = 3; return true; }
    if (level == 2 && sv->unlocked == 3) { sv->beaten = 3; sv->unlocked = 4; return true; }
    return false;
}

static void grid_build(Game *g);

/* ------------------------------------------------------------------ init */
void game_init(Game *g, int level, const LevelData *lv, const char *player_name, uint32_t seed)
{
    memset(g, 0, sizeof *g);
    g->level = level;
    g->rng = seed ? seed : 12345u;
    snprintf(g->player_name, sizeof g->player_name, "%s", player_name);
    strcpy(g->elim_msg, "No sheep have been eliminated.");

    Sheep *p = &g->s[0];
    p->x = lv->player.x; p->z = lv->player.z; p->yaw = lv->player.yaw;
    p->alive = true; p->player = true; p->expl_t = -1; p->number = -1;

    for (int i = 0; i < lv->nsheep; i++) {
        Sheep *s = &g->s[1 + i];
        s->x = lv->sheep[i].x; s->z = lv->sheep[i].z; s->yaw = lv->sheep[i].yaw;
        s->alive = true; s->expl_t = -1; s->number = i;
        s->bleat_t = frand_range(g, 2.0f, 15.0f);
        s->engine = 100.0f;
    }
    /* Algunas salidas permiten perseguir al jugador de inmediato. En las demás,
       las rivales pueden atacarse entre sí desde el primer paso. */
    if (frand(g) >= 0.30f)
        g->player_chase_ready = (uint32_t)(PHYS_HZ * frand_range(g, 3.0f, 7.0f));
    g->n = 1 + lv->nsheep;
    g->remain = lv->nsheep;
    for (int i = 0; i < lv->nprops; i++)            /* model 0 = fencircular: radio 32 * escala */
        if (lv->props[i].model == 0) {
            const float *m = lv->props[i].m;
            g->fence_cx = m[9]; g->fence_cz = m[11];
            g->fence_r = 32.0f * sqrtf(m[0] * m[0] + m[3] * m[3] + m[6] * m[6]);
        }
    grid_build(g);                      /* la IA del primer paso necesita la cuadricula ya construida */
}

/* ------------------------------------------------------------------ cuadricula */
static int cell_of(float v, float origin)
{
    /* Truncar es equivalente aquí porque las coordenadas negativas se limitan a cero. */
    int c = (int)((v - origin) / GRID_CS);
    return c < 0 ? 0 : (c >= GRID_N ? GRID_N - 1 : c);
}

static void grid_build(Game *g)
{
    memset(g->grid_head, 0xFF, sizeof g->grid_head);      /* -1 */
    for (int i = 0; i < g->n; i++) {
        const Sheep *s = &g->s[i];
        if (!s->alive) continue;
        int c = cell_of(s->z, GRID_OZ) * GRID_N + cell_of(s->x, GRID_OX);
        g->grid_next[i] = g->grid_head[c];
        g->grid_head[c] = (int16_t)i;
    }
}

/* ------------------------------------------------------------------ eliminaciones */
static void kill_sheep(Game *g, int i)
{
    Sheep *s = &g->s[i];
    if (!s->alive) return;
    s->alive = false;
    s->expl_t = 0.0f;
    s->ex = s->x; s->ez = s->z;
    push_event(g, EV_EXPLODE, i, 1.0f, s->x, s->z);
    if (i == 0) {
        snprintf(g->elim_msg, sizeof g->elim_msg, "%s has been eliminated.", g->player_name);
        g->player_dead = true;
        push_event(g, EV_PLAYER_DEAD, 0, 1.0f, s->x, s->z);
        push_event(g, EV_HORN_OFF, 0, 1.0f, 0, 0);
    } else {
        snprintf(g->elim_msg, sizeof g->elim_msg, "Sheep No. %d has been eliminated.", s->number);
        g->remain--;
    }
}

/* ------------------------------------------------------------------ cajas OBB */
typedef struct { float cx, cz, ux, uz, fx, fz; } Box;      /* ux,uz: eje lateral(+izq); fx,fz: eje adelante */

static void make_box(const Sheep *s, float sn, float cs, Box *b)
{
    b->fx = sn;  b->fz = cs;
    b->ux = cs;  b->uz = -sn;
    b->cx = s->x + sn * SHEEP_BOX_OFFSET;
    b->cz = s->z + cs * SHEEP_BOX_OFFSET;
}

/* SAT 2D. n apunta de A a B. Devuelve true si se solapan. */
static bool box_vs_box(const Box *A, const Box *B, float *nx, float *nz, float *depth, float *px, float *pz)
{
    const float hw = SHEEP_HALF_W, hl = SHEEP_HALF_L;
    float axes[4][2] = {{A->ux, A->uz}, {A->fx, A->fz}, {B->ux, B->uz}, {B->fx, B->fz}};
    float dx = B->cx - A->cx, dz = B->cz - A->cz;
    float best = 1e9f, bnx = 0, bnz = 0, bra = 0;
    for (int k = 0; k < 4; k++) {
        float ax = axes[k][0], az = axes[k][1];
        float ra = hw * fabsf(ax * A->ux + az * A->uz) + hl * fabsf(ax * A->fx + az * A->fz);
        float rb = hw * fabsf(ax * B->ux + az * B->uz) + hl * fabsf(ax * B->fx + az * B->fz);
        float d = dx * ax + dz * az;
        float ov = ra + rb - fabsf(d);
        if (ov <= 0.0f) return false;
        if (ov < best) { best = ov; bra = ra; if (d < 0) { bnx = -ax; bnz = -az; } else { bnx = ax; bnz = az; } }
    }
    *nx = bnx; *nz = bnz; *depth = best;
    float tx = -bnz, tz = bnx;
    float tcomp = 0.5f * (dx * tx + dz * tz);
    *px = A->cx + bnx * (bra - 0.5f * best) + tx * tcomp;
    *pz = A->cz + bnz * (bra - 0.5f * best) + tz * tcomp;
    return true;
}

/* ------------------------------------------------------------------ colisiones oveja-oveja */
static void tilt_kick(Sheep *s, float dvx, float dvz, float sn, float cs)
{
    float dv_lat = dvx * cs - dvz * sn;      /* componente sobre el eje lateral (+izq) */
    float dv_fwd = dvx * sn + dvz * cs;
    if (fabsf(dv_lat) + fabsf(dv_fwd) < 1.0f) return;
    s->rollv  += -ROLL_KICK * dv_lat;
    s->pitchv +=  PITCH_KICK * dv_fwd;
}

static void collide_pair(Game *g, int ia, int ib, const float *sn, const float *cs)
{
    Sheep *a = &g->s[ia], *b = &g->s[ib];
    Box A, B;
    make_box(a, sn[ia], cs[ia], &A);
    make_box(b, sn[ib], cs[ib], &B);
    float nx, nz, depth, px, pz;
    if (!box_vs_box(&A, &B, &nx, &nz, &depth, &px, &pz)) return;

    float rax = px - A.cx, raz = pz - A.cz, rbx = px - B.cx, rbz = pz - B.cz;
    float vax = a->vx + a->wyaw * raz, vaz = a->vz - a->wyaw * rax;
    float vbx = b->vx + b->wyaw * rbz, vbz = b->vz - b->wyaw * rbx;
    float vn = (vbx - vax) * nx + (vbz - vaz) * nz;
    if (vn < 0.0f) {
        float ca = raz * nx - rax * nz, cb = rbz * nx - rbx * nz;
        float inv_m = 1.0f / SHEEP_MASS, inv_i = 1.0f / SHEEP_INERTIA;
        float j = -(1.0f + RESTITUTION) * vn / (2.0f * inv_m + ca * ca * inv_i + cb * cb * inv_i);
        a->vx -= j * inv_m * nx; a->vz -= j * inv_m * nz;
        b->vx += j * inv_m * nx; b->vz += j * inv_m * nz;
        a->wyaw -= j * ca * inv_i;
        b->wyaw += j * cb * inv_i;
        a->wyaw = clampf(a->wyaw, -8.0f, 8.0f);
        b->wyaw = clampf(b->wyaw, -8.0f, 8.0f);
        float dv = j * inv_m;
        tilt_kick(a, -dv * nx, -dv * nz, sn[ia], cs[ia]);
        tilt_kick(b,  dv * nx,  dv * nz, sn[ib], cs[ib]);
    }
    float corr = depth * 0.5f * 0.9f;
    a->x -= nx * corr; a->z -= nz * corr;
    b->x += nx * corr; b->z += nz * corr;
}

static void collisions(Game *g, const float *sn, const float *cs)
{
    for (int i = 0; i < g->n; i++) {
        const Sheep *a = &g->s[i];
        if (!a->alive || a->falling) continue;
        int cx = cell_of(a->x, GRID_OX), cz = cell_of(a->z, GRID_OZ);
        for (int zz = cz - 1; zz <= cz + 1; zz++) {
            if (zz < 0 || zz >= GRID_N) continue;
            for (int xx = cx - 1; xx <= cx + 1; xx++) {
                if (xx < 0 || xx >= GRID_N) continue;
                for (int j = g->grid_head[zz * GRID_N + xx]; j >= 0; j = g->grid_next[j]) {
                    if (j <= i) continue;
                    const Sheep *b = &g->s[j];
                    if (b->falling) continue;
                    float dx = b->x - a->x, dz = b->z - a->z;
                    if (dx * dx + dz * dz > 4.6f) continue;       /* (2*1.15)^2 */
                    collide_pair(g, i, j, sn, cs);
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ vallado circular */
static void fence_collide(Game *g, const float *sn, const float *cs)
{
    if (g->fence_r <= 0.0f) return;
    const float R = g->fence_r;
    const float inner = fmaxf(0.0f, R - 3.0f);
    const float inner2 = inner * inner;
    for (int i = 0; i < g->n; i++) {
        Sheep *s = &g->s[i];
        if (!s->alive || s->falling) continue;
        Box b; make_box(s, sn[i], cs[i], &b);
        float rx = b.cx - g->fence_cx, rz = b.cz - g->fence_cz;
        float d2 = rx * rx + rz * rz;
        if (d2 < inner2) continue;                    /* lejos del muro */
        float d = sqrtf(d2);
        float nx = d > 1e-4f ? rx / d : 1.0f, nz = d > 1e-4f ? rz / d : 0.0f;   /* normal hacia fuera */
        /* extension de la caja hacia fuera */
        float ext = SHEEP_HALF_W * fabsf(nx * b.ux + nz * b.uz) + SHEEP_HALF_L * fabsf(nx * b.fx + nz * b.fz);
        float pen = d + ext - R;
        if (pen <= 0.0f) continue;
        s->x -= nx * pen; s->z -= nz * pen;            /* empujar hacia dentro */
        float vn = s->vx * nx + s->vz * nz;
        if (vn > 0.0f) {
            float dv = (1.0f + WALL_RESTITUTION) * vn;
            s->vx -= dv * nx; s->vz -= dv * nz;
            /* el golpe en un punto fuera de centro hace girar la oveja */
            float cx = b.cx + nx * ext - s->x, cz = b.cz + nz * ext - s->z;
            float cross = cz * nx - cx * nz;
            s->wyaw += clampf(-0.12f * dv * cross, -3.0f, 3.0f);
            tilt_kick(s, -dv * nx * WALL_KICK_SCALE, -dv * nz * WALL_KICK_SCALE, sn[i], cs[i]);
        }
    }
}

/* El vallado tiene prioridad sobre la persecución de otras ovejas. */
static bool ai_avoid_fence(const Game *g, Sheep *s, float sn, float cs)
{
    const float rx = s->x - g->fence_cx, rz = s->z - g->fence_cz;
    const float d2 = rx * rx + rz * rz;
    const float inner = g->fence_r - 50.0f;
    if (g->fence_r <= 0.0f || (inner > 0.0f && d2 < inner * inner) || d2 < 1e-6f) {
        s->wall_turn = 0;
        s->wall_reverse = false;
        return false;
    }

    const float distance = sqrtf(d2);
    const float clearance = g->fence_r - distance;
    const float outward = (rx * sn + rz * cs) / distance;
    const float vf = s->vx * sn + s->vz * cs;
    const float lookahead = clampf(6.0f + vf * 1.1f, 6.0f, 46.0f);
    const float safe_r = fmaxf(0.0f, g->fence_r - 2.5f);
    const float projected_d2 = d2 + lookahead * (2.0f * distance * outward + lookahead);
    if (outward < (s->wall_turn ? -0.65f : -0.25f) ||
        (!s->wall_turn && projected_d2 < safe_r * safe_r)) {
        s->wall_turn = 0;
        s->wall_reverse = false;
        return false;
    }

    if (!s->wall_turn) {
        const float inward_left = (rz * sn - rx * cs) / distance;
        /* Al llegar de frente, repartir el lado y mantenerlo hasta salir del borde. */
        s->wall_turn = fabsf(inward_left) > 0.08f ? (inward_left > 0.0f ? 1 : -1)
                                               : ((s->number & 1) ? 1 : -1);
    }
    if (s->wall_reverse)
        s->wall_reverse = clearance < 6.0f && outward > 0.2f;
    else if (clearance < 3.0f && outward > 0.4f && vf < 3.0f)
        s->wall_reverse = true;

    /* Con dirección trasera, al retroceder hay que invertir el volante. */
    const float steer = -s->wall_turn * AI_STEER_HARD;
    s->steer = vf < -0.25f || (s->wall_reverse && vf <= 0.25f) ? -steer : steer;
    s->engine = s->wall_reverse ? clampf(-15.0f - 15.0f * (vf + 6.0f), -120.0f, 0.0f)
                               : clampf(25.0f + 12.0f * (11.0f - vf), -180.0f, 110.0f);
    return true;
}

/* ------------------------------------------------------------------ IA de combate */
static float ai_target_score(const Sheep *s, const Sheep *other, float sn, float cs, float range2)
{
    if (s == other || !other->alive || other->falling) return INFINITY;
    float dx = other->x - s->x, dz = other->z - s->z;
    float d2 = dx * dx + dz * dz;
    if (d2 > range2) return INFINITY;
    float lateral = dx * cs - dz * sn;
    float ahead = dx * sn + dz * cs;
    return d2 + lateral * lateral + (ahead < 0.0f ? 180.0f : 0.0f)
           + (other->player ? 140.0f : 0.0f);
}

static int ai_find_target(const Game *g, const Sheep *s, float sn, float cs, float range)
{
    int first_target = g->tick < g->player_chase_ready ? 1 : 0;
    float range2 = range * range;
    int cx0 = cell_of(s->x - range, GRID_OX), cx1 = cell_of(s->x + range, GRID_OX);
    int cz0 = cell_of(s->z - range, GRID_OZ), cz1 = cell_of(s->z + range, GRID_OZ);
    float best_score = INFINITY;
    int target = -1;
    for (int zz = cz0; zz <= cz1; zz++)
        for (int xx = cx0; xx <= cx1; xx++)
            for (int j = g->grid_head[zz * GRID_N + xx]; j >= 0; j = g->grid_next[j]) {
                if (j < first_target) continue;
                float score = ai_target_score(s, &g->s[j], sn, cs, range2);
                if (score < best_score) {
                    best_score = score;
                    target = j;
                }
            }

    /* En el tramo final, las supervivientes se buscan aunque estén dispersas. */
    if (target < 0 && g->remain <= 8) {
        for (int j = first_target; j < g->n; j++) {
            float score = ai_target_score(s, &g->s[j], sn, cs, INFINITY);
            if (score < best_score) {
                best_score = score;
                target = j;
            }
        }
    }
    return target;
}

static void ai_begin_roam(Game *g, Sheep *s)
{
    s->ai_target = 0;
    s->ai_tail_ticks = 0;
    s->ai_phase_until = g->tick + (uint32_t)frand_range(g, 55.0f, 125.0f);
    float turn = frand_range(g, 0.11f, 0.32f);
    s->ai_roam_steer = frand(g) < 0.5f ? -turn : turn;
}

static void ai_drive_roam(Sheep *s)
{
    s->steer = s->ai_roam_steer;
    s->engine = 125.0f;
}

static void ai_think(Game *g, Sheep *s, float sn, float cs)
{
    if (ai_avoid_fence(g, s, sn, cs)) {
        if (s->ai_target) ai_begin_roam(g, s);
        return;
    }

    bool charge = s->number % 3 != 0;
    if (!s->ai_target) {
        if (g->tick >= s->ai_phase_until) {
            int target = ai_find_target(g, s, sn, cs, charge ? 42.0f : 30.0f);
            if (target >= 0) {
                s->ai_target = (uint16_t)(target + 1);
                s->ai_phase_until = g->tick + (target == 0 ? 80u : (uint32_t)frand_range(g, 100.0f, 145.0f));
                /* Deja un respiro al jugador incluso si hay varias rivales cerca. */
                if (target == 0) g->player_chase_ready = g->tick + 240u;
            } else {
                ai_begin_roam(g, s);
            }
        }
        if (!s->ai_target) {
            ai_drive_roam(s);
            return;
        }
    }

    const Sheep *other = &g->s[s->ai_target - 1];
    float vf = s->vx * sn + s->vz * cs;
    float dx = other->x - s->x, dz = other->z - s->z;
    float d2 = dx * dx + dz * dz;
    float alongside = dx * cs - dz * sn;
    float other_vf = other->vx * sn + other->vz * cs;
    bool tailing = d2 < 100.0f && dx * sn + dz * cs > 0.0f && fabsf(alongside) < 2.5f
                   && other_vf > 7.0f && vf - other_vf < 5.0f
                   && fabsf(other->vx * cs - other->vz * sn) < 3.0f;
    s->ai_tail_ticks = tailing ? (uint8_t)(s->ai_tail_ticks + AI_PERIOD) : 0;
    if (g->tick >= s->ai_phase_until || !other->alive || other->falling || s->ai_tail_ticks >= 16) {
        ai_begin_roam(g, s);
        ai_drive_roam(s);
        return;
    }

    float lead = fminf(0.65f, sqrtf(d2) / (20.0f + 0.5f * fabsf(vf)));
    dx += other->vx * lead;
    dz += other->vz * lead;
    float aim_dist = fmaxf(0.1f, sqrtf(dx * dx + dz * dz));
    float lateral = dx * cs - dz * sn;
    float alignment = (dx * sn + dz * cs) / aim_dist;
    if (alignment < 0.0f) {
        if (fabsf(lateral) < 0.1f) lateral = (s->number & 1) ? 1.0f : -1.0f;
        s->steer = lateral > 0.0f ? -AI_STEER_HARD : AI_STEER_HARD;
    } else {
        s->steer = clampf(-1.25f * lateral / aim_dist, -AI_STEER_HARD, AI_STEER_HARD);
    }

    /* Con la oveja alineada, acelerar para golpear; en giros cerrados, recuperar radio. */
    float attack = clampf((alignment - 0.65f) / 0.35f, 0.0f, 1.0f);
    float corner_engine = clampf(60.0f + 11.0f * (14.0f - vf), -100.0f, 130.0f);
    float charge_engine = charge ? 260.0f : 215.0f;
    s->engine = corner_engine + attack * (charge_engine - corner_engine);
}

/* ------------------------------------------------------------------ paso de fisica */
static void integrate(Game *g, int i, float dt, float *sn, float *cs,
                      float grip_damp, float yaw_damp, const PlayerInput *in)
{
    Sheep *s = &g->s[i];

    if (s->player) {                                   /* vehicle_body_3d.gd: _physics_process */
        float target = clampf(in->steer_axis, -1, 1) * PLAYER_MAX_STEER;
        float k = clampf(PLAYER_STEER_LERP * dt, 0, 1);
        s->steer += (target - s->steer) * k;
        s->engine = clampf(in->throttle_axis, -1, 1) * PLAYER_ENGINE;
    }

    if (s->falling) {                                  /* se ha salido del suelo: caida libre */
        s->vy -= 30.0f * dt;
        s->y += s->vy * dt;
        s->x += s->vx * dt; s->z += s->vz * dt;
        s->roll += 1.5f * dt;
        if (s->y < -45.0f) kill_sheep(g, i);
        return;
    }

    float vf = s->vx * *sn + s->vz * *cs;
    float vl = s->vx * *cs - s->vz * *sn;
    float accel = s->engine * ENGINE_ACCEL_PER_N;
    float drag = DRAG_LINEAR * vf + DRAG_QUAD * vf * fabsf(vf);
    vf += (accel - drag) * dt;
    vl *= grip_damp;

    /* direccion trasera: positivo = giro a la derecha => el yaw disminuye al avanzar */
    float rate = -vf * tanf(s->steer) / WHEELBASE;
    float lim = MAX_LAT_ACCEL / fmaxf(fabsf(vf), 1.0f);
    lim = fminf(lim, MAX_YAW_RATE);
    rate = clampf(rate, -lim, lim);
    s->yaw += (rate + s->wyaw) * dt;
    s->wyaw *= yaw_damp;
    if (s->yaw > 3.14159265f) s->yaw -= 6.2831853f; else if (s->yaw < -3.14159265f) s->yaw += 6.2831853f;

    float nsn = sinf(s->yaw), ncs = cosf(s->yaw);
    *sn = nsn;
    *cs = ncs;
    s->vx = nsn * vf + ncs * vl;
    s->vz = ncs * vf - nsn * vl;
    s->x += s->vx * dt;
    s->z += s->vz * dt;

    /* inclinacion: resorte con punto de equilibrio inestable (vuelca si se pasa de *_CRIT) */
    float rf = 1.0f - (s->roll / ROLL_CRIT) * (s->roll / ROLL_CRIT);
    s->rollv += (-ROLL_K * s->roll * rf - ROLL_C * s->rollv) * dt;
    s->roll += s->rollv * dt;
    float pf = 1.0f - (s->pitch / PITCH_CRIT) * (s->pitch / PITCH_CRIT);
    s->pitchv += (-PITCH_K * s->pitch * pf - PITCH_C * s->pitchv) * dt;
    s->pitch += s->pitchv * dt;
    s->roll = clampf(s->roll, -2.2f, 2.2f);
    s->pitch = clampf(s->pitch, -2.2f, 2.2f);

    if (fabsf(s->roll) > ROLL_DEAD || fabsf(s->pitch) > PITCH_DEAD) { kill_sheep(g, i); return; }

    if (fabsf(s->x - FLOOR_CX) > FLOOR_HX || fabsf(s->z - FLOOR_CZ) > FLOOR_HZ) {
        s->falling = true; s->vy = 0; s->y = 0;
    }
}

static void step(Game *g, float dt, const PlayerInput *in)
{
    float sn[MAX_SHEEP], cs[MAX_SHEEP];
    const float grip_damp = expf(-GRIP * PHYS_DT);
    const float yaw_damp = expf(-YAW_SPIN_DAMP * PHYS_DT);
    g->tick++;

    /* 1. IA (usa la cuadricula del paso anterior) */
    for (int i = 0; i < g->n; i++) {
        Sheep *s = &g->s[i];
        if (!s->alive || s->falling) continue;
        sn[i] = sinf(s->yaw); cs[i] = cosf(s->yaw);
        if (i == 0) continue;
        if ((g->tick + (uint32_t)i) % AI_PERIOD == 0) ai_think(g, s, sn[i], cs[i]);
        s->bleat_t -= dt;
        if (s->bleat_t <= 0.0f) {
            s->bleat_t = frand_range(g, 2.0f, 15.0f);
            float dx = s->x - g->s[0].x, dz = s->z - g->s[0].z;
            if (dx * dx + dz * dz < 45.0f * 45.0f)
                push_event(g, EV_BLEAT, i, frand_range(g, 0.7f, 1.3f), s->x, s->z);
        }
    }

    /* 2. integracion */
    for (int i = 0; i < g->n; i++) {
        Sheep *s = &g->s[i];
        if (!s->alive) continue;
        integrate(g, i, dt, &sn[i], &cs[i], grip_damp, yaw_damp, in);
    }

    /* 3. colisiones */
    grid_build(g);
    collisions(g, sn, cs);
    fence_collide(g, sn, cs);

    /* 4. victoria: if dead == false and Global.global_sheep == 0 */
    if (!g->win && !g->player_dead && g->s[0].alive && g->remain <= 0) {
        g->win = true;
        push_event(g, EV_WIN, 0, 1.0f, 0, 0);
    }
}

void game_update(Game *g, float dt, const PlayerInput *in)
{
    if (in->horn_pressed)  push_event(g, EV_BLEAT, 0, frand_range(g, 0.7f, 1.3f), g->s[0].x, g->s[0].z);
    if (in->horn_released) push_event(g, EV_HORN_OFF, 0, 1.0f, 0, 0);

    g->time += dt;
    g->accum += dt;
    int steps = 0;
    while (g->accum >= PHYS_DT && steps < MAX_SUBSTEPS) {
        step(g, PHYS_DT, in);
        g->accum -= PHYS_DT;
        steps++;
    }
    if (g->accum >= PHYS_DT) g->accum = fmodf(g->accum, PHYS_DT);

    for (int i = 0; i < g->n; i++)               /* animacion de explosion: 19 frames a 20 fps */
        if (g->s[i].expl_t >= 0.0f) {
            g->s[i].expl_t += dt;
            if (g->s[i].expl_t > 0.95f) g->s[i].expl_t = -1.0f;
        }
}

/* ------------------------------------------------------------------ render */
/* M = Ry(yaw) * Rz(-roll) * Rx(-pitch); out en orden de columnas (x_axis, y_axis, z_axis) */
void sheep_basis(const Sheep *s, float o[9])
{
    float cy = cosf(s->yaw), sy = sinf(s->yaw);
    float cr = cosf(-s->roll), sr = sinf(-s->roll);
    float cp = cosf(-s->pitch), sp = sinf(-s->pitch);
    /* Rz(r) * Rx(p) */
    float a[9] = { cr,  sr * cp, sr * sp,        /* columna x */
                  -sr,  cr * cp, cr * sp,        /* columna y */
                   0.0f,   -sp,     cp };        /* columna z */
    /* Ry(yaw) * a  (aplicado por columnas) */
    for (int c = 0; c < 3; c++) {
        float x = a[c * 3 + 0], y = a[c * 3 + 1], z = a[c * 3 + 2];
        o[c * 3 + 0] =  cy * x + sy * z;
        o[c * 3 + 1] =  y;
        o[c * 3 + 2] = -sy * x + cy * z;
    }
}
