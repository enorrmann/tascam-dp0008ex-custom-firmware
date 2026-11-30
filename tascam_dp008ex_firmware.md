# TASCAM DP-008EX Firmware Analysis

> [!CAUTION]
> **DOCUMENTO SUPERADO — varias afirmaciones son incorrectas.** El firmware ya se
> ha recuperado completo (sin hardware). La fuente autorizada es
> **[`FIRMWARE_FORMAT.md`](FIRMWARE_FORMAT.md)**. Correcciones principales:
> - La base de flash es **`0xFFE00000`**, no `0xFF600000` (los bytes scrambleados
>   dieron la pista falsa). Todas las direcciones `0xFF60xxxx` de este doc deben
>   leerse `0xFFE0xxxx`.
> - El cuerpo **sí está ofuscado**: una **sustitución de bytes** (tabla TEAC fija)
>   seguida de **compresión LZSS**. Ambas capas ya están revertidas.
> - El campo 0x10 es **`sum32 = suma(image[:-4]) mod 2³²`** (coincide exacto), no un
>   checksum "confirmado por 0,5 % de desviación".
> - El trailer `xTX<` es el **sum32 scrambleado**, no una firma.
> - La fecha es **año(u16)+mes(u8)+día(u8)**, no un campo de 4 bytes.
> - La SDRAM es de **8 MB**, no 4 MB.
> - La ISA ColdFire V2 es correcta, pero se confirma con la imagen **ya
>   des scrambleada** y la decompilación (3730 funciones), no con los vectores
>   scrambleados. La tabla de vectores "al 100 %" de §8 se basaba en bytes
>   ofuscados y sus direcciones eran inválidas.

> Archivo: `DP008E22.101` (extraído de `DP-008EX_v101.zip`)  
> Tamaño: **366,624 bytes** (358 KB)  
> Fecha de compilación: **2017-01-06**

---

## 1. Identificación del archivo

| Campo | Valor |
|-------|-------|
| Nombre | `DP008E22.101` |
| Tipo (`file`) | `data` (binario propietario) |
| Magic string | `DP008EX` (ASCII, offset 0x00) |
| Versión firmware | v1.01 (byte 0x09 = 0x65 = 101 decimal) |
| Build/variante | 22 (bytes 0x0A-0x0B = `00 16`) |
| Fecha | 2017-01-06 (bytes 0x0C-0x0F: `07 E1 01 06`) |
| Tamaño en header | `0x00059820` = 366,624 bytes ✅ coincide con tamaño real |

> [!NOTE]
> El nombre del archivo sigue el patrón `DP008E` + `22` (build) + `.101` (versión). El ZIP se llama `DP-008EX_v101.zip`, confirmando que es el firmware versión 1.01 del grabador multipista TASCAM DP-008EX.

---

## 2. Estructura general del binario

```
Offset      Tamaño    Descripción
─────────────────────────────────────────────────────────────
0x000000    0x020     Header propietario TASCAM (32 bytes)
0x000020    0x040     Tabla de vectores / jump table (64 bytes)
0x000060    0x098     Código bootstrap / tabla secundaria (152 bytes)
0x000100    0xF20     Padding 0xFF (flash erased = 3,872 bytes)
0x001000    0x018     Inicio de sección de código (con padding 0xFF al inicio)
0x001020    ~0x1200   Sección de código principal (ISA por identificar)
0x001D00    ~0x100    Sección de ceros (BSS / datos inicializados en cero)
0x002000    ~0x200    Sección mixta (zeros + código)
0x002200    ~0xE00    Padding 0xFF
0x003000    continúa  Sección de código/datos (grandes bloques de contenido)
0x004000    →EOF      Datos de alta entropía (posiblemente cifrado o comprimido)
```

> [!IMPORTANT]
> Los bloques de `0xFF` continuos son el patrón típico de **flash NOR no programada** (erased state). Esto confirma que el archivo es un volcado de imagen de flash que se escribe directamente en la memoria del dispositivo.

---

## 3. Header detallado (primeros 32 bytes)

