/* gfx.c - ver gfx.h. */
#include "gfx.h"

#include <tex3ds.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vshader_shbin.h"

#define DISPLAY_TRANSFER_FLAGS \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

/* si las texturas salen boca abajo, poner a 0 */
#define FLIP_V 1

static C3D_RenderTarget *s_top, *s_bot;
static DVLB_s *s_dvlb;
static shaderProgram_s s_prog;
static int u_proj, u_mv, u_light, u_params, u_tint, u_batch;
static C3D_AttrInfo s_attr, s_batch_attr;
/* Tres filas por modelo, modelView[72] en el shader. */
#define MODELS_PER_BATCH 24
static C3D_Mtx s_proj3d, s_proj_top2d, s_proj_bot2d;
static float s_view[12];
static float s_tanh = 1.0f, s_aspect = 400.0f / 240.0f;
static float s_frustum_x, s_frustum_y;
static float s_frustum_pad_x, s_frustum_pad_y;
static Model s_quad_model;
static const void *s_last_vbo;                 /* evita reenviar el BufInfo si no cambia */
static float s_last_tint[4] = {-1, -1, -1, -1};
#define SPR_MAX 700
static float *s_spr_vbo[2];
static u16 *s_spr_idx;
static int s_spr_n, s_spr_buf;
static float *s_text_vbo;
static int s_text_quads;

static void set_tint(float r, float g, float b, float a)
{
    if (s_last_tint[0] == r && s_last_tint[1] == g && s_last_tint[2] == b && s_last_tint[3] == a) return;
    s_last_tint[0] = r; s_last_tint[1] = g; s_last_tint[2] = b; s_last_tint[3] = a;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, r, g, b, a);
}
static void reset_cache(void)
{
    s_last_vbo = NULL;
    s_last_tint[0] = -1;
}

/* ------------------------------------------------------------------ utilidades de matrices 3x4 */
static void mat_set(float mv[12], C3D_Mtx *M)
{
    for (int r = 0; r < 3; r++) {
        M->r[r].x = mv[r * 4 + 0]; M->r[r].y = mv[r * 4 + 1];
        M->r[r].z = mv[r * 4 + 2]; M->r[r].w = mv[r * 4 + 3];
    }
    M->r[3].x = 0; M->r[3].y = 0; M->r[3].z = 0; M->r[3].w = 1;
}

static void mul34(const float a[12], const float b[12], float o[12])
{
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++)
            o[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] + a[r * 4 + 1] * b[1 * 4 + c] + a[r * 4 + 2] * b[2 * 4 + c];
        o[r * 4 + 3] = a[r * 4 + 0] * b[3] + a[r * 4 + 1] * b[7] + a[r * 4 + 2] * b[11] + a[r * 4 + 3];
    }
}

static void upload_mv(const float mv[12])
{
    C3D_Mtx M;
    mat_set((float *)mv, &M);
    C3D_FVUnifMtx3x4(GPU_VERTEX_SHADER, u_mv, &M);       /* el shader solo usa 3 filas */
}

