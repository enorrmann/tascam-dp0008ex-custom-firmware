# JT-4000 — guía de interfaz de los motores

Reglas comunes para la interfaz de todos los motores (`eng/*.c`, que se
presentan con `ui/xeng_ui.c`). Un motor nuevo o uno que se modifique tiene
que cumplirlas. Lo que sea común a todos va en `xeng_ui.c`, no repetido en
cada motor.

## 1. Controles físicos: siempre la misma función

| Control | Función en todos los motores |
|---|---|
| Fader MASTER | Volumen general (`XC_MASTER`). |
| Faders 1–8 | Envolventes como el JT (1–4 filtro, 5–8 amplitud) si el motor las tiene; si no tiene envolvente de amplitud, 7 / 8 = cutoff / resonance de su filtro (el analógico, `filt_fader = 7`, solo en los motores que lo conservan: `KNOB_ASSIGN.md` §5) y 1–6 del motor. Ver `KNOB_ASSIGN.md`. |
| Perilla REVERB 1 | **rev send**: envío al efecto del DSP (envío A). |
| Perilla REVERB 2 | **dly send**: envío al efecto del DSP (envío B). |
| Perillas REVERB 3–8 | Bloque de filtro del JT (cutoff, resonance, env amt, lfo rate, lfo amt, glide) si el motor lo tiene; si no, del motor (`rev[]`): primero su efecto propio, después los de juego. Ver `KNOB_ASSIGN.md`. |
| Perillas PAN 1–8 | Las filas 1–8 de la página abierta. La fila del preset no se toca con perillas: solo con el jog. |
| Pads | Notas o las 8 teclas del motor (`pads = 1`, `XC_PAD`). |

- REV 1 y 2 son siempre los envíos, también en los motores que no tienen
  `rev[]`: si `nrev == 0`, `xeng_ui.c` los asigna solo y los manda con
  `XC_KSEND`. Un motor con `rev[]` pone `"rev send"` y `"dly send"` en sus
  posiciones 0 y 1.
- Un parámetro asignado a una perilla o a un fader también aparece en
  alguna página del menú: el control físico es un atajo, no el único acceso.

## 2. Páginas del menú

Las teclas de página son F1–F4, METRO y EQ (posiciones 0–5 de `pages[]`).

| Tecla | Contenido |
|---|---|
| F1 | El sonido o el patrón principal del motor (con la fila del preset). |
| F2–F4 | Las páginas propias del motor. |
| METRO | Secuenciador / tempo, si el motor tiene uno; si no, vacía (`{ 0 }`). |
| EQ | **MIX**: siempre la página de mezcla y efectos. |

La página **MIX** (tecla EQ) empieza siempre igual:

| Fila | Ítem |
|---|---|
| 1 | `rev send` |
| 2 | `dly send` |
| 3… | Los parámetros del efecto propio del motor (reverb, gate, espiral…) y los niveles. |

Así, rev send y dly send están en las filas 1 y 2 de MIX y en REV 1 y 2,
el mismo lugar en todos los motores. Un motor no crea otra página de
efectos aparte (SPACE, FX, REVERB, SPIRAL…): esos ítems van en MIX, a
partir de la fila 3. Si no entran en una página, la segunda va en F4 y se
llama `FX`.

## 3. Efectos en el DSP

- El efecto del motor corre en el DSP:
  - si el motor tiene un efecto propio, como módulo propio
    (`dspfx/*.c`: `gatevrb`, `spiral`);
  - si no, en `revdly`.
- El motor lo declara en `fx()`, con `xeng_fx.mod` y los parámetros por
  nombre. `xeng_ui` lo carga al empezar el motor; en la página FX del
  sistema se puede elegir cualquier otro.
- Con el módulo propio cargado, el motor manda su nivel con
  `xh_fx_send()`. Con otro módulo cargado, el efecto propio no suena y solo
  cuentan los envíos de las perillas (rev send / dly send).
- El nivel del efecto en el DSP tiene que coincidir con el que tenía en la
  CPU. Se mide con una prueba en la PC (motor → envíos → módulo) contra el
  render original, como se hizo con `gatevrb` y `spiral`.

## 4. Nombres y valores

- Ítems en minúsculas, hasta 10 caracteres (se muestran como `%-10s`).
- Siempre los mismos nombres: `rev send`, `dly send`, `cutoff`,
  `resonance`, `tempo`, `swing`, `decay`, `mix`.
- Rangos 0–100 (%), salvo unidades reales (`shift Hz`, `tempo`) o listas
  de nombres.
- Las acciones (filas que se ejecutan con REC) usan `XENG_ACTION`, y
  guardar / cargar patrón usan `XENG_LSAVE` / `XENG_LLOAD`; las perillas
  no las disparan.
- Todo lo que guarda, pisa o borra algo (store, clear, random, mutate…) es
  una acción, nunca una fila de valor: una perilla PAN que se mueve sin
  querer no puede cambiar nada guardado. Así fallaba el "store in" de
  DRONE: con solo rozar la perilla 5, pisaba escenas.

## 5. Pantalla

- Nada que se mueva: ni cursores de secuenciador, ni osciloscopios, ni
  medidores animados. Redibujar la pantalla cuesta CPU de audio.
- La barra de título muestra siempre el % de CPU y `!` si hubo cortes en
  los últimos 2 s (`title()` en `xeng_ui.c`).
- HOME: el nombre del motor, el preset y una línea de estado fija
  (`status()`); el dibujo opcional (`draw()`) es estático.
- Al mover un control aparece una línea con `nombre valor` (la da
  `xeng_ui.c`; el motor no dibuja nada propio para eso).

## 6. Dónde va cada cosa

| Qué | Dónde |
|---|---|
| Envíos por perilla, títulos, mensajes de control, carga del efecto | `ui/xeng_ui.c` (una vez, para todos) |
| Envíos hacia el DSP, palabra de control (`xh_ctl`) | `eng/xhost.c` |
| Parámetros, páginas, `rev[]` / `fad[]` del motor | El motor (`eng/<motor>.c`), según estas reglas |
| Efectos propios de los motores | `dspfx/` |

## 7. Estado actual: lo que falta ajustar

| Motor | Envíos en el menú | Página de efectos | Faders del filtro |
|---|---|---|---|
| ACID | MIX (EQ) ✓ | — | sin filtro analógico: 7 / 8 = cutoff / resonance del bajo |
| BIOSWARM, GROOVE, OVERRIDE, RUNGLER, ZAPBOX | MIX, pero no en la tecla EQ | SPIRAL (OVERRIDE, ZAPBOX) aparte | 7 / 8 ✓ |
| SPORE, STRUM | SPACE, no MIX | SPACE | SPORE 7 / 8; STRUM sin faders |
| GATEHOUSE | no (solo REV 1 / 2) | REVERB, GATE | 1 / 2 |
| CHOIR, DRONE, SOUNDBOX, WAVETABLE | no (solo REV 1 / 2) | SPACE / FX | 1 / 2 |
| SPEAK | no (solo REV 1 / 2) | — | 1 / 2 |
| TRANCE | MIX (EQ) ✓ | — (el efecto del DSP que se elija) | sin filtro analógico: 7 / 8 = cutoff / resonance del SVF |

Pendiente:

- Hacer la página MIX común en `xeng_ui.c`:
  - rev send y dly send propios de `xeng_ui`, guardados con el motor, en
    las filas 1 y 2;
  - después, los ítems MIX del motor.
- Sacar `V_RSEND` / `V_DSEND` de cada motor.
- Pasar los faders del filtro a 7 / 8 en todos los motores.