```
Offset  Bytes                   Interpretación
──────────────────────────────────────────────────────────
0x00    44 50 30 30 38 45 58 00  Magic: "DP008EX\0"
0x08    00 65                    Versión: 0x0065 → v1.01 (decimal 101)
0x0A    00 16                    Sub-versión / build: 22
0x0C    07 E1 01 06              Fecha: año=0x07E1=2017, mes=01, día=06
0x10    02 7E 73 41              sum32 = suma(image[:-4]) mod 2^32 (0x027E7341) ✅ exacto
0x14    00 05 98 20              Tamaño total del archivo: 366,624 bytes
0x18    00 00 00 00              Reservado / padding
0x1C    00 00 00 00              Reservado / padding
```

---

## 4. Tabla de vectores (0x0020 – 0x005F)

Contiene **16 entradas de 4 bytes** con el patrón `0xFF60XXXX`:

```
Offset   Valor         Posible interpretación
──────────────────────────────────────────────────────────
0x0020   0x003C7F70   Entrada 0: posible checksum/base address
0x0024   0xFF600030   Vector 1 → función en 0xFF600030
0x0028   0xFF6000C6   Vector 2 → función en 0xFF6000C6
0x002C   0xFF6000CE   Vector 3 → función en 0xFF6000CE
0x0030   0xFF6000E0   Vector 4 → función en 0xFF6000E0
0x0034   0xFF6000EA   Vector 5 → función en 0xFF6000EA
0x0038   0xFF6000DC   Vector 6 → función en 0xFF6000DC (repetido)
0x003C   0xFF6000DC   Vector 7 → función en 0xFF6000DC
...
0x005C   0xFF60002C   Vector 15
```

> [!NOTE]
> La dirección base `0xFF60xxxx` es consistente con microcontroladores **Renesas** donde la ROM interna se mapea en el rango superior del espacio de direcciones (`0xFF000000+`). Esto aplica particularmente a las familias **R8C, M16C, RX100/RX200** o chips similares. Los vectores de interrupción en estos MCUs se colocan al final del espacio de flash.

---

## 5. Sección de código bootstrap (0x0060 – 0x00F8)

Contiene patrones de instrucciones diferentes a la tabla anterior. Se observan dos sub-patrones:

**Sub-sección A (0x0060 – 0x008F):** opcodes más variados
```
10 ac c0 00 00 18 3a 51 73 7a ...
```

**Sub-sección B (0x00C0 – 0x00F7):** patrón altamente repetitivo
```
3a 4f | ff 46 | 3a 58  (se repite ~12 veces)
```
Posiblemente un **NOP sled** o tabla de vectores de baja prioridad todos apuntando al mismo handler.

---

## 6. Análisis de entropía por sección

| Región | Entropía (bits/byte) | Interpretación |
|--------|---------------------|----------------|
| Header 0x00–0x20 | 3.59 | Datos estructurados (baja aleatoriedad) |
| Tabla 0x20–0x60 | 2.99 | Tabla de punteros (patrón repetitivo) |
| Bootstrap 0x60–0x100 | 4.18 | Código con patrones |
| Código 0x1020–0x2000 | 5.52 | Código de máquina |
| Datos 0x4000–0x8000 | 7.17 | Alta entropía |
| Datos 0x8000–0x10000 | 7.58 | **Muy alta entropía** |
| Datos 0x10000–0x20000 | 7.56 | **Muy alta entropía** |
| Datos 0x20000–0x40000 | 7.66 | **Máxima entropía** |
| Datos 0x40000–EOF | 7.64 | **Máxima entropía** |

> [!WARNING]
> La entropía de 7.5–7.7 bits/byte en la mayor parte del archivo es **sospechosamente alta**. Para código de máquina normal se esperaría 6–7 bits/byte. Esto sugiere que la mayor parte del firmware está **cifrado o comprimido** con un algoritmo desconocido. El bootloader (secciones de baja entropía) se encarga probablemente de descifrar/descomprimir el resto en RAM.

---

## 7. Falsos positivos de formatos embebidos

