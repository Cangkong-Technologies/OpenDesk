#pragma once
#include "screen_capturer.h"
#include "privacy_controller.h"
#include "display_stream_id.h"
#include <CoreGraphics/CoreGraphics.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>
#include <thread>
#include <atomic>
#include <vector>
#include <algorithm>
#include <cerrno>

namespace crossdesk {
class A16Display final : public ScreenCapturer {
  std::atomic<bool> stop_{false}, live_{false},paused_{false};
  std::atomic<int> fps_{60};
  std::thread reader_;
  cb_desktop_data callback_;
  PrivacyController* privacy_=nullptr;
  void loop(){
    using Clock=std::chrono::steady_clock;
    std::vector<unsigned char> data(1920*1080*3/2);
    auto next=Clock::now();
    size_t pos=0;
    while(!stop_){
      pollfd p{STDIN_FILENO,POLLIN,0};
      int r=poll(&p,1,100);
      if(r<0&&errno==EINTR)continue;
      if(r<0||(r>0&&!(p.revents&POLLIN)))break;
      if(!r)continue;
      ssize_t n=read(0,data.data()+pos,data.size()-pos);
      if(n<0&&errno==EINTR)continue;
      if(n<=0)break;
      pos+=n;
      if(pos!=data.size())continue;
      pos=0;
      auto now=Clock::now();
      if(!live_||paused_||(privacy_&&privacy_->Engaged())){next=now;continue;}
      if(now+std::chrono::milliseconds(2)<next)continue;
      auto dt=std::chrono::microseconds(1000000/fps_.load());
      next=std::max(next+dt,now);
      callback_(data.data(),int(data.size()),1920,1080,MakeDisplayStreamId(0).c_str(),nullptr);
    }
    stop_=true;
  }
 public:
  ~A16Display() override {Destroy();}
  const char* CaptureMethod() const override{return "A16 NMGopFB";}
  void SetPrivacyController(PrivacyController* p) override{privacy_=p;}
  int Init(int fps,cb_desktop_data cb) override{
    struct stat st{};
    if(!cb||reader_.joinable()||geteuid()==0||fstat(0,&st)||!S_ISFIFO(st.st_mode))return -1;
    callback_=std::move(cb);SetCaptureFrameRate(fps);
    reader_=std::thread([this]{loop();});return 0;
  }
  int Start(bool) override{if(stop_)return -1;paused_=false;live_=true;return 0;}
  int Stop() override{live_=false;return 0;}
  int Destroy() override{stop_=true;live_=false;if(reader_.joinable())reader_.join();return 0;}
  int Pause(int) override{paused_=true;return 0;}
  int Resume(int) override{paused_=false;return 0;}
  int SwitchTo(int index) override{return index==0?0:-1;}
  int ResetToInitialMonitor() override{return 0;}
  void SetCaptureFrameRate(int fps) override{fps_=fps<=0?60:std::min(fps,60);}
  std::vector<DisplayInfo> GetDisplayInfoList() override{
    return {DisplayInfo((void*)(uintptr_t)CGMainDisplayID(),MakeDisplayStreamId(0),true,0,0,2560,1440)};
  }
};
}
