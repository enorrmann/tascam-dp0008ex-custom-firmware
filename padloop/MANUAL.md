# PADLOOP 2.0 para el TASCAM DP-008EX — manual

PADLOOP es el **Roland SP-404MKII** (Reference Manual v5.50) en el DP-008EX: las mismas opciones, con los mismos
nombres, valores y comportamiento. Cambian los controles: este manual dice qué tecla del DP-008EX es cada botón del SP
(§2) y qué hace cada cosa. Lo que falta o difiere está en `SP404.md`.

Reglas de la interfaz:

- **Cada botón del SP tiene su tecla** (§2). SHIFT es **ASSIGN**; VALUE es el **jog** (girar) y **MENU** (apretar).
- **Las pantallas son listas** con los nombres y valores del SP: <<| |>> eligen la fila, el jog cambia el valor.
- **La tecla de una pantalla otra vez vuelve** a la pantalla principal, igual que **HOME** (el EXIT del SP).
- **Todo se guarda solo.** Tres segundos después de un cambio el proyecto queda grabado en la tarjeta.

---

## 1. Conceptos

| | |
|---|---|
| **Pad** | Las 8 teclas REC 1–8. Son interruptores: no miden la fuerza (velocidad fija 127; ver 16 VELOCITY y TR-REC). Cada pad reproduce un sample (mono o estéreo, de cualquier duración) con sus parámetros. |
| **Banco** | 10 bancos (A–J) × 8 pads = 80 pads (el SP tiene 16 por banco). |
| **Sample seleccionado** | El último pad tocado (o MENU mantenido + pad, sin sonar). PITCH/SPEED, ENVELOPE, START/END y F1–F4 trabajan sobre él. |
| **Patrón** | 80 patrones, uno por posición de pad (A1–J8), de 1 a 64 compases. |
| **Buses** | Cada sample sale por BUS 1, BUS 2 o DRY. Cada bus tiene un efecto; después vienen BUS 3 y BUS 4 (la mezcla). |
| **Proyecto** | 100 proyectos (P00–P99; el SP tiene 16) en la tarjeta, en `/PADLOOP/Pnn/`. |

---

## 2. El panel

### Los botones del SP en el DP-008EX

| SP-404MKII | DP-008EX |
|---|---|
| Pads 1–16 | REC 1–8 |
| [SHIFT] | ASSIGN |
| SHIFT + pad 1–8 | ASSIGN + pad 1–8 |
| SHIFT + pad 9–16 | **TRACK EDIT** mantenido + ASSIGN + pad 1–8 |
| [VALUE] girar / apretar / mantener | jog / MENU / MENU mantenido |
| Bank [A/F]–[E/J] | <<\| \|>>: banco anterior / siguiente (en una lista: ASSIGN + <<\| \|>>) |
| [EXIT] | HOME |
| [REMAIN] / [HOLD] | IO / UN/REDO |
| [REC] / [RESAMPLE] / [MARK] | REC / REC MODE / TUNER |
| [PATTERN SELECT] / [PATTERN EDIT] / [RECORD SETTING] | PHANTOM / METRO / ASSIGN + METRO |
| [BPM SYNC] [GATE] [LOOP] [REVERSE] | F1 F2 F3 F4 (su estado en la última línea: invertido = encendido) |
| [PITCH/SPEED] [START/END] [COPY] [DEL] | F1 F2 F3 F4 después de tocar **TRACK EDIT**, que cambia la página de F1–F4 (y otra vez la devuelve) |
| [ROLL] / [EXT SOURCE] | REPEAT / INPUT |
| [BUS FX] | REVERB: sola cambia entre BUS 1 y BUS 2 |
| [FILTER+DRIVE] [RESONATOR] [DELAY] [ISOLATOR] [DJFX LOOPER] | **REVERB mantenido + pad 1–5** (DIRECT FX 1–5) |
| [MFX] | EQ |
| [CTRL 1]–[CTRL 3] | las perillas REVERB (abajo) |
| [SUB PAD] | no hay |