Se detectaron patrones que parecen formatos conocidos pero son **falsos positivos**:

| Patrón | Offset | Resultado |
|--------|--------|-----------|
| `1F 8B` (gzip magic) | 0x4A861 | ❌ Falso positivo (byte anterior = `DE`, no es un gzip válido) |
| `PK` (zip magic) | múltiples | ❌ Solo coincide en 2 bytes; sin `PK\x03\x04` (local header) real |
| `S0` (Motorola S-Record) | 0x3F2B | ❌ Por verificar |
| `:` (Intel HEX) | 0x0066 | ❌ Falso positivo (es parte de código) |

---

## 8. Arquitectura del Procesador Confirmada: NXP/Freescale ColdFire V2 (Familia SCF5249 / SCF5250)

> [!IMPORTANT]
> La arquitectura del procesador principal es **Freescale/NXP ColdFire Version 2 (MCF5249 / SCF5250)**.
> **Nota de corrección:** esto se confirma con la imagen **ya des scrambleada** y la
> decompilación (3730 funciones C), no con la tabla de vectores de este archivo tal
> cual. Los bytes originales están ofuscados (sustitución TEAC), por lo que la
> "tabla de vectores al 100 %" de abajo, leída sobre los bytes scrambleados, daba
> direcciones inválidas (impares, reset apuntando dentro de la tabla). Tras aplicar
> la tabla de sustitución, los vectores son válidos y apuntan a `0xFFE0xxxx`.
> La familia ColdFire V2 es una arquitectura RISC de 32 bits derivada del Motorola 68000, optimizada específicamente para procesamiento y compresión de audio digital (incluye la unidad eMAC para DSP).

### Evidencia Clave: Tabla de Vectores de Excepción Motorola 68000 / ColdFire (Offset 0x0020)
Al interpretar los primeros 64 bytes después del header (offset `0x0020`), la estructura coincide **al 100% con la especificación de la tabla de vectores ColdFire/m68k**:

| Vector # | Offset archivo | Valor uint32 (Big-Endian) | Función en ColdFire / M68K | Interpretación en DP-008EX |
|:--------:|:--------------:|:-------------------------:|:--------------------------:|:--------------------------:|
| **0** | `0x0020` | `0x003C7F70` | **Initial Supervisor Stack Pointer (SSP)** | Puntero de pila inicial ubicado en SDRAM externa (~3.8 MB) |
| **1** | `0x0024` | `0xFF600030` | **Initial Program Counter (Reset Vector)** | Punto de entrada del Reset en Flash ROM |
| **2** | `0x0028` | `0xFF6000C6` | **Access / Bus Error** | Handler de error de bus en Flash |
| **3** | `0x002C` | `0xFF6000CE` | **Address Error** | Handler de error de alineación |
| **4** | `0x0030` | `0xFF6000E0` | **Illegal Instruction** | Handler de instrucción ilegal |
| **5** | `0x0034` | `0xFF6000EA` | **Divide by Zero** | Handler de división por cero |
| **6** | `0x0038` | `0xFF6000DC` | **CHK / CHK2** | Handler común de excepciones no usadas |
| **7** | `0x003C` | `0xFF6000DC` | **TRAPV** | Handler común de excepciones no usadas |
| **8** | `0x0040` | `0xFF6000E1` | **Privilege Violation** | Handler de violación de privilegios |
| **9** | `0x0044` | `0xFF6000DC` | **Trace** | Handler común de excepciones no usadas |
| **10** | `0x0048` | `0xFF600003` | **Line 1010 (Line A)** | Emulación / trap Line-A |
| **11** | `0x004C` | `0xFF60000C` | **Line 1111 (Line F)** | Emulación / trap Line-F |
| **12** | `0x0050` | `0xFF6000DC` | **Reserved** | Handler común de excepciones no usadas |
| **13** | `0x0054` | `0xFF6000DC` | **Reserved** | Handler común de excepciones no usadas |
| **14** | `0x0058` | `0xFF600006` | **Format Error** | Error de formato de stack frame |
| **15** | `0x005C` | `0xFF60002C` | **Uninitialized Interrupt** | Handler de interrupción no inicializada |

