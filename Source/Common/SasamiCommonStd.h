#pragma once
// The non-module headers (Windows SDK, STL) of Sasami.Common's global module fragment.
// MSVC reports redefinitions (C2011, C2572) when a source #includes an STL header after
// "import Sasami.Common;" and the module already read that header, so every source reads this
// list first: StdFirst.h includes it, and StdFirst.h is force-included everywhere (directly in the
// samples, through SasamiPch.h in the libraries). Add a header here when a Common header needs it.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <semaphore>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>