Propias del DP-008EX:

| Tecla | Función |
|---|---|
| PLAY | El patrón seleccionado arranca. |
| STOP | Para el patrón. Parado: vuelve al compás 1. |
| PLAY mantenido + <<\| \|>> | Sonando: un compás atrás / adelante. Parado: el compás desde donde arranca PLAY. |
| Pedal (FOOT) | El REC del looper, desde cualquier pantalla (con *MARK Func* Looper). |
| POWER | Apagar (pregunta y guarda). El menú del equipo (USB, tarjeta) está en UTILITY → **USB / POWER OFF**. |

En las **pantallas propias** (TR-REC, marcadores, cadenas, copiar…) <<\| \|>> son los botones de banco y
**ASSIGN + <<\| \|>>** eligen la fila; F1, F3 y F4 son siempre PITCH/SPEED, COPY y DEL.

Una tecla se registra si queda apretada unos 35 ms o más: es lo que tarda el panel en leerse.

### Controles continuos

| Control | Función |
|---|---|
| **Faders 1–8** | VOLUME de los pads 1–8 del banco. |
| **PAN 1–8** | PAN de los pads 1–8; en una lista, sus filas 1–8. |
| **REVERB 1–3** | CTRL 1–3 del BUS 1. |
| **REVERB 4–6** | CTRL 1–3 del BUS 2. |
| **REVERB 7 / 8** | Envío al efecto del DSP / su retorno (extra). |
| **MASTER** | Salida. |

Una perilla cambia un valor **solo cuando se mueve** y **lo toma cuando pasa por él** (`fader 3: up to 96`). Con
*Edit Knob* / *EFX Knob* en Direct lo toma enseguida. En una lista, mover PAN *k* lleva además el
cursor a su fila, y el jog ajusta desde ahí. **MENU mantenido** + REVERB 1–6: los sub-parámetros del efecto.

---

## 3. Pantalla principal

```
SAMPLE  A 120.0*  9%     modo (SAMPLE / PATTERN / CHROMA / 16 VEL), banco, tempo (* sin guardar), CPU; LIVE
A1  KICK      0.181s     sample seleccionado, nombre, duración
 KICK                    nombre grande (CHROMATIC: tónica y escala; PATTERN: el patrón)
PTN A1 BAR:2.1/4 REC >   patrón, compás.tiempo / largo, REC / CNT / REH / DEL / MOT, > = otro en cola
SB* off           v3     MARK (SB skip-back, * = hay audio; LP looper), estado del looper, voces
>1:Filter* 2:Lo-fi       efectos (> = el bus de BUS FX, * = encendido), o el aviso del momento
SYNC GATE LOOP REV       F1–F4 (con TRACK EDIT: PITCH STEND COPY DEL)
```

**IO (REMAIN) mantenido** muestra los parámetros del sample seleccionado.

---

## 4. Las pantallas (listas)

<<| |>>: fila. Jog: valor (ASSIGN + jog: paso fino). PAN *k* es la fila *k*. **MENU** abre el menú de la pantalla, si
tiene. **La misma tecla otra vez, o HOME,** vuelve.

