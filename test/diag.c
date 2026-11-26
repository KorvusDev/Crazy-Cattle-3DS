#include "game.h"
#include <stdio.h>
#include <math.h>
int main(void){
  static LevelData lv; static Game g; level_load(&lv,"romfs/levels/ireland.lvl");
  game_init(&g,0,&lv,"P",7919);
  static float pr[MAX_SHEEP], pp[MAX_SHEEP]; static int was[MAX_SHEEP]; PlayerInput in={0};
  int nroll=0,npitch=0,nfall=0,printed=0;
  for(int f=0;f<30*40;f++){
    for(int i=1;i<g.n;i++){pr[i]=g.s[i].roll;pp[i]=g.s[i].pitch;was[i]=g.s[i].alive;}
    game_update(&g,1.0f/30,&in); game_clear_events(&g);
    for(int i=1;i<g.n;i++) if(was[i]&&!g.s[i].alive){
      const Sheep*s=&g.s[i]; int fall=s->falling; 
      if(fall)nfall++; else if(fabsf(s->roll)>1.45f)nroll++; else npitch++;
      if(printed<12){printed++; printf("t=%5.1f #%d roll=%.2f pitch=%.2f v=%.1f pos=(%.0f,%.0f) falling=%d\n",f/30.0,i,s->roll,s->pitch,hypotf(s->vx,s->vz),s->x,s->z,fall);}
    }
  }
  printf("roll=%d pitch=%d fall=%d\n",nroll,npitch,nfall);
  double r=0; int c=0; for(int i=1;i<g.n;i++) if(g.s[i].alive){ r+=hypotf(g.s[i].vx,g.s[i].vz); c++; }
  printf("vivas=%d vel media=%.1f\n",c,c?r/c:0);
}
