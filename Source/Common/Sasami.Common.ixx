// Sasami.Common: the bottom layer (Math / Jobs / Tools / Profiling / Boot), built as SasamiCommon.lib.
// Other layers write "import Sasami.Common;". The headers below are only read here: each one stops
// with #error unless SASAMI_COMMON_MODULE_INTERFACE is defined, so they cannot be #included from
// outside. Common sees no other layer: nothing is imported here, and every header it reads lives
// in these five folders. Non-module headers (Windows SDK, STL) go in the global module fragment,
// listed in SasamiCommonStd.h so that importers read the same headers before the import.
module;

#include "Common/SasamiCommonStd.h"

export module Sasami.Common;

#define SASAMI_COMMON_MODULE_INTERFACE

export {
#include "Common/Math/Vector3.h"
#include "Common/Math/ViewProjection.h"
#include "Common/Math/MathUtil.h"
#include "Common/Math/Float3.h"
#include "Common/Math/Color.h"
#include "Common/Math/Pcg32.h"
#include "Common/Math/Rotation3.h"
#include "Common/Math/SymmetricEigen3.h"
#include "Common/Math/ViewProjectionSelfTest.h"
#include "Common/Jobs/JobTypes.h"
#include "Common/Jobs/JobCounter.h"
#include "Common/Jobs/WorkStealingDeque.h"
#include "Common/Jobs/JobWorker.h"
#include "Common/Jobs/JobSystem.h"
#include "Common/Jobs/ParallelFor.h"
#include "Common/Tools/DebugLogSystem.h"
#include "Common/Tools/DebugOutput.h"
#include "Common/Tools/ScopedPerfTimer.h"
#include "Common/Profiling/CpuZoneRecorder.h"
#include "Common/Profiling/Profiler.h"
#include "Common/Boot/BootStatus.h"
#include "Common/Boot/MainThreadTaskPump.h"
#include "Common/Boot/InitTaskScheduler.h"
}