| Tecla | Pantalla | Filas |
|---|---|---|
| TRACK EDIT, F1 | **PITCH/SPEED** | SPEED 50–150 % · PITCH −12.00…+12.00 · FINE · VOLUME 0–127 · PAN (MONO(L), L50–R50, MONO(R)) · BPM · VINYL MODE · VARI MODE · FIXED VEL · BUS. MENU: *BPM SET*. REPEAT: **Groove**. |
| TRACK EDIT, ASSIGN + F1 | **ENVELOPE** | ATTACK 0–127 (127 = 3 s) · HOLD 1–100 % · RELEASE 0–127 |
| TRACK EDIT, F2 | **START/END** | START · LOOP · END · ZOOM, con la forma de onda (§10). MENU: TRUNCATE, NORMALIZE, EMPHASIS. F4 (DEL): los puntos al sample entero. |
| METRO | **PATTERN EDIT** | pattern · BPM · LOOP START · LENGTH. MENU: DUPLICATE, CROP, QUANTIZE, ERASE PAD'S HITS, DELETE PATTERN, UNDO, ERASE EFX MOTION, ERASE PAD MUTES. |
| ASSIGN + METRO | **RECORD SETTING** | BPM · LENGTH 1–64 · STRENGTH · SHFL RATE · TIME SIGN 1/4–7/4 · METRO VOL 0–5 · QTZ (Off, GRID 32 … GRID 4, SHUFFLE 16, SHUFFLE 8) · REC MODE. En la espera de REC abre INPUT SETTING. |
| ASSIGN + INPUT | **INPUT SETTING** | BPM · ROUTING Mix / ExtIn · PAN · LEVEL 0–127 · canales (estéreo, A, B, A+B) · Input Bus · rec max. MENU: INPUT FX. |
| TUNER (con *MARK Func* Looper) | **LOOPER** | MEAS Free / 1 / 2 / 4 / 8 · AUTO TRIG · BPM (con un loop: PLAY-RATE 1.0–199.0 %) · BUS · ROUTING · Rec Level · Feedback · METRO VOL · max time. MENU: menú. |
| IO + un botón de efecto | **EFX** (del bus de BUS FX) | EFX, sus parámetros y Routing. MENU: principales / sub-parámetros. |

Los parámetros de un sample se aplican **a todo el banco** si se cambian con **IO mantenido**, y **a todo su MUTE
GROUP** con **COPY mantenido** (F3 en su segunda página).

---

## 5. Tocar (SAMPLE MODE)

### F1–F4

| Tecla | Sola | Con ASSIGN (SHIFT) | Otras |
|---|---|---|---|
| F1 BPM SYNC | La velocidad sigue al tempo (necesita el BPM del sample). | SYNC ALL (el banco) | |
| F2 GATE | Suena mientras se mantiene el pad. | GATE ALL (el banco) | MENU mantenido + F2: **one-shot**. INPUT mantenido + F2: EXT SOURCE momentáneo. |
| F3 LOOP | Loop. | PING-PONG (ida y vuelta) | |
| F4 REVERSE | Al revés (sonando, se da vuelta; *Reverse Type* 404 = desde el final, 303 = desde donde está). | + pads: **Pad MUTE** | |

### Pads con botones

| Combinación | Qué hace |
|---|---|
| MENU mantenido + pad | Selecciona sin sonar (en PATTERN SELECT, el patrón). |
| UN/REDO (HOLD) + pad, o pad + UN/REDO | Un sample *gate* sigue sonando al soltarlo; uno en LOOP vuelve a empezar. |
| HOME mantenido + pad | Para ese sample. |
| REPEAT (ROLL) mantenido + pad | ROLL (hasta 4 a la vez). |
| REPEAT solo | Los samples que suenan pasan a roll desde que se suelta; otra vez: fin. Encendido, los pads también hacen roll. |
| ASSIGN + REPEAT | ROLL SET: 1/4, 1/8, 1/16, 1/32, 1/64, 3/8, 3/16, 3/32, 3/64. |
| REPEAT mantenido + jog | Roll más corto (a la derecha); a la izquierda vuelve, nunca más largo que el elegido. |
| IO (REMAIN) + pad | El sample pasa entre el bus de BUS FX y DRY (los pads muestran el bus: fijo = bus de BUS FX, titila = el otro, apagado = DRY). |
| IO + <<\| \|>> | El banco entero cambia de bus. |
| IO + INPUT | El bus de la entrada (DRY → BUS 1 → BUS 2). |
| ASSIGN + F4 + pads | Pad MUTE (no en patrones). Con IO también: queda activado sin ASSIGN hasta HOME. |
| HOME ×4 rápido | **STOP**: todo para y se desmutean los pads. ASSIGN + HOME: STOP sin desmutear. |
| ASSIGN + UN/REDO | **PAUSE**: todo queda quieto; otra vez sigue. |
| ASSIGN + IO mantenido 3 s | **LIVE MODE**: DEL, REC, RESAMPLE, COPY y MARK no hacen nada. Otra vez: off. |
| ASSIGN + <<\| \|>> | **BANK VOLUME** del banco (0–127). |

