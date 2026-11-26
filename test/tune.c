#include "game.h"
#include <stdio.h>
#include <math.h>
static float wrap(float a){ while(a>3.14159f)a-=6.28318f; while(a<-3.14159f)a+=6.28318f; return a; }
int main(void){
  const char *names[3]={"ireland","egypt","sweden"};
  for(int L=0;L<3;L++){
    static LevelData lv; static Game g; char p[128]; snprintf(p,sizeof p,"romfs/levels/%s.lvl",names[L]);
    level_load(&lv,p);
    double tai=0, twin=0; int wins=0, deaths=0;
    for(int seed=1;seed<=4;seed++){
      /* 1) solo IA */
      game_init(&g,L,&lv,"P",seed*7919); PlayerInput in={0}; float a50=600;
      for(int f=0;f<30*600;f++){ game_update(&g,1.0f/30,&in); game_clear_events(&g);
        if(1.0f-(float)g.remain/lv.nsheep>=0.5f){a50=f/30.0f;break;} }
      tai+=a50;
      /* 2) bot jugador que embiste a la oveja mas cercana */
      game_init(&g,L,&lv,"P",seed*7919); float tw=600;
      for(int f=0;f<30*600;f++){
        const Sheep*me=&g.s[0]; float best=1e9; int bi=-1;
        for(int i=1;i<g.n;i++) if(g.s[i].alive){ float dx=g.s[i].x-me->x,dz=g.s[i].z-me->z,d=dx*dx+dz*dz; if(d<best){best=d;bi=i;} }
        in.throttle_axis=1; in.steer_axis=0;
        if(bi>0){ float dx=g.s[bi].x-me->x,dz=g.s[bi].z-me->z; float diff=wrap(atan2f(dx,dz)-me->yaw); in.steer_axis=-fmaxf(-1,fminf(1,diff*2)); }
        game_update(&g,1.0f/30,&in); game_clear_events(&g);
        if(g.win){tw=f/30.0f;wins++;break;} if(g.player_dead){deaths++;break;}
      }
      twin+=tw;
    }
    printf("%-8s solo-IA 50%% a %4.0fs | bot embistiendo: gana %d/4 (media %.0fs), muere %d/4\n",names[L],tai/4,wins,wins?twin/wins:0.0,deaths);
  }
}
