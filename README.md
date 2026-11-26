# Crazy Cattle 3DS

Port no oficial de **Crazy Cattle 3D** para Nintendo 3DS, mantenido por **Korvus**. Embiste a las demás ovejas y sé la última en pie para desbloquear la siguiente arena. El proyecto comenzó en clase con la ayuda de Claude y está reimplementado en C con devkitARM, libctru y citro3d.

## Compilar

Necesitas devkitPro con `3ds-dev`, Python 3, NumPy, Pillow y FFmpeg. Asegúrate de que `tex3ds` y `ffmpeg` estén disponibles en el PATH. Para generar el CIA también necesitas `makerom` y `bannertool`.

Desde la raíz del port, en la terminal de devkitPro:

```sh
python -m pip install numpy Pillow
git clone https://github.com/Desyncfy/CrazyCattle3Decomp.git ../CrazyCattle3Decomp
python tools/build_assets.py ../CrazyCattle3Decomp
python tools/make_cia_assets.py ../CrazyCattle3Decomp
make
make cia
```

El primer conversor prepara los niveles, las mallas, las texturas y el audio en `romfs/`. El segundo prepara el icono, el banner y su balido. Los recursos del juego original se generan en tu copia local.

## Instalar y jugar

- **Homebrew Launcher.** Descarga [CrazyCattle3D.3dsx](CrazyCattle3D.3dsx), cópialo a `/3ds/` en la SD y ábrelo desde el lanzador. Este formato ya arrancó en una consola física.
- **Menú HOME.** Instala [CrazyCattle3D.cia](CrazyCattle3D.cia) con un gestor de títulos compatible. Queda pendiente confirmar el arranque en la consola que mostró el error ErrDisp.
- **Audio y guardado.** Para el audio durante la partida necesitas `/3ds/dspfirm.cdc`. El progreso se guarda en `/3ds/crazycattle3d/save.bin`.

El port incluye Irlanda, Egipto y Suecia. Las rivales alternan embestidas con recorridos libres y maniobran al acercarse al vallado.

| Control | Acción |
| --- | --- |
| Circle Pad o cruceta | Acelerar y girar |
| R / L | Avanzar / dar marcha atrás |
| A | Balar, reintentar o continuar |
| START | Pausar |
| SELECT | Mostrar los FPS y tiempos de simulación y renderizado |
| Pantalla táctil | Usar los menús |

En Azahar, selecciona **OpenGL** en **Emulación → Configurar → Gráficos → Avanzado → API gráfica**. La barra de estado indica la velocidad real del emulador. El contador interno usa el reloj de la 3DS emulada.

## Pruebas de simulación

```sh
gcc -O2 -std=c99 -Isource test/sim_test.c source/game.c -lm -o sim_test
./sim_test romfs/levels cc-test.sav
```

## Créditos

- **Korvus** · port para Nintendo 3DS.
- **Anna Mayberry LLC** · juego original, arte y audio.
- **Desyncfy** · proyecto utilizado como referencia y fuente para la conversión local. [CrazyCattle3Decomp](https://github.com/Desyncfy/CrazyCattle3Decomp)
