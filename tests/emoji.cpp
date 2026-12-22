#include "conversation.h"
#include "emoji_scan.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <zlib.h>

using namespace charm;
using namespace emoji;
static Key key(const std::string& s) {
  assert(s.size() <= CHARM_EMOJI_BYTES);
  Key result = {};
  result.length = uint8_t(s.size());
  memcpy(result.text,s.data(),s.size());
  assert(result.valid());
  return result;
}

static const char* examples[] = {
  "😊","🐰","👍","☀️","❤️","🎉","🍣","🥺","🇯🇵","👍🏽","👩‍💻","👨‍👩‍👧‍👦","1️⃣"
};

static void framing() {
  for (auto s: {"","A","家","3","#","☀","☀︎","❤","©","🇯","😊︎","👍︎","✈︎"})
    assert(!Typeface::emojiBytes(s));
  for (auto s: examples) {
    auto joined = std::string(s)+s;
    assert(Typeface::emojiBytes(joined.c_str()) == strlen(s));
    auto partial = key(s);
    assert(charmEmojiLength(partial.text,partial.length) == partial.length);
    assert(charmEmojiLength(partial.text,partial.length-1) < partial.length);
  }
  Requests q = {};
  Key symbol = key("😊");
  assert(q.queue(symbol));
  const uint8_t* answer[batchSize];
  uint8_t response[sizeof(Key)+1+imageBytes] = {};
  auto encoded = q.pending.encode(response);
  assert(q.pending.decode(response,encoded+1,answer) && !answer[0]);
  q.missing(symbol);
  assert(q.finish(0,200) && !q.queue(symbol));
  q.reconnect(500);
  assert(q.queue(symbol));
  response[encoded]=1;
  assert(q.pending.decode(response,encoded+1+imageBytes,answer) && answer[0] && q.finish(500,200));

  Batch request = {};
  assert(request.add(key("🇯🇵")) && !request.add(key("🇯🇵")) && request.add(key("👩‍💻")));
  uint8_t out[Batch::maxRequest];
  size_t n = request.encode(out);
  assert(n == 2+strlen("🇯🇵👩‍💻"));
  std::vector<uint8_t> reply(out,out+9);
  reply.push_back(1);
  reply.resize(reply.size()+imageBytes,0x2a);
  reply.insert(reply.end(),out+9,out+n);
  reply.push_back(0);
  const uint8_t* cells[batchSize];
  assert(request.decode(reply.data(),reply.size(),cells) && cells[0][10]==42 && !cells[1]);
  for (size_t i=0; i<reply.size(); ++i) assert(!request.decode(reply.data(),i,cells));
  reply[9]=2;
  assert(!request.decode(reply.data(),reply.size(),cells));
  reply[9]=1;
  reply[1]^=1;
  assert(!request.decode(reply.data(),reply.size(),cells));
  reply[1]^=1;
  reply.push_back(0);
  assert(!request.decode(reply.data(),reply.size(),cells));
  for (int i=0; i<6; ++i) assert(request.add(key(examples[i])));
  assert(!request.add(key("🍣")));
}

struct Disk {
  std::vector<Record> records;
  size_t writes, erases;
  bool fail;
  Disk():records(slots),writes(0),erases(0),fail(false) {
    memset(records.data(),255,slots*sector);
  }
  bool read(size_t i, Record& r) { r=records.at(i); return true; }
  bool erase(size_t i) {
    ++erases;
    memset(&records.at(i),255,sector);
    return true;
  }
  bool write(size_t i, const Record& r) {
    ++writes;
    memcpy(&records.at(i), &r, fail ? sector/2 : sector);
    return !fail;
  }
  bool digest(const Record& r, uint8_t* out) {
    // Detect damaged records without coupling the native test to ESP-IDF.
    auto value=crc32(0,reinterpret_cast<const Bytef*>(&r),offsetof(Record,hash));
    memset(out,0,32);
    memcpy(out,&value,sizeof(value));
    return true;
  }
};

