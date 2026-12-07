#ifndef TPC_NATIVE_MEMORY_H
#define TPC_NATIVE_MEMORY_H
#if defined(TPC_NATIVE_LAB) && defined(TPC_BG_LAB4)
#include <psp2/appmgr.h>
#include <malloc.h>
#include "console.h"
/* Budget free is outside the reserved heap; mallinfo describes allocator usage,
 * not exact live-object or peak memory, and may include fragmentation. */
static inline void native_memory(const char *stage){
 SceAppMgrBudgetInfo b={0};b.size=sizeof b;int rc=sceAppMgrGetBudgetInfo(&b);
 struct mallinfo m=mallinfo();
 console_logf("[native-memory] %s budget_rc=%d total_kib=%u free_kib=%u heap_arena=%u heap_used=%u heap_free=%u",stage,rc,b.total_user_rw_mem/1024,b.free_user_rw/1024,(unsigned)m.arena,(unsigned)m.uordblks,(unsigned)m.fordblks);
}
#else
#define native_memory(stage) ((void)0)
#endif
#endif
