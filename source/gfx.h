/* gfx.h - capa fina sobre citro3d: 3D con un unico vertex shader + 2D (quads y texto) */
#ifndef GFX_H
#define GFX_H
#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>

#define TOP_W 400
#define TOP_H 240
#define BOT_W 320
#define BOT_H 240

typedef struct { C3D_Tex tex; bool valid; int w, h; } Texture;
typedef struct { void *vbo; u16 *idx; int nverts, nidx; } Model;
typedef struct { float *vertices; u16 *indices; int indices_per_model; } ModelBatch;
typedef struct { float eye[3]; float axes[9]; } Camera;   /* axes: columnas right, up, back(+z) en el mundo */

bool gfx_init(void);
void gfx_exit(void);

bool tex_load(Texture *t, const char *path, bool repeat, bool linear);
void tex_free(Texture *t);
bool model_load(Model *m, const char *path);
void model_free(Model *m);
bool model_batch_init(ModelBatch *batch, const Model *model);
void model_batch_free(ModelBatch *batch);
void model_make_floor(Model *m, float x0, float z0, float x1, float z1, float y, int n, float uvscale);
void model_make_sky(Model *m);
void model_make_quad(Model *m);

void gfx_frame_begin(void);
void gfx_frame_end(void);
void gfx_top_begin(u32 clear_rgba);
void gfx_bottom_begin(u32 clear_rgba);

/* 3D (solo pantalla superior) */
void gfx_3d_begin(const Camera *cam, float fov_deg);
void gfx_3d_light(float lx, float ly, float lz, float ambient);
void gfx_bind(const Texture *t);
void gfx_set_cull(bool on);
void gfx_set_blend(bool on);
void gfx_set_alpha_test(bool on);
void gfx_draw_model(const Model *m, const float m34[12], float r, float g, float b, float a);
void gfx_draw_model_batch(const ModelBatch *batch, const float transforms[][12], int count);
void gfx_draw_sky(const Model *sky);
void gfx_draw_billboard(const Model *quad, float x, float y, float z, float w, float h, bool full);
void gfx_draw_atlas_billboard(float x, float y, float z, float w, float h, float u0, float v0, float u1, float v1, bool full);
/* billboards en lote: 1 sola llamada de dibujo por textura (hierba, palmeras) */
void gfx_sprites_begin(void);
void gfx_sprites_add(float x, float y, float z, float w, float h);
void gfx_sprites_flush(const Texture *t);
/* Centro de la esfera relativo a la posición de la cámara, en ejes del mundo. */
bool gfx_visible_sphere(float dx, float dy, float dz, float radius);
bool gfx_project(float x, float y, float z, float *sx, float *sy);

/* 2D */
void gfx_2d_begin(int w, int h);
void gfx_quad(const Texture *t, float x, float y, float w, float h, float u0, float v0, float u1, float v1, u32 rgba);
void gfx_rect(float x, float y, float w, float h, u32 rgba);
bool gfx_font_load(void);
void gfx_font_free(void);
void gfx_text(float x, float y, float scale, u32 rgba, const char *s);
float gfx_text_width(float scale, const char *s);
void gfx_text_shadow(float x, float y, float scale, u32 rgba, const char *s);
#endif
