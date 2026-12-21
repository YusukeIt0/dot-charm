#include "voice.h"
#include <cassert>
#include <string>
int main() {
  using namespace voice;
  assert(submit(true,false,false,2200,30000));
  assert(!submit(true,false,true,2200,30000));
  assert(!submit(false,false,false,500,30000));
  assert(!submit(true,true,false,30000,30000));
  char* answer = nullptr;
  char sample[] = "質問\0返答";
  assert(split(sample,sizeof(sample)-1,answer));
  assert(!strcmp(answer,"返答"));
  assert(!split(sample,sizeof(sample),answer));
  assert(!split(sample,6,answer));
  std::string max(maxQuestion,'q');
  max += '\0'; max += std::string(maxAnswer,'a'); max += '\0';
  assert(split(&max[0],max.size()-1,answer));
  assert(!split(&max[0],max.size(),answer));
}