static void set_identity_mv(void)
{
    static const float id[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    upload_mv(id);
}

/* ------------------------------------------------------------------ init */
bool gfx_init(void)
{
    gfxInitDefault();
    gfxSet3D(false);
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return false;

    s_top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    s_bot = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (!s_top || !s_bot) return false;
    C3D_RenderTargetSetOutput(s_top, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
    C3D_RenderTargetSetOutput(s_bot, GFX_BOTTOM, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);

    s_dvlb = DVLB_ParseFile((u32 *)vshader_shbin, vshader_shbin_size);
    shaderProgramInit(&s_prog);
    shaderProgramSetVsh(&s_prog, &s_dvlb->DVLE[0]);
    C3D_BindProgram(&s_prog);
    u_proj   = shaderInstanceGetUniformLocation(s_prog.vertexShader, "projection");
    u_mv     = shaderInstanceGetUniformLocation(s_prog.vertexShader, "modelView");
    u_light  = shaderInstanceGetUniformLocation(s_prog.vertexShader, "light");
    u_params = shaderInstanceGetUniformLocation(s_prog.vertexShader, "params");
    u_tint   = shaderInstanceGetUniformLocation(s_prog.vertexShader, "tint");
    u_batch  = shaderInstanceGetUniformLocation(s_prog.vertexShader, "batchMode");
    C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_batch, false);

    AttrInfo_Init(&s_attr);
    AttrInfo_AddLoader(&s_attr, 0, GPU_FLOAT, 3);   /* posicion */
    AttrInfo_AddLoader(&s_attr, 1, GPU_FLOAT, 2);   /* uv */
    AttrInfo_AddLoader(&s_attr, 2, GPU_FLOAT, 3);   /* normal */
    AttrInfo_Init(&s_batch_attr);
    AttrInfo_AddLoader(&s_batch_attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(&s_batch_attr, 1, GPU_FLOAT, 3); /* UV + índice de la primera fila */
    AttrInfo_AddLoader(&s_batch_attr, 2, GPU_FLOAT, 3);
    C3D_SetAttrInfo(&s_attr);

    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);

    Mtx_OrthoTilt(&s_proj_top2d, 0.0f, TOP_W, TOP_H, 0.0f, 0.0f, 1.0f, true);
    Mtx_OrthoTilt(&s_proj_bot2d, 0.0f, BOT_W, BOT_H, 0.0f, 0.0f, 1.0f, true);
    model_make_quad(&s_quad_model);
    for (int i = 0; i < 2; i++) s_spr_vbo[i] = linearAlloc((size_t)SPR_MAX * 4 * 8 * sizeof(float));
    s_spr_idx = linearAlloc((size_t)SPR_MAX * 6 * sizeof(u16));
    s_text_vbo = linearAlloc((size_t)SPR_MAX * 4 * 8 * sizeof(float));
    if (!s_spr_vbo[0] || !s_spr_vbo[1] || !s_spr_idx) return false;
    for (int q = 0; q < SPR_MAX; q++) {
        u16 b = (u16)(q * 4);
        u16 ix[6] = {b, (u16)(b + 1), (u16)(b + 2), (u16)(b + 2), (u16)(b + 1), (u16)(b + 3)};
        memcpy(s_spr_idx + q * 6, ix, sizeof ix);
    }
    GSPGPU_FlushDataCache(s_spr_idx, SPR_MAX * 6 * sizeof(u16));
    return true;
}

void gfx_exit(void)
{
    model_free(&s_quad_model);
    for (int i = 0; i < 2; i++) if (s_spr_vbo[i]) linearFree(s_spr_vbo[i]);
    if (s_spr_idx) linearFree(s_spr_idx);
    if (s_text_vbo) linearFree(s_text_vbo);
    gfx_font_free();
    shaderProgramFree(&s_prog);
    DVLB_Free(s_dvlb);
    C3D_Fini();
    gfxExit();
}

/* ------------------------------------------------------------------ texturas y modelos */
bool tex_load(Texture *t, const char *path, bool repeat, bool linear)
{
    memset(t, 0, sizeof *t);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    Tex3DS_Texture t3x = Tex3DS_TextureImportStdio(f, &t->tex, NULL, true);      /* VRAM */
    if (!t3x) {                                                                  /* VRAM llena: RAM lineal */
        rewind(f);
        t3x = Tex3DS_TextureImportStdio(f, &t->tex, NULL, false);
        if (t3x) C3D_TexFlush(&t->tex);
    }
    fclose(f);
    if (!t3x) return false;
    Tex3DS_TextureFree(t3x);
    C3D_TexSetFilter(&t->tex, linear ? GPU_LINEAR : GPU_NEAREST, linear ? GPU_LINEAR : GPU_NEAREST);
    if (t->tex.maxLevel > 0) C3D_TexSetFilterMipmap(&t->tex, GPU_LINEAR);
    C3D_TexSetWrap(&t->tex, repeat ? GPU_REPEAT : GPU_CLAMP_TO_EDGE, repeat ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
    t->w = t->tex.width; t->h = t->tex.height;
    t->valid = true;
    return true;
}

void tex_free(Texture *t)
{
    if (t->valid) C3D_TexDelete(&t->tex);
    t->valid = false;
}

static bool model_alloc(Model *m, int nv, int ni)
{
    m->nverts = nv; m->nidx = ni;
    m->vbo = linearAlloc((size_t)nv * 8 * sizeof(float));
    m->idx = linearAlloc((size_t)ni * sizeof(u16));
    if (!m->vbo || !m->idx) { model_free(m); return false; }
    return true;
}

static void model_flush(Model *m)
{
    GSPGPU_FlushDataCache(m->vbo, (u32)m->nverts * 8 * sizeof(float));
    GSPGPU_FlushDataCache(m->idx, (u32)m->nidx * sizeof(u16));
}

bool model_load(Model *m, const char *path)
{
    memset(m, 0, sizeof *m);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char magic[4];
    uint32_t nv, ni;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "CCM1", 4) || fread(&nv, 4, 1, f) != 1 || fread(&ni, 4, 1, f) != 1) {
        fclose(f); return false;
    }
    if (!model_alloc(m, (int)nv, (int)ni)) { fclose(f); return false; }
    bool ok = fread(m->vbo, 8 * sizeof(float), nv, f) == nv && fread(m->idx, sizeof(u16), ni, f) == ni;
    fclose(f);
    if (!ok) { model_free(m); return false; }
#if FLIP_V
    float *v = (float *)m->vbo;
    for (uint32_t i = 0; i < nv; i++) v[i * 8 + 4] = 1.0f - v[i * 8 + 4];
#endif
    model_flush(m);
    return true;
}

