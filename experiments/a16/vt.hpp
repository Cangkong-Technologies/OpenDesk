#pragma once
#include <VideoToolbox/VideoToolbox.h>
#include <dlfcn.h>
#include <unistd.h>
#include <cstdlib>
#include <cstdio>
namespace a16 {
inline bool enabled(){const char* p=getenv("OPENDESK_A16");return p&&p[0]=='1'&&p[1]==0;}
inline CFStringRef id(bool hevc){return hevc?CFSTR("org.nvenc.videoencoder.hevc"):CFSTR("org.nvenc.videoencoder.avc");}
inline bool setup(CFMutableDictionaryRef spec, bool hevc){
  if(geteuid()==0||!spec)return false;
  static const bool ready=[]{
    const char* lib=getenv("OPENDESK_NVENC_LIB");
    if(!lib||*lib!='/')return false;
    setenv("NVENCVT_AMPERE_ENC","1",1);
    setenv("NVENCVT_NO_DEC","1",1);
    auto h=dlopen(lib,RTLD_LOCAL|RTLD_NOW);
    auto reg=h?reinterpret_cast<int(*)(int)>(dlsym(h,"NVEncVT_Register")):nullptr;
    return reg&&reg(1100)==0;
  }();
  if(!ready)return false;
  CFDictionarySetValue(spec,kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder,kCFBooleanTrue);
  CFDictionarySetValue(spec,kVTVideoEncoderSpecification_EncoderID,id(hevc));
  return true;
}
inline bool check(VTCompressionSessionRef s,bool hevc){
  CFTypeRef actual=nullptr,hw=nullptr;
  auto sym=(CFStringRef*)dlsym(RTLD_DEFAULT,"kVTCompressionPropertyKey_EncoderID");
  if(!s||!sym)return false;
  bool ok=VTSessionCopyProperty(s,*sym,nullptr,&actual)==0&&actual&&CFEqual(actual,id(hevc))&&
          VTSessionCopyProperty(s,kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder,nullptr,&hw)==0&&hw==kCFBooleanTrue;
  if(actual)CFRelease(actual);
  if(hw)CFRelease(hw);
  fprintf(stderr,"A16 NVENC %s verified=%d\n",hevc?"HEVC":"H264",ok);
  return ok;
}
}