static void storage() {
  uint8_t owner[32]={1},other[32]={2};
  uint8_t tile[imageBytes]={7};
  Disk s;
  Index index;
  s.records[0].padding[2]=6;
  assert(index.open(s,owner) && index.count==0);
  s.fail=true;
  Key firstKey=key("🇯🇵");
  assert(!index.save(s,firstKey,tile));
  assert(index.open(s,owner) && index.find(firstKey)<0);
  s.fail=false;
  assert(index.save(s,firstKey,tile));
  assert(index.save(s,firstKey,tile) && s.writes==2 && !s.erases);
  assert(index.open(s,owner) && index.load(s,index.find(firstKey))[0]==7);
  assert(index.open(s,other) && index.find(firstKey)<0);
  assert(index.save(s,firstKey,tile) && !s.erases);
  assert(index.open(s,owner) && index.count==1);
  s.records.at(index.find(firstKey)).pixels[3]^=1;
  assert(!index.load(s,index.find(firstKey)));
  assert(index.open(s,owner) && index.count==0);
  std::vector<Key> keys;
  for (unsigned cp=0x1f300; cp<0x1fbff && keys.size()<capacity+2; ++cp) {
    char text[]={char(0xf0|(cp>>18)),char(0x80|((cp>>12)&63)),char(0x80|((cp>>6)&63)),char(0x80|(cp&63)),0};
    if (Typeface::emojiBytes(text)==4) keys.push_back(key(text));
  }
  assert(keys.size()>capacity);
  for (size_t i=0;i<capacity;i++) assert(index.save(s,keys[i],tile));
  assert(index.count==capacity && !s.erases && index.open(s,owner));
  for (size_t i=0;i<capacity;i++) index.pin(keys[i]);
  assert(!index.save(s,keys[capacity],tile) && !s.erases);
  index.unpin();
  for (size_t i=1;i<capacity;i++) index.pin(keys[i]);
  assert(index.save(s,keys[capacity],tile) && s.erases==1);
  assert(index.open(s,owner) && index.count==capacity && index.find(keys[0])<0);
  for (size_t i=1;i<=capacity;++i) assert(index.load(s,index.find(keys[i]))[0]==7);
  assert(s.records[0].padding[2]==6);
  assert(index.open(s,other) && index.count==1 && index.load(s,index.find(firstKey))[0]==7);
  for (int px:{19,26,30,34}) {
    int count=0;
    memset(tile,0,sizeof(tile));
    paint(tile,px,0x2945,[&](int x,int y,uint16_t c){
      assert(x>=0 && y>=0 && x<px && y<px && c==0x2945);
      ++count;
    });
    assert(count==px*px);
    for (size_t i=0;i<sizeof(tile);i+=3) {tile[i+1]=0xf8;tile[i+2]=255;}
    paint(tile,px,0x2945,[](int,int,uint16_t c){assert(c==0xf800);});
  }
  printf("Offline storage: %zu slots, %zu retained after overflow\n",slots,capacity);
}

static History h;
static Conversation chat;
static int paints;
static bool tile(const char* s,size_t n,int,int,int px,uint16_t) {
  assert(n==charmEmojiLength(s,n) && px>=26 && px<=34);
  ++paints;
  return true;
}

static bool offline(const char*,size_t,int,int,int,uint16_t) { return false; }

static std::vector<int> mask(Typeface& f, const char* s, bool emoji, int size) {
  auto line = f.measure(s,0,size,0,emoji);
  if (emoji) assert(line.width == size);
  std::vector<int> pixels;
  int origin = 0;
  f.paint(s,0,line,0,0,[&](int x,int y,int v) {
    if (pixels.empty()) origin=y*128+x;
    pixels.push_back((y*128+x-origin)*16+v);
  },emoji ? offline : nullptr);
  assert(!pixels.empty());
  return pixels;
}

static void layout() {
  std::ifstream file(".runtime/font.bin", std::ios::binary);
  std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
  std::vector<uint8_t> cache(Typeface::cacheBytes);
  Typeface f;
  assert(f.begin(bytes.data(),bytes.size(),cache.data(),[](uint8_t* out,size_t cap,const uint8_t* in,size_t n){
    uLongf len=cap;
    return uncompress(out,&len,in,n)==Z_OK?size_t(len):size_t(0);
  }));
  for (int px : {26,30,34}) {
    for (const auto& pair : {std::make_pair("1️⃣","1"),std::make_pair("©️","©"),
                             std::make_pair("☀️","☀"),std::make_pair("👨‍👩‍👧‍👦","□")}) {
      assert(mask(f,pair.first,true,px)==mask(f,pair.second,false,px));
    }
  }
  for (int size=0;size<3;++size) for (const auto& star : {"⭐","⚡"}) {
    std::string prefix;
    for (int i=0;i<13;++i) {
      auto plain = prefix+star;
      auto marked = plain+"\xef\xb8\x8f";
      assert(Typeface::emojiBytes(marked.c_str()+prefix.size()) == strlen(star));
      assert(chat.build(h,f,0,size,"Q",plain.c_str()));
      auto b=chat.bubbles[1];
      assert(chat.build(h,f,0,size,"Q",marked.c_str()));
      auto withSelector=chat.bubbles[1];
      assert(b.lines==withSelector.lines && b.width==withSelector.width);
      char last[Conversation::lineBytes+1];
      chat.line(withSelector,b.lines-1,last);
      assert(strstr(last,(std::string(star)+"\xef\xb8\x8f").c_str()));
      prefix+="字";
    }
  }
  for (auto loc:{0,4,1}) for (int size=0;size<3;++size) for (auto s:examples) {
    std::string pre;
    for (int i=0;i<23;++i) {
      auto message=pre+s+"abc";
      assert(chat.build(h,f,loc,size,"Q",message.c_str()));
      const auto& b=chat.bubbles[1];
      paints=0;
      std::string joined;
      for (int j=0;j<b.lines;++j) {
        char run[Conversation::lineBytes+1];
        chat.line(b,j,run);
        joined+=run;
        auto l=f.measure(run,loc,chat.pixels,b.width-32,true);
        f.paint(run,loc,l,0,0,[](int,int,int){},tile);
      }
      assert(paints==1 && joined==message);
      pre+=loc==0?"字":loc==4?"好":"w";
    }
  }
  std::string limit;
  while (limit.size()+strlen("👨‍👩‍👧‍👦")<=voice::maxAnswer) limit+="👨‍👩‍👧‍👦";
  limit.resize(voice::maxAnswer,'x');
  assert(chat.build(h,f,0,0,"Q",limit.c_str()));
  std::string joined;
  auto& b=chat.bubbles[1];
  for (int i=0;i<b.lines;++i) {
    char run[Conversation::lineBytes+1];
    chat.line(b,i,run);
    joined+=run;
  }
  assert(joined==limit);
}
int main() {framing();storage();layout();}