### ASSIGN + pad (los atajos del SP)

| Pad | Función | Pad (con TRACK EDIT) | Función |
|---|---|---|---|
| 1 | FIXED VELOCITY on / off | 9 | METRONOME on / off (el de grabación; en PATTERN SELECT, el de los patrones) |
| 2 | 16 VELOCITY: los pads tocan el sample seleccionado a 8 velocidades (HOME sale) | 10 | COUNT-IN 1MEAS / 2MEAS / WAIT / OFF (ídem) |
| 3 | CUE (no hay: una sola salida) | 11 | TEMPO SEL: PROJECT o BANK; jog: el tempo; los pads: TAP TEMPO |
| 4 | CHROMATIC (HOME sale) | 12 | GAIN |
| 5 | EXCHANGE: dos pads (o dos patrones, parados) se intercambian | 13 | UTILITY |
| 6 | INIT PARAM: el sample vuelve a los valores de fábrica | 14 | IMPORT/EXPORT |
| 7 | PAD LINK GROUPS A–J: hasta 4 pads que suenan juntos | 15 | PAD SETTING (no hay: los pads no miden la fuerza) |
| 8 | MUTE GROUP A–J: hasta 16 samples; suena el último tocado | 16 | EFX SETTING |

Pad 9–16 = TRACK EDIT + ASSIGN mantenidos + pad 1–8 (el 13 es el pad 5). En PAD LINK y MUTE GROUP: el jog elige el
grupo, cada pad entra o sale, <<| |>> cambian de banco, HOME termina.

### CHROMATIC

Los pads tocan el sample seleccionado en la escala. **MENU**: la escala siguiente (Major, minor, Dorian, Phrygian, maj
penta, min penta y *chromatic*, un extra). **Jog**: corre el rango de teclas (el sample tal cual = C4). **REPEAT +
jog**: la tónica. **IO**: LEGATO / MONO / POLY.

---

## 6. Samplear

Las grabaciones se escriben directo a la tarjeta. REC, RESAMPLE y SKIP BACK van a un **pad vacío** que se elige
tocándolo (titilan). Los bancos con PROTECT no se ofrecen.

| Qué | Cómo |
|---|---|
| **REC** (entrada) | REC entra en espera y los pads vacíos titilan: tocá uno y REC empieza. REC o ese pad terminan; con LENGTH en compases termina solo. HOME cancela. |
| **RESAMPLE** (mezcla) | REC MODE y un pad vacío: "Press Pad to START". Empieza al tocar un sample (o un patrón, con PATTERN SELECT) o con REC; termina con REC o con el pad. |
| **SKIP BACK** | TUNER muestra la onda de lo último que sonó ("SB*" = hay algo). REC, y un pad vacío lo recibe. HOME lo descarta. |
| **IMPORT SAMPLE** | MENU en la pantalla principal → IMPORT/EXPORT (§10). |

En la espera: **LENGTH** 1–32 compases o INF, **TIME SIGN**, **BPM**, **LEVEL** y los canales. ASSIGN + METRO abre los
ajustes de entrada. START/END (TRACK EDIT, F2) activa **END Snap**: el final queda en el último tiempo entero.
*Count-In:REC* WAIT arranca al entrar un sonido.

