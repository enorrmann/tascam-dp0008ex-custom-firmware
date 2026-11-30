# fwkit — toolkit para modificar el firmware del DP-008EX

Herramientas para inspeccionar, parchear (en ensamblador o C) y reempaquetar
el firmware `DP008E22.101` (DP-008EX v1.01 build 22). El formato del archivo
está explicado en `FIRMWARE_FORMAT.md`.

```
fwkit/
  fw.py                     CLI (único punto de entrada)
  fwlib/                    container, LZSS, imagen, ELF, análisis, builder
  include/fw.h              macros para parches en C (FW_REPLACE, MEM32, ...)
  include/dp008ex.h         API conocida del firmware (transporte, repeat, ...)
  include/ghidra.h          tipos de Ghidra para pegar código descompilado
  targets/dp008ex_b22/
    target.toml             firmware base (+ sha256), magic/versión/fecha
    symbols.txt             nombres de direcciones conocidas  ← ampliar
    caves.txt               huecos libres para código nuevo (generado)
patches/
  gapless_repeat/           loop sin cortes (asm)   ← parche real
  examples/c_interval/      ejemplo en C (reimplementa FUN_0000879c)
out/                        .101 generados + build/ (map, report, app parcheada)
```

## Requisitos (Debian 13)

```
sudo apt install binutils-m68k-linux-gnu gcc-m68k-linux-gnu
```
Más `python3` (≥ 3.11) y `gcc` del host (compila `lzss_encode.c` solo).

## Uso rápido

```bash
F=fwkit/fw.py
$F build patches/gapless_repeat -o out/DP008E22_gapless.101   # compilar + aplicar
$F dis 0x6fbc 0x7100                    # desensamblar el firmware original
$F dis -f out/DP008E22_gapless.101 0x56d4 +0x90   # ...o uno parcheado
$F refs 0x2e3c8                          # quién llama/apunta a una dirección
$F diff DP008E22.101 out/DP008E22_gapless.101     # qué cambió, desensamblado
$F info DP008E22.101                     # header + tabla de secciones
$F verify out/X.101                      # verificaciones de seguridad (ver Protecciones)
$F caves --write                         # regenerar la lista de huecos
$F unpack DP008E22.101 work/ ; (editar work/sections/*.bin) ; $F pack work/ out/x.101
```
Las direcciones van en hex (`0x6fbc` o `6fbc`); `+LEN` también es hex.
`build` acepta varios parches juntos: `$F build patches/a patches/b -o out/x.101`.

Cada `build`:
1. ensambla/compila las fuentes del parche,
2. ubica el código (direcciones fijas `.at.ADDR` + el resto en caves),
3. resuelve símbolos (`symbols.txt` + nombres de Ghidra),
4. enlaza con `m68k-linux-gnu-ld` (errores de rango/símbolos cortan el build),
5. comprueba los `[[expect]]` contra el firmware original,
6. recomprime solo las secciones cambiadas, rehace la tabla, alinea a 0x800,
   recalcula sum32 y rescramblea,
7. vuelve a abrir el `.101` generado y comprueba cada sección (round-trip).

## Escribir un parche

Un parche es un directorio con `patch.toml` + fuentes (`.s`, `.S`, `.c`).

```toml
name = "mi_parche"
description = "qué hace"
sources = ["code.s", "extra.c"]       # opcional: por defecto todos los .s/.S/.c

[[expect]]                            # bytes originales que se van a pisar
addr = 0x6fcc
bytes = "4aaa1840 49ea1828 6700012a"
```

### Reglas de ubicación (por nombre de sección)

| Sección | Dónde va |
|---|---|
| `.at.0xADDR` (o `.at.0xADDR.loquesea`) | exactamente en ADDR — hooks, bytes sueltos, entradas de tablas |
| cualquier otra (`.text`, `.rodata`, `.data`, `.bss` …) | en una cave libre, la elige el builder |

Si un `.at.` pisa código que **no** está en una cave y no tiene `[[expect]]`,
el build avisa. Poné siempre `expect`: es lo que evita aplicar un parche
sobre un firmware distinto.

`bsr.w`/`bra.w` llegan a ±32 KB. Si un hook necesita una rutina cercana, ponela
explícitamente en una cave cercana con `.section .at.0xCAVE` (ver
`gapless_repeat`: rutinas en `.at.0x56d4`, cerca de los hooks en 0x6fcc). Si
el rango no alcanza, el linker da *relocation truncated* y el build se
corta: no se genera nada roto.

### Ensamblador (GNU as, sintaxis Motorola con `%`)