void model_free(Model *m)
{
    if (m->vbo) linearFree(m->vbo);
    if (m->idx) linearFree(m->idx);
    memset(m, 0, sizeof *m);
}

bool model_batch_init(ModelBatch *batch, const Model *model)
{
    if (model->nverts > (UINT16_MAX + 1) / MODELS_PER_BATCH) return false;
    size_t vertex_bytes = (size_t)model->nverts * MODELS_PER_BATCH * 9 * sizeof(float);
    size_t index_bytes = (size_t)model->nidx * MODELS_PER_BATCH * sizeof(u16);
    batch->vertices = linearAlloc(vertex_bytes);
    batch->indices = linearAlloc(index_bytes);
    if (!batch->vertices || !batch->indices) {
        model_batch_free(batch);
        return false;
    }
    batch->indices_per_model = model->nidx;

    const float *src = model->vbo;
    for (int copy = 0; copy < MODELS_PER_BATCH; copy++) {
        int base = copy * model->nverts;
        for (int i = 0; i < model->nverts; i++) {
            float *v = batch->vertices + (base + i) * 9;
            memcpy(v, src + i * 8, 5 * sizeof(float));
            v[5] = (float)(copy * 3);
            memcpy(v + 6, src + i * 8 + 5, 3 * sizeof(float));
        }
        for (int i = 0; i < model->nidx; i++)
            batch->indices[copy * model->nidx + i] = (u16)(base + model->idx[i]);
    }
    GSPGPU_FlushDataCache(batch->vertices, vertex_bytes);
    GSPGPU_FlushDataCache(batch->indices, index_bytes);
    return true;
}

void model_batch_free(ModelBatch *batch)
{
    if (batch->vertices) linearFree(batch->vertices);
    if (batch->indices) linearFree(batch->indices);
    memset(batch, 0, sizeof *batch);
}

void model_make_floor(Model *m, float x0, float z0, float x1, float z1, float y, int n, float uvscale)
{
    model_alloc(m, (n + 1) * (n + 1), n * n * 6);
    float *v = (float *)m->vbo;
    for (int j = 0; j <= n; j++)
        for (int i = 0; i <= n; i++) {
            float x = x0 + (x1 - x0) * i / n, z = z0 + (z1 - z0) * j / n;
            float *p = v + (j * (n + 1) + i) * 8;
            p[0] = x; p[1] = y; p[2] = z;
            p[3] = (x - x0) * uvscale; p[4] = (z - z0) * uvscale;
            p[5] = 0; p[6] = 1; p[7] = 0;
        }
    u16 *ix = m->idx;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            u16 a = (u16)(j * (n + 1) + i), b = (u16)(a + 1), c = (u16)(a + n + 1), d = (u16)(c + 1);
            *ix++ = a; *ix++ = c; *ix++ = b;
            *ix++ = b; *ix++ = c; *ix++ = d;
        }
    model_flush(m);
}

