#include "types.h"
#include "usys.h"

int rmtree(const char *pathname)
{
    return SYS_CALL_DEF1(NR_RMTREE, (uint64_t)pathname);
}