```asm
        .section .at.0x707a,"ax"      | hook: pisa 6 bytes
        bsr.w   mi_rutina
        nop

        .text                         | va a una cave
mi_rutina:
        tst.l   ui_repeat_active      | símbolo de symbols.txt
        beq.s   1f
        jsr     FUN_0002e3c8          | nombre de Ghidra: se resuelve solo
1:      rts
```
`.s` se ensambla directo; `.S` pasa por el preprocesador de C (`#include`, `#define`).

### C

```c
#include "dp008ex.h"          /* fw.h + API conocida */

u32 mi_funcion(u32 x) { ... }
FW_REPLACE(0x879c, mi_funcion);      /* jmp mi_funcion en la entrada original */
FW_CALL_AT(0x894a, mi_funcion);      /* cambia un jsr puntual (6 bytes) */
FW_PTR_AT(0x100944, mi_funcion);     /* cambia una entrada de tabla de punteros */
```
Flags: `-mcpu=5249 -Os -ffreestanding -fno-builtin -ffunction-sections …`
(cada función va a su propia sección y el builder las reparte entre caves).

**ABI — importante**
- Argumentos en el stack (32 bit cada uno), resultado en `%d0`,
  `%d0/%d1/%a0/%a1` libres, el resto se preserva. gcc y el firmware coinciden.
- **Punteros devueltos:** el firmware los devuelve en `%d0`; gcc los busca en
  `%a0`. Declarar las funciones del firmware que devuelven punteros como
  `u32` y castear. Las funciones propias pueden devolver lo que sea (gcc
  pone el valor en `%d0` y `%a0`).
- Sin libgcc: no usar `long long`, float ni `/` de 64 bits (el link falla
  con `undefined symbol __muldi3` y similares). La división de 32 bits es nativa.
- Sin libc: no hay `memcpy`/`printf`. Si gcc genera `memcpy` (copias de
  structs), escribí tu propia versión o agregá la del firmware a `symbols.txt`.
  `dbg_printf` (0xbbc0) escribe al log UART.
- `int` en structs se alinea a 2 (igual que el firmware). Para structs del
  firmware usá offsets explícitos (`MEM32(song_ptr + 0x1498)`).

### Pegar código de `decompiled/DP008E22_app.c`

Con `#include "ghidra.h"` compilan los tipos de Ghidra (`undefined4`, `uint`,
`byte`…) y los nombres `FUN_xxxxxxxx`, `DAT_xxxxxxxx`, `s_…_xxxxxxxx` y
`PTR_…_xxxxxxxx` se resuelven a la dirección que llevan en el nombre (solo
hay que declararlos `extern`). Lo que hay que limpiar a mano:
- líneas `*(undefined4 *)(puVar + -4) = 0x…;` (son direcciones de retorno y
  argumentos apilados que Ghidra no supo convertir): borrarlas y escribir
  la llamada con sus argumentos reales (mirar `fw.py dis`);
- accesos parciales `DAT_x._2_1_` → `MEM8(0x… + 2)`;
- llamadas por tabla `(*DAT_001009bc)()` → `extern u32 (*DAT_001009bc)(void);`.

`patches/examples/c_interval` es el ejemplo completo: `FUN_0000879c` copiada
del descompilado, compilada y enlazada en lugar de la original.

**El `.c` descompilado completo no se puede recompilar como firmware.** Son
116 mil líneas de pseudo-C con artefactos de pila, tipos inventados y saltos
que Ghidra no resolvió. El camino viable es el incremental: el firmware
original sigue siendo la base y se reemplazan funciones de a una, en C
limpio, con `FW_REPLACE`. Así se puede reescribir tanto como quieras, y
cada paso se prueba por separado.

## Protecciones (no romper nada de forma definitiva)

`build` y `pack` arman el `.101` en memoria, lo verifican contra el
original y **solo lo escriben si no hay errores**. `fw.py verify X.101` corre
las mismas verificaciones sobre cualquier archivo. Las reglas están en
`targets/dp008ex_b22/safety.toml`.

Por qué importa: el loader de flash y el actualizador son lo que permite
recuperarse de un build malo. El actualizador vive **dentro de la app**:
carga el `.101` en RAM en `0x440000` (`FUN_00061328`), lo valida
(`FUN_0009189c`), lo descramblea y graba la flash (`FUN_000915a0` + driver
AMD `0x91924–0x91e58`). En cada update borra y reescribe el sector 0
(loader) y los sectores de 64 KB que ocupe la imagen. Además, la app llama
en runtime a rutinas del loader en flash (`jsr 0xffe01xxx`).

Errores (impiden escribir el archivo):
- **Contenedor:** magic, largo del header igual al del archivo, archivo de
  hasta 0x100000 bytes (el actualizador rechaza más), versión no menor a la
  original (no admite downgrade), sum32 de header = trailer = calculado.