void model_make_sky(Model *m)
{
    const int SL = 32, ST = 12;
    model_alloc(m, (SL + 1) * (ST + 1), SL * ST * 6);
    float *v = (float *)m->vbo;
    for (int j = 0; j <= ST; j++) {
        float phi = 3.14159265f * j / ST;                    /* 0 = cenit */
        for (int i = 0; i <= SL; i++) {
            float th = 6.2831853f * i / SL;
            float *p = v + (j * (SL + 1) + i) * 8;
            p[0] = sinf(phi) * sinf(th); p[1] = cosf(phi); p[2] = -sinf(phi) * cosf(th);
            p[3] = (float)i / SL; p[4] = 1.0f - (float)j / ST;   /* v=1 arriba de la imagen */
            p[5] = -p[0]; p[6] = -p[1]; p[7] = -p[2];
        }
    }
    u16 *ix = m->idx;
    for (int j = 0; j < ST; j++)
        for (int i = 0; i < SL; i++) {
            u16 a = (u16)(j * (SL + 1) + i), b = (u16)(a + 1), c = (u16)(a + SL + 1), d = (u16)(c + 1);
            *ix++ = a; *ix++ = c; *ix++ = b;
            *ix++ = b; *ix++ = c; *ix++ = d;
        }
    model_flush(m);
}

void model_make_quad(Model *m)
{
    model_alloc(m, 4, 6);
    static const float q[4][8] = {
        {-0.5f, -0.5f, 0, 0, 0, 0, 0, 1}, {0.5f, -0.5f, 0, 1, 0, 0, 0, 1},
        {-0.5f,  0.5f, 0, 0, 1, 0, 0, 1}, {0.5f,  0.5f, 0, 1, 1, 0, 0, 1}};
    memcpy(m->vbo, q, sizeof q);
    static const u16 id[6] = {0, 1, 2, 2, 1, 3};
    memcpy(m->idx, id, sizeof id);
    model_flush(m);
}

/* ------------------------------------------------------------------ frame */
void gfx_frame_begin(void)
{
    static u32 last_vblank;
    /* Si el trabajo de CPU ya atravesó un VBlank, podemos empezar sin esperar otro. */
    u32 vblank = C3D_FrameCounter(0);
    C3D_FrameBegin(vblank == last_vblank ? C3D_FRAME_SYNCDRAW : 0);
    last_vblank = C3D_FrameCounter(0);
    s_text_quads = 0;
}
/* Los recursos en RAM lineal se sincronizan al cargarlos o modificarlos. */
void gfx_frame_end(void)
{
    if (s_text_quads)
        GSPGPU_FlushDataCache(s_text_vbo, (u32)s_text_quads * 4 * 8 * sizeof(float));
    s_text_quads = 0;
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
}

void gfx_top_begin(u32 c)
{
    C3D_RenderTargetClear(s_top, C3D_CLEAR_ALL, c, 0);
    C3D_FrameDrawOn(s_top);
}
void gfx_bottom_begin(u32 c)
{
    C3D_RenderTargetClear(s_bot, C3D_CLEAR_ALL, c, 0);
    C3D_FrameDrawOn(s_bot);
}

/* ------------------------------------------------------------------ 3D */
void gfx_set_cull(bool on)  { C3D_CullFace(on ? GPU_CULL_BACK_CCW : GPU_CULL_NONE); }
void gfx_set_alpha_test(bool on) { C3D_AlphaTest(on, GPU_GREATER, 0x40); }
void gfx_set_blend(bool on)
{
    if (on) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
    else    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
}

void gfx_bind(const Texture *t) { C3D_TexBind(0, (C3D_Tex *)&t->tex); }

