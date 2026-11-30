# Validación de `tascam_dp008ex_firmware.md` y del trabajo Ghidra previo

Fecha: 2026-11-04 · Archivo analizado: `DP008E22.101` (366 624 bytes)

> [!CAUTION]
> **CONCLUSIÓN CENTRAL SUPERADA (2026-11-23).** Este documento concluyó que el
> firmware "no se puede recuperar estáticamente" y que "hace falta un volcado de
> hardware". **Eso es falso.** El cuerpo está ofuscado con una **sustitución de
> bytes** (tabla TEAC fija, la misma del DR-05 / Portacapture X8) y luego
> **comprimido con LZSS**. Ambas capas se han revertido **sin hardware**:
> imágenes en claro + apps decompiladas a C (3730 funciones EX, 3521 DP-008).
> Ver **[`FIRMWARE_FORMAT.md`](FIRMWARE_FORMAT.md)** y los scripts
> `tascam_unpack.py` / `tascam_decompress.py`.
>
> Qué acertó este doc y qué no:
> - ✅ "No es deflate/zlib/gzip/lz4/lzo/lzma" — correcto: es **LZSS** (Okumura).
> - ✅ "`3ABB 3A5A 3AB1` no es un epílogo, es un delimitador de datos" — correcto
>   (y además esos bytes estaban scrambleados).
> - ✅ "El loader no es ColdFire en claro" — correcto **mientras estaba
>   scrambleado**; tras la sustitución sí es ColdFire válido.
> - ❌ "No está cifrado / es LZ sin codificación de entropía" — la capa externa es
>   una **sustitución monoalfabética** (eso explica el chi² enorme, el sesgo hacia
>   0x00/0xFF y el 100 % de bloques de 16 B únicos: una biyección de bytes preserva
>   la unicidad de bloques y sesga el histograma). No era compresión en esa capa.
> - ❌ "Hace falta volcado de hardware" — no; la vía estática funcionó.
> - ❌ Las direcciones `0xFF60xxxx` y la base de flash eran artefactos del
>   scrambling; la base real es **`0xFFE00000`**.

## Resumen

| Afirmación del documento original | Estado | Evidencia |
|---|---|---|
| Header "DP008EX", v1.01, build 22, fecha 2017-01-06 | ✅ Correcto | bytes 0x00–0x0F |
| Campo 0x14 = tamaño del archivo (0x59820) | ✅ Correcto | coincide con el tamaño real |
| Regiones de padding 0xFF en 0xFA–0x101F, 0x2174–0x302F, 0x597C8–0x5981B | ✅ Correcto | escaneo de rachas 0xFF ≥ 64 B |
| Trailer final `78 54 58 3C` ("xTX<") | ✅ Existe | significado desconocido |
| Campo 0x10 (`0x027E7341`) es un checksum aritmético "confirmado" | ❌ No confirmado | ninguna suma probada coincide (ver abajo); un "0,5 % de desviación" no confirma un checksum |
| CPU ColdFire V2 (SCF5249) "confirmada al 100 %" por la tabla de vectores | ❌ No sostenido | ver sección CPU |
| El código en el archivo es ColdFire ejecutable | ❌ Falso | firmas m68k ausentes |
| El cuerpo principal (0x4000→EOF) está cifrado o comprimido | ✅ Muy probable | entropía 7,58–7,66 bits/byte |
| Mapa de memoria: SDRAM 4 MB | ⚠️ Inconsistente | la tabla de hardware dice 8 MB (M12L64164A = 64 Mbit) |
| Componentes de PCB (SCF5249VM140, MX29LV800, M12L64164A) | ⚠️ No verificable aquí | procede de esquemáticos, no del binario |
| Desensamblado Ghidra (`ghidra_disassembly_report.txt`) | ❌ Inválido | 15 instrucciones sin sentido |
| Proyecto `ghidra_project_c` con C decompilado | ❌ Vacío | no existe ninguna salida .c |

## Checksum (campo 0x10 = 0x027E7341)

Sumas probadas, ninguna coincide:

| Rango | Suma de bytes | Suma de words BE |
|---|---|---|
| archivo completo | 0x02B9AB57 | 0x5DE22756 |
| desde 0x20 | 0x02B9A633 | 0x5DE00B4B |
| desde 0x20 sin trailer | 0x02B9A4D3 | 0x5DDF3ABB |
| bytes ≠ 0xFF desde 0x20 | 0x027AA375 | 0x3E4D5BAD |