> [!NOTE]
> Observa que los vectores 6, 7, 9, 12 y 13 apuntan exactamente a la misma dirección: `0xFF6000DC`. Este es el handler por defecto estándar en sistemas embebidos Motorola/ColdFire para trampas e interrupciones que no requieren manejo individual.

### Mapa de Memoria del Hardware
```
Espacio de Direcciones ColdFire:
┌───────────────────────────────┐ 0x00000000
│  SDRAM Externa (8 MB)         │
│  - Buffers de audio multipista│
│  - Datos de mezcla y efectos  │
│  - Supervisor Stack (SSP)     │ <--- Pila inicial real en 0x004109C0
└───────────────────────────────┘ 0x007FFFFF
               ...
┌───────────────────────────────┐ 0x10000000
│  Periféricos Internos (MBAR1) │ (Controlador SDRAM, SIM, PLL, Timers)
└───────────────────────────────┘
               ...
┌───────────────────────────────┐ 0x80000000
│  Periféricos de Audio (MBAR2) │ (Interfaces I2S, eMAC DSP, USB OTG)
└───────────────────────────────┘
               ...
┌───────────────────────────────┐ 0xFFE00000
│  Flash ROM (Chip Select 0)    │ <--- Base del firmware en Flash (CORREGIDO)
│  - 0xFFE00000: Vector Table   │
│  - 0xFFE00040: Reset Handler  │ <--- Inicio de ejecución del bootloader
│  - 0xFFE000A4: Vector Stubs   │
│  - 0xFFE01000: Loader         │
│  - 0xFFE03010: Etapa 2 + tablas│
└───────────────────────────────┘ 0xFFE59800
```

---

## 9. Mapa visual del firmware

```
0x000000  ┌──────────────────────────┐
          │  Header (32 B)           │  "DP008EX" magic, versión, fecha, tamaño
0x000020  ├──────────────────────────┤
          │  Tabla de vectores       │  16 × 4B, apuntan a 0xFF60xxxx
0x000060  ├──────────────────────────┤
          │  Bootstrap / tabla 2     │  Código de inicio, patrones repetitivos
0x000100  ├──────────────────────────┤
          │  Padding 0xFF            │  Flash no programada (3.9 KB)
0x001000  ├──────────────────────────┤
          │  Código principal        │  ISA desconocida (Renesas?)
0x001D00  ├──────────────────────────┤
          │  BSS (ceros)             │  Variables no inicializadas
0x002000  ├──────────────────────────┤
          │  Datos + padding 0xFF    │  Código + relleno hasta 0x3000
0x003000  ├──────────────────────────┤
          │  Código/datos            │  Contenido significativo
0x004000  ├──────────────────────────┤
          │  Alta entropía           │  Cifrado o comprimido
          │  (358 KB de 358 KB       │
          │   total ≈ mayoría)       │
0x059820  └──────────────────────────┘  EOF
```

---

## 10. Análisis de patrones de instrucciones

> [!IMPORTANT]
> Ninguna de las herramientas estándar (capstone SH2/SH2A/SH4/M68K/MIPS/ARM) produce un desensamblado con alta cobertura. Esto descarta esas ISAs como arquitectura del payload principal. La cobertura máxima obtenida fue ~30% con SH2A, que genera instrucciones sin sentido semántico.

### Patrón de epílogo de función
La secuencia `3A BB 3A 5A 3A B1 00 00` aparece **42–43 veces** en la sección de código (0x1020–0x2200), siempre marcando el fin de un bloque de código seguido por el inicio de otro. Es con toda certeza un **epílogo de función estándar** (3 instrucciones + padding de alineación).

### Instrucción de llamada (`3A EE XX YY`)
La secuencia `3A EE` seguida de 2 bytes de dirección aparece **47 veces**. Los destinos más frecuentes:

| Dirección destino | Veces | Contenido en ese offset |
|------------------|-------|------------------------|
| `0x46D8` | 3 | Tabla de datos |
| `0x4B6F` | 3 | Tabla con separador 0x77 |
| `0xFF88` | 2 | Posible vector de sistema |
| `0x42CE` | 2 | Código |

> Las direcciones destino en `0x41xx`–`0x46xx` apuntan a **offsets de archivo directos**, sugiriendo que el espacio de direcciones del MCU empieza cerca de `0x0000` para el payload principal.

### Pares de bytes más frecuentes en código (0x1020–0x2200)

| Par | Ocurrencias | Interpretación probable |
|-----|-------------|------------------------|
| `3A B1 00 00` | 41 | Instrucción RETURN + padding |
| `3A BB 3A 5A` | 24 | Parte del epílogo (restore reg) |
| `10 AC xx xx` | 23 | Prólogo de función (push/frame) |
| `3D CB` | 27 | Instrucción frecuente |
| `34 5D` | 25 | Instrucción frecuente |
| `3C 4E` | 21 | Posible BRANCH o CALL corto |
| `90 00` | 43 | NOP o instrucción base |
| `50 00` | 40 | Instrucción con operando 0 |

---

## 11. Estructura del espacio de datos (tablas de codificación)

Se identificaron **múltiples tablas de bytes** en la región `0x4186`–`0x4B70`. Cada tabla usa un byte de separación diferente:

| Región | Separador | Ejemplo |
|--------|-----------|---------|
| `0x4800`–`0x4990` | `0x00` | `XX 00 YY 00 ZZ 00` |
| `0x4993`–`0x4B4F` | `0x77` | `77 XX 77 YY 77 ZZ` |
| `0x56F8`–`0x5800` | `0x7C` | `XX 7C YY 7C ZZ 7C` |
| `0x46D8`–`0x4800` | `0x70` | `70 XX e0 70 YY d0` |

Dentro de cada tabla hay **marcadores de fila** `0xFF` cada ~7 elementos. El contenido es una **tabla de permutación de bytes** (posible mapa de codificación de caracteres, tabla de acordes MIDI, o LUT de DSP).

> [!NOTE]
> El hecho de que los separadores sean `0x00`, `0x70`, `0x77`, `0x7C` (rango `0x70–0x7F`) sugiere que estos son **índices de registros** en el ISA, no separadores arbitrarios. Las tablas serían entonces secuencias de instrucciones `LOAD Rn, #imm8` donde `Rn ∈ {R0, R112, R119, R124}`.

---

## 12. Estructura de Bloques y Padding de Flash

El archivo de actualización `DP008E22.101` es una **imagen directa para grabación en memoria Flash NOR** precedida por un encabezado de 32 bytes (`0x0000 - 0x001F`):

```
Offset Archivo     Dirección Flash    Tamaño       Descripción
────────────────────────────────────────────────────────────────────────────────
0x000000-0x00001F  (No va a Flash)    32 B         Encabezado TASCAM ("DP008EX\0", v1.01, build 22)
0x000020-0x0000F9  0xFF600000         218 B        Bloque 1: Vector Table + Bootstrap Stubs
0x0000FA-0x00101F  0xFF6000DA         3,878 B      Padding 0xFF (Flash NOR borrada / no usada)
0x001020-0x002173  0xFF601000         4,436 B      Bloque 2: Inicialización hardware / SDRAM / PLL
0x002174-0x00302F  0xFF602154         3,772 B      Padding 0xFF (Flash NOR borrada / no usada)
0x003030-0x0597C7  0xFF603010         354,200 B    Bloque 3: Firmware Principal (Audio OS, USB, FAT32)
0x0597C8-0x05981B  0xFF6597A8         84 B         Padding 0xFF final
0x05981C-0x05981F  0xFF6597FC         4 B          Firma / Trailer final (`0x7854583C` / "xTX<")
```