**BPM del sample:** en PITCH/SPEED, MENU abre *BPM SET*: AUTO (por el largo, o análisis en 100–199, 80–159, 70–139,
50–99), MANU (0.1) o MANU-F (0.01). Los patrones y BPM SYNC siguen el tempo de TEMPO SEL.

**EXT SOURCE** (INPUT) hace sonar la entrada por su bus (*Input Bus*).

---

## 7. Patrones

1. **PATTERN SELECT (PHANTOM):** los pads arrancan los patrones del banco; uno nuevo entra al terminar el que suena
   (`>`); el que suena, otra vez, lo para. MENU mantenido + pad lo selecciona sin arrancarlo. Al cambiar de patrón los
   samples se cortan (*PTN Change: MKII*) o siguen (*SX*).
2. **Grabar:** en PATTERN SELECT, REC: titilan los pads sin patrón, tocá uno y aparece RECORD SETTING. REC empieza;
   HOME cancela. Arranca según *Count-In:PTN*. Mientras graba, los pads tocan samples y cada vuelta suma.
   - Con un patrón sonando, REC muestra **Wait for REC** y graba desde el comienzo.
   - REC mientras graba: **ensayo** (`REH`) y otra vez REC vuelve a grabar.
   - DEL mientras graba: **borrado**: los golpes de los pads que mantenés apretados se borran al pasar.
   - HOME termina de grabar; HOME de nuevo para el patrón. ASSIGN + PHANTOM deshace.
3. **TR-REC** (REC MODE en RECORD SETTING, o **ASSIGN + REC** en PATTERN SELECT): los pads son los pasos; <<| |>>
   avanzan de a 8. ASSIGN + <<| |>> eligen la fila y el jog cambia el valor: BAR, SAMPLE, SUBSTEP, PITCH, VELOCITY,
   SHUFFLE, START, PITCH MODE, BPM, TAP QTZ. Es la forma de dar **velocidad** a cada golpe.
   - IO: TRIG / HOLD STEP. UN/REDO: suena solo ese sample. F1: PITCH MODE; MENU, la escala.
   - F4 + <<|: borra el sample en el compás; F4 + |>>: borra todos.
   - REPEAT mantenido + jog: graba el cambio de SUBSTEP, PITCH o VELOCITY en los pasos que van pasando.
   - REC: **tap recording**, una nota en ese momento.
   - METRO mantenido + un paso encendido: **MICROSCOPE** (ITEM, PITCH, VELOCITY, TIMING; F4 borra).
4. **PATTERN EDIT (METRO):** LOOP START y LENGTH eligen los compases que suenan. ASSIGN + METRO en esa pantalla abre
   **QUANTIZE** (samples, rango y fuerza; se puede deshacer). DEL borra samples dentro del rango.
5. **Movimientos:** grabando, TUNER graba los efectos (**MOTION REC**) y ASSIGN + TUNER borra los que pasan. ASSIGN +
   F4 + IO graba los mutes de los pads. En PATTERN SELECT, START/END prende o apaga EFX MOTION PLAY. Para borrarlos:
   menú de PATTERN EDIT, ERASE EFX MOTION / ERASE PAD MUTES.
6. **PATTERN CHAIN:** en PATTERN SELECT, UN/REDO + pad abre la cadena 1–8 (con TRACK EDIT también apretado, 9–16). Los
   pads agregan patrones en el cursor (jog), F4 quita, ASSIGN + F4 vuelve atrás, IO / F2 eligen la repetición. PLAY la
   arranca y STOP la para.
7. **COPY** con PATTERN SELECT: origen y destino; ASSIGN + <<| |>> eligen otro proyecto; IO extrae solo algunos
   samples; PHANTOM convierte el patrón en sample (**BOUNCE**, sin efectos y sin sonar). UN/REDO + pad como origen: una
   cadena.

---

## 8. Looper

