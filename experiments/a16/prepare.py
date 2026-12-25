"""Prepare a disposable OpenDesk checkout. Refuse unrecognized upstream code."""
from pathlib import Path
import sys
here=Path(__file__).resolve().parent
root=here.parents[1]
cap=root/'apps/desktop/src/platform/macos/screen_capturer/screen_capturer_factory.cpp'
media=root/'deps/submodules/minirtc/src/media/video/encode'
vt=media/'video_toolbox/video_toolbox_encoder.mm'
factory=media/'video_encoder_factory.cpp'
def rewrite(s,old,new):
    if s.count(old)!=1:raise ValueError('check upstream near '+old)
    return s.replace(old,new)
c='#include "display.hpp"\n#include <cstdlib>\n#include <cstring>\n'+rewrite(cap.read_text(encoding='utf8'),'  return new ScreenCapturerSck();','''  const char* mode=std::getenv("OPENDESK_A16");
  if(mode && !std::strcmp(mode,"1"))return new A16Display();
  return new ScreenCapturerSck();''')
v='#include "vt.hpp"\n'+vt.read_text(encoding='utf8')
v=rewrite(v,'  *session_out = nullptr;\n\n  CFMutableDictionaryRef encoder_spec','  *session_out = nullptr;\n\n  CFMutableDictionaryRef encoder_spec')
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
if '--check' not in sys.argv:
    for p in [cap,vt,factory,cap.with_name('display.hpp'),vt.with_name('vt.hpp')]:
        if p in [cap,vt,factory]:continue
        if p.exists():raise FileExistsError(p)
    for p,s in [(cap,c),(vt,v),(factory,f)]:
        p.write_text(s,encoding='utf8')
    for name,p in [('display.hpp',cap),('vt.hpp',vt)]:
        p.with_name(name).write_bytes((here/name).read_bytes())
print('A16 patch matches pinned sources')
