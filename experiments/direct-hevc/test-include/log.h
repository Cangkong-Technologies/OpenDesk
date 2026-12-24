#pragma once
// Only the standalone packet parser uses this sink. No spdlog dependency.
#include <cstdio>
#define LOG_WARN(message, ...) std::fprintf(stderr, "%s\n", message)
#define LOG_ERROR(message, ...) std::fprintf(stderr, "%s\n", message)