- **Flash:** `0x0000–0x3840` (vectores, loader, stage-2, tablas) idéntico al
  original; tabla de secciones con las mismas entradas y destinos; stage-2
  intacto; datos LZSS contiguos que descomprimen exacto; relleno 0xFF; imagen
  de hasta `0x60000` (más grande borraría sectores de flash que el firmware
  original nunca escribió).
- **RAM protegida** (`[[protect]]`): entrada de la app y funciones de
  arranque que llaman al loader, actualizador (archivo, CD, segundo
  actualizador, menú), descramble y driver de flash, chequeo de versión,
  tablas y punteros que usa el actualizador. Cualquier byte distinto del
  original es un error. Las caves que caen ahí se descartan.
- **Punteros prohibidos** (`[[no_pointer]]`): ningún valor de 32 bits que
  cambie un parche puede apuntar al buffer de carga del update
  (`0x440000–0x540020`). En `build` el chequeo es exacto: el código del
  parche se desensambla y se revisan sus **operandos** (direcciones absolutas
  e inmediatos), y los datos se revisan palabra por palabra. En `verify` sobre
  un archivo suelto, lo que aparece dentro del código de la app es solo
  advertencia, porque el escaneo crudo de instrucciones da falsos positivos.
  Si un parche usa una de esas direcciones a propósito (por ejemplo, para leer
  buffers), se declara en `patch.toml` con `[[allow_pointer]] value / why`.
- **Tabla de slots de audio** (`[slots]`, `0x100a58`): sus direcciones son
  **palabras de 16 bits** relativas a `0x440000`
  (byte = `0x440000 + 2·(palabra − 0x440000)`, `FUN_00006404`). Cada entrada
  modificada tiene que caer, en bytes, dentro de la ventana de buffers del
  firmware original (`0x440000–0x740000`). La v5 caía en `0x740000–0x8bffff`,
  fuera de los 8 MB de SDRAM, y por eso se colgaba.

- **Funciones prohibidas** (`[[forbidden_call]]`): el código de un parche no
  puede referenciar las funciones de dibujo del LCD (`0x48bb4`, `0x48bd8`,
  `0x48e9c`, `0x89390`). Un diagnóstico que dibujaba en pantalla la dejó
  inusable. Para diagnosticar se usa el log a la SD (`patches/diag_loop`).
- **Registro de estado / interrupciones**: el código de un parche no puede
  tocar `%sr` (ni `stop`, `rte`, `movec`) salvo que `patch.toml` declare
  `allow_sr = "motivo"`. El diagnóstico diag2 enmascaraba interrupciones
  mientras sumaba muestras, y apareció **"FX Rx Failed / Press HOME"** (error 9,
  `FUN_0007d6b0`: el CPU no atendió a tiempo al DSP de audio).
- **Estado del sistema de archivos**: la tarea de disco trabaja con la unidad
  actual (`A:` = canciones) y su carpeta actual (por unidad, sin getcwd). Un
  parche que use archivos tiene que guardar y restaurar la unidad
  (`FUN_0001a190` / `FUN_0001a660`) y no hacer `chdir` en `A:`. La diag4 dejó
  `C:` seleccionada y al conectar USB salió `FileErr: 0c05ff` (comando 5 de
  canción falló). El firmware solo crea archivos (modo `0x102`) en la carpeta
  actual de la unidad de canciones; en `C:` (FAT/UTILITY) solo lee.
- Regla general para código en tareas o callbacks: trabajo pesado solo en el
  tick de UI y con interrupciones habilitadas; en callbacks, solo contadores.
- Los operandos se toman de la **codificación** de cada instrucción (palabras
  de extensión), no del texto de objdump, que imprime las direcciones
  absolutas sin `0x`.

Advertencias:
- Valores que parecen punteros a RAM por encima de BSS/pila, fuera de las
  secciones cargadas, de los buffers del firmware y de `free_verified`
  (posibles buffers nuevos: verificar en el equipo). Hay falsos positivos
  (bytes de instrucciones).
- Imagen no alineada a 0x800 (el actualizador no lo exige; la v1 no lo estaba).

Cuando una zona de RAM se pruebe libre en el equipo, agregala a
`free_verified`. Cuando se pruebe en uso, a `[[no_pointer]]` con la fecha.

Probado: el original y la v4 pasan. Un parche que pisa `FUN_000915a0`, un
puntero a `0x450000`, la v5, un byte cambiado en el loader y una app agrandada
con datos aleatorios son **rechazados sin escribir archivo**.

## Diagnóstico en el equipo (`patches/diag_loop`)

