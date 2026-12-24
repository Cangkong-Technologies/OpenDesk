// Offline probe for one encoder session. No sockets and no desktop capture.
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "encoded_frame.h"
#include "rtp_packetizer_h265.h"
#include "rtp_timestamp.h"
#include "video_frame_rate.h"
#include "video_frame_rates.h"

namespace {
constexpr uint32_t kMaxAu = 2 * 1024 * 1024;
constexpr uint32_t kSsrc = 0x41423136;
constexpr int kHz = 90;

void require(bool ok, const char* error) {
  if (!ok) throw std::runtime_error(error);
}

uint32_t be32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
         (uint32_t(p[2]) << 8) | p[3];
}

// Guest contract: one Annex B AU, each NAL prefixed by 00 00 00 01.
// Accept the low-delay single-layer IDR / TRAIL profile used by this encoder.
bool inspect(const uint8_t* data, size_t size) {
  constexpr std::array<uint8_t, 3> suffix{0, 0, 1};
  const auto end = data + size;
  unsigned params = 0;
  int picture = -1;
  while (data < end) {
    require(end - data >= 7 && be32(data) == 1, "invalid Annex B prefix");
    const auto nal = data + 4;
    require(!(nal[0] & 0x81) && (nal[1] & 0xf8) == 0 && (nal[1] & 7),
            "invalid HEVC layer or NAL header");
    const int type = (nal[0] >> 1) & 63;
    require(type < 48, "RTP payload inside AU");
    if (type >= 32 && type <= 34) {
      require(picture < 0, "late parameter set");
      params |= 1u << (type - 32);
    }
    if (type < 32) {
      require(type == 19 || type == 20 || type <= 1, "unexpected picture type");
      require(bool(nal[2] & 0x80) == (picture < 0), "missing or multiple first slices");
      require(picture < 0 || picture == type, "mixed slice types");
      picture = type;
    }
    data = std::search(nal + 2, end, suffix.begin(), suffix.end());
    if (data != end) {
      require(data[-1] == 0, "expected four-byte guest start code");
      --data;
    }
    require(data - nal >= 3, "short NAL");
  }
  require(picture >= 0, "no picture");
  require(picture < 19 || params == 7, "IDR missing in-band VPS/SPS/PPS");
  return picture >= 19;
}
}  // namespace

int main(int argc, char** argv) try {
  require(argc == 4, "usage: hevc_probe INPUT OUTPUT plain|aggregate");
  const bool aggregate = std::string(argv[3]) == "aggregate";
  require(aggregate || std::string(argv[3]) == "plain", "bad mode");
  std::ifstream input(argv[1], std::ios::binary);
  require(input.good(), "cannot open fixture");
  require(!std::filesystem::exists(argv[2]) ||
          !std::filesystem::equivalent(argv[1], argv[2]), "output equals input");
  std::ofstream output(argv[2], std::ios::binary);
  output.exceptions(std::ios::failbit | std::ios::badbit);
  auto packetizer = minirtc::RtpPacketizer::Create(minirtc::rtp::H265, kSsrc, aggregate);
  if (aggregate) {
    require(packetizer->SetMaxPayloadSize(1100), "bad payload limit");
    packetizer->SetAbsoluteSendTimeExtensionId(3);
  }
  minirtc::RtpTimestampGenerator timestamps(minirtc::rtp::kVideoPayloadTypeFrequency,
                                            0xffff0000u);
  uint32_t previous = 0, first = 0;
  bool waiting = true;
  size_t frames = 0, keys = 0, packets = 0, skipped = 0, peak = 0;
  while (input.peek() != std::char_traits<char>::eof()) {
    uint8_t h[8];
    require(bool(input.read(reinterpret_cast<char*>(h), sizeof h)), "short header");
    const uint32_t size = be32(h), seq = be32(h + 4);
    require(size && size <= kMaxAu && seq > previous, "invalid size or frame number");
    minirtc::EncodedFrame frame(size, 2560, 1440);
    require(bool(input.read(reinterpret_cast<char*>(frame.MutableBuffer()), size)),
            "short AU");
    const bool key = inspect(frame.Buffer(), size);
    if (seq != previous + 1) waiting = true;
    previous = seq;
    if (waiting && !key) {
      ++skipped;
      continue;
    }
    waiting = false;
    if (!first) first = seq;
    // V1 has no source PTS. Only the offline fixture uses this synthetic clock.
    const auto capture_us = 1'000'000 + (int64_t(seq - first) * 1'000'000 + kHz - 1) / kHz;
    frame.SetCapturedTimestamp(capture_us);
    frame.SetEncodedTimestamp(capture_us);
    frame.SetEncodedWidth(2560);
    frame.SetEncodedHeight(1440);
    frame.SetFrameType(key ? minirtc::kVideoFrameKey : minirtc::kVideoFrameDelta);
    const auto stamp = timestamps.TimestampForCaptureTimeUs(frame.CapturedTimestamp());
    packetizer->SetIsKeyFrame(key);
    auto batch = packetizer->Build(frame.MutableBuffer(), size, stamp, true);
    require(!batch.empty() && batch.size() <= minirtc::rtp::kMaxVideoPacketsPerFrame,
            "packetization rejected or exceeds receive window");
    for (const auto& packet : batch) {
      const auto wire = packet->Buffer();
      require(wire.size() && wire.size() <= 65535, "invalid RTP size");
      const char length[] = {char(wire.size() >> 8), char(wire.size() & 255)};
      output.write(length, 2);
      output.write(reinterpret_cast<const char*>(wire.data()), wire.size());
    }
    ++frames;
    keys += key;
    packets += batch.size();
    peak = std::max(peak, batch.size());
  }
  output.close();
  require(!input.bad() && frames && !waiting, "stream ended without a recoverable IDR");
  std::cout << argv[3] << " frames=" << frames << " idr=" << keys
            << " skipped=" << skipped << " packets=" << packets << " peak=" << peak
            << " wire_accepts_90=" << crossdesk::IsVideoFrameRate(kHz)
            << " minirtc_normalizes_90_to=" << minirtc::NormalizeVideoFrameRate(kHz)
            << '\n';
  return 0;
} catch (const std::exception& ex) {
  std::cerr << ex.what() << '\n';
  return 1;
}
