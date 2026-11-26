/* Prueba nativa (PC) de la logica de juego: gcc -O2 -Isource test/sim_test.c source/game.c -lm -o sim_test */
#include "game.h"
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <time.h>

static int check(int cond, const char *msg) { printf("  [%s] %s\n", cond ? "OK" : "FALLO", msg); return cond ? 0 : 1; }

static int test_fence_avoidance(void)
{
    static LevelData level;
    static Game game;
    const PlayerInput input = {0};
    level.nprops = 1;
    level.props[0].m[0] = 4.0f;
    level.props[0].m[9] = -8.0f;
    level.props[0].m[11] = -48.0f;
    level.player = (Spawn){-8.0f, -80.0f, 0.0f};
    level.nsheep = 1;

    int fails = 0;
    for (int stuck = 0; stuck <= 1; stuck++) {
        const float clearance = stuck ? 1.0f : 18.0f;
        level.sheep[0] = (Spawn){-8.0f, -48.0f + 128.0f - clearance, 0.0f};
        game_init(&game, 0, &level, "Test", 42);
        Sheep *rival = &game.s[1];
        rival->vz = stuck ? 0.0f : 24.0f;
        float min_clearance = clearance, max_clearance = clearance;
        bool reversed = false;
        for (int frame = 0; frame < 160; frame++) {
            game_update(&game, 1.0f / 40.0f, &input);
            game_clear_events(&game);
            float gap = game.fence_r - hypotf(rival->x - game.fence_cx, rival->z - game.fence_cz);
            min_clearance = fminf(min_clearance, gap);
            max_clearance = fmaxf(max_clearance, gap);
            reversed |= rival->vz < -1.0f && gap < 4.0f;
        }
        if (stuck)
            fails += check(reversed && max_clearance >= clearance + 6.0f && rival->alive,
                           "retrocede y sale del vallado estando atascada");
        else
            fails += check(min_clearance > 2.0f && rival->alive, "frena y gira antes del choque frontal");
        printf("  distancia al muro: minima %.2f, maxima %.2f; marcha atras: %s\n",
               min_clearance, max_clearance, reversed ? "si" : "no");
    }
    return fails;
}

static int test_ai_attack(void)
{
    static Game game;
    static LevelData level;
    const PlayerInput input = {0};
    level.nsheep = 1;
    level.player = (Spawn){-5.0f, -25.0f, 1.5707963f};
    level.sheep[0] = (Spawn){0.0f, -45.0f, 0.0f};
    game_init(&game, 0, &level, "Test", 42);
    game.player_chase_ready = 0;
    game.s[0].vx = 15.0f;
    game.s[1].vz = 10.0f;
    game_update(&game, 1.0f / 40.0f, &input);
    int fails = check(game.s[1].steer < 0.0f, "anticipa el cruce de un objetivo en movimiento");
    bool hit = false;
    for (int frame = 0; frame < 160; frame++) {
        game_update(&game, 1.0f / 40.0f, &input);
        game_clear_events(&game);
        hit |= fabsf(game.s[0].vz) > 0.3f;
    }
    fails += check(hit, "la embestida alcanza al jugador en movimiento");

    level.player = (Spawn){0.0f, 10.0f, 0.0f};
    game_init(&game, 0, &level, "Test", 42);
    game.player_chase_ready = 0;
    game_update(&game, 1.0f / 40.0f, &input);
    fails += check(game.s[1].ai_target == 1 && game.s[1].engine > 200.0f,
                   "la última rival busca al jugador fuera del alcance local");
    return fails;
}

static int test_ai_disengages(void)
{
    static Game game;
    static LevelData level;
    const PlayerInput input = {0};
    level.player = (Spawn){0.0f, -30.0f, 0.0f};
    level.sheep[0] = (Spawn){0.0f, -38.0f, 0.0f};
    level.sheep[1] = level.player;
    int fails = 0;
    for (int target = 0; target <= 2; target += 2) {
        level.nsheep = target == 0 ? 1 : 2;
        game_init(&game, 0, &level, "Test", 42);
        game.s[1].ai_target = (uint16_t)(target + 1);
        game.s[1].ai_phase_until = 100;
        game.s[target].ai_phase_until = 100;
        for (int frame = 0; frame < 20 && game.s[1].ai_target; frame++) {
            /* Cola estable: ambos avanzan por el mismo carril a igual velocidad. */
            game.s[1].z = -38.0f;
            game.s[target].z = -30.0f;
            game.s[1].vz = game.s[target].vz = 22.0f;
            game_update(&game, 1.0f / 40.0f, &input);
        }
        fails += check(game.s[1].ai_target == 0 && fabsf(game.s[1].steer) > 0.1f &&
                       game.s[1].ai_phase_until > game.tick + 40,
                       target == 0 ? "abandona la cola del jugador y se va por libre"
                                   : "abandona la cola de otra oveja y se va por libre");
    }

    level.nsheep = 2;
    level.sheep[0] = (Spawn){-12.0f, -38.0f, 0.98f};
    level.sheep[1] = (Spawn){12.0f, -38.0f, -0.98f};
    game_init(&game, 0, &level, "Test", 42);
    game.player_chase_ready = 0;
    game_update(&game, 0.08f, &input);
    int chasing = (game.s[1].ai_target == 1) + (game.s[2].ai_target == 1);
    fails += check(chasing == 1 && game.player_chase_ready > game.s[1].ai_phase_until,
                   "solo una rival persigue al jugador y luego hay un respiro");
    return fails;
}

