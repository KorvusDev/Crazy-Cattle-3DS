/*
 * game.h - logica de Crazy Cattle 3D (port 3DS). Codigo C99 portable: no usa nada de libctru,
 * asi que se puede compilar y probar en PC (ver test/sim_test.c).
 *
 * Reimplementa, sin motor de fisicas 3D, el comportamiento de los scripts GDScript originales:
 *   vehicle_body_3d.gd  -> jugador (acelerar / girar / eliminar / ganar / guardar)
 *   characternode.tscn  -> IA de las ovejas (persecución y esquiva del vallado)
 *   label_3d.gd         -> numeracion de ovejas (mensaje "Sheep No. N has been eliminated.")
 *   global.gd/node.gd   -> estado global y guardado
 * La fisica es "arcade": cada oveja es una caja 2D (x, z, yaw) con inclinacion (roll/pitch).
 * Igual que el original, una oveja muere cuando vuelca (la caja detect_dead de 7 m de altura toca el suelo).
 */
#ifndef GAME_H
#define GAME_H

#include <stdbool.h>
#include <stdint.h>

#define MAX_SHEEP   260          /* 1 jugador + 249 (nivel Suecia) */
#define MAX_PROPS   8
#define MAX_SPRITES 512
#define MAX_EVENTS  96
#define MAX_STEMS   4

/* ----------------------------------------------------------------- constantes ajustables */
#define GROUND_Y            (-0.516f)   /* parte superior del CSGBox del suelo                     */
#define SHEEP_HALF_W        0.60f       /* caja de colision (original 1.0 x 1.72) + margen visual   */
#define SHEEP_HALF_L        0.98f
#define SHEEP_BOX_OFFSET    (-0.112f)   /* desplazamiento z de la CollisionShape3D                  */
#define SHEEP_MASS          30.0f
#define SHEEP_INERTIA       12.0f       /* m*(w^2+l^2)/12                                           */
#define WHEELBASE           1.67f       /* ruedas delanteras z=+0.75, traseras (direccion) z=-0.92  */
#define ENGINE_ACCEL_PER_N  (2.0f / SHEEP_MASS) /* 2 ruedas motrices: a = 2*F/m                    */
#define DRAG_LINEAR         0.10f       /* linear_damp por defecto de Godot                         */
#define DRAG_QUAD           0.00924f    /* ajustado: fuerza 100 -> ~22 m/s de velocidad maxima      */
#define GRIP                9.0f        /* amortiguacion de la velocidad lateral (1/s)              */
#define MAX_YAW_RATE        2.9f        /* rad/s                                                    */
#define MAX_LAT_ACCEL       48.0f       /* m/s^2                                                    */
#define YAW_SPIN_DAMP       3.0f
#define RESTITUTION         0.30f
#define WALL_RESTITUTION    0.25f
#define WALL_KICK_SCALE     0.20f       /* un muro vertical apenas hace volcar (la caja es baja) */

#define PLAYER_MAX_STEER    0.4f        /* Input.get_axis(...) * 0.4  */
#define PLAYER_STEER_LERP   5.0f        /* lerp(steering, target, 5*delta) */
#define PLAYER_ENGINE       100.0f      /* Input.get_axis(...) * doamovespeed */

#define AI_STEER_HARD       0.55f       /* límite de giro de las rivales */

/* inclinacion / vuelco */
#define ROLL_K              60.0f
#define ROLL_C              4.0f
#define ROLL_CRIT           1.00f       /* mas alla de este angulo el equilibrio es inestable        */
#define ROLL_DEAD           1.46f       /* ~84 deg: la caja detect_dead toca el suelo                */
#ifndef ROLL_KICK
#define ROLL_KICK           0.55f       /* rad/s de giro por cada m/s de cambio de velocidad lateral */
#endif
#define PITCH_K             45.0f
#define PITCH_C             3.5f
#define PITCH_CRIT          1.10f
#define PITCH_DEAD          1.30f       /* ~75 deg                                                   */
#ifndef PITCH_KICK
#define PITCH_KICK          0.22f
#endif