void gfx_3d_begin(const Camera *cam, float fov_deg)
{
    C3D_BindProgram(&s_prog);
    C3D_SetAttrInfo(&s_attr);
    reset_cache();
    C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
    gfx_set_cull(true);
    gfx_set_blend(false);
    gfx_set_alpha_test(false);

    s_tanh = tanf(fov_deg * 0.5f * 3.14159265f / 180.0f);
    s_frustum_x = s_tanh * s_aspect;
    s_frustum_y = s_tanh;
    s_frustum_pad_x = sqrtf(1.0f + s_frustum_x * s_frustum_x);
    s_frustum_pad_y = sqrtf(1.0f + s_frustum_y * s_frustum_y);
    Mtx_PerspTilt(&s_proj3d, C3D_AngleFromDegrees(fov_deg), C3D_AspectRatioTop, 0.2f, 1200.0f, false);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_proj, &s_proj3d);

    /* vista = inversa de la camara: filas = ejes, t = -R^T * eye */
    for (int r = 0; r < 3; r++) {
        s_view[r * 4 + 0] = cam->axes[r * 3 + 0];
        s_view[r * 4 + 1] = cam->axes[r * 3 + 1];
        s_view[r * 4 + 2] = cam->axes[r * 3 + 2];
        s_view[r * 4 + 3] = -(cam->axes[r * 3 + 0] * cam->eye[0] + cam->axes[r * 3 + 1] * cam->eye[1] +
                              cam->axes[r * 3 + 2] * cam->eye[2]);
    }
    /* cam->axes esta en columnas: axes[c*3+r]; arriba usamos axes[r*3+k] = componente k del eje r  */
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, 1, 1, 1, 1);
    gfx_3d_light(0.35f, 0.85f, 0.4f, 0.72f);
}

/* luz en coordenadas del mundo (direccion hacia la luz) -> espacio de vista */
void gfx_3d_light(float lx, float ly, float lz, float ambient)
{
    float n = sqrtf(lx * lx + ly * ly + lz * lz);
    lx /= n; ly /= n; lz /= n;
    float vx = s_view[0] * lx + s_view[1] * ly + s_view[2] * lz;
    float vy = s_view[4] * lx + s_view[5] * ly + s_view[6] * lz;
    float vz = s_view[8] * lx + s_view[9] * ly + s_view[10] * lz;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_light, vx, vy, vz, 0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_params, ambient, 1.0f - ambient, 0, 0);
}

static void draw_indexed(const Model *m)
{
    if (m->vbo != s_last_vbo) {
        C3D_BufInfo *bi = C3D_GetBufInfo();
        BufInfo_Init(bi);
        BufInfo_Add(bi, m->vbo, 8 * sizeof(float), 3, 0x210);
        s_last_vbo = m->vbo;
    }
    C3D_DrawElements(GPU_TRIANGLES, m->nidx, C3D_UNSIGNED_SHORT, m->idx);
}

void gfx_draw_model(const Model *m, const float m34[12], float r, float g, float b, float a)
{
    float mv[12];
    mul34(s_view, m34, mv);
    upload_mv(mv);
    set_tint(r, g, b, a);
    draw_indexed(m);
}

void gfx_draw_model_batch(const ModelBatch *batch, const float transforms[][12], int count)
{
    if (count <= 0) return;
    C3D_SetAttrInfo(&s_batch_attr);
    C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_batch, true);
    set_tint(1, 1, 1, 1);
    C3D_BufInfo *bi = C3D_GetBufInfo();
    BufInfo_Init(bi);
    BufInfo_Add(bi, batch->vertices, 9 * sizeof(float), 3, 0x210);
    s_last_vbo = NULL;
    for (int base = 0; base < count; base += MODELS_PER_BATCH) {
        int n = count - base;
        if (n > MODELS_PER_BATCH) n = MODELS_PER_BATCH;
        C3D_FVec *rows = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, u_mv, n * 3);
        for (int i = 0; i < n; i++) {
            float mv[12];
            mul34(s_view, transforms[base + i], mv);
            for (int r = 0; r < 3; r++)
                rows[i * 3 + r] = FVec4_New(mv[r * 4], mv[r * 4 + 1], mv[r * 4 + 2], mv[r * 4 + 3]);
        }
        C3D_DrawElements(GPU_TRIANGLES, n * batch->indices_per_model, C3D_UNSIGNED_SHORT, batch->indices);
    }
    C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_batch, false);
    C3D_SetAttrInfo(&s_attr);
}

void gfx_draw_sky(const Model *sky)
{
    float mv[12];
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) mv[r * 4 + c] = s_view[r * 4 + c] * 600.0f;
        mv[r * 4 + 3] = 0;
    }
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    gfx_set_cull(false);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_params, 1.0f, 0.0f, 0, 0);   /* sin sombreado */
    upload_mv(mv);
    set_tint(1, 1, 1, 1);
    draw_indexed(sky);
    C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
    gfx_set_cull(true);
    gfx_3d_light(0.35f, 0.85f, 0.4f, 0.72f);
}