Con *MARK Func* = **Looper** (ASSIGN + MENU alterna con SBS, o UTILITY → SYSTEM), TUNER entra y sale del looper.

| En el looper | |
|---|---|
| REC (o el pedal) | Vacío: graba (con AUTO TRIG espera un sonido). Primera pasada: termina. Sonando: para. Parado: reproduce. |
| REC MODE (RESAMPLE) | OVERDUB on / off. Antes de terminar la primera pasada: sigue en overdub al cerrarla. |
| PITCH/SPEED mantenido + pad | El tempo del pad pasa al looper (con un loop: ajusta PLAY-RATE). |
| DEL | Borra el loop (parado; pide confirmación). |
| COPY | El loop a un pad. |
| ASSIGN + PHANTOM | Deshace / rehace la última pasada. |
| ASSIGN + HOME, HOME ×4 | Para todo, el looper incluido. |
| MENU | play / stop, clear, undo / redo, copy to pad, free memory. |

---

## 9. DEL, COPY, PROTECT

(F4 y F3 después de TRACK EDIT.)

| | |
|---|---|
| **DEL** | "Press Pad": el pad (o el patrón, con PATTERN SELECT) a borrar; confirmar. **DEL + HOME**: borra el banco. |
| **COPY** | El pad de origen, después el de destino (<<\| \|>> o el jog cambian de banco; ASSIGN + <<\| \|>>, de proyecto); confirmar si pisa algo. **COPY + HOME**: copia el banco. |
| **ASSIGN + COPY** | **PROTECT** del banco (samples y patrones). Otra vez: lo quita. |

---

## 10. Efectos y menús

### Efectos de los buses

- **REVERB (BUS FX) sola** elige el bus que manejan los botones de efecto (`>`). **ASSIGN + REVERB**: MUTE BUS.
  **MENU + REVERB**: BUS 3 y 4 apagados. **IO + REVERB**: intercambia los efectos de BUS 1 y BUS 2.
- **REVERB mantenido + pad 1–5** (DIRECT FX 1–5) y **EQ (MFX)** encienden su efecto en ese bus; otra vez lo apagan. Con
  REVERB apretado los pads 1–5 muestran cuál está encendido.
- **MFX (EQ mantenido):** el jog, CTRL 3 o los pads eligen (con TRACK EDIT, 9–16; con REVERB + pad 5, desde el 17; con
  REVERB + pad 4, desde el 33). Al soltar EQ queda encendido.
- **MENU mantenido + botón de efecto**: EFFECT GRAB (encendido mientras se mantiene). **IO + botón**: la pantalla del
  efecto, fija; sin IO se va sola a los 3 s.
- De fábrica DIRECT FX 1–5 son Filter+Drive, Resonator, Sync Delay, Isolator y DJFX Looper. Están los 46 efectos del
  manual, con sus parámetros; el sonido es propio, no el de Roland.
- **Los efectos corren en la CPU.** La mayoría gasta del 4 al 20 %, y unos pocos mucho más: Cloud Delay ~50 %;
  Hyper-Reso, Ha-Dou, Reverb y SX Reverb ~35–40 %; SBF ~25 %. Con dos de los pesados a la vez no alcanza: aparece
  **`CPU: EFX too heavy`** y el sonido se corta hasta que se apague uno.
- **BUS 3 y 4** son un FAVORITE (1–16, sirven en cualquier proyecto). **INPUT FX:** MENU en INPUT SETTING.
- **Qué se guarda:** INPUT, BUS 3 y 4 siempre. CTRL 1–3 de BUS 1 y 2, solo con **ASSIGN + TUNER 3 s**. Los
  sub-parámetros de un efecto son los mismos en INPUT, BUS 1 y BUS 2.

### UTILITY (MENU en la pantalla principal, o TRACK EDIT + ASSIGN + pad 5)

