#include "audio.h"

#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUSIC_CH 0
#define FIRST_SFX 1
#define NCH 24

static bool s_ok;
static ndspWaveBuf s_wb[NCH];
static float s_master = 1.0f, s_music = 1.0f;
static int s_next = FIRST_SFX;
static const Sound *s_cur_music;

static float db2lin(float db) { return db <= -70.0f ? 0.0f : powf(10.0f, db / 20.0f); }

bool audio_init(void)
{
    if (R_FAILED(ndspInit())) return false;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    s_ok = true;
    return true;
}

void audio_exit(void)
{
    if (!s_ok) return;
    ndspExit();
    s_ok = false;
}

bool snd_load(Sound *s, const char *path)
{
    memset(s, 0, sizeof *s);
    if (!s_ok) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char magic[4];
    unsigned rate, n;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "CSN1", 4) || fread(&rate, 4, 1, f) != 1 || fread(&n, 4, 1, f) != 1) {
        fclose(f); return false;
    }
    s->data = linearAlloc((size_t)n * 2);
    if (!s->data) { fclose(f); return false; }
    if (fread(s->data, 2, n, f) != n) { fclose(f); linearFree(s->data); s->data = NULL; return false; }
    fclose(f);
    s->n = (int)n; s->rate = (int)rate;
    DSP_FlushDataCache(s->data, (u32)n * 2);
    return true;
}

void snd_free(Sound *s)
{
    if (s->data) linearFree(s->data);
    memset(s, 0, sizeof *s);
}

static void set_mix(int ch, float vol, float pan)
{
    float mix[12] = {0};
    float l = vol * (pan > 0 ? 1.0f - pan : 1.0f), r = vol * (pan < 0 ? 1.0f + pan : 1.0f);
    mix[0] = l; mix[1] = r;
    ndspChnSetMix(ch, mix);
}

static void start(int ch, const Sound *s, float vol, float pitch, float pan, bool loop)
{
    ndspChnReset(ch);
    ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
    ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
    ndspChnSetRate(ch, (float)s->rate * pitch);
    set_mix(ch, vol, pan);
    memset(&s_wb[ch], 0, sizeof s_wb[ch]);
    s_wb[ch].data_vaddr = s->data;
    s_wb[ch].nsamples = (u32)s->n;
    s_wb[ch].looping = loop;
    ndspChnWaveBufAdd(ch, &s_wb[ch]);
}

void audio_set_volumes(float master_db, float music_db)
{
    s_master = db2lin(master_db);
    s_music = db2lin(music_db);
    if (s_ok && s_cur_music) set_mix(MUSIC_CH, s_master * s_music, 0);
}

void audio_music(const Sound *s)
{
    if (!s_ok) return;
    s_cur_music = s;
    if (!s) { ndspChnReset(MUSIC_CH); return; }
    start(MUSIC_CH, s, s_master * s_music, 1.0f, 0, true);
}

int audio_play(const Sound *s, float vol, float pitch, float pan)
{
    if (!s_ok || !s || !s->data) return -1;
    int ch = s_next;
    s_next = (s_next + 1 >= NCH) ? FIRST_SFX : s_next + 1;
    start(ch, s, vol * s_master, pitch, pan, false);
    return ch;
}

void audio_stop(int ch)
{
    if (s_ok && ch >= 0) ndspChnReset(ch);
}
