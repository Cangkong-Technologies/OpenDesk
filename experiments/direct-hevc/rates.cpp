#include <iostream>
#include <remote_action.h>
#include <video_frame_rate.h>

int main() {
  for (int rate : {-1, 0, 15, 24, 30, 59, 60, 89, 90, 91, 120, 144, 145}) {
    bool allowed = rate == 30 || rate == 60 || rate == 120 || rate == 144;
#ifdef EXPECT_90
    allowed = allowed || rate == 90;
#endif
    const bool wire = crossdesk::ValidVideoSettings({1, rate, 2, 1, false});
    const bool live = minirtc::IsLiveVideoFrameRate(rate);
    const int initial = minirtc::NormalizeVideoFrameRate(rate);
    if (rate == 90)
      std::cout << "90 fps: wire=" << wire << " live=" << live << " initial=" << initial << '\n';
    if (wire != allowed || live != (allowed || rate == 15) ||
        initial != (allowed ? rate : 60)) {
      std::cerr << "unexpected setting at " << rate << " fps\n";
      return 1;
    }
  }
}
