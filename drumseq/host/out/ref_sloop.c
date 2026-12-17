/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: SLOOP's core (core/, one compilation unit as on the FM-1) with the platform glue
 * (port/plat.h, port/usb_stub.c).  The application (ui/) talks to it through port/sloop_api.h. */
#include <stdint.h>
#include "plat.h"
#include "felucca_tables.h"
#define memset felucca_memset
#define memcpy felucca_memcpy
#define memcmp felucca_memcmp
#include "libc.c"
#undef memset
#undef memcpy
#undef memcmp
#include <string.h>                      /* the kernel's (faster) memset / memcpy / memcmp */
#include "core.h"
#include "cpu1.h"
#include "cpu1_stub.c"
#include "engines.c"
#include "drums.c"
#include "params.c"
#include "voice.c"
#include "slicer.c"
#include "fx.c"
#define REF_MIDI_PRE
#include "ref_hooks.h"
#undef REF_MIDI_PRE
#include "usb_stub.c"
#define REF_MIDI
#include "ref_hooks.h"
#undef REF_MIDI
#include "arranger.c"
#define REF_SEQ_PRE
#include "ref_hooks.h"
#undef REF_SEQ_PRE
#include "seq.c"
#define REF_SEQ_POST
#include "ref_hooks.h"
#undef REF_SEQ_POST
#include "model.c"
#include "project_core.c"
#include "model_proj.c"
#include "arranger_scene.c"
#include "api.c"
#include "slk_c.c"                      /* port/slk.h: the models and the integer forms */
#include "ref_api.c"