| Menú | Filas |
|---|---|
| PROJECT | save project · load project · save as… · new project · memory |
| SYSTEM | **GENERAL**: Edit Knob Catch / Direct · EFX Knob Catch / Direct / Manual · Load Project · BPM Auto Dtct · BPM Rng · Pop-up Time · Bank Mute. **SAMPLING/PATTERN**: MARK Func SBS Def / SBS Long / Looper · Reverse Type · Auto Trig Level 1–10 · SBS Long time · PTN Change MKII / SX · Voices max. **CLICK**: Click Level 1–5 · Metronome:REC · Metronome:PTN · Count-In:REC · Count-In:PTN. **GAIN**: Noise Gate · LINE OUT 0 / +6 / +12 dB |
| EFX SETTING | FAVORITE (Routing TYPE A / B, FAVORITE) · BUS 3 · BUS 4 · SIDE CHAIN · DIRECT · OTHER · DSP effect (extra) |
| IMPORT/EXPORT | IMPORT SAMPLE · EXPORT SAMPLE · MULTIPAD |
| RENAME | PROJECT (32 letras) · NAME, el sample seleccionado (23). También **IO + jog** en la pantalla principal |
| FACTORY RESET | ALL DATA (borra **todos** los proyectos y sus samples) · SYSTEM DATA (solo ajustes y favoritos) |
| USB / POWER OFF | El menú del equipo: tarjeta por USB, apagar, estado. Antes guarda y para el sonido. |

En los menús: jog o <<| |>>, **F4 o PLAY = aceptar**, **F1, HOME o STOP = volver**. Los pads siguen sonando.

- **IMPORT SAMPLE**: primero tocá el pad de destino. Después abre el explorador (en `/IMPORT` si existe; la próxima
  vez, donde quedó):

  | Tecla | En el explorador |
  |---|---|
  | jog, <<\| \|>> | Moverse; al detenerse, el WAV se escucha solo |
  | ASSIGN + jog | Elegir varios seguidos (`*`): van a ese pad y a los siguientes |
  | TUNER + jog | De a 8 |
  | **PLAY o F3** | **Escuchar el WAV seleccionado.** Otra vez: desde el principio. |
  | F4 | Abrir carpeta / elegir el WAV |
  | F1 | Subir de carpeta |
  | STOP | Corta la escucha; otra vez: salir |
  | HOME, MENU | Salir |

  La escucha la toca el pad de destino, por DRY; al salir vuelve a ser como era. Se oye el comienzo del archivo, hasta
  1 MB. Cualquier WAV: 4–192 kHz, 8/16/24/32 bit o float, mono o estéreo, de cualquier duración; se convierte en
  segundo plano (`IMPORT A1 42%`).
- **EXPORT SAMPLE**: elegí los pads y MENU. Escribe cada región en `/PADLOOP/EXPORT/A1_001.WAV`.
- **MULTIPAD**: un patrón, en un WAV por pad, sin efectos.
- **START/END:** START, LOOP, END y ZOOM (la onda, alrededor del último punto movido).
  - TUNER mientras suena: pone START; otra vez: END. REPEAT mantenido: escucha los últimos 2 s antes de END.
  - REC MODE: **SNAP** al cruce por cero. IO: los puntos se frenan entre sí o se empujan. ASSIGN + MENU: el valor por
    dígitos. TRUNCATE, NORMALIZE y EMPHASIS (más agudos) hacen un archivo nuevo.
- **Marcadores (TRACK EDIT, ASSIGN + F2):** el jog mueve el cursor (con ASSIGN, zoom), TUNER agrega, ASSIGN + <<| |>>
  eligen, PLAY + <<| |>> mueven, F4 borra. El pad 1 toca desde el comienzo y los demás su parte; un pad libre, mientras
  suena, agrega un marcador ahí. <<| |>>: partes 1–8 / 9–16. MENU: **AUTO MARK**, **ASSIGN TO PAD** (cada parte a su
  pad; el jog las ordena seguidas y TUNER confirma), DELETE ALL MARKERS.