### Verificación del Checksum del Encabezado (CORREGIDO)
En el encabezado:
- Bytes `0x10-0x13`: `02 7E 73 41` (`0x027E7341`).
- **Es `sum32 = suma(image[:-4]) & 0xFFFFFFFF`**, la suma aritmética de bytes de la
  imagen **des scrambleada** excluyendo sus últimos 4 bytes (que repiten este mismo
  valor). Coincide **exactamente**, no con "0,5 % de desviación". La suma sobre los
  bytes scrambleados o excluyendo padding daba otros valores (`0x027AA375`, etc.)
  porque se calculaba sobre los datos equivocados.
- El trailer final `78 54 58 3C` ("xTX<") es simplemente `0x027E7341` pasado por la
  tabla de sustitución; no es una firma independiente.

---

## 13. Componentes Hardware Confirmados de la Placa Principal (Main PCB E95378900A)

Los esquemáticos y la lista oficial de partes de fábrica de la placa principal confirman al 100% los componentes de hardware:

| Designador | Número de Parte | Fabricante | Descripción |
|:----------:|:---------------:|:----------:|:------------|
| **U3** | `SCF5249VM140` | NXP / Freescale | **Microprocesador ColdFire V2 @ 140 MHz**, 96 KB SRAM interna, unidad eMAC para DSP de audio |
| **U4** | `M12L64164A-7T-G` | ESMT | **SDRAM Sincrónica de 64 Mbit (8 MB)**, bus de 16 bits |
| **U5** | `MX29LV800CBTC-70G` | Macronix | **Flash ROM de 8 Mbit (1 MB)**, encapsulado TSOP-48 |
| **U2** | `BD46285G` | ROHM | Detector de voltaje y generador de reset del sistema |

---

## 14. Proyecto Ghidra Creado y Desensamblado

El proyecto se ha configurado, importado y analizado exitosamente en Ghidra mediante la herramienta headless analyzer:

### Ubicación del Proyecto:
- **Ruta del Proyecto:** `/home/emilio/Documents/01_sintes/tascam/ghidra_project/`
- **Archivo de Proyecto:** [`tascam_dp008ex.gpr`](file:///home/emilio/Documents/01_sintes/tascam/ghidra_project/tascam_dp008ex.gpr)
- **Directorio de Datos:** `/home/emilio/Documents/01_sintes/tascam/ghidra_project/tascam_dp008ex.rep/`

### Configuración de la Memoria en Ghidra:
1. **Flash ROM (imagen en claro):** `0xFFE00000 - 0xFFE59800` (obtenida tras aplicar la tabla de sustitución al archivo desde offset `0x20`; ver `FIRMWARE_FORMAT.md`).
2. **SDRAM Externa:** `0x00000000 - 0x007FFFFF` (Bloque de RAM R/W/X de 8 MB).
3. **MBAR1 (Módulo de Periféricos Internos):** `0x10000000 - 0x100FFFFF` (SIM, PLL, Timers, SDRAMC).
4. **MBAR2 (Módulo de Periféricos de Audio/DSP):** `0x80000000 - 0x800FFFFF` (I2S, eMAC, USB OTG).

### Scripts de Soporte Creados:
- **Setup Script:** [`ghidra_scripts/TascamSetup.java`](file:///home/emilio/Documents/01_sintes/tascam/ghidra_scripts/TascamSetup.java) (Crea los bloques de memoria y etiqueta los vectores ColdFire).
- **Disassembly Script:** [`ghidra_scripts/FullDisasm.java`](file:///home/emilio/Documents/01_sintes/tascam/ghidra_scripts/FullDisasm.java) (Desensambla los bloques y exporta el reporte).
- **Reporte de Desensamblado:** [`ghidra_disassembly_report.txt`](file:///home/emilio/Documents/01_sintes/tascam/ghidra_disassembly_report.txt)

### Para abrir el proyecto en la Interfaz Gráfica (GUI) de Ghidra:
```bash
/home/emilio/ghidras/ghidra_11.3.2_PUBLIC/ghidraRun
```
En el menú de Ghidra: `File -> Open Project` y selecciona:
`/home/emilio/Documents/01_sintes/tascam/ghidra_project/tascam_dp008ex.gpr`

