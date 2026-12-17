# Asignación de perillas y faders (knob assign)

Un mismo parámetro va siempre en el mismo control, en todos los motores,
siempre que el motor lo tenga. La referencia es el motor JT-4000: lo que
allí está en un control, en los demás motores va en ese mismo control o,
si ese control ya tiene otra función fija en los motores portados (PAN,
REV 1/2), en el lugar equivalente que se define acá.

Complementa `INTERFACE_GUIDELINES.md` (páginas, nombres, efectos).

## 1. Referencia: el motor JT-4000 (`ui/app.c`, `ctl_param[]`)

| Control | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Faders | F Attack | F Decay | F Sustain | F Release | Attack | Decay | Sustain | Release |
| PAN | Cutoff | Resonance | Env Amt | LFO1 Speed | LFO1 Amt | LFO2 Speed | LFO2 Amt | Portamento |
| REVERB | OSC1 Wave | OSC1 Param | OSC1 Tune | OSC2 Wave | OSC2 PWM | OSC2 Tune | OSC2 Fine | Balance |

## 2. Motores portados (`eng/*.c`, `fad[]` y `rev[]`)

En estos motores, PAN 1–8 son siempre las filas de la página abierta y
REV 1/2 son siempre los envíos (`INTERFACE_GUIDELINES.md` §1). Por eso el
bloque de filtro y modulación, que el JT tiene en PAN, va acá en REV 3–8,
en el mismo orden.

| Control | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Faders | f attack | f decay | f sustain | f release | attack | decay | sustain | release |
| REVERB | rev send | dly send | cutoff | resonance | env amt | lfo rate | lfo amt | glide |
| PAN | las filas 1–8 de la página abierta |||||||| 

Correspondencia con el JT: faders 1–8 iguales; REV 3–8 = PAN 1, 2, 3, 4,
5 y 8 del JT (no hay lugar para LFO2: si un motor tiene un segundo LFO, va
en sus páginas).

## 3. Reglas

1. **Bloques.** Las envolventes (faders 1–4 y 5–8) y el bloque de filtro
   (REV 3–8) se respetan aunque al motor le falte un parámetro: ese lugar
   queda vacío (`{0}` en `fad[]` / `rev[]`). Ejemplo: TRANCE no tiene
   release en la envolvente del filtro, y el fader 4 no hace nada. Un
   control vacío es mejor que un parámetro distinto donde la mano espera
   otro.
2. **Motor sin envolvente de amplitud:** los faders 7/8 son el filtro,
   cutoff / resonance: el suyo propio (`XENG_NO_FILTER` y los ítems en
   `fad[6]`, `fad[7]`), como ACID, o el analógico (`filt_fader = 7`) en los
   motores que lo conservan (§5).
3. **Motor sin envolventes:** los faders 1–6 son del motor (niveles o lo
   que más se toca en vivo), como hasta ahora.
4. **Motor sin filtro:** REV 3–8 son del motor (primero los parámetros de
   su efecto propio, después los de juego), como hasta ahora.
5. **Nombres:** los de las tablas de §2, en minúsculas. El mismo
   parámetro lleva el mismo nombre en el control y en la página.
6. **También en una página:** todo lo que está en un control aparece en
   alguna página del menú, con el mismo rango.
7. Las acciones (store, random, clear...) nunca van en un control.

## 4. Estado

| Motor | Faders | REV 3–8 | Notas |
|---|---|---|---|
| JT-4000 | ✓ | — (es la referencia: PAN) | |
| TRANCE | ✓ | ✓ (`lfo>cut` = lfo amt) | Sin filtro analógico. `f release` propio (antes era el release de amplitud, como en el SDK). |
| ACID | 7/8 cutoff / resonance ✓ (sin envolvente de amplitud); 1–6 mezcla | pendiente: echo, drive, slide time, hat dly, hat length, hat tone | Debería ir: REV 3 cutoff, 4 resonance, 5 env mod, 8 slide time; `decay` (envolvente del filtro) en el fader 2. |
| ACID2 | 1–5 niveles (bass1, bass2, kick, snare, hat), 6 kick duck, 7/8 cutoff de cada bajo ✓ | ✓ 1/2 drive y echo, snare tune / tone | Dos bajos y snare 606. Pads 1–5: mute de cada parte. Páginas: BASS1, BASS2, DRUMS, STEPS; METRO = SEQ, EQ = MIX. |
| SPORE | cutoff / resonance en 4/5, decay en 6; 7/8 libres | pendiente | Cutoff / resonance deberían ir en 7/8 (o REV 3/4). |
| GROOVE | niveles ✓; 7/8 libres | pendiente: `bass cutoff` en REV 6 | El filtro del bajo: REV 3. |
| RUNGLER | del motor ✓; 7/8 libres | pendiente: `filter res` en REV 5 | Resonance: REV 4. |
| BIOSWARM | attack en 5 ✓, release en 6; 7/8 libres | del motor | Release: al fader 8. |
| OVERRIDE | del motor; 7/8 libres | del motor | |
| ZAPBOX | decay en 3, lfo rate / depth en 5/6; 7/8 filtro analógico | del motor | Revisar. |
| STRUM | sin `fad[]` | del motor | Filtro analógico. |
| CHOIR, DRONE, GATEHOUSE, SOUNDBOX, WAVETABLE | sin `fad[]`; 1/2 filtro analógico | sin `rev[]` | Revisar al pasarlos a MIX (`INTERFACE_GUIDELINES.md` §7). |
| SPEAK | sin `fad[]` | sin `rev[]` | Sin filtro analógico. |

## 5. El filtro analógico

El modelo del filtro analógico del simulador del SDK (`xd_ana`, en
`eng/xdsp.c`) queda solo en los motores cuyo único cutoff / resonance es
ese filtro: CHOIR, DRONE, GATEHOUSE, SOUNDBOX, STRUM, WAVETABLE y ZAPBOX,
en una forma más barata de las mismas ecuaciones (cinco productos en un
acumulador por muestra). ACID, ACID2, BIOSWARM, GROOVE, OVERRIDE, RUNGLER, SPEAK,
SPORE y TRANCE no lo tienen (`xsdk.dry`, `XENG_NO_FILTER`): suenan con sus
propios filtros. El motor JT-4000 tiene su propio ladder (`dsplib`) y no
se toca.