Se compila junto con otro parche: `fw.py build patches/gapless_repeat patches/diag_loop -o out/X.101`.
Mientras el loop nativo está armado, guarda eventos en RAM: armado, precarga
terminada, re-lectura de IN, vueltas, cambios de flags y muestras
periódicas, con la suma de muestras en la caché y en el ring. Al desarmar
(STOP), la tarea de disco escribe `\LOOPDIAG.BIN` en la raíz de la tarjeta,
con la misma secuencia que usa el firmware para `SNG_LIST` (vía un
subtipo libre del mensaje tipo 8 de la tarea de disco). Se copia por USB y
se decodifica con `fwkit/tools/loopdiag.py LOOPDIAG.BIN`. También vuelca la
tabla de slots del servidor y el registro de slots de la tarea de disco.

## Caves (espacio para código nuevo)

`fw.py caves` busca funciones a las que nada referencia: ni llamadas,
saltos o `lea/pea` relativos al PC, ni punteros de 32 bits a su entrada en
ninguna sección. Resultado actual: 78 funciones muertas, unos 10,9 KB.
Cada línea de `caves.txt` es `inicio fin # nota`. Si desconfiás de una,
borrala. La de 0x56d4 ya se probó en el equipo (parche gapless).

Con varios parches, el builder los ubica **en el orden de la línea de comandos**,
cada uno con sus `prefer_caves` primero: un parche queda en las mismas
direcciones que si se compilara solo (gapless v6 sigue idéntico byte a byte
a la release cuando se le suma otro parche).

El builder une caves contiguas. Un parche puede pedir caves concretas con
`prefer_caves = [0x954b0]` en `patch.toml`. Las más seguras son las de
0x953ec–0x95620: funciones de libgcc (float) que se enlazaron pero nadie usa.
`fw.py caves` descarta las funciones que tocan registros de periféricos,
`%sr`/`%vbr` o `rte` (podrían ser ISRs instaladas en runtime).

Límite de la heurística: no detecta funciones a las que se llega por
direcciones calculadas en runtime (por ejemplo base + offset de 16 bits).
Por eso conviene probar en el equipo cada cave nueva que se use.

### Extensión de la app (`app_ext`, RAM después de la app)

La RAM entre el final de la app (`0x9580e`) y la sección de datos (`0x100000`),
unos 425 KB, no la usa nada que se vea en el firmware: el BSS es
`0x105250–0x4009b9` (tabla de ceros del loader en flash `0xffe0381c`), la
pila/heap `0x4009bc–0x4109c0` (SSP puesto por el stage-2) y ningún código la
direcciona. El loader descomprime cada sección por su tamaño **comprimido** (la
tabla no guarda el tamaño de salida), así que una sección de la app más larga
simplemente se descomprime más lejos.

El builder puede agrandar la sección de la app hacia esa zona
(`app_ext = [0x95810, 0x100000]` en `target.toml`):
- secciones `.ext*` → extensión, en orden; `.ext.last*` al final (marcador);
- `ext = true` en `patch.toml` → todo el código movible del parche va a la
  extensión, salvo las secciones `.cave*`, que siguen yendo a caves.
`safety` acepta que crezca **solo** la sección de la app y solo hasta el
límite de `app_ext`, y avisa mientras esa RAM no esté en `free_verified`. El
límite real es la flash: la imagen no puede pasar de `0x60000` (quedan unos
25 KB comprimidos).

**Sin verificar en el equipo** → `patches/ext_probe`: carga en la extensión un
patrón de 96 KB y un marcador final, y en cada tick (lazo de 30 ms, hook
`0xa0fc`) relee el patrón y saca checksums por bloque de 4 KB del resto hasta
`0x100000`. Es de solo lectura. Los hooks están en la cave de `0x56d4` (ya
probada) y solo llaman a la extensión si el marcador final está bien cargado.
Después de cada PLAY → STOP (como mucho cada ~20 s) escribe `\EXTPROBE.TXT`
en la raíz de la tarjeta. Si sale `RESULT: CLEAN so far` tras un buen rato
de uso (reproducir, grabar, menús, import, USB), se agrega el rango a
`free_verified` y el código nuevo pasa a la extensión en vez de las caves.

## Firmware "from scratch"

Done in `from_scratch/` (see the "Custom kernel" section at the end): the
stock app is NOT replaced, because the updater (UPDATE MODE) lives inside it
and a non-booting app would leave no way to update without BDM or a flash
programmer. Instead a single 8-byte hook (`FUN_0003314c`) starts the kernel
when no key is held at power-on, and the stock firmware stays complete.

## Encontrar cosas