void gfx_draw_billboard(const Model *quad, float x, float y, float z, float w, float h, bool full)
{
    (void)full;
    /* billboard en Y: eje z del quad apunta a la camara en el plano XZ */
    float ex = -(s_view[0] * s_view[3] + s_view[4] * s_view[7] + s_view[8] * s_view[11]);   /* eye = -R^T t */
    float ez = -(s_view[2] * s_view[3] + s_view[6] * s_view[7] + s_view[10] * s_view[11]);
    float dx = ex - x, dz = ez - z, d = sqrtf(dx * dx + dz * dz);
    if (d < 1e-4f) return;
    dx /= d; dz /= d;
    float m[12] = {
        dz * w, 0, dx, x,
        0,      h, 0,  y,
        -dx * w, 0, dz, z};
    gfx_draw_model(quad ? quad : &s_quad_model, m, 1, 1, 1, 1);
}

/* quad con uv arbitrarios mirando a la camara (explosion) */
void gfx_draw_atlas_billboard(float x, float y, float z, float w, float h, float u0, float v0, float u1, float v1, bool full)
{
    (void)full;
    /* ejes de la camara en el mundo = filas de la inversa -> columnas de R: right = (v00,v01,v02) */
    float rx = s_view[0], ry = s_view[1], rz = s_view[2];
    float ux = s_view[4], uy = s_view[5], uz = s_view[6];
    set_identity_mv();
    float mv[12];
    memcpy(mv, s_view, sizeof mv);
    upload_mv(mv);                                   /* los vertices se envian en coordenadas del mundo */
    set_tint(1, 1, 1, 1);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_params, 1.0f, 0.0f, 0, 0);
    float hx = w * 0.5f, hy = h * 0.5f;
    float c[4][3];
    for (int k = 0; k < 4; k++) {
        float sx = (k & 1) ? hx : -hx, sy = (k & 2) ? hy : -hy;
        c[k][0] = x + rx * sx + ux * sy; c[k][1] = y + ry * sx + uy * sy; c[k][2] = z + rz * sx + uz * sy;
    }
    float uu[4] = {u0, u1, u0, u1}, vv[4] = {v1, v1, v0, v0};
    static const int tri[6] = {0, 1, 2, 2, 1, 3};
    C3D_ImmDrawBegin(GPU_TRIANGLES);
    for (int t = 0; t < 6; t++) {
        int k = tri[t];
        C3D_ImmSendAttrib(c[k][0], c[k][1], c[k][2], 1.0f);
        C3D_ImmSendAttrib(uu[k], vv[k], 0, 0);
        C3D_ImmSendAttrib(0, 0, 1, 0);
    }
    C3D_ImmDrawEnd();
    s_last_vbo = NULL;
    gfx_3d_light(0.35f, 0.85f, 0.4f, 0.72f);
}

/* ------------------------------------------------------------------ billboards en lote */
void gfx_sprites_begin(void)
{
    s_spr_buf ^= 1;
    s_spr_n = 0;
}

void gfx_sprites_add(float x, float y, float z, float w, float h)
{
    if (s_spr_n >= SPR_MAX) return;
    float ex = -(s_view[0] * s_view[3] + s_view[4] * s_view[7] + s_view[8] * s_view[11]);
    float ez = -(s_view[2] * s_view[3] + s_view[6] * s_view[7] + s_view[10] * s_view[11]);
    float dx = ex - x, dz = ez - z, d = sqrtf(dx * dx + dz * dz);
    if (d < 1e-4f) return;
    dx /= d; dz /= d;
    float rx = dz * w * 0.5f, rz = -dx * w * 0.5f, hh = h * 0.5f;
    float *v = s_spr_vbo[s_spr_buf] + s_spr_n * 32;
    /* 0 abajo-izq, 1 abajo-der, 2 arriba-izq, 3 arriba-der; v hardware: 1 = arriba de la imagen */
    const float cx[4] = {-1, 1, -1, 1}, cy[4] = {-1, -1, 1, 1}, uu[4] = {0, 1, 0, 1}, vv[4] = {0, 0, 1, 1};
    for (int k = 0; k < 4; k++) {
        float *p = v + k * 8;
        p[0] = x + rx * cx[k]; p[1] = y + hh * cy[k]; p[2] = z + rz * cx[k];
        p[3] = uu[k]; p[4] = vv[k];
        p[5] = 0; p[6] = 1; p[7] = 0;
    }
    s_spr_n++;
}