/* suelo (CSGBox3D 624.43 x 635.964 centrado en (-55.3291, -117.341)) */
#define FLOOR_CX   (-55.3291f)
#define FLOOR_CZ   (-117.341f)
#define FLOOR_HX   312.215f
#define FLOOR_HZ   317.982f

/* ----------------------------------------------------------------- datos de nivel */
typedef struct { float x, z, yaw; } Spawn;
typedef struct { uint32_t model; float m[12]; } Prop;     /* Transform3D de Godot: 3x3 por filas + origen */
typedef struct { float x, y, z, sx, sy, px, vis; uint32_t tex; } SpriteDef;

typedef struct {
    char  floor[32], sky[32], music[32];
    Spawn player;
    int   nsheep;   Spawn sheep[MAX_SHEEP];
    int   nprops;   Prop props[MAX_PROPS];
    int   nstems;   char stems[MAX_STEMS][32];
    int   nsprites; SpriteDef sprites[MAX_SPRITES];
} LevelData;

bool level_load(LevelData *lv, const char *path);

/* ----------------------------------------------------------------- estado */
typedef struct {
    float x, z, yaw;
    float vx, vz;               /* velocidad en el mundo */
    float wyaw;                 /* giro extra por impactos */
    float steer;                /* direccion suavizada (rad) */
    float roll, pitch, rollv, pitchv;
    float y, vy;                /* solo se usa al caer fuera del suelo */
    float engine;               /* fuerza de motor aplicada */
    float bleat_t;              /* temporizador de balido (IA) */
    float expl_t;               /* <0: sin explosion; si no, segundos desde la explosion */
    float ex, ez;               /* posicion de la explosion */
    int   number;               /* numero de oveja (Label3D) */
    bool  alive, player, falling;
    int8_t wall_turn;           /* lado elegido durante la maniobra junto al vallado */
    bool  wall_reverse;
    uint16_t ai_target;         /* índice + 1; cero cuando no hay objetivo */
    uint8_t ai_tail_ticks;
    uint32_t ai_phase_until;
    float ai_roam_steer;
} Sheep;

typedef enum { EV_BLEAT, EV_EXPLODE, EV_WIN, EV_PLAYER_DEAD, EV_HORN_OFF } EventType;
typedef struct { EventType type; int sheep; float pitch; float x, z; } GameEvent;

typedef struct {
    int   level;                /* 0 ireland, 1 egypt, 2 sweden */
    Sheep s[MAX_SHEEP];         /* s[0] = jugador */
    int   n;
    int   remain;               /* Global.global_sheep */
    bool  player_dead, win;
    float time;
    char  elim_msg[96];         /* Global.eliminated */
    char  player_name[32];
    uint32_t rng;
    uint32_t tick;
    uint32_t player_chase_ready;
    float fence_cx, fence_cz, fence_r;   /* vallado circular (fencircular.glb tiene colision trimesh); r=0: sin vallado */
    float accum;                /* acumulador del paso fijo de fisica */
    GameEvent ev[MAX_EVENTS];
    int   nev;
    /* cuadricula espacial */
    int16_t grid_head[96 * 96];
    int16_t grid_next[MAX_SHEEP];
} Game;

/* progreso (Global.unlockedlevels / beatenlevels / ...) */
typedef struct {
    int   unlocked;             /* 1..4 */
    int   beaten;               /* 0..3 */
    char  name[32];
    float master_db, music_db;  /* -72..0 */
} SaveData;

void save_defaults(SaveData *sv);
bool save_load(SaveData *sv, const char *path);
bool save_store(const SaveData *sv, const char *path);
/* unlockshit(): devuelve true si cambia el progreso */
bool progress_unlock(SaveData *sv, int level);

typedef struct { float steer_axis; float throttle_axis; bool horn_pressed; bool horn_released; } PlayerInput;

void game_init(Game *g, int level, const LevelData *lv, const char *player_name, uint32_t seed);
void game_update(Game *g, float dt, const PlayerInput *in);
void game_clear_events(Game *g);

/* utilidades para el render */
void sheep_basis(const Sheep *s, float out[9]);   /* matriz 3x3 columna-mayor: yaw * roll * pitch */

#endif
