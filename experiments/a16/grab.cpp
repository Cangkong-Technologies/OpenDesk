#include <Accelerate/Accelerate.h>
#include <IOKit/IOKitLib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <grp.h>
#include <chrono>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <cerrno>
#include <csignal>

// NMGopFB four-slot QHD reader ABI. This executable never opens a network socket.
struct Ring {
  uint64_t latest, versions[4];
  uint32_t pins[4];
  unsigned char padding[4096-56], pixels[4][2560*1440*4];
};
static_assert(sizeof(Ring)==4096+4*2560*1440*4);
static constexpr unsigned W=1920,H=1080;
using Clock=std::chrono::steady_clock;
static bool emit(const uint8_t *p,size_t len) {
  while(len){
    auto n=write(STDOUT_FILENO,p,len);
    if(n<0 && errno==EINTR)continue;
    if(n<=0)return false;
    p+=n;len-=n;
  }
  return true;
}
int main(int argc,char** argv) {
  struct stat st{};
  if(argc!=2||fstat(1,&st)||!S_ISFIFO(st.st_mode)||geteuid()!=0 ||
     !getenv("SUDO_UID")||!getenv("SUDO_GID"))return 2;
  const int seconds=atoi(argv[1]);
  const uid_t uid=atoi(getenv("SUDO_UID"));
  const gid_t gid=atoi(getenv("SUDO_GID"));
  if(uid<501||uid>INT32_MAX||!gid||gid>INT32_MAX||seconds<1||seconds>300)return 3;
  alarm(seconds+10);
  auto svc=IOServiceGetMatchingService(0,IOServiceMatching("NMGopFB"));
  io_connect_t c=0;
  if(!svc||IOServiceOpen(svc,mach_task_self(),0x4e4d5231,&c))return 4;
  IOObjectRelease(svc);
  mach_vm_address_t a=0;
  mach_vm_size_t size=0;
  if(IOConnectMapMemory64(c,0,mach_task_self(),&a,&size,kIOMapAnywhere|kIOMapReadOnly) ||
     !a||size!=sizeof(Ring))return 5;
  if(setgroups(1,&gid)||setgid(gid)||setuid(uid)||geteuid()!=uid||getuid()!=uid)return 6;
  const auto* ring=reinterpret_cast<const Ring*>(a);
  std::vector<uint8_t> scale(W*H*4),nv(W*H*3/2);
  vImage_Buffer dst{scale.data(),H,W,W*4},y{nv.data(),H,W,W},uv{nv.data()+W*H,H/2,W/2,W};
  vImage_ARGBToYpCbCr conversion{};
  vImage_YpCbCrPixelRange range={16,128,219,224,255,0,255,0};
  if(vImageConvert_ARGBToYpCbCr_GenerateConversion(kvImage_ARGBToYpCbCrMatrix_ITU_R_709_2,
    &range,&conversion,kvImageARGB8888,kvImage420Yp8_CbCr8,kvImageNoFlags))return 7;
  const uint8_t channels[]={3,2,1,0};
  signal(SIGPIPE,SIG_IGN);
  uint64_t last=0;
  unsigned sent=0,unique=0,steady=0,updates=0;
  Clock::time_point warm{};
  auto start=Clock::now(),target=start;
  const auto interval=std::chrono::nanoseconds(16666667);
  while(Clock::now()<start+std::chrono::seconds(seconds)){
    std::this_thread::sleep_until(target);
    const auto tick=Clock::now();
    if(tick>target+interval)target=tick;
    target+=interval;
    uint64_t n,args[2]={0,0};
    do {
      n=args[0]=__atomic_load_n(&ring->latest,__ATOMIC_ACQUIRE);
      if(n&&IOConnectCallScalarMethod(c,1,args,2,nullptr,nullptr)==0)break;
      if(Clock::now()>tick+std::chrono::seconds(2))return 8;
      usleep(150);
    }while(true);
    vImage_Buffer src{const_cast<unsigned char*>(ring->pixels[n&3]),1440,2560,2560*4};
    auto err=vImageScale_ARGB8888(&src,&dst,nullptr,kvImageNoFlags);
    if(IOConnectCallScalarMethod(c,2,args,2,nullptr,nullptr)||err)return 9;
    if(vImageConvert_ARGB8888To420Yp8_CbCr8(&dst,&y,&uv,&conversion,channels,kvImageNoFlags))return 10;
    if(!emit(nv.data(),nv.size()))break;
    ++sent;unique+=last!=n;
    if(sent==120) warm=Clock::now();
    if(sent>120){++steady;updates+=last!=n;}
    last=n;
  }
  IOServiceClose(c);
  double dt=std::chrono::duration<double>(Clock::now()-start).count();
  fprintf(stderr,"grab frames=%u publications=%u fps=%.2f publications_per_sec=%.2f\n",sent,unique,sent/dt,unique/dt);
  if(steady){
    double t=std::chrono::duration<double>(Clock::now()-warm).count();
    fprintf(stderr,"steady_frames=%u unique=%u fps=%.2f new_per_sec=%.2f\n",steady,updates,steady/t,updates/t);
  }
  return sent?0:11;
}