- strings: `plaintext/EX_app_strings.txt`; dirección en la app:
  `grep -obUaP 'texto' plaintext/EX_sections/sec_00002000.bin` (+0x2000)
- quién usa una string o función: `fw.py refs ADDR`
- leer el C: `decompiled/DP008E22_app.c` (buscar `/* ---- 0000xxxx ---- */`)
- ver el código real: `fw.py dis ADDR END` (anota los nombres de `symbols.txt`)
- cada dirección que identifiques, agregala a `symbols.txt` (y el prototipo
  a `include/dp008ex.h`)

## Parches incluidos

### Versión actual: gapless v8 + preview ✅ (probada en el equipo, 2026-11-24)

**Release:** `release/DP008E22_gapless_v8_preview.101`
(sha256 `7cbf40c7fd1734f728abb8e65df5351166471c10e05eb92bcf78526d2ecf7d21`),
fuentes congeladas en `release/src_gapless_v8_preview/` (se reconstruye
idéntica). Loop de 8 s con 8 pistas, sin saltos; preview de WAV en IMPORT.

**gapless v8** (la v6 fallaba con 6+ pistas en loops largos):
1. *Relectura al volver al IN:* el firmware ponía `srv_loop_start` = IN, así
   que releía lo que ya estaba en la caché y el DSP no salía de la caché hasta
   que terminaba (con 6 pistas: 1,17 s > 1,11 s de caché → salto a ~1 s).
   Ahora `srv_loop_start = IN + caché − 0x800` (el margen es mayor que una
   transferencia al DSP, ≤ 1837 frames).
2. *Ring:* la v5c–v7 había partido el ring de 3,34 s en 2,23 s + caché. Con 8
   pistas un bloque de 1,11 s tarda ~1,0–1,15 s en leerse: con 2 bloques de
   ring no hay margen. La v8 vuelve al ring original (3 bloques).
3. *Caché de 2,23 s* (slot 11) en bytes `0x680000–0x800000`: buffer de
   grabación (no se graba con el loop armado; la caché se recarga al armar) +
   parte alta de la SDRAM. Ninguna referencia del firmware a esa zona y el
   probe no vio escrituras (`patches/ext_probe` v2).
4. *Cola de lecturas:* la tarea de disco acepta como máximo 2 lecturas
   anticipadas pendientes (`FUN_00014118`, contador `0x300639`); una tercera
   se **rechaza y el contador se pone en 0** con lecturas en curso → la cola se
   descontrola (saltos, servidor trabado, cuelgue al STOP). `rq_gate`
   (hook `0x30c54`) nunca manda más de 2 y, con el loop armado, nada después
   del OUT. `rr_return` reemplaza `FUN_00030ed0`: el primer bloque por locate
   (~1 s) y el resto en cola.
El código nuevo (`stream.c`) va en la extensión de la app; lo de la v6 sigue
en la cave de libgcc. Diagnóstico usado: `patches/diag_stream` (tiempos de
lectura, `\LOOPDIAG.TXT`).

### `gapless_repeat` — loop sin cortes, de cualquier largo ✅ (v6, probado en el equipo)

**Release:** `release/DP008E22_gapless_v6.101`
(sha256 `17fc7c4b41488b675e0b5520cd3351ab9d497e072972d7b36c6d58ce01fb4970`,
en `release/SHA256SUMS`). Se reconstruye byte a byte con
`fwkit/fw.py build patches/gapless_repeat -o out/X.101`.

Probado en el equipo (2026-11-24): loops de 2, 3 y 4 s, y largos, sin cortes
desde la primera vuelta.

Qué hace:
1. **Repeat Int desde 0,0 s** (antes el mínimo era 1,0 s): `ui_set_interval`
   y el jog (`0x87bb`, `0x882f`, `0x8845`).
2. **Usa el loop nativo del servidor de disco** cuando Int = 0
   (`tp_repeat_set` = `FUN_0002e3c8`): precarga IN y vuelve al inicio sin
   parar. El firmware original lo tiene pero la interfaz nunca lo usa: hacía
   STOP → LOCATE → PLAY en cada vuelta, y de ahí el silencio.
   - PLAY y REPEAT arman el loop antes de reproducir, si se arranca en IN o
     fuera del loop (`play_wrap` en la tabla `0x100944`, `play_wrap_force` en
     `0x894a`).
   - PLAY en medio del loop: respeta la posición y arma el loop al llegar a
     OUT (hook B en `0x707a`).
   - Con el loop armado se desactiva la lógica de fin de loop de la interfaz,
     y el loop se desarma con STOP, al apagar repeat o con Int ≠ 0 (hook A en
     `0x6fcc`).
