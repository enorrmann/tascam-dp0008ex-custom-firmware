# LOOPER 1.0: manual

Ocho loops estéreo que se graban por compases, con metrónomo, un efecto propio por pista y los efectos de envío en el DSP. Todo a 44,1 kHz, 16 bits.
Los loops se guardan solos en la tarjeta (hace falta una: sin tarjeta solo suena el metrónomo).

## Grabar el primer loop

1. **Tempo**: `<<|` y `|>>` lo mueven de a 1 BPM (con ASSIGN apretada, de a 0,1), o tocá F1 (TAP) al pulso.
2. **Compases**: la rueda (o F3) elige cuántos se graban: `FREE`, o 1, 2, 4, 8... hasta 1024.
3. **REC 1** elige la pista 1 y la tecla **REC** habilita la grabación: la pista queda armada (los dos LED parpadean, `A`
   en la pantalla). Sin REC encendida no se graba nada. REC otra vez la apaga.
4. **PLAY**: suena un compás de cuenta y la grabación empieza en el compás 1 (el LED parpadea rápido, `R`).
5. Con una cantidad elegida, termina sola. En `FREE`, apretá **STOP** (o REC 1, o REC): sigue hasta completar 1, 2, 4,
   8... compases, los que sigan al momento en que apretaste, y el loop empieza a sonar sin corte.

**Un loop dura lo que entre en la tarjeta** (hasta 2 GB por toma, 3,4 horas): se graba y se reproduce directo de ella, la
memoria no lo limita. Si nadie aprieta STOP, termina solo en la mayor cantidad de compases que entra.

STOP se perdona un cuarto de pulso: si lo apretás apenas pasado el compás 4, quedan 4 y no 8. Con una cantidad elegida,
STOP también corta antes (por ejemplo 4 de 8). Un segundo STOP, además, detiene todo cuando la toma termina.

**El primer golpe** se guarda entero aunque te adelantes al compás 1 (hasta 80 ms): suena donde lo tocaste, también la
primera vez después de PLAY.

## Las demás pistas

- Mientras suena, elegí otra pista vacía y apretá **REC**: empieza a grabar en el **compás 1 del ciclo** (el del loop más largo). La
  pantalla dice cuántos compases faltan: `REC T3 IN 2`.
- Cada pista puede tener otra cantidad de compases: cambiala con la rueda antes de que empiece la toma.
- REC vale para una toma: al terminar se apaga sola. Con REC encendida, el REC de otra pista vacía cambia cuál se graba.
- Para encadenar, mientras se graba una apretá el REC de la siguiente: empieza en el instante en que la otra termina.
- Si la pista elegida ya tiene un loop, REC sola toma la próxima vacía. Para grabar en una pista precisa, aunque tenga un
  loop, mantené REC y tocá su REC. El **pedal** hace lo mismo que REC, y además, parado y
  con una pista armada, arranca.
- Los pulsos por compás quedan fijos mientras haya un loop. El tempo no: ver abajo.

## Cambiar el tempo con los loops sonando

El tempo se mueve siempre: parado, sonando o grabando. Los loops lo siguen en el acto, **como una cinta**: más rápido
suenan más agudos, más lento más graves, sin cortes y siempre en el compás. Lo que pasa después depende de cada loop:

- `repitch` (lo normal en lo que grabás e importás): queda así. Volviendo al tempo original suena idéntico a la toma.
- `stretch`: cuando dejás quieto el tempo, el equipo prepara de fondo una versión estirada, con su tono original, y la
  pone en su lugar sin corte. En la pantalla dice `STR2 65%` (pista y avance), y un `~` al lado del número marca los
  loops que todavía suenan como cinta.

Se elige para todas en METRO, `loops`, o para una sola en TRACK EDIT, `fit`. Se puede cambiar cuando quieras: siempre se
parte de la toma original, que no se toca, así que mover el tempo muchas veces no la gasta. Si hay varias en `stretch`,
entran cuando están todas listas, para que no desafinen entre sí.

Si el tempo cambia mientras grabás, la toma queda igual en sus compases (la parte grabada a otro tempo cambia de tono).

## El efecto de cada pista (EQ) y FREEZE

La tecla **EQ** abre el INSERT de la pista elegida: un efecto solo para ella, antes de su fader, su paneo y su envío. Son
los 46 de PADLOOP (filtros, delays, reverbs, lo-fi, compresor...). REC 1-8 elige otra pista sin silenciarla.

| control | hace |
|---|---|
| PAN 1 | el efecto (también F2 `<FX` y F3 `FX>`) |
| PAN 2-7 | sus valores (hasta seis) |
| PAN 8 | `freeze` |
| F1 | prenderlo o apagarlo; lo que queda sonando (ecos) se apaga solo |
| F4 | `FRZ` congela, `UNFRZ` descongela |

