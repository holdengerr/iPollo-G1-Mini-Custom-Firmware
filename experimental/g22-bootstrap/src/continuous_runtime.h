#ifndef G1_CONTINUOUS_RUNTIME_H
#define G1_CONTINUOUS_RUNTIME_H

#include "full_work_dispatch.h"

/* High half identifies this version; low half is a serialized work number. */
#define CONT_ARM_BASE UINT32_C(0x4db60000)
#define CONT_DONE_BASE UINT32_C(0x4db70000)
#define CONT_FAIL_BASE UINT32_C(0x4db80000)
#define CONT_RUN_BASE UINT32_C(0x4db90000)
#define CONT_FETCH_REJECT UINT32_C(0x4dbafffe)
#define CONT_ENDPOINT UINT32_C(0x5b95fcd3)

extern struct work_session seam_session;
uint32_t d_runtime_endpoint(void);
void seam_layout_entry_c(void);

#endif