3. **Sin lectura anticipada en loops que entran en la caché** (hook al final
   de `srv_repeat_set`, `0x324ae`): `srv_read_trigger = 0xffffffff`.
4. **Caché del loop separada del ring de reproducción:** el slot 9 se parte
   en ring de 2,23 s (palabras `0x440000–0x4fffff`) y slot 11 como caché de
   1,11 s (palabras `0x500000–0x55ffff`). `FUN_0003176c` usa el slot 11 como
   caché (`0x31788`).
5. **Corrige un bug del firmware en el descriptor del DSP** (`FUN_00031298`,
   hook `0x313ba` → `dsp_slot_fix`). El inicio del slot se pasaba tal cual
   al DSP; ahora se convierte como lo hace el propio firmware para el buffer
   de grabación (`FUN_000310fc`): `inicio_DSP = inicio_ring + (inicio_slot −
   inicio_ring) · b35`. Para el ring principal es la identidad, así que la
   reproducción normal no cambia.

Comportamiento:
- Con el loop armado, el firmware rechaza locate y grabación. Para usar
  FF/REW/marcas, primero STOP: el loop se desarma.
- El colchón de lectura anticipada del disco en reproducción normal es de
  2,23 s (antes 3,34 s). No se notaron cortes en las pruebas.

#### Historial (de cada versión fallida aprendimos algo)

| Versión | Qué cambiaba | Resultado en el equipo | Lección |
|---|---|---|---|
| v1 | arma el loop en OUT (suspender → armar → reanudar) | OK, con corte en la 1ª vuelta | el loop nativo funciona |
| v2 | arma con el transporte parado, al apretar PLAY | 1ª vuelta OK, en OUT salta | ver v4 |
| v3 | arma apenas arranca, ya reproduciendo | igual que v2 | no era el momento del armado |
| v4 | v2 + sin lectura anticipada si el loop entra en la caché | 2–3 s perfecto; 4 s con desfase | la lectura anticipada pisaba la caché; el límite era el tamaño del ring (3,34 s) |
| v5 | caché propia (slot 11) en palabras `0x5c0000+` | **cuelgue** | la tabla de slots está en palabras: caía en bytes `0x740000–0x8bffff`, fuera de la SDRAM |
| v5b | slot 11 sobre el buffer de grabación | primer ~1 s en silencio | (en ese momento lo atribuí al DMA: era falso; ver v6) |
| v5c | slot 9 partido en ring + caché | primer ~0,6 s en silencio | el log del equipo mostró caché correcta y DSP leyendo otra dirección |
| **v6** | conversión de dirección para el DSP | **perfecto** | bug del firmware en `FUN_00031298` |

Las fuentes y los `.101` de v2 a v5c están en `patches/gapless_repeat/attic/`.
La v1 (armada a mano) quedó en `patched/DP008E22.101` y su receta en
`tascam_patch_repeat.py`.

### `wav_preview` — escuchar el WAV antes de importarlo (⚠ sin probar en el equipo)

`fwkit/fw.py build patches/gapless_repeat patches/wav_preview -o out/DP008E22_gapless_v6_preview.101`
(gapless queda igual que la v6; el preview solo agrega código).

En IMPORT TRACK, en la lista de archivos (BACK / NEXT), **F3** reproduce el
archivo seleccionado y la etiqueta pasa de ▶ (ícono `0xa9`) a STOP (`0xcc`).
F3 otra vez, STOP, BACK, NEXT, HOME o mover el cursor lo paran. Al terminar
el archivo se para solo. Después vuelve la canción a la posición que tenía.

Cómo funciona: reutiliza el **motor del reproductor de CD** que sigue en la app
(transporte cmd `0x12` → servidor cmd `0x1b`, modo `0x600`, ring estéreo
intercalado en el slot 8, rama `0x600` del descriptor del DSP en
`FUN_00031298`). La "fuente" del CD es una tabla de punteros
(`0x100684` largo, `0x100688` inicio, `0x100690` abrir+leer, `0x100694` leer
más) y la lectura la hace la tarea de disco (mensaje tipo 8). Mientras hay
preview, esos punteros sirven el WAV: la tarea de disco lee `\WAVE\<archivo>`
con las mismas funciones que usa el import (`FUN_000105a8`, `FUN_000104b4`,
`FUN_00010488`) directo al ring, sin tocar los bytes de las muestras (WAV
estéreo de 16 bits = mismo formato que CD-DA; mono se duplica a L y R) y
siempre restaura la unidad actual. La lista de import solo ofrece WAV de
44,1 kHz / 16 bits, mono o estéreo (`FUN_0001677c`).