void gfx_sprites_flush(const Texture *t)
{
    if (s_spr_n <= 0) return;
    GSPGPU_FlushDataCache(s_spr_vbo[s_spr_buf], (u32)s_spr_n * 32 * sizeof(float));
    upload_mv(s_view);
    set_tint(1, 1, 1, 1);
    gfx_bind(t);
    C3D_BufInfo *bi = C3D_GetBufInfo();
    BufInfo_Init(bi);
    BufInfo_Add(bi, s_spr_vbo[s_spr_buf], 8 * sizeof(float), 3, 0x210);
    s_last_vbo = NULL;
    C3D_DrawElements(GPU_TRIANGLES, s_spr_n * 6, C3D_UNSIGNED_SHORT, s_spr_idx);
    s_spr_n = 0;
}

bool gfx_visible_sphere(float dx, float dy, float dz, float radius)
{
    float depth = -(s_view[8] * dx + s_view[9] * dy + s_view[10] * dz);
    if (depth + radius < 0.2f) return false;
    float x = s_view[0] * dx + s_view[1] * dy + s_view[2] * dz;
    if (fabsf(x) > depth * s_frustum_x + radius * s_frustum_pad_x) return false;
    float y = s_view[4] * dx + s_view[5] * dy + s_view[6] * dz;
    return fabsf(y) <= depth * s_frustum_y + radius * s_frustum_pad_y;
}

bool gfx_project(float x, float y, float z, float *sx, float *sy)
{
    float vx = s_view[0] * x + s_view[1] * y + s_view[2] * z + s_view[3];
    float vy = s_view[4] * x + s_view[5] * y + s_view[6] * z + s_view[7];
    float vz = s_view[8] * x + s_view[9] * y + s_view[10] * z + s_view[11];
    if (vz > -0.3f) return false;
    *sx = TOP_W * 0.5f + TOP_W * 0.5f * (vx / -vz) / (s_tanh * s_aspect);
    *sy = TOP_H * 0.5f - TOP_H * 0.5f * (vy / -vz) / s_tanh;
    return true;
}

/* ------------------------------------------------------------------ 2D */
void gfx_2d_begin(int w, int h)
{
    C3D_BindProgram(&s_prog);
    C3D_SetAttrInfo(&s_attr);
    reset_cache();
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    gfx_set_cull(false);
    gfx_set_alpha_test(false);
    gfx_set_blend(true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_proj, (w == TOP_W) ? &s_proj_top2d : &s_proj_bot2d);
    set_identity_mv();
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_light, 0, 0, 1, 0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_params, 1.0f, 0.0f, 0, 0);
}

static void tint_u32(u32 rgba, float *r, float *g, float *b, float *a)
{
    *r = ((rgba >> 24) & 0xFF) / 255.0f; *g = ((rgba >> 16) & 0xFF) / 255.0f;
    *b = ((rgba >> 8) & 0xFF) / 255.0f;  *a = (rgba & 0xFF) / 255.0f;
}

static void emit_quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1)
{
    float X[4] = {x, x + w, x, x + w}, Y[4] = {y, y, y + h, y + h};
    float U[4] = {u0, u1, u0, u1}, V[4] = {v0, v0, v1, v1};
    static const int tri[6] = {0, 2, 1, 1, 2, 3};
    for (int t = 0; t < 6; t++) {
        int k = tri[t];
        C3D_ImmSendAttrib(X[k], Y[k], 0.5f, 1.0f);
        C3D_ImmSendAttrib(U[k], V[k], 0, 0);
        C3D_ImmSendAttrib(0, 0, 1, 0);
    }
}

/* (u,v) en convencion de imagen: v=0 arriba, v=1 abajo; se convierte a la del hardware aqui */
void gfx_quad(const Texture *t, float x, float y, float w, float h, float u0, float v0, float u1, float v1, u32 rgba)
{
    float r, g, b, a;
    tint_u32(rgba, &r, &g, &b, &a);
    gfx_bind(t);
    set_tint(r, g, b, a);
    C3D_ImmDrawBegin(GPU_TRIANGLES);
    emit_quad(x, y, w, h, u0, 1.0f - v0, u1, 1.0f - v1);
    C3D_ImmDrawEnd();
}