**FREEZE** graba de fondo el loop con su efecto adentro y lo pone en lugar del efecto en vivo: suena igual y ya no gasta
CPU. El título dice `FREEZING 40%` y después `frozen`. Al descongelar vuelve el efecto en vivo, sin corte, en 2 a 4 s.
Con el loop congelado, los cambios de sus valores (o del tempo, en `stretch`) se vuelven a grabar de fondo y se oyen
cuando terminan: para ajustar de oído, descongelá primero.

Cada efecto en vivo gasta CPU: la mayoría del 4 al 20 %, y unos pocos mucho más (Cloud Delay, Hyper-Reso, Ha-Dou, Reverb y
SX Reverb, del 35 al 50 %). Si no alcanza, se apaga el último que prendiste y aparece `T3: CPU full, FREEZE`: congelá
alguna pista y volvé a prenderlo con F1 (dos veces).

## Grabar cuando empezás a tocar (umbral)

En INPUT, `rec above` (PAN 6) es el nivel que dispara la grabación, de -60 a -6 dB, o `off`.

- **Para ajustarlo**: arriba están los dB de cada entrada y abajo sus medidores, con una marca en el umbral. La letra A o B
  se pone oscura cuando la señal lo supera. Dejalo por encima del ruido en silencio y por debajo de tu nota más suave.
- **Parado**: elegí una pista, REC, y la pantalla dice `T1 WAITS FOR SIGNAL`. No hace falta PLAY: tu primera nota es el
  compás 1, sin cuenta y con el ataque completo.
- **Sonando**: espera lo que haga falta. La toma empieza en el compás 1 del ciclo en que entrás (sin loops, en el compás en
  que entrás), así que queda en tiempo aunque entres por la mitad. Entrar un cuarto de pulso antes cuenta como a tiempo.
- REC o STOP cancelan la espera. Grabando encima de un loop que está sonando (REC + REC n) no se espera: arranca en el compás 1.
- Con los micrófonos incorporados, el metrónomo por los parlantes también puede dispararlo.

## Panel

| control | hace |
|---|---|
| faders 1-8, MASTER | nivel de cada loop, nivel general |
| PAN 1-8 | en la pantalla principal, el paneo; en una página, el valor de su fila 1-8 |
| REVERB 1-8 | envío de cada loop al efecto |
| REC | habilitar la grabación para una toma, o apagarla. Grabando: terminar |
| REC 1-8 | vacía: elegirla (con REC encendida, es la que se graba). Con loop: silenciar o volver. Grabando: terminar |
| REC + REC n | mantener REC y tocar una pista: se graba **en esa**. Si tiene un loop, encima: el viejo suena hasta el compás 1 |
| PLAY / STOP | arrancar desde el compás 1 / parar. Parado, STOP desarma |
| UN/REDO | la toma anterior de la pista elegida (subrayada), y otra vez para volver. Grabando: descarta la toma |
| ASSIGN + UN/REDO | vaciar la pista (UN/REDO la recupera) |
| rueda | compases a grabar; en una página, el valor de la fila |
| `<<|` `|>>` | tempo; en una página, la fila |
| F1 TAP, F2 CLICK, F3 BARS, F4 SONG | tempo al pulso; metrónomo no / al grabar / siempre; compases; canciones |
| TRACK EDIT | la página SAMPLE de la pista elegida: importar un WAV, estirar, afinar, recortar. Otra vez: el editor de forma de onda |
| EQ | la página INSERT de la pista elegida: su efecto y FREEZE |
| TUNER | la página VOICE TUNE: afinador, y corrección de lo que entra |
| METRO, INPUT | sus páginas (INPUT otra vez: la del monitor; HOME para salir) |
| REVERB (tecla) | el efecto del DSP: cuál, sus parámetros y el retorno |
| MENU | menú del sistema (modo USB, apagar). Detiene los loops |

## Pantalla principal

- Arriba: canción, tempo, compás, `>` sonando o `R` grabando, y la carga de CPU.
- Los **recuadros grandes son los pulsos**: el que suena está lleno. El primero es más alto, y su clic más agudo y fuerte.
- La línea del medio: compás actual y total, la cuenta, lo que se graba y lo que falta para la pista armada; a la derecha,
  lo que se prepara de fondo (`STR2 65%` estirar, `FRZ1 40%` congelar).
- Abajo, las ocho pistas: `>` suena, `~` suena como cinta (a otro tempo que el suyo), `M` silenciada, `A` armada, `R` graba, `.` cargando; debajo, sus compases, que se
  van llenando con la posición del loop (`1c` = 128, `2c` = 256, `5c` = 512, `1k` = 1024...).

## Páginas

