/* Recomp Achievements (base/third_party/rl_achievements, vendored unchanged), as one unit, with warnings off here and only here. A kit that reports
 * achievements adds this file and the four include folders below to its build (xbox360_ppc's gen_xbox.py).
 * Nearest existing: imgui_build.cpp beside this - the same for Dear ImGui. */
#ifdef _MSC_VER
#pragma warning(push, 0)
#pragma warning(disable : 4100 4127 4189 4244 4245 4267 4389 4456 4457 4701 4702 4996)
#endif
#define RC_DISABLE_LUA
#define RC_CLIENT_SUPPORTS_NOTHING 1
#include "rl_achievements/src/rl_achievements.c"
#include "rl_achievements/src/rl_ra.c"
#include "rl_achievements/third_party/cjson/cJSON.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_alloc.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_condition.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_condset.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_consoleinfo.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_format.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_lboard.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_memref.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_operand.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_richpresence.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_runtime.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_runtime_progress.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_trigger.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_typed_value.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_validate.c"
#include "rl_achievements/third_party/rcheevos/src/runtime/rc_value.c"
#include "rl_achievements/third_party/rcheevos/src/util/md5.c"
#include "rl_achievements/third_party/rcheevos/src/util/rc_compat.c"
#include "rl_achievements/third_party/rcheevos/src/util/rc_util.c"
#include "rl_achievements/third_party/rcheevos/src/util/rc_version.c"