Conclusión: el algoritmo del campo 0x10 sigue sin identificarse.

## CPU / ISA

El hardware puede llevar un ColdFire (según los esquemáticos), pero **el contenido del archivo no es código ColdFire en claro**:

- Firmas m68k en los 366 KB: `rts` (4E75) = 3, `link` (4E56) = 1, `unlk` (4E5E) = 1, `jsr abs.l` (4EB9) = 4. Un archivo aleatorio del mismo tamaño tendría unas 5,6 de cada una. Código m68k real tendría cientos.
- La "tabla de vectores" contiene direcciones impares (`0xFF600003`, `0xFF6000E1`), algo imposible como destino de código en m68k/ColdFire.
- Los destinos de los vectores (0xFF6000C0…) son el patrón repetido `3A4F FF46 3A58`, no código m68k.
- El bloque 0x1020–0x2174 (entropía 5,39) sí tiene estructura de código con palabras de 16 bits: el epílogo `3ABB 3A5A 3AB1 0000` aparece 42 veces y hay prólogos frecuentes (`10AC`, `3C4E 9000 0000`). No corresponde a la codificación m68k estándar: o es otra ISA o es código ofuscado o transformado.
- 0x3030 contiene de nuevo `003C 7F70` y `…0030`, es decir, el mismo par SSP/PC: probable cabecera de una segunda etapa.

## Entropía por región

| Región | Bits/byte |
|---|---|
| 0x1020–0x2174 | 5,39 |
| 0x3030–0x4000 | 6,77 |
| 0x4000–0x20000 | 7,58 |
| 0x20000–0x597C8 | 7,66 |

Una simple sustitución de bytes no elevaría la entropía por encima de la del código original (~6–6,5). Que la región principal esté en 7,6 indica compresión o cifrado real.

## Consecuencia para la decompilación

Ejecutar el decompilador de Ghidra sobre este archivo produce pseudo-C de bytes mal interpretados, sin valor. Para obtener C con sentido hace falta la **imagen en claro tal como queda en la flash o en la RAM del equipo**.

### Prueba realizada (2026-11-04)

Se importó el archivo sin el header de 32 bytes como ColdFire (`68000:BE:32:Coldfire`) en la base 0xFF600000, con los 15 vectores sembrados como puntos de entrada. Ghidra solo logró crear 1 función (`vec2_handler`, en 0xFF6000C6) y el decompilador devolvió `halt_baddata()` con el aviso "Bad instruction". Los demás vectores no llegan a formar funciones. Esto confirma de forma empírica que los bytes no son ColdFire válido.

### Correcciones a los scripts

- `ghidra_scripts/SeedEntryPoints.java`: leía los vectores desde `getMinAddress()`, que es 0x0 (la SDRAM creada por `TascamSetup`), en lugar de 0xFF600000, y fallaba con `MemoryAccessException`. Además trataba el vector 0 (SSP) como código. Ambos problemas corregidos.
- Nuevo `decompile_dump.sh`: pipeline headless completo (importar → setup → sembrar vectores → analizar → exportar C a `decompiled/`). Probado y funcional.

Vía recomendada: leer la flash MX29LV800 (U5) de una unidad propia con un programador TSOP-48, o volcarla por BDM/JTAG del SCF5249. Con ese volcado, `decompile_dump.sh` genera el C directamente.

---

## Análisis ampliado (2026-11-04) — naturaleza del contenido

### No está cifrado (descartado con pruebas)

| Prueba | Resultado | Lectura |
|---|---|---|
| Chi² del histograma de bytes (cuerpo 0x4000–EOF) | **279 959** | Un cifrador (AES/stream) da ~255 (plano). Valor enorme ⇒ datos muy estructurados, no cifrado. |
| Frecuencia de `0x00` en el cuerpo | **3,7 %** (13 002/350 152) | Lo esperado en flujo cifrado sería 0,39 %. El sesgo hacia `0x00`/`0xFF`/valores redondos descarta cifrado. |
| Índice de coincidencia por periodo 1–16 | **0,00703 constante** | No hay periodo destacado ⇒ no es XOR de clave repetida. |

### Compatible con compresión LZ sin codificación de entropía (hipótesis principal)

| Prueba (cuerpo 0x4000–EOF) | Resultado |
|---|---|
| Bloques de 16 B únicos | 21 884 / 21 884 = **100 % únicos** (0 repeticiones) |
| Bloques de 8 B repetidos | 0,1 % |
| Strings ASCII legibles (menús, "TASCAM", "USB", "REC"…) | **ninguno** en 358 KB |