**METRO**: `tempo`, `loops` (cómo lo siguen todas las pistas: `repitch` o `stretch`), `beats` (1 a 8 por compás), `click` (`off`, `rec`: solo en la cuenta y al grabar, `on`), `level`,
`count-in` (0, 1 o 2 compases), `rec bars`.

**INPUT** (1/2): `input A` y `input B` (`jack low / mid / high`, `mic low / high`), `record` (estéreo A|B, mono A, mono B o
A+B), `gain A` y `gain B` (0 a +24 dB, se graba con ella), `rec above` (el umbral). Las entradas INPUT A/B tienen además su
perilla y su llave LINE/MIC.

**MONITOR** (2/2, otra vez la tecla INPUT): `monitor` (`off`, `auto`: con una pista armada o grabando, `on`), `level` y
`to effect`. El monitor llega unos 12 ms tarde: si te molesta, apagalo.

Si el conversor de audio arranca mal (entrada muda del todo), el equipo lo apaga y lo prende solo, hasta dos veces, con un
corte de sonido de algo más de 1 s cada una. Si se dispara (los dos canales a tope con la misma forma de onda), corta la
salida en menos de medio segundo y, cuando termina, lo apaga y lo prende: unos 2 s sin sonido. Una fuente mono que entre por
A y B con la misma ganancia y sature las dos también lo dispara. Si aparece `input dead: power off`, apagá y prendé. El apagado tarda cerca de
1 s más que antes: apaga primero el conversor, como el firmware original.

El metrónomo y los efectos nunca se graban: los loops guardan solo la entrada (con la corrección de VOICE TUNE, si está
puesta).

## Importar un WAV y editar el loop (TRACK EDIT)

1. Elegí la pista (REC 1-8) y tocá **TRACK EDIT**. Dentro de la página, REC 1-8 solo elige pista.
2. **F1 WAV** abre el explorador: rueda para moverte, F4 entra a la carpeta o elige, **F3 (o PLAY) lo escucha** (los
   primeros 3 s), STOP lo calla, F1 sube de carpeta. **F2 EDIT** lo elige y, cuando entró, abre el editor.
3. Se convierte y entra solo, llevado como una cinta a la cantidad de compases más parecida (`repitch`). Mientras tanto todo lo demás sigue
   andando: podés tocar y grabar otras pistas. El título muestra el avance.

Sirve cualquier WAV de hasta 48 kHz (más también, pero tarda), de 8 a 32 bits o float, mono o estéreo (de más canales, los dos primeros).

Después de importar, o sobre una toma tuya, cambiá las filas y tocá **F4 MAKE** (aparece cuando hay cambios):

| fila | qué hace |
|---|---|
| `fit` | cómo entra en los compases, y cómo sigue el tempo después: `repitch` cambia la duración y el tono, como una cinta; `stretch` solo la duración; `cut` ninguno (corta o deja silencio); `song tempo` no toca el sample: **la canción toma su tempo** y los demás loops lo siguen |
| `bars` | compases del loop: 1, 2, 4... |
| `start`, `end` | el pedazo que se usa. La rueda mueve de a 10 ms, con ASSIGN de a 1. El comienzo se acomoda al golpe más cercano |
| `pitch` | -12 a +12 semitonos |
| `gain` | `auto` lleva el pico al máximo; o -12 a +12 dB |

Para un WAV que no termina justo, con audio de más o de menos, usá el editor (abajo).

**F3** da vuelta el sonido (`FWD` / `REV`), **F2 RESET** vuelve a los valores del comienzo. Siempre se parte del original,
así que rehacerlo no lo gasta. UN/REDO vuelve a lo que había en la pista. Los originales importados se borran al abrir otra
canción o apagar; el loop hecho queda.

**Defrag**: todo lo que se importa se escribe en un solo tramo de la tarjeta. Para las tomas grabadas en una tarjeta muy
usada: F4 SONG, `Defrag takes`. No hace falta parar.

## Ajustar un sample a un loop perfecto (el editor)

En la página SAMPLE de una pista con sonido, tocá **TRACK EDIT otra vez** (o **F2 EDIT** al elegir el WAV).

Lo más rápido: **F1 AUTO**, **PLAY** para escucharlo dando vueltas, **F4 MAKE**.

- **AUTO** busca los golpes, saca el tempo y pone comienzo, final y compases. Si no encuentra pulso (voces, colchones), solo
  saca el silencio de las puntas: poné vos el tempo o el final. **ASSIGN + F1** vuelve al sample entero.
- El original no se toca: lo que ves son marcas, y se puede volver a entrar y corregir.

