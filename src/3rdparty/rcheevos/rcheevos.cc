// The openMSX build only compiles .cc files: compile the (unmodified) C
// sources of rcheevos as one C++ translation unit, without the openMSX
// warning flags (this is not our code).
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wmissing-declarations"
#pragma GCC diagnostic ignored "-Wunused-macros"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wundef"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "src/rcheevos/alloc.c"
#include "src/rcheevos/condition.c"
#include "src/rcheevos/condset.c"
#include "src/rcheevos/consoleinfo.c"
#include "src/rcheevos/format.c"
#include "src/rcheevos/lboard.c"
#include "src/rcheevos/memref.c"
#include "src/rcheevos/operand.c"
#include "src/rcheevos/richpresence.c"
#include "src/rcheevos/runtime.c"
#include "src/rcheevos/trigger.c"
#include "src/rcheevos/value.c"
#include "src/rc_compat.c"
#include "src/rc_util.c"
#include "src/rapi/rc_api_common.c"
#include "src/rapi/rc_api_runtime.c"
#include "src/rhash/md5.c"