La ausencia total de repeticiones de 16 B **junto a** un histograma muy sesgado es la firma típica de un **LZ byte-orientado (estilo LZSS, sin Huffman/aritmética)**: el compresor ya eliminó las repeticiones, y los literales conservan el sesgo del fuente. Un cifrador aplanaría el histograma; un bloque de código/datos plano tendría repeticiones. No es prueba definitiva, pero es el modelo que explica todas las observaciones a la vez.

### El propio loader tampoco es ColdFire en claro

Conteo de opcodes ColdFire/m68k por región (rts/rte/link/unlk/jsr/jmp/movem):

| Región | Opcodes ColdFire |
|---|---|
| Loader 0x1020–0x2174 | **0** |
| Etapa 2 0x3030–0x4000 | **0** |
| Archivo completo | 3+9+1+1+4+3+3+1 (ruido estadístico) |

Si en este archivo hubiera código que se ejecuta directamente sobre el ColdFire antes de descomprimir, ahí aparecerían estas instrucciones. No aparecen en ninguna parte.

### La tabla de vectores del doc original es incoherente

| Vector | Valor | Apunta a (file) | Contenido en destino |
|---|---|---|---|
| 1 (Reset) | 0xFF600030 | 0x50 | `FF6000DC` — otro puntero de la misma tabla, no código |
| 4 (Illegal) | 0xFF6000E0 | 0x100 | `FFFFFFFF` — flash borrada |
| 5 (Div0) | 0xFF6000EA | 0x10A | `FFFFFFFF` — flash borrada |

Un vector de reset que apunta dentro de la propia tabla, y handlers que apuntan a flash sin programar, no pueden ser una tabla de vectores ColdFire operativa. La afirmación "ISA confirmada al 100 %" del doc original queda refutada.

## Modelo final

> **SUPERADO:** el "desempaquetador no legible" sí estaba en el archivo (en el
> loader, una vez des scrambleado). Es `FUN_ffe03558` (LZSS). El paquete se ha
> abierto completo estáticamente. Ver `FIRMWARE_FORMAT.md`.

`DP008E22.101` es, con alta probabilidad, un **paquete de actualización empaquetado/comprimido** (contenedor con header TASCAM + "checksum" + trailer `xTX<`), no una imagen de flash ejecutable en claro. El código real está comprimido dentro; el descompresor vive en el bootloader del equipo (en ROM/boot-flash, probablemente **fuera de este archivo**).

**Consecuencia:** este archivo, por sí solo, no se puede decompilar a C con sentido con ninguna ISA en Ghidra, porque lo que Ghidra necesita es la imagen ya desempaquetada. Hay dos caminos para obtenerla:

1. **Volcado del dispositivo** (recomendado): leer la flash U5 o la RAM del SCF5249 por BDM/JTAG tras el arranque → imagen en claro → `./decompile_dump.sh volcado.bin`.
2. **Revertir el desempaquetador**: identificar el algoritmo LZ en el loader. Bloqueado mientras el loader siga en una codificación no identificada; requeriría primero el volcado del punto 1 para ver el loader en claro.

Ambos caminos pasan por conseguir un volcado del hardware. Con él, el pipeline ya está listo y probado.

---

## Ronda 2 (2026-11-04) — intento de recuperar código sin volcado

El usuario indica que no es posible obtener un volcado en claro. Se intentó extraer código directamente del archivo. Resultado: **no hay código nativo recuperable estáticamente en este archivo**, con ninguna ISA. Detalle de todo lo probado:

### Transformaciones de bytes — descartadas

Búsqueda exhaustiva sobre el bloque 0x1020 (candidato a código) puntuando densidad de firmas m68k: identidad, XOR (256 claves), ADD (256 claves), bit-reverse, nibble-swap, byte-swap y combinaciones.

- El único "pico" fue `XOR 0x4E` (score 13). **Falso positivo demostrado**: el bloque tiene 1460 bytes `0x00`; tras XOR 0x4E hay exactamente 1460 bytes `0x4E`, y los 13 "hits" m68k provienen **todos** de bytes `0x00` originales (0x4E es el prefijo de todos los opcodes `4Exx`). Artefacto de los ceros, no una clave.

### Identificación de ISA con Ghidra (cobertura + coherencia de flujo)

