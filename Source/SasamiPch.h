#pragma once
// Precompiled header of SasamiRenderer.lib and AppFramework.lib (SasamiPch.targets). It is
// force-included, so sources do not include it and still list what they use. /Bt+ on a
// Renderer.h touch build showed ~99% of cl.exe time in the front end, and /showIncludes showed
// the Windows SDK and the STL as ~95% of all header opens; only those go here, no project
// headers, so editing engine headers never rebuilds the PCH.
// NOMINMAX is defined here for every source (several already defined it themselves); WIN32_LEAN_AND_MEAN
// is not, so sources that need the full windows.h still get it.
#include "StdFirst.h"

// Windows SDK and D3D12 only on Windows; the Android build (todo104) excludes the DX12-only sources.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wrl/client.h>
#include <d3d12.h>
#include <dxgi1_6.h>
// minwindef.h keeps the 16-bit pointer keywords as macros; sources use near/far as names.
// FAR/NEAR (used by DEFINE_GUID and other SDK headers) expand to them, so make those empty first.
#undef FAR
#define FAR
#undef NEAR
#define NEAR
#undef near
#undef far
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