- **SAMPLE MERGE (ASSIGN + REC MODE):** de 2 a 4 pads en uno solo, SUM o MUL, con volumen por pad.
- **VINYL MODE** *Yes*: tono y velocidad juntos, como un disco; *No*: por separado, con VARI MODE Off / Backing /
  Ensemble. Los samples de más de 1 MB (6 s estéreo), que se leen de la tarjeta, van siempre como disco.

---

## 11. Proyectos y tarjeta

- Proyecto `Pnn` = carpeta `/PADLOOP/Pnn/`: `PROJECT.BIN` (parámetros, patrones, efectos) más un archivo por sample
  (`S0001.WAV`…). Cada sample se escribe una sola vez, cuando entra. Guardar escribe solo `PROJECT.BIN`.
- **Guardado automático:** 3 s después de cada cambio (en el título, `*` = todavía sin guardar), al cambiar de
  proyecto, al abrir USB / POWER OFF y al apagar. Tocar un pad no cuenta como cambio.
- **Proyectos de PADLOOP 1.x:** se abren y se convierten solos al guardarse. El archivo original queda al lado como
  **`PROJECT.V1`**. Los efectos viejos pasan al más parecido de los nuevos, con sus valores de fábrica. PADLOOP 1.x no lee un proyecto ya
  convertido: para volver, borrá `PROJECT.BIN` y renombrá `PROJECT.V1` a `PROJECT.BIN`.
- **Armar un kit en la PC:** una carpeta `Pnn` sin `PROJECT.BIN`, con archivos `A1.WAV … J8.WAV`, se carga con esos
  archivos como pads (los importa al abrirla).
- Los samples de más de 1 MB suenan desde la tarjeta (streaming): la memoria no limita la duración.
- Los archivos que ya no usa ningún pad se borran al guardar. *save as* copia los samples a la otra carpeta.
- **Un pad cuyo sample no se pudo cargar** muestra `unread`. El pad conserva el archivo, y la próxima carga lo intenta
  de nuevo.

---

## 12. LEDs

| LED | Significado |
|---|---|
| Pads | SAMPLE / CHROMATIC: encendido = suena o está apretado, titila = muteado. PATTERN SELECT: fijo = tiene notas, titila = suena, rápido = en cola. En la espera de REC: titilan los vacíos. Con IO: el bus de cada sample. Con REVERB: DIRECT FX 1–5. |
| REC | Titila = en espera. Rápido = espera un sonido, cuenta, o el looper grabando. Fijo = grabando. |
| PHANTOM | Fijo = PATTERN SELECT, titila = CHROMATIC o un patrón sonando. |
| INPUT | EXT SOURCE activo. |
| ASSIGN | Apretado; titila = Pad MUTE enganchado. |
| UN/REDO | Apretado; titila = PAUSE. |

---

## 13. Límites y lo que no está

- Voces: *Voices max* (8–24; 16 de fábrica). Si la CPU se acerca al límite, se apagan primero las más viejas. Los
  efectos no se apagan solos: ver §10.
- Grabación: hasta 240 s por toma.
- La memoria del equipo es de 8 MB: skip back de 5 s (*SBS Def*) o de 5 a 12 s (*SBS Long*); looper de 2 a 8 s (el SP:
  25 / 40 s y 16 s).
- **Frecuencia:** el motor corre a 44,1 kHz. La versión de 22,05 kHz (`make image SR=22050` → `out/padloop22.101`) da
  el doble de segundos (skip back hasta 25 s, looper hasta 16 s) y corta en ~10 kHz. Usa su propia carpeta,
  `/PADLOOP22/`: las dos versiones no comparten proyectos.
- No están: la fuerza de los pads (PAD SETTING), MIDI, CUE, Anti Feedback, SOUND GENERATOR y DJ MODE. Cambiar de patrón
  en el acto tampoco: era con SUB PAD.
