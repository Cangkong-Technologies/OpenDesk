#include "vt.hpp"
#include <chrono>
#include <vector>
#include <algorithm>
#include <atomic>
#include <array>
#include <mutex>
#include <cstring>
#include <sys/stat.h>
#include "rtp_packetizer_h265.h"
#include "rtp_timestamp.h"
using Clock=std::chrono::steady_clock;
constexpr size_t W=1920,H=1080;
static std::mutex guard;
static unsigned count,errors,idrs,peak;
static size_t bytes,packets;
static auto pack=minirtc::RtpPacketizer::Create(minirtc::rtp::H265,17,true);
static minirtc::RtpTimestampGenerator stamps(minirtc::rtp::kVideoPayloadTypeFrequency,1000);
static Clock::time_point start;
static void got(void*,void*,OSStatus status,VTEncodeInfoFlags flags,CMSampleBufferRef sample){
  std::lock_guard<std::mutex> g(guard);
  if(status||!sample||(flags&kVTEncodeInfo_FrameDropped)){++errors;return;}
  auto db=CMSampleBufferGetDataBuffer(sample);
  size_t size=db?CMBlockBufferGetDataLength(db):0;
  std::vector<uint8_t> av(size),au;
  if(!size||CMBlockBufferCopyDataBytes(db,0,size,av.data())){++errors;return;}
  auto add=[&](const uint8_t*p,size_t n){
    au.insert(au.end(),{0,0,0,1});au.insert(au.end(),p,p+n);
  };
  bool key=false;
  for(size_t i=0;i<size;){
    if(size-i<4){++errors;return;}
    unsigned n;memcpy(&n,&av[i],4);n=CFSwapInt32BigToHost(n);i+=4;
    if(n<2||n>size-i){++errors;return;}
    int type=(av[i]>>1)&63;
    if((type==19||type==20)&&!key){
      key=true;
      for(int j=0;j<3;j++){
        const uint8_t* p=nullptr;size_t len=0;
        if(CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(CMSampleBufferGetFormatDescription(sample),j,&p,&len,nullptr,nullptr)||!p||!len){++errors;return;}
        add(p,len);
      }
    }
    add(&av[i],n);i+=n;
  }
  auto pts=CMSampleBufferGetPresentationTimeStamp(sample);
  auto timestamp=stamps.TimestampForCaptureTimeUs(CMTimeConvertScale(pts,1000000,kCMTimeRoundingMethod_Default).value+1000000);
  pack->SetIsKeyFrame(key);
  auto batch=pack->Build(au.data(),au.size(),timestamp,true);
  if(batch.empty()||batch.size()>minirtc::rtp::kMaxVideoPacketsPerFrame){++errors;return;}
  packets+=batch.size();bytes+=au.size();idrs+=key;peak=std::max(peak,(unsigned)au.size());
  if(!count)fprintf(stderr,"first_ms=%.1f first_idr=%d\n",std::chrono::duration<double,std::milli>(Clock::now()-start).count(),key);
  ++count;
}
int main(){
  if(geteuid()==0||!pack||!pack->SetMaxPayloadSize(1100))return 2;
  auto spec=CFDictionaryCreateMutable(nullptr,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
  if(!a16::setup(spec,true))return 3;
  VTCompressionSessionRef enc=nullptr;
  auto rc=VTCompressionSessionCreate(nullptr,W,H,kCMVideoCodecType_HEVC,spec,nullptr,nullptr,got,nullptr,&enc);
  CFRelease(spec);
  if(rc||!a16::check(enc,true))return 4;
  auto prop=[&](CFStringRef k,int v){
    auto n=CFNumberCreate(nullptr,kCFNumberIntType,&v);
    auto r=VTSessionSetProperty(enc,k,n);CFRelease(n);return r;
  };
  if(VTSessionSetProperty(enc,kVTCompressionPropertyKey_RealTime,kCFBooleanTrue)||
     VTSessionSetProperty(enc,kVTCompressionPropertyKey_AllowFrameReordering,kCFBooleanFalse)||
     prop(kVTCompressionPropertyKey_AverageBitRate,6000000)||
     prop(kVTCompressionPropertyKey_ExpectedFrameRate,60)||
     prop(kVTCompressionPropertyKey_MaxKeyFrameInterval,60)||
     VTCompressionSessionPrepareToEncodeFrames(enc))return 5;
  std::vector<uint8_t> data(W*H*3/2);
  unsigned n=0;
  while(fread(data.data(),1,data.size(),stdin)==data.size()){
    if(!n)start=Clock::now();
    CVPixelBufferRef b=nullptr;
    if(CVPixelBufferCreate(nullptr,W,H,kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,nullptr,&b)||CVPixelBufferLockBaseAddress(b,0))return 6;
    for(unsigned plane=0;plane<2;plane++){
      auto p=(uint8_t*)CVPixelBufferGetBaseAddressOfPlane(b,plane);
      auto stride=CVPixelBufferGetBytesPerRowOfPlane(b,plane);
      if(!p||stride<W)return 7;
      for(unsigned y=0;y<(H>>plane);y++)memcpy(p+y*stride,data.data()+plane*W*H+y*W,W);
    }
    CVPixelBufferUnlockBaseAddress(b,0);
    rc=VTCompressionSessionEncodeFrame(enc,b,CMTimeMake(n++,60),CMTimeMake(1,60),nullptr,nullptr,nullptr);
    CVPixelBufferRelease(b);
    if(rc)return 8;
  }
  if(VTCompressionSessionCompleteFrames(enc,kCMTimeInvalid))return 9;
  VTCompressionSessionInvalidate(enc);CFRelease(enc);
  std::lock_guard<std::mutex> g(guard);
  if(n<2)return 10;
  double sec=std::chrono::duration<double>(Clock::now()-start).count();
  printf("1080p submitted=%u packetized=%u errors=%u idr=%u peak=%u packets=%zu rate=%.3f Mbps fps=%.3f\n",n,count,errors,idrs,peak,packets,8e-6*bytes/sec,(n-1)/sec);
  return n==count&&idrs&&!errors?0:11;
}
