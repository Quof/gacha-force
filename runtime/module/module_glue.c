/* What the library of translated code gives the runtime (gg4e08_module.h). */
#include "generated.h"
#include "dol_info.h"
#include "gg4e08_module.h"

#if defined(_WIN32)
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
const GatchaCode* gatcha_code(void);

static int call(CPUState* ctx, u32 address) { return dolrecomp_call(ctx, address); }

const GatchaCode* gatcha_code(void) {
  static const GatchaCode code = {GATCHA_CODE_VERSION, sizeof(CPUState),   DOLRECOMP_ENTRY_POINT,
                                  GATCHA_DOL_SIZE,     GATCHA_DOL_FNV1A64, &call};
  return &code;
}
