"""Prepare a disposable OpenDesk checkout. Refuse unrecognized upstream code."""
from pathlib import Path
import sys
here=Path(__file__).resolve().parent
root=here.parents[1]
cap=root/'apps/desktop/src/platform/macos/screen_capturer/screen_capturer_factory.cpp'
media=root/'deps/submodules/minirtc/src/media/video/encode'
vt=media/'video_toolbox/video_toolbox_encoder.mm'
factory=media/'video_encoder_factory.cpp'
manager=root/'apps/desktop/src/gui/features/devices/session_device_manager.cpp'
def rewrite(s,old,new):
    if s.count(old)!=1:raise ValueError('check upstream near '+old)
    return s.replace(old,new)
c='#include "display.hpp"\n#include <cstdlib>\n#include <cstring>\n'+rewrite(cap.read_text(encoding='utf8'),'  return new ScreenCapturerSck();','''  const char* mode=std::getenv("OPENDESK_A16");
  if(mode && !std::strcmp(mode,"1"))return new A16Display();
  return new ScreenCapturerSck();''')
v='#include "vt.hpp"\n'+vt.read_text(encoding='utf8')
v=rewrite(v,'  if (@available(macOS 11.3, *)) {\n    if (try_realtime_options) {','''  if(a16::enabled()){
    if(!a16::setup(encoder_spec,hevc_)){CFRelease(encoder_spec);return -1;}
    int rc=TryCompressionSession(width,height,encoder_spec,false,false,session_out);
    CFRelease(encoder_spec);
    return rc;
  }
  if (@available(macOS 11.3, *)) {
    if (try_realtime_options) {''')
v=rewrite(v,'  low_latency_active_ = low_latency;','''  if(a16::enabled()&&!a16::check(new_session,hevc_)){
    VTCompressionSessionInvalidate(new_session);
    CFRelease(new_session);
    return -1;
  }
  low_latency_active_ = low_latency;''')
f='#include <cstdlib>\n#include <cstring>\n'+factory.read_text(encoding='utf8')
prefix='    std::shared_ptr<SystemClock> clock, bool hardware_acceleration,\n'
f=rewrite(f,prefix+'    VideoCodecType codec_type) {\n#ifdef MINIRTC_USE_VAAPI',prefix+'''    VideoCodecType codec_type) {
#if defined(__APPLE__) && TARGET_OS_OSX
  const char* mode=std::getenv("OPENDESK_A16");
  if(mode&&!std::strcmp(mode,"1")){
    if(codec_type!=VideoCodecType::H264 && codec_type!=VideoCodecType::H265)return nullptr;
    return std::make_unique<VideoToolboxEncoder>(clock,codec_type);
  }
#endif
#ifdef MINIRTC_USE_VAAPI''')
m=manager.read_text(encoding='utf8')
permission='if (!owner_.EnsureMacScreenRecordingPermission())'
if m.count(permission)!=2:raise ValueError("check screen source initialization")
# Only a manually launched, local pipe can supply the alternate desktop source.
# SCK keeps its native permissions, including separate window capture.
m='''#ifdef __APPLE__
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
static bool HasDirectDisplayPipe(){
  const char* mode=std::getenv("OPENDESK_A16");
  struct stat st{};
  return mode&&!std::strcmp(mode,"1")&&geteuid()!=0&&
    fstat(STDIN_FILENO,&st)==0&&S_ISFIFO(st.st_mode);
}
#endif
'''+m.replace(permission,'if (!HasDirectDisplayPipe() && !owner_.EnsureMacScreenRecordingPermission())')
ice=media.parents[2]/'transport'/'ice_transport_controller.cpp'
h=ice.with_suffix('.h')
t='#include "cadence.hpp"\n'+ice.read_text(encoding='utf8')
t=rewrite(t,'  starting_bitrates_ = starting_bitrates;', '''  starting_bitrates_ = starting_bitrates;
  video_bitrate_limit_bps_ = od_cadence::cap(0);''')
t=rewrite(t,'  return task_queue_cc_->PostTask([weak, max_bitrate_bps] {','''  max_bitrate_bps = od_cadence::cap(max_bitrate_bps);
  return task_queue_cc_->PostTask([weak, max_bitrate_bps] {''')
t=rewrite(t,'      context->admission_frame_rate = resolution_adapter_->FrameRateForBudget(','''      const int od_prev = context->admission_frame_rate.value_or(0);
      context->admission_frame_rate = resolution_adapter_->FrameRateForBudget(''')
t=rewrite(t,'      context->desired_target_bitrate = per_video_bitrate;',r'''      context->desired_target_bitrate = per_video_bitrate;
      if (od_cadence::cap(0) && video_codec_type_ == VideoCodecType::H264 &&
          media_config_.video_content_type == MiniRtcVideoContentTypeScreenContent &&
          context->source_width == 1920 && context->source_height == 1080) {
        const int base = *context->admission_frame_rate;
        const int delay = paced_sender_ ? int(paced_sender_->ExpectedQueueTime().ms()) : 80;
        const bool pressured = is_congested_.load() || cwnd_reduce_ratio_ > .05 || delay >= 50;
        const int fps = od_cadence::adapt(base, media_bps, od_prev,
                                        media_config_.max_frame_rate, pressured);
        context->admission_frame_rate = fps;
        if (now_ms - context->od_report_ms >= 1000) {
          context->od_report_ms = now_ms;
          auto& rc=context->video_rate_control;
          std::fprintf(stderr,"OD rate cap=%d media=%d enc=%d base=%d fps=%d queue=%d pressure=%d drops=%llu cwnd=%llu\n",
            video_bitrate_limit_bps_/1000, media_bps/1000, per_video_bitrate/1000,
            base, fps, delay, int(pressured), (unsigned long long)rc.rate_dropped_frames(),
            (unsigned long long)rc.cwnd_dropped_frames());
        }
      }''')
header=rewrite(h.read_text(encoding='utf8'),'    VideoEncoderRateControl video_rate_control;','''    int64_t od_report_ms = 0;
    VideoEncoderRateControl video_rate_control;''')
if '--check' not in sys.argv:
    for p in [cap.with_name('display.hpp'),vt.with_name('vt.hpp')]:
        if p.exists():raise FileExistsError(p)
    for p,s in [(cap,c),(vt,v),(factory,f),(manager,m),(ice,t),(h,header)]:
        p.write_text(s,encoding='utf8')
    for name,p in [('display.hpp',cap),('vt.hpp',vt),('cadence.hpp',ice)]:
        p.with_name(name).write_bytes((here/name).read_bytes())
print('A16 patch matches pinned sources')
