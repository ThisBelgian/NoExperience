#pragma once

#include <RE/Fallout.h>
#include <F4SE/F4SE.h>
#include <REL/Offset2ID.h>

#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <MinHook.h>
#undef ERROR  // windows.h macro clashes with REX::ERROR

#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <cmath>
#include <chrono>
#include <random>
#include <vector>
#include <intrin.h>
#include <string>
#include <format>

using namespace std::literals;
