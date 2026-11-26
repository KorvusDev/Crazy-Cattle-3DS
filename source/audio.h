/* audio.h - ndsp: musica en bucle + efectos (PCM16 mono generado por build_assets.py) */
#ifndef AUDIO_H
#define AUDIO_H
#include <stdbool.h>

typedef struct { short *data; int n; int rate; } Sound;

bool audio_init(void);                 /* false si falta sdmc:/3ds/dspfirm.cdc: el juego sigue sin sonido */
void audio_exit(void);
bool snd_load(Sound *s, const char *path);
void snd_free(Sound *s);
void audio_set_volumes(float master_db, float music_db);
void audio_music(const Sound *s);      /* NULL: parar */
int  audio_play(const Sound *s, float vol, float pitch, float pan);   /* pan -1..1; devuelve canal */
void audio_stop(int ch);
#endif