Se midió en Ghidra, para 10 arquitecturas, el desensamblado del bloque 0x1020. Métrica discriminante: ramas que caen dentro del bloque (`flowIn`) vs fuera (`flowOut`) — el barrido lineal decodifica cualquier cosa, así que `cover%` no sirve.

| ISA | flowIn | flowOut | Veredicto |
|---|---|---|---|
| MCS96 (Intel 8096) | 220 | 15 | mejor ratio… pero ver abajo |
| M16C/60 (Renesas) | 48 | 3 | buen ratio… pero ver abajo |
| ColdFire | 19 | 0 | muestra ínfima (1,6 % ramas) |
| V850 | 20 | 14 | mixto |
| ARM / MIPS / PowerPC | ~10 | >100 | descartadas |

Al **inspeccionar el desensamblado real** de las dos "ganadoras", ninguna produce código coherente: MCS96 y M16C llenan la salida de `SKIP`/`BRK` (el byte `0x00`, el más frecuente del bloque), y la secuencia repetida `3ABB 3A5A 3AB1` no decodifica como un retorno en ninguna. El buen "ratio de flujo" es otro artefacto de decodificadores CISC little-endian de longitud variable que encuentran ramas relativas cortas por azar.

### La secuencia repetida no es un epílogo — es un delimitador de datos

`3ABB 3A5A 3AB1 0000` aparece 41–42 veces con **espaciado variable** (20, 80, 74, 30, 14, 44, 134, 58… bytes). No es un epílogo de función (sería periódico): es un **delimitador de registros de longitud variable**. La región 0x60 (que el doc llamaba "bootstrap") son filas de tabla con un campo índice decreciente (`73 7A / 7B / 76 / 75`). Ambas regiones son **datos estructurados o bloques empaquetados, no código**.

> Además, una secuencia repetida 42 veces es **incompatible con compresión LZ** (un compresor la habría sustituido por referencias). Por eso el bloque 0x1020, pese a su baja entropía, es datos/tabla sin comprimir, no payload comprimido.

### No es compresión estándar

Se intentó `inflate` raw/zlib/gzip en cada offset y se buscaron magics de LZ4/LZO/LZMA/zlib. Los únicos "éxitos" producen salida repetitiva basura (`9bef079bef07…`) que luego falla, y los magics (gzip @0x4A861, zlib @0x4D13) son los falsos positivos ya catalogados. **No es deflate/zlib/gzip/lz4/lzo/lzma.**

## Conclusión de la ronda 2

> **SUPERADO:** el código nativo sí estaba, oculto tras la sustitución de bytes.
> Aplicando la tabla TEAC (`tascam_unpack.py`) el loader y la etapa 2 son ColdFire
> legible, y el cuerpo se descomprime con LZSS (`tascam_decompress.py`). Las
> transformaciones XOR/ADD/etc. probadas aquí fallaban porque la ofuscación no es
> una clave, sino una **permutación fija de 256 bytes** compartida entre productos
> TEAC. Ver `FIRMWARE_FORMAT.md`.

El archivo no contiene código nativo legible de ninguna arquitectura. Lo que parecía código son tablas y bloques empaquetados de longitud variable. El ejecutable real solo existe en forma empacada/comprimida con un formato propietario cuyo desempaquetador **no está en forma legible dentro de este archivo**. 

Esto **no es un problema de herramienta ni de ajustar la ISA**: no hay más que extraer estáticamente de este `.101`. Decompilar a C desde este archivo, solo, no es alcanzable.

### Opciones que NO requieren volcado de hardware

1. **Cruzar con otras versiones/modelos.** Conseguir otra versión del firmware DP-008EX, o el de modelos hermanos (DP-004/DP-006/DP-008/DP-018), y comparar. Si comparten formato de empaquetado, los diffs entre versiones revelan la estructura de bloques y, a veces, un stub descompresor menos empacado. Vía más realista sin hardware.
2. **Buscar el formato del empaquetador TASCAM/TEAC** (herramienta de actualización oficial, foros de reparación). El trailer `xTX<` y el header podrían estar documentados por la comunidad.
3. **Aceptar el límite** y pasar a documentar el formato del contenedor (header, "checksum", delimitadores, trailer) como entregable, en vez de C.

Si quieres, puedo seguir por la opción 1 (necesito que aportes otro archivo de firmware para diferenciar) o la 2 (búsqueda web del formato).
