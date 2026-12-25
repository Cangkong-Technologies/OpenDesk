#include "cadence.hpp"
#include <cassert>
#ifdef _WIN32
#define setenv(k,v,overwrite) _putenv_s(k,v)
#define unsetenv(k) _putenv_s(k,"")
#endif
int main() {
  using namespace od_cadence;
  unsetenv("OPENDESK_A16");
  setenv("OD_LIMIT","6",1);
  assert(cap(0)==0);
  setenv("OPENDESK_A16","1",1);
  assert(cap(0)==6000000 && cap(3500000)==3500000 && cap(9000000)==6000000);
  unsetenv("OD_SMOOTH");
  assert(adapt(30,6000000,30,60,false)==30);
  setenv("OD_SMOOTH","1",1);
  assert(adapt(30,6000000,30,60,false)==60);
  assert(adapt(30,6000000,30,60,true)==30);
  assert(adapt(30,6000000,30,30,false)==30);
  assert(adapt(20,4400000,60,60,false)==60);
  assert(adapt(20,4400000,45,60,false)==45);
  assert(adapt(15,2600000,45,60,false)==30);
  assert(adapt(8,1400000,30,60,false)==8);
  setenv("OD_LIMIT","8",1);
  assert(cap(0)==8000000 && cap(6000000)==6000000);
  setenv("OD_LIMIT","80",1);
  assert(cap(0)==0 && adapt(30,6000000,60,60,false)==30);
}
