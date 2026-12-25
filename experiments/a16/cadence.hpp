#pragma once
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace od_cadence {
inline int cap(int client) {
  const char* pipe = std::getenv("OPENDESK_A16");
  const char* budget = std::getenv("OD_LIMIT");
  if (!pipe || std::strcmp(pipe,"1") || !budget) return client;
  const int ceiling = !std::strcmp(budget,"6") ? 6000000 :
                      !std::strcmp(budget,"8") ? 8000000 : 0;
  return !ceiling ? client : client > 0 ? std::min(client,ceiling) : ceiling;
}

// Only the cadence target changes. Budget is the actual post-FEC allocation.
// The queue guard, overshoot dropper, CWND pushback and client ceiling still apply.
inline int adapt(int upstream, int bps, int previous, int ceiling, bool pressured) {
  const char* mode=std::getenv("OD_SMOOTH");
  if (!mode || std::strcmp(mode,"1") || !cap(0) || pressured || ceiling < 30)
    return upstream;
  const int threshold = previous >= 60 ? 4200000 : 4700000;
  const int mid = previous >= 45 ? 3000000 : 3400000;
  int fps = bps >= threshold ? 60 : bps >= mid ? 45 :
            bps >= (previous >= 30 ? 2000000 : 2300000) ? 30 : 0;
  return std::max(upstream,std::min(fps,ceiling));
}
}
