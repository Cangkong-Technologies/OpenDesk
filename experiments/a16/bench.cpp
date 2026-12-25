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
static const bool hevc=getenv("OD_TEST_AVC")==nullptr;
static auto pack=minirtc::RtpPacketizer::Create(hevc?minirtc::rtp::H265:minirtc::rtp::H264,17,true);
static std::atomic<unsigned> decoded{0},bad{0};
static VTDecompressionSessionRef decoder=nullptr;
static void decode(void*,void*,OSStatus status,VTDecodeInfoFlags,CVImageBufferRef image,CMTime,CMTime){
  if(status||!image||CVPixelBufferGetWidth(image)!=W||CVPixelBufferGetHeight(image)!=H)++bad;
  else ++decoded;
}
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
    int type=hevc?(av[i]>>1)&63:av[i]&31;
    if((hevc?(type==19||type==20):type==5)&&!key){
      key=true;
      for(int j=0;j<(hevc?3:2);j++){
        const uint8_t* p=nullptr;size_t len=0;
        auto fmt=CMSampleBufferGetFormatDescription(sample);
        OSStatus rc=hevc?CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(fmt,j,&p,&len,nullptr,nullptr):CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmt,j,&p,&len,nullptr,nullptr);
        if(rc||!p||!len){++errors;return;}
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
  if(!decoder){
    VTDecompressionOutputCallbackRecord rec={decode,nullptr};
    if(VTDecompressionSessionCreate(nullptr,CMSampleBufferGetFormatDescription(sample),nullptr,nullptr,&rec,&decoder))++bad;
  }
  if(decoder&&VTDecompressionSessionDecodeFrame(decoder,sample,kVTDecodeFrame_EnableAsynchronousDecompression,nullptr,nullptr))++bad;
  packets+=batch.size();bytes+=au.size();idrs+=key;peak=std::max(peak,(unsigned)au.size());
  if(!count)fprintf(stderr,"first_ms=%.1f first_idr=%d bytes=%zu packets=%zu\n",std::chrono::duration<double,std::milli>(Clock::now()-start).count(),key,au.size(),batch.size());
  ++count;
}
int main(){
  if(geteuid()==0||!pack||!pack->SetMaxPayloadSize(1100))return 2;
  auto spec=CFDictionaryCreateMutable(nullptr,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
  if(!a16::setup(spec,hevc))return 3;
  VTCompressionSessionRef enc=nullptr;
  auto rc=VTCompressionSessionCreate(nullptr,W,H,hevc?kCMVideoCodecType_HEVC:kCMVideoCodecType_H264,spec,nullptr,nullptr,got,nullptr,&enc);
  CFRelease(spec);
  if(rc||!a16::check(enc,hevc))return 4;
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
  if(decoder){
    VTDecompressionSessionFinishDelayedFrames(decoder);
    VTDecompressionSessionWaitForAsynchronousFrames(decoder);
    VTDecompressionSessionInvalidate(decoder);CFRelease(decoder);
  }
  printf("local VT decode 1920x1080=%u errors=%u\n",decoded.load(),bad.load());
  double sec=std::chrono::duration<double>(Clock::now()-start).count();
  printf("1080p submitted=%u packetized=%u errors=%u idr=%u peak=%u packets=%zu rate=%.3f Mbps fps=%.3f\n",n,count,errors,idrs,peak,packets,8e-6*bytes/sec,(n-1)/sec);
  return n==count&&idrs&&!errors&&decoded==count&&!bad?0:11;
}
