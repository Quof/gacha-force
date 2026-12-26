/* Interface between the native runtime and the translated code of the game (runtime/module).

   The code is a library of its own, code-en or code-ja, that the runtime loads: it is made from the
   player's disc, on their computer, and it is never distributed. */
#ifndef GG4E08_MODULE_H
#define GG4E08_MODULE_H

#include "core/cpu.h"

/* Goes up when the entry hooks, DolRecomp's patches or CPUState change: older libraries are made again. */
#define GATCHA_CODE_VERSION 1u

typedef struct GatchaCode {
  u32 version;       /* GATCHA_CODE_VERSION */
  u32 state_size;    /* sizeof(CPUState) */
  u32 entry_point;   /* of the DOL (__start) */
  u32 dol_size;      /* the main.dol it was made from (dol_info.h, by gatcha-dol) */
  u64 dol_fnv1a64;
  /* Runs the translated code from address to the next jump that returns to the dispatcher. 0 if there
     is no translated code at that address (dolrecomp_call). */
  int (*call)(CPUState* ctx, u32 address);
} GatchaCode;

/* The only function the library exports. */
#define GATCHA_CODE_SYMBOL "gatcha_code"
typedef const GatchaCode* (*GatchaCodeFunction)(void);

#endif