static int test_random_opening(void)
{
    static Game game;
    static LevelData level;
    const PlayerInput input = {0};
    level.player = (Spawn){0.0f, -30.0f, 0.0f};
    level.nsheep = 2;
    level.sheep[0] = (Spawn){-12.0f, -38.0f, 0.98f};
    level.sheep[1] = (Spawn){12.0f, -38.0f, -0.98f};
    int immediate = 0, delayed = 0;
    bool valid_targets = true;
    uint32_t shortest_delay = UINT32_MAX, longest_delay = 0;
    for (uint32_t seed = 1; seed <= 64; seed++) {
        game_init(&game, 0, &level, "Test", seed * 7919u);
        uint32_t delay = game.player_chase_ready;
        game_update(&game, 0.08f, &input);
        bool chases_player = game.s[1].ai_target == 1 || game.s[2].ai_target == 1;
        if (delay == 0) {
            immediate++;
            valid_targets &= chases_player;
        } else {
            delayed++;
            if (delay < shortest_delay) shortest_delay = delay;
            if (delay > longest_delay) longest_delay = delay;
            valid_targets &= !chases_player && game.s[1].ai_target == 3 && game.s[2].ai_target == 2;
        }
    }
    int fails = check(immediate > 0 && delayed > immediate && longest_delay > shortest_delay,
                      "las salidas varían con la semilla y predominan las que dan respiro");
    fails += check(valid_targets, "el respiro inicial permite las embestidas entre rivales");
    return fails;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "romfs/levels";
    const char *save_path = argc > 2 ? argv[2] : "/tmp/cc.sav";
    const char *names[3] = {"ireland", "egypt", "sweden"};
    int fails = 0;
    for (int L = 0; L < 3; L++) {
        char path[256]; snprintf(path, sizeof path, "%s/%s.lvl", dir, names[L]);
        static LevelData lv; static Game g;
        printf("== %s ==\n", names[L]);
        fails += check(level_load(&lv, path), "level_load");
        game_init(&g, L, &lv, "Nardo Polo", 42);
        printf("  ovejas IA=%d  sprites=%d props=%d  floor=%s sky=%s music=%s\n", lv.nsheep, lv.nsprites, lv.nprops, lv.floor, lv.sky, lv.music);
        PlayerInput in = {0};
        clock_t t0 = clock();
        int nan = 0, frames = 30 * 90;           /* 90 s a 30 fps */
        float maxv = 0;
        int first_death = -1;
        for (int f = 0; f < frames; f++) {
            in.throttle_axis = (f < 60) ? 0.0f : 1.0f;     /* el jugador acelera recto tras 2 s */
            in.steer_axis = (f % 150 < 40) ? 0.7f : 0.0f;
            game_update(&g, 1.0f / 30.0f, &in);
            game_clear_events(&g);
            for (int i = 0; i < g.n; i++) {
                const Sheep *s = &g.s[i];
                if (!s->alive) continue;
                if (!isfinite(s->x) || !isfinite(s->z) || !isfinite(s->yaw) || !isfinite(s->roll)) nan++;
                float v = hypotf(s->vx, s->vz); if (v > maxv) maxv = v;
            }
            if (first_death < 0 && g.remain < lv.nsheep) first_death = f;
            if (f % (30 * 15) == 0) printf("  t=%3ds restantes=%3d jugador %s  vmax=%.1f\n", f / 30, g.remain, g.player_dead ? "muerto" : "vivo", maxv);
        }
        double ms = 1000.0 * (clock() - t0) / CLOCKS_PER_SEC;
        printf("  coste CPU PC: %.3f ms/frame (x%d aprox en 3DS)\n", ms / frames, 40);
        fails += check(nan == 0, "sin NaN/inf");
        fails += check(maxv < 80.0f, "velocidades acotadas");
        printf("  fin: restantes=%d jugador_muerto=%d win=%d  msg='%s'\n", g.remain, g.player_dead, g.win, g.elim_msg);
        uint32_t previous_tick = g.tick;
        game_update(&g, 0.09f, &in);
        fails += check(g.tick - previous_tick >= 3, "recupera pasos fijos tras un frame lento");
    }
    fails += test_fence_avoidance();
    fails += test_ai_attack();
    fails += test_ai_disengages();
    fails += test_random_opening();
    /* guardado */
    SaveData sv; save_defaults(&sv);
    fails += check(progress_unlock(&sv, 0) && sv.unlocked == 2 && sv.beaten == 1, "unlock ireland");
    fails += check(!progress_unlock(&sv, 0), "no repite unlock");
    fails += check(progress_unlock(&sv, 1) && progress_unlock(&sv, 2) && sv.unlocked == 4 && sv.beaten == 3, "unlock egypt+sweden");
    strcpy(sv.name, "Test"); sv.master_db = -10;
    SaveData sv2; fails += check(save_store(&sv, save_path) && save_load(&sv2, save_path) && sv2.unlocked == 4 && !strcmp(sv2.name, "Test") && sv2.master_db == -10, "save roundtrip");
    printf("\n%s (%d fallos)\n", fails ? "HAY FALLOS" : "TODO OK", fails);
    return fails != 0;
}