| control | hace |
|---|---|
| PAN 1, 2 | comienzo, final |
| PAN 3 | compases: 1, 2, 4... |
| PAN 4 | tempo del sample: calcula el final solo |
| PAN 5 | volumen: -12 a +12 dB, y al tope `auto` (el pico al máximo) |
| PAN 6 | unión: cuántos ms del final se funden con el comienzo (0 a 99) |
| PAN 7, F3 | acercar (ASSIGN + F3 aleja) |
| `<<|` `|>>` y rueda | elegir el valor (el que está invertido) y moverlo de a un punto de pantalla. ASSIGN + rueda: fino |
| F2 SEAM / WAVE | la unión de cerca: a la izquierda el final del loop, a la derecha el comienzo. PLAY repite solo ese paso |
| PLAY / STOP | escuchar el loop mientras lo movés (la pista se calla) / parar. Sin nada sonando, STOP para los loops |
| UN/REDO | el valor elegido vuelve al inicial: comienzo a 0, final al final del sample, volumen 0 dB, unión 5 ms, compases como al entrar, y el tempo suelta el final donde estaba antes de fijarlo |
| ASSIGN + UN/REDO | todo como estaba al entrar al editor |
| F4 MAKE | hacerlo. TRACK EDIT o HOME salen sin hacerlo: los cambios quedan (`*`) para MAKE en la página SAMPLE |

En la pantalla, `S` y `E` son comienzo y final en segundos; lo que queda afuera del loop se ve gris, y las rayitas de abajo son
los pulsos: tienen que caer en los golpes. Un `+0` al lado del final avisa que el sample no alcanza y **se completa con silencio**.

- El comienzo **frena en 0** y el final **en el final del sample**. Para pasarte (agregar silencio), seguí girando medio segundo.
- **`=` delante del tempo**: el largo está fijo en ese tempo. Mover el comienzo corre el loop entero, y cambiar los compases
  cambia el largo. Aparece con AUTO o al poner el tempo; se va al mover el final.
- Sabés el tempo pero AUTO no lo encontró: PAN 3 los compases, PAN 4 el tempo, y con PAN 1 llevá el comienzo al primer golpe.
- Se escucha a la velocidad original del sample; ya hecho, sigue el tempo de la canción.
- Hace un clic en la vuelta: subí la unión. Si se come el primer golpe, bajala.

## Afinar la voz (TUNER)

La página muestra la nota que entra y cuánto se va, en cents (abajo, la aguja: el centro es afinado). Con `correct` en
`ON` la entrada se lleva a la nota más cercana de la escala, **y así se escucha en el monitor y se graba**. En la pantalla
principal aparece `tu`.

| fila | qué hace |
|---|---|
| `correct` | `off` (solo afinador) / `ON` |
| `key`, `scale` | tonalidad y escala: `chromatic`, `major`, `minor`, `harm. minor`, `pentatonic`, `minor penta`, `blues` |
| `speed` | cuánto tarda en llegar a la nota: `at once` suena a robot; 20 a 80 ms corrige; más de 150 ms deja el vibrato |
| `amount` | cuánto corrige: 100 % va a la nota, 50 % a mitad de camino |
| `A is` | el La de referencia, 430 a 450 Hz |

Es para una voz o un instrumento de una nota por vez (66 a 1100 Hz): los acordes no se corrigen bien. Lo que no tiene nota
(consonantes, aire, silencio) pasa sin tocar. El monitor llega 9 ms más tarde que sin corregir; la toma queda igual en su
lugar. Si lo cambiás grabando, vale desde la toma siguiente.

## Canciones

F4: abrir, nueva, borrar (hasta 99). Cada una es una carpeta `/LOOPER/SONGnn` con sus tomas en WAV (`T3_012.WAV`: pista
3), que cualquier programa abre. Se guarda sola: tempo, compases, paneos, silencios, el efecto y dos tomas por pista (la
que suena y la de UN/REDO). Los niveles y envíos son los de las perillas.

## Avisos

| aviso | qué pasa |
|---|---|
| `the loops hold beats` | con loops no se cambian los pulsos por compás: vaciá las pistas o abrí una canción nueva |
| `loops too long` | a ese tempo el loop más largo no entra |
| `T3: CPU full, FREEZE` | no alcanza la CPU para tantos efectos en vivo: se apagó el de esa pista. Congelá alguna |
| `T3 insert: no memory` | no queda memoria para otro delay o reverb: ese efecto deja pasar el sonido sin tocar. Congelá uno |
| `card full` | no entra ni un compás más; en `FREE`, con poco lugar, la toma termina sola en lo que entra |
| `T3: card too slow` | la tarjeta no llegó a escribir la toma: se descarta y vuelve el loop anterior |
| `take NOT saved` | la tarjeta falló al guardar |
| `one at a time` | ya se está importando o rehaciendo un sample: esperá a que termine |
| `4 times as fast at most` | el pedazo es demasiado largo para esos compases: más `bars`, o `cut` |
| `T3: other beats` | la toma de UN/REDO se grabó con otra cantidad de pulsos por compás |