Hooks: teclas `0x64b38`, jog `0x64b52`, mensajes `0x64bae`, lista dibujada
`0x645f8`, tick `0x710c` (todas las órdenes al transporte salen de ahí, en
secuencia), punteros `0x10066c` y `0x100684–0x100694`. La etiqueta de F3 se
dibuja con la misma secuencia que las teclas del firmware (`FUN_0007e0f4`:
fuente `0xb` + `FUN_0008950c`), solo desde la tarea de UI y con la lista en
pantalla; el tick pide el redibujo con un mensaje de UI propio (`0x5a`).
**No se combina con `diag_loop`** (los dos usan `0x710c` y `0x10066c`).

Prueba 1 en el equipo (2026-11-24): el ▶ aparece, pero F3 no hacía nada y al
mover la rueda desaparecía. Causa: el modo normal parado es `0x0000` (como
asume `gl_arm` en gapless), no `0x200`; el tick rechazaba el pedido. Corregido
(se rechazan solo los modos `0x100` loop, `0x500` punch y `0x600` CD), y la
etiqueta se redibuja después de cada movimiento de la rueda. Se agregó un log
en RAM que se escribe en `\PVDIAG.TXT` al salir de la lista (BACK / NEXT /
HOME): ticks, teclas, pedidos, estados, comandos al servidor y lectura del
archivo.

Prueba 2 (2026-11-24, versión con probe): **suena, pero con ruido**; después de
NEXT, `FileErr: 240300` (proceso 0x24 Import Exec, mensaje de disco 3 =
import). Causa del FileErr: el import abre el WAV por nombre en la carpeta
actual de C: (`FUN_000104b4`, la deja en `\WAVE` el escaneo de la lista) y
el log `PVDIAG.TXT`, escrito justo al apretar NEXT, hacía `chdir "\"`. El
reporte del probe hacía lo mismo tras el PLAY → STOP del preview. Corregido:
`PVDIAG.TXT` se escribe en la carpeta actual (`\WAVE`, el escaneo ignora lo
que no es RIFF/WAVE) y el probe no escribe con una pantalla de IMPORT/EXPORT
abierta. **Regla:** un parche nunca cambia la carpeta actual de C: mientras
haya un flujo de archivos en curso.
Ruido: se asume orden de bytes invertido (el ring del modo CD espera muestras
big-endian); las muestras se invierten por defecto y **F4** alterna la
inversión durante el preview (se nota en ~3 s, lo que tarda en renovarse el
ring), para comparar A/B. El código del log va en la extensión de la app
(`.ext.pvdiag.*`): las caves ya no alcanzan.

Pruebas 4–6: el import ya funciona (la causa del FileErr era escribir el
log al apretar NEXT: la tarea de disco quedaba a mitad de una escritura FAT
cuando Import Exec usa la FAT directo desde la UI). Sonido: con bytes
invertidos "como radio", sin invertir ruido; con un tono de prueba de 441 Hz,
sin invertir sonaba más grave y con ruido. Causa: **segundo bug del firmware
en `FUN_00031298`**, rama `0x600`: el paso del DSP por muestra es
`b35 × b34` = 2 bytes, pero el ring del CD es estéreo intercalado (4 bytes por
frame); el DSP leía L,R,L,R como muestras seguidas (una octava abajo y
desincronizado). Hook `0x313f6`: `move.l %d7,%d0` (`unit` = canales) → paso
4. Solo afecta al modo `0x600`. Las muestras van tal cual las guarda el WAV
(little-endian), igual que el import (que no convierte nada).

Sin verificar en el equipo (primera prueba con el volumen bajo):
- que el DSP saque audio en modo `0x600` en el DP-008EX (el CD player no tiene
  menú en este modelo; el descriptor lo trata como 2 canales intercalados,
  posiblemente por los canales 1–2 del mezclador);
- orden de bytes: se asume que el ring espera el mismo orden que el archivo
  (el import copia las muestras del WAV sin convertir);
- que el tick `0x710c` corra con el menú abierto (si no, F3 no arranca nada).

## Hallazgos del firmware (referencia)

Los nombres y direcciones están en `fwkit/targets/dp008ex_b22/symbols.txt`.

**Buffers de audio**
- Tabla de slots del servidor en `0x100a58`, 13 × `{unit, start, end, size}`.
  Se registra en la tarea de disco al arrancar el servidor (`FUN_00031708` →
  `FUN_00006a54`, registro en `0x205490`, 13 × 20 B, con `frames = size/unit`).
- **Lado disco:** `start/end/size` son **palabras de 16 bits** relativas a
  `0x440000`, con byte = `0x440000 + 2·(w − 0x440000)` y layout plano por pista
  (`FUN_00006404`, modo `DAT_0020548c = 0`).