/* ------------------------------------------------------------------ fuente */
static Texture s_font;
static bool s_font_ok;
static int s_fcell = 28, s_fcols = 16, s_fw = 512, s_fh = 256;
static unsigned char s_adv[95];

bool gfx_font_load(void)
{
    FILE *f = fopen("romfs:/font/font.fnt", "rb");
    if (!f) return false;
    char magic[4];
    unsigned short hdr[4];
    bool ok = fread(magic, 1, 4, f) == 4 && !memcmp(magic, "CFN1", 4) && fread(hdr, 2, 4, f) == 4 && fread(s_adv, 1, 95, f) == 95;
    fclose(f);
    if (!ok) return false;
    s_fcell = hdr[0]; s_fcols = hdr[1]; s_fw = hdr[2]; s_fh = hdr[3];
    s_font_ok = tex_load(&s_font, "romfs:/font/font.t3x", false, true);
    return s_font_ok;
}

void gfx_font_free(void)
{
    if (s_font_ok) tex_free(&s_font);
    s_font_ok = false;
}

void gfx_rect(float x, float y, float w, float h, u32 rgba)
{
    if (!s_font_ok) return;
    float u = 488.0f / s_fw, v = 232.0f / s_fh, du = 8.0f / s_fw, dv = 8.0f / s_fh;
    gfx_quad(&s_font, x, y, w, h, u, v, u + du, v + dv, rgba);
}

float gfx_text_width(float scale, const char *s)
{
    float w = 0;
    for (; *s; s++) if (*s >= 32 && *s < 127) w += s_adv[*s - 32] * scale;
    return w;
}

void gfx_text(float x, float y, float scale, u32 rgba, const char *s)
{
    if (!s_font_ok || !*s) return;
    float r, g, b, a;
    tint_u32(rgba, &r, &g, &b, &a);
    gfx_bind(&s_font);
    set_tint(r, g, b, a);
    int first = s_text_quads;
    bool buffered = s_text_vbo && strlen(s) <= (size_t)(SPR_MAX - first);
    if (!buffered) C3D_ImmDrawBegin(GPU_TRIANGLES);
    float cx = x;
    float size = s_fcell * scale;
    for (; *s; s++) {
        int c = (unsigned char)*s;
        if (c < 32 || c > 126) continue;
        int i = c - 32;
        float gx = (float)((i % s_fcols) * s_fcell), gy = (float)((i / s_fcols) * s_fcell);
        float u0 = (gx + 0.5f) / s_fw, u1 = (gx + s_fcell - 0.5f) / s_fw;
        float v0 = 1.0f - (gy + 0.5f) / s_fh, v1 = 1.0f - (gy + s_fcell - 0.5f) / s_fh;
        if (c != ' ') {
            if (buffered) {
                const float vertices[4][8] = {
                    {cx,        y,        0.5f, u0, v0, 0, 0, 1},
                    {cx + size, y,        0.5f, u1, v0, 0, 0, 1},
                    {cx,        y + size, 0.5f, u0, v1, 0, 0, 1},
                    {cx + size, y + size, 0.5f, u1, v1, 0, 0, 1}
                };
                memcpy(s_text_vbo + s_text_quads * 32, vertices, sizeof vertices);
                s_text_quads++;
            } else {
                emit_quad(cx, y, size, size, u0, v0, u1, v1);
            }
        }
        cx += s_adv[i] * scale;
    }
    if (!buffered) {
        C3D_ImmDrawEnd();
    } else if (s_text_quads > first) {
        C3D_BufInfo *bi = C3D_GetBufInfo();
        BufInfo_Init(bi);
        BufInfo_Add(bi, s_text_vbo + first * 32, 8 * sizeof(float), 3, 0x210);
        s_last_vbo = NULL;
        C3D_DrawElements(GPU_TRIANGLES, (s_text_quads - first) * 6, C3D_UNSIGNED_SHORT, s_spr_idx);
    }
}

void gfx_text_shadow(float x, float y, float scale, u32 rgba, const char *s)
{
    gfx_text(x + 1.5f, y + 1.5f, scale, 0x000000C0, s);
    gfx_text(x, y, scale, rgba, s);
}