- **Lado DSP:** el descriptor (`0x2ebd54…`, armado en `FUN_00031298`) usa
  direcciones en unidades de `b35` (`0x100b35`, vale 2, o sea bytes):
  `start`, `cur = start + (pos % frames)·b35`, `end`, `stride = frames·b35`.
  Solo coincide con el lado disco si se convierte (ver v6).
- Configuración con < 24 pistas (`FUN_0003176c`): ring principal = slot 9,
  grabación = slot 10, caché del loop = slot 9 (original) o 11 (v6), jog =
  slot 6. Las pistas son 8 (`0x2ebcb8`) y el bloque de lectura anticipada es
  `0x100a54`.
- Lectura anticipada: cuando `srv_position >= srv_read_trigger (0x2ebc88)`,
  se pide un bloque en `srv_read_next (0x2ebc90)`.
- Loop nativo: precarga de IN con el comando de disco 3 (`FUN_000141ac`);
  "Need to return" / "Repeat Returned" en `FUN_00031878`; re-lectura de IN
  en el ring en cada vuelta para loops largos (`FUN_00030ed0` → callback
  `FUN_00030b30`).

**Sistema de archivos**
- `A:` = área de canciones (filesystem crudo de TASCAM, no se ve por USB),
  driver con vtable `0x1007b8`: `open` = `FUN_0001d598`, donde `0x100` = crear.
- `C:` = FAT visible (BACKUP, UTILITY, WAVE), driver con vtable `0x1008a0`:
  `open` (`FUN_00021384`) **solo abre archivos existentes**; crear es
  `FUN_0001b1ec(nombre, attr)` → `FUN_000213c0`.
- `D:` = CD (IMAGE/TRACK).
- VFS: `FUN_0001a660` selecciona unidad, `FUN_0001a190` devuelve el nombre de
  la actual, `FUN_0001aea8` hace chdir (un componente), `FUN_0001b0a0`
  escribe, `FUN_0001b054` lee, `FUN_0001b0ec` cierra, `FUN_0001b29c` hace
  sync. Cada unidad tiene su carpeta actual y no hay getcwd.
- Las funciones de archivo de la interfaz seleccionan `C:` y después dejan
  `A:`. La tarea de disco trabaja en la unidad y carpeta actuales: un parche
  **no puede dejarlas cambiadas** (la diag4 lo hizo y apareció `FileErr:
  0c05ff`).

**Actualizador y errores**
- El actualizador está dentro de la app: carga el `.101` en RAM en
  `0x440000` (≤ 1 MB), valida (magic, largo, versión ≥ instalada, sum32) y
  graba la flash con el driver AMD (`0x91444–0x91e58`). Reescribe siempre el
  sector del loader.
- `FUN_0007d6b0(n)` muestra un error grave con "Press HOME": por ejemplo,
  9 = "FX Rx Failed", cuando el CPU no atiende a tiempo al DSP (lo provocó
  enmascarar interrupciones).
- `FileErr: XXYYYY` es el error 0x48, donde `YYYY` = (comando << 8) |
  resultado del último comando síncrono al servidor de archivos
  (`DAT_0022380c`).
- Mensajes emergentes `FUN_0007d570(id)`: los ids mayores que 5 indexan la
  tabla `0x104f1c` (por ejemplo, 8 = "I/O Too Short").

## Custom kernel (`from_scratch/`)

FreeRTOS + FatFs + own drivers, dual boot with the stock firmware (no key
held = kernel, any key = stock). See `from_scratch/README.md` and
`from_scratch/ARCHITECTURE.md`.

fwkit changes made for it:

- `.ext.payload*` sections: an opaque blob in the app extension, excluded
  from the pointer scan (code that only runs once the stock firmware is
  gone). `fw.py verify` on a standalone `.101` still prints raw-scan warnings
  for that blob; they are expected.
- `allow_sr` is checked per patch: every SR/`movec` instruction must belong
  to a patch that declares it (before, combining patches required all of
  them to declare it).
- `max_image` raised to `0xFFFE0`: measured on the unit (2026-11-25, kernel
  read-only probe), flash 0x60000-0xFFFFF was blank and the chip is 1 MB
  (0xFFF00000 mirrors 0xFFE00000). The updater accepts files up to 1 MB
  (`FUN_00061328`) and programs whole 64 KB sectors (table `0x91a5c`).

Findings: the stock UPDATE MODE lives in the app (`FUN_0000a670`), not in the
flash loader; the DP-008EX has no ATA device (the SD card is native SD on the
flash media interface, stock driver in SRAM `0xa001d530`); USB is an external
card-reader bridge switched with GPIO1 bits 6/7.
