#include <Arduino.h>
#include <M5Unified.h>
#include <Preferences.h>
#include "connectivity.h"
#include "clock_editor.h"
#include "display_startup.h"
#include "display_idle.h"
#include "interface.h"
#include "orientation.h"
#include "settings_summary.h"
#include "conversation.h"
#include "image_view.h"
#include "watch_image.h"
#include "watch_history.h"
#include "watch_inbox.h"
#include "watch_emoji.h"
#include "emoji_cache.h"
#include "watch_pet.h"
#include "wireless.h"
#ifdef CHARM_WIRELESS
#include "update_copy.h"
#endif
#include "watch_voice.h"
#include "watch_feedback.h"
#include "watch_transport.h"
#include "voice_copy.h"
#include <new>
#include "standby.h"
#include "charm_assets.h"
#include "typeface.h"
#include <esp_partition.h>
#include <esp32s3/rom/miniz.h>

using charm::Screen;
extern "C" const uint32_t charm_atlas_bytes;
extern "C" const uint32_t charm_default_language;

namespace {
bool expanderReady = false;
uint32_t expanderWaitMs = 0;

void prepareDisplayBus() {
  // StopWatch internal I2C. Probe M5IOE1 before board detection (m5stack/M5GFX#466).
  constexpr int port = 1, sda = 47, scl = 48;
  const uint32_t start = millis();
  if (lgfx::i2c::init(port, sda, scl).has_value()) {
    expanderReady = charm::waitForDisplayExpander(millis, [] {
      return lgfx::i2c::readRegister8(port, 0x4f, 0x03, 100000).has_value();
    }, delay);
    lgfx::i2c::release(port);
  }
  expanderWaitMs = millis() - start;
}

#ifdef CHARM_WIRELESS
bool petAvailable() { return wireless::fallback != nullptr; }
const uint16_t* artwork() { return wireless::fallback; }
#else
bool petAvailable() { return charm_atlas_bytes == 13 * 192 * 208 * 2; }
const uint16_t* artwork() { return reinterpret_cast<const uint16_t *>(charm_atlas); }
#endif
charm::Interface ui;
charm::DisplayIdle displayIdle;
charm::WakeGreeting greeting;
charm::RedButton redButton;
bool redReady = false;
M5Canvas frame(&M5.Display);
Preferences prefs;
bool persistent = false;
bool settingSaveFailed = false;
bool clockSet = false;
constexpr uint16_t mint = 0x7f79, pale = 0xe73c, ink = 0x0944, gray = 0x2945;
constexpr int center = 233;
enum Copy {
  Native, Settings, Language, TextSize, Small, Medium, Large, Example, Question, Answer,
  MicTest, LocalOnly, MicError, Searching, Empty, ScanFailed, Back, TimeNotSet,
  Question30, Answer30, Question34, Answer34, DateTime, Join, Joining, Connected, JoinFailed,
  Password, Forget, Offline, Rescan, ForgetPrompt, PickRegion, Unsupported, Reconnect,
  SaveFailed, Automatic, City, DateLabel, TimeLabel, Done, InvalidTime, ZoneUnset
};

uint16_t mix565(uint16_t fg, uint16_t bg, int weight) {
  const int inverse = 15 - weight;
  return ((((fg >> 11) * weight + (bg >> 11) * inverse) / 15) << 11) |
         (((((fg >> 5) & 63) * weight + ((bg >> 5) & 63) * inverse) / 15) << 5) |
         (((fg & 31) * weight + (bg & 31) * inverse) / 15);
}

charm::Typeface typeface;

size_t inflateBlock(uint8_t *dest, size_t capacity, const uint8_t *src, size_t size) {
  static tinfl_decompressor state;
  tinfl_init(&state);
  const auto status = tinfl_decompress(&state, src, &size, dest, dest, &capacity,
      TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  return status == TINFL_STATUS_DONE ? capacity : 0;
}

bool startTypeface() {
  const auto *partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
      ESP_PARTITION_SUBTYPE_ANY, "typeface");
  const void *data = nullptr;
  static spi_flash_mmap_handle_t handle;
  if (!partition || esp_partition_mmap(partition, 0, charm::fontBytes,
      SPI_FLASH_MMAP_DATA, &data, &handle) != ESP_OK) return false;
  auto *cache = static_cast<uint8_t *>(ps_malloc(charm::Typeface::cacheBytes));
  if (!typeface.begin(static_cast<const uint8_t *>(data), charm::fontBytes, cache, inflateBlock))
    return false;
  for (uint32_t cp : {0x30, 0x41, 0x8a2d, 0x20bb7, 0xd55c, 0x25a1}) {
    auto id = typeface.lookup(cp, 0);
    charm::Glyph g;
    if (!id || !typeface.load(id, g) || !g.width || !g.height) return false;
  }
  return true;
}

enum class Alignment { Center, Left, Right, Key };
bool paintEmoji(const char* text, size_t bytes, int x, int y, int px, uint16_t bg) {
  auto pixels = emoji::lookup(text, bytes);
  if (!pixels) return false;
  emoji::paint(pixels, px, bg, [&](int c, int r, uint16_t color) {
    frame.drawPixel(x+c, y+r, color);
  });
  return true;
}

void textLine(const char *text, int x, int y, int pixels = 30, uint16_t fg = TFT_WHITE,
              uint16_t bg = TFT_BLACK, int limit = 340, int locale = -1, Alignment align = Alignment::Center,
              bool conversation = false) {
  if (locale < 0) locale = ui.language;
  auto line = typeface.measure(text, locale, pixels, limit, conversation);
  uint16_t shades[16];
  for (int i = 1; i < 16; ++i) shades[i] = mix565(fg, bg, i);
  if (align == Alignment::Key) y = charm::Typeface::keyCenterY(line, y);
  const bool right = align == Alignment::Right;
  if (align == Alignment::Left) x += line.width / 2;
  int left = right ? x - limit : x - limit / 2;
  if (right) x -= (line.width + 1) / 2;
  typeface.paint(text, locale, line, x, y, [&](int col, int row, int level) {
    if (col >= left && col < left + limit) frame.drawPixel(col, row, shades[level]);
  }, conversation ? paintEmoji : nullptr, bg);
}

void label(int index, int x, int y, uint16_t fg = TFT_WHITE, uint16_t bg = TFT_BLACK,
           int locale = -1) {
  if (locale < 0) locale = ui.language;
  const auto &run = labels[locale][index];
  textLine(run.text, x, y, run.size, fg, bg, run.limit, locale);
}

void companion(int y, int width, int pose) {
  if (!watchpet::pixels() && !petAvailable()) {
    int radius = width / 4;
    frame.fillCircle(center, y, radius, mint);
    for (int side : {-1, 1}) frame.fillCircle(center + side * radius / 3, y, radius / 10, ink);
    return;
  }
  const auto *pixels = (watchpet::pixels() ? watchpet::pixels() : artwork())
                       + pose * 192 * 208;
  // The atlas stores native RGB565. An untyped uint16_t row defaults to wire byte order.
  lgfx::rgb565_t line[340];
  for (int row = 0; row < width * 208 / 192; ++row) {
    int source = row * 192 / width * 192;
    for (int col = 0; col < width; ++col) line[col] = pixels[source + col * 192 / width];
    frame.pushImage(center - width / 2, y + row - width * 65 / 100, width, 1, line);
  }
}

// A failed credential save still leaves an active Wi-Fi connection.
bool connected() {
  return device::link == device::Link::Online || device::link == device::Link::SaveError;
}

void drawStatus(uint32_t now) {
  // Read the power controller independently of the companion's animation rate.
  static uint32_t lastRead = 0;
  static int level = -1;
  static bool charging = false;
  if (!lastRead || now - lastRead >= 2000) {
    level = M5.Power.getBatteryLevel();
    charging = M5.Power.isCharging();
    lastRead = now;
  }

  const bool online = connected();
  const uint16_t signal = online ? TFT_WHITE : 0xad97;
  frame.fillArc(212, 42, 17, 15, 227, 313, signal);
  frame.fillArc(212, 42, 11, 9, 227, 313, signal);
  frame.fillCircle(212, 41, 2, signal);
  if (!online) {
    for (int i = -3; i <= 3; ++i) frame.drawLine(203+i, 26, 221+i, 43, TFT_BLACK);
    for (int i = -1; i <= 1; ++i) frame.drawLine(203+i, 26, 221+i, 43, signal);
  }

  frame.fillRoundRect(232, 27, 31, 17, 4, TFT_WHITE);
  frame.fillRoundRect(234, 29, 27, 13, 2, TFT_BLACK);
  frame.fillRoundRect(264, 32, 3, 7, 1, TFT_WHITE);
  const int width = charm::batteryWidth(level);
  if (width < 0) frame.fillRect(243, 34, 9, 2, pale);
  else if (width) frame.fillRect(236, 31, width, 9, charging ? mint : level < 20 ? 0xfb2b : TFT_WHITE);
  if (charging) {
    frame.fillTriangle(251, 23, 239, 37, 248, 37, TFT_BLACK);
    frame.fillTriangle(243, 48, 256, 32, 247, 32, TFT_BLACK);
    frame.fillTriangle(250, 24, 241, 36, 247, 36, TFT_WHITE);
    frame.fillTriangle(244, 46, 254, 33, 248, 33, TFT_WHITE);
  }
}

void settingsIcon(Screen target, int x, int y) {
  auto stroke = [&](int x0, int y0, int x1, int y1) {
    frame.drawWideLine(x + x0, y + y0, x + x1, y + y1, 1.0f, TFT_WHITE);
  };
  if (target == Screen::WiFi) {
    for (int r : {18, 12, 6}) frame.fillArc(x, y + 9, r, r - 2, 225, 315, TFT_WHITE);
    frame.fillSmoothCircle(x, y + 9, 2, TFT_WHITE);
  } else if (target == Screen::Update) {
    stroke(0, -11, 0, 6);
    stroke(-6, 0, 0, 6);
    stroke(6, 0, 0, 6);
    stroke(-10, 11, 10, 11);
  } else if (target == Screen::Settings) {
    frame.fillRoundRect(x - 6, y - 10, 12, 21, 3, TFT_WHITE);
    frame.fillRoundRect(x - 4, y - 8, 8, 17, 2, gray);
    for (int side : {-1, 1}) {
      stroke(9*side, -6, 10*side, 0);
      stroke(10*side, 0, 9*side, 6);
      stroke(13*side, -9, 15*side, 0);
      stroke(15*side, 0, 13*side, 9);
    }
  } else if (target == Screen::Display) {
    frame.fillRoundRect(x - 14, y - 10, 29, 20, 4, TFT_WHITE);
    frame.fillRoundRect(x - 12, y - 8, 25, 16, 2, gray);
    stroke(-6, 13, 6, 13);
  } else if (target == Screen::AutoOff) {
    frame.fillSmoothCircle(x, y, 12, TFT_WHITE);
    frame.fillSmoothCircle(x + 5, y - 4, 11, gray);
  } else if (target == Screen::Size) {
    auto letter = [&](int left, int w, int h) {
      stroke(left, 9, left + w / 2, 9 - h);
      stroke(left + w / 2, 9 - h, left + w, 9);
      stroke(left + 2, 9 - h / 3, left + w - 2, 9 - h / 3);
    };
    letter(-13, 10, 12);
    letter(-1, 14, 19);
  } else {
    frame.fillSmoothCircle(x, y, 12, TFT_WHITE);
    frame.fillSmoothCircle(x, y, 10, gray);
    if (target == Screen::Language) {
      frame.drawEllipse(x, y, 5, 11, TFT_WHITE);
      frame.drawEllipse(x, y, 6, 11, TFT_WHITE);
      stroke(-11, 0, 11, 0);
    } else {
      stroke(0, -6, 0, 0);
      stroke(0, 0, 5, 3);
    }
  }
}

void drawSwitch(int x, int y, bool enabled) {
  frame.fillRoundRect(x - 36, y - 20, 72, 40, 20, enabled ? mint : 0x632d);
  frame.fillCircle(x + (enabled ? 16 : -16), y, 16, TFT_WHITE);
}

void drawSettings(int pose) {
  using Menu = charm::SettingsMenu;
  using Text = charm::SettingsText;
  const auto& display = charm::displayCopy[ui.language];
  const bool sub = ui.screen == Screen::Display;
  if (sub) companion(68, 104, pose);
  else companion(53, 82, pose);
  if (settingSaveFailed) label(SaveFailed, center, sub ? 133 : 102);
  else if (sub) textLine(display.title, center, 133, 30);
  else label(Settings, center, 102);
  const auto& copy = labels[ui.language];
  char ssid[36];
  const char* network = copy[device::link == device::Link::Joining ? Joining : Offline].text;
  if (!sub && connected()) {
    charm::networkSummary(ssid, device::activeName.c_str(), typeface, ui.language);
    network = *ssid ? ssid : copy[Connected].text;
  }
  const auto page = ui.settingsPage;
  for (int row = 0; row < (sub ? 2 : Menu::count(page)); ++row) {
    const int y = sub ? Menu::displayRowY(row) : Menu::rowY(row);
    const int radius = Menu::pitch / 2 - 5;
    frame.fillSmoothRoundRect(Menu::left, y - radius, Menu::width, 2*radius+1, radius, gray);
    const auto target = sub ? (row ? Screen::AutoOff : Screen::Size) : Menu::target(page, row);
    settingsIcon(target, 95, y);
    const char *title, *value;
    switch (target) {
      case Screen::WiFi: title = "Wi-Fi"; value = network; break;
      case Screen::Display: title = display.title; value = ""; break;
      case Screen::AutoOff: title = display.autoOff; value = display.choices[ui.autoOff]; break;
      case Screen::Clock:
        title = copy[DateTime].text;
        value = charm::clockMode(ui.language, device::automatic);
        break;
#ifdef CHARM_WIRELESS
      case Screen::Update: title = wireless::copy[ui.language].title; value = ""; break;
#endif
      case Screen::Language: title = copy[Language].text; value = copy[Native].text; break;
      case Screen::Size: title = copy[TextSize].text; value = copy[Small + ui.size].text; break;
      case Screen::Settings:
        textLine(charm::vibrationTitle[ui.language], Text::left, y, Text::titlePx, TFT_WHITE,
                 gray, Text::switchLabelWidth, -1, Alignment::Left);
        drawSwitch(Text::switchX, y, ui.vibration);
        continue;
      default: continue;
    }
    Text fit(typeface, ui.language, title, value);
    // Allow for rounding when textLine converts the measured width back to pixels.
    textLine(title, Text::left, y, fit.titleSize, TFT_WHITE, gray,
             fit.titleWidth + 1, -1, Alignment::Left);
    textLine(value, Text::right, y, fit.valueSize, pale, gray,
             fit.valueWidth + 1, -1, Alignment::Right);
    frame.drawWideLine(376, y - 5, 381, y, 0.8f, pale);
    frame.drawWideLine(381, y, 376, y + 5, 0.8f, pale);
  }
  if (sub) {
    label(Back, center, Menu::displayBackY, mint);
    return;
  }
  const auto& speech = voice::copy[ui.language];
  textLine(page ? "<" : ">", page ? 160 : 306, Menu::pagerY);
  textLine(page ? "2/2" : "1/2", center, Menu::pagerY, 26, pale);
  textLine(speech.input, center, 405, 17, pale, TFT_BLACK, 205);
  textLine("Whisper small", center, 428, 18, TFT_WHITE, TFT_BLACK, 182);
}

void itemBackground(int y, bool selected) {
  frame.fillRoundRect(64, y - 29, 338, 59, 27, gray);
  if (selected) {
    frame.drawRoundRect(64, y - 29, 338, 59, 27, mint);
    frame.fillCircle(370, y, 6, mint);
  }
}

void item(int y, int index, bool selected = false, int locale = -1) {
  itemBackground(y, selected);
  label(index, center, y, selected ? mint : TFT_WHITE, gray, locale);
}

charm::Conversation* chat = nullptr;
charm::Scroll scroll;
charm::ImageTap imageTap;
uint32_t enlarged = 0;
unsigned restoredPictures = 0;

bool hasImage(uint32_t sequence) {
  int width, height;
  return watchimage::lookup(sequence, width, height) != nullptr;
}

bool drawImage(uint32_t sequence, int cx, int cy, int side) {
  int width, height;
  const auto* pixels = watchimage::lookup(sequence, width, height);
  if (!pixels) return false;
  auto rect = charm::ImageRect::fit(width, height, side, cx, cy);
  rect.paint<lgfx::rgb565_t>(pixels, width, height, [](int x, int y, int n, lgfx::rgb565_t* row) {
    frame.pushImage(x, y, n, 1, row);
  });
  return true;
}
bool chatReady = false;
uint32_t unread = 0, pendingAfter = UINT32_MAX;
uint32_t waitingSince = 0;

void openConversation(bool incoming = false, bool newReply = false) {
  const auto* history = device::history();
  if (!chat) {
    void* memory = ps_malloc(sizeof(charm::Conversation));
    if (memory) chat = new (memory) charm::Conversation;
  }
  int removed = 0;
  // Preserve the first visible row through eviction and late image arrivals.
  uint32_t anchor = 0;
  int oldTop = 0;
  bool answer = false;
  if (incoming && chatReady && history && history->bytes()) {
    const auto first = history->at(0).header.sequence;
    for (int i = 0; i < chat->count; ++i) {
      const auto& bubble = chat->bubbles[i];
      if (!bubble.sequence) break;
      if (bubble.sequence >= first) {
        if (bubble.top + bubble.height <= scroll.position) continue;
        anchor = bubble.sequence;
        answer = bubble.fromDot;
        oldTop = bubble.top;
        break;
      }
      removed = bubble.top + bubble.height + (bubble.fromDot ? 20 : 10);
    }
  }
  chatReady = history && chat && chat->build(*history, typeface, ui.language, ui.size,
                                             voice::question(), voice::answer(), pendingAfter);
  if (chatReady) {
    // Reserve the thumbnail space so the caption stays put when pixels arrive.
    chat->placeImages([](uint32_t id) {
      return hasImage(id) || (connected() && watchimage::pending(id));
    });
    for (int i = 0; anchor && i < chat->count; ++i) {
      const auto& b = chat->bubbles[i];
      if (b.sequence == anchor && b.fromDot == answer) {
        removed = oldTop - b.top;
        break;
      }
    }
  }
  if (chatReady && newReply) chat->layoutReply(scroll, removed, enlarged != 0);
  else scroll.layout(chatReady ? chat->height : 0, !incoming, removed, enlarged != 0);
}

void drawReplyDots(uint32_t now, int cx, int cy) {
  charm::ReplyDots::paint(now - waitingSince, cx, cy, [](int x, int y, uint8_t brightness) {
    frame.fillCircle(x, y, 6, frame.color565(brightness, brightness, brightness));
  });
}

void drawConversation(uint32_t now) {
  using namespace charm;
  if (enlarged && drawImage(enlarged, center, center, 320)) return;
  enlarged = 0;
  const auto& copy = historyCopy[ui.language];
  auto state = voice::state();
  const auto* message = voice::copy[ui.language].state[state];
  if (!chatReady || !chat->count || (state != voice::Idle && !voice::question() && voice::active(state))) {
    companion(158, 132, 12);
    if (state == voice::Waiting) drawReplyDots(now, center, 288);
    else textLine(state == voice::Idle ? (chatReady ? copy.empty : copy.error) : message, center, 288, 26);
    return;
  }
  // The Pet and title stay clear of the scrolling, clipped message area.
  companion(27, 38, 12);
  const char* title = copy.title;
  textLine(title, center, 58, 19, mint, TFT_BLACK, 210);
  frame.setClipRect(0, chatTop, frame.width(), chatHeight);
  int origin = chat->origin(scroll);
  for (int i = 0; i < chat->count; ++i) {
    const auto& b = chat->bubbles[i];
    int y = origin + b.top;
    if (y >= chatBottom) break;
    if (y + b.height <= chatTop) continue;
    const bool answer = b.fromDot;
    int x = answer ? Conversation::answerX : 396 - b.width;
    uint16_t bg = answer ? gray : mint;
    frame.fillRoundRect(x, y, b.width, b.height, 21, bg);
    if (b.waiting()) {
      drawReplyDots(now, x + b.width / 2, y + b.height / 2);
      continue;
    }
    if (b.image) {
      const int cx = x + b.width / 2, cy = y + b.height - 10 - Conversation::thumb / 2;
      if (!drawImage(b.sequence, cx, cy, Conversation::thumb)) {
        const int angle = (now / 210 % 6) * 60;
        frame.fillArc(cx, cy, 16, 12, angle, angle + 250, mint);
      } else {
        const int icon = Conversation::thumb / 2 - 21;
        frame.fillCircle(cx+icon, cy+icon, 15, gray);
        for (int dx : {-1, 1}) for (int dy : {-1, 1}) {
          frame.fillRect(cx+icon+dx*6-1, cy+icon+dy*8-1, 4, 2, TFT_WHITE);
          frame.fillRect(cx+icon+dx*8-1, cy+icon+dy*6-1, 2, 4, TFT_WHITE);
        }
      }
    }
    if (b.quote) {
      frame.fillRoundRect(x+15, y+12, 3, 23, 1, mint);
      char excerpt[100] = {};
      const char* p = b.quote;
      while (*p && *p != '\n' && *p != '\r' && p - b.quote < 90) {
        const char* end = p;
        const size_t n = Typeface::emojiBytes(p);
        if (n) end += n;
        else charm::nextChar(end);
        if (end - b.quote > 90) break;
        memcpy(excerpt, b.quote, end - b.quote);
        if (typeface.measure(excerpt, ui.language, 19, 0, true).width > 216) break;
        p = end;
      }
      strcpy(excerpt + (p - b.quote), *p ? "…" : "");
      textLine(excerpt, x+25, y+23, 19, pale, bg, 240, ui.language, Alignment::Left, true);
      y += 32;
    }
    int first = std::max(0, (chatTop - y - 10) / chat->pitch);
    for (int j = first; j < b.lines; ++j) {
      int cy = y + 10 + j * chat->pitch + chat->pitch / 2;
      if (cy - chat->pitch / 2 >= chatBottom) break;
      char line[Conversation::lineBytes + 1];
      chat->line(b, j, line);
      textLine(line, x + 16, cy, chat->pixels, answer ? TFT_WHITE : ink, bg,
               b.width - 32, ui.language, Alignment::Left, true);
    }
  }
  frame.clearClipRect();
  if (unread && scroll.position != scroll.end()) frame.fillCircle(center + 76, 58, 5, mint);
  if (state != voice::Idle && state != voice::Waiting)
    textLine(message, center, 411, 18, mint, TFT_BLACK, 249);
  if ((scroll.dragging || scroll.velocity) && scroll.end()) {
    const int bar = std::max(18, 260 * chatHeight / chat->height);
    int top = 103 + (260 - bar) * scroll.position / scroll.end();
    for (int y = top; y < top + bar; ++y) {
      int dx = int(sqrtf(224 * 224 - (y - center) * (y - center)));
      frame.drawFastHLine(center + dx, y, 3, pale);
    }
  }
}

int level = 0;

charm::Keyboard keyboard;
charm::Alignment alignment;
charm::Orientation orientation;
int alignX[4], alignY[4], step = 0;
uint32_t readyAt = 0;
int flashKey = charm::Keyboard::None;
uint32_t flashStart = 0;
bool controlFeedback = false;
String selected;
bool unsecured = false, supported = true, inRange = false, forgetFailed = false;
int region = 0;
bool redraw = false;

void button(int x, int y, int w, int index, bool active = false) {
  frame.fillRoundRect(x - w / 2, y - 24, w, 49, 22, active ? mint : gray);
  if (index >= 0) label(index, x, y, active ? ink : TFT_WHITE, active ? mint : gray);
}

// Network names are untrusted UTF-8. Do not pass them to a printf-style API.
void networkName(String name, int x, int y, int width, uint16_t bg = TFT_BLACK, int pixels = 24,
                 uint16_t color = TFT_WHITE) {
  for (unsigned i = 0; i < name.length(); ++i)
    if (uint8_t(name[i]) < 32 || name[i] == 127) name[i] = ' ';
  textLine(name.c_str(), x, y, pixels, color, bg, width);
}

void pageBar(int count) {
  const int pages = charm::pageCount(count);
  if (pages > 1) {
    char num[16];
    snprintf(num, sizeof(num), "%d/%d", ui.listPage + 1, pages);
    textLine("<", 124, 339);
    textLine(num, center, 339, 26, pale);
    textLine(">", 342, 339);
  }
  label(Back, center, 395, mint);
}

int linkText() {
  switch (device::link) {
    case device::Link::Joining: return Joining;
    case device::Link::Online: return Connected;
    case device::Link::Failed: return JoinFailed;
    case device::Link::SaveError: return SaveFailed;
    default: return Offline;
  }
}

bool online(const String& name) {
  return name == device::activeName && connected();
}

void drawWifi() {
  if (device::found > 0 && device::networks.failed) label(ScanFailed, center, 49);
  else textLine("Wi-Fi  2.4 GHz", center, 49);
  label(Rescan, center, 100, mint);
  if (device::found <= 0)
    label(device::found == device::storageError ? SaveFailed : device::found < 0 ? Searching :
          device::networks.failed ? ScanFailed : Empty,
          center, 218);
  for (int row = 0; row < 3; ++row) {
    int idx = ui.listPage * 3 + row;
    if (idx >= device::found) break;
    const auto& network = device::networks.rows[idx];
    int y = 161 + row * 58;
    bool current = online(network.name);
    button(center, y, 350, -1);
    networkName(network.name, center, y, 250, gray, 24,
                current ? mint : network.visible ? TFT_WHITE : 0x94b2);
    if (current) frame.fillCircle(90, y, 6, mint);
    if (!network.open) {
      frame.drawRoundRect(373, y - 11, 12, 15, 6, pale);
      frame.fillRoundRect(370, y - 3, 18, 14, 4, pale);
    }
  }
  pageBar(device::found);
}

void drawPassword() {
  if (!supported || unsecured) {
    networkName(selected, center, 70, 226);
    if (!supported) label(Unsupported, center, 210);
    else button(center, 220, 244, Join, true);
    label(Back, center, 395, mint);
    return;
  }
  using Key = charm::Keyboard;
  const int hit = controlFeedback ? flashKey : keyboard.candidate;
  const char* keys = keyboard.keys();
  if (Key::isLetterKey(hit)) {
    frame.fillRoundRect(180, 17, 106, 91, 29, mint);
    const char enlarged[] = {keys[hit], 0};
    if (keys[hit] == ' ') textLine("[ ]", center, 62, 38, ink, mint);
    else textLine(enlarged, center, 61, 64, ink, mint);
  } else {
    networkName(selected, center, 34, 196);
    if (keyboard.length == 0) label(Password, center, 74, pale);
    else if (keyboard.visible) {
      textLine(keyboard.text, 320, 74, 26, TFT_WHITE, TFT_BLACK, 176, -1, Alignment::Right);
    } else {
      int count = min(12, keyboard.length);
      for (int i = 0; i < count; ++i)
        frame.fillCircle(center - 7 * (count - 1) + i * 14, 74, 4, pale);
    }
  }
  for (int d : {-1, 1}) {
    for (int i = 0; i < 4; ++i) frame.drawLine(97 + i, 74, 110 + i, 74 + d * 13, mint);
  }
  frame.drawEllipse(361, 74, 20, 12, mint);
  frame.fillCircle(361, 74, 6, mint);
  if (!keyboard.visible) frame.drawLine(345, 89, 376, 59, mint);
  for (int i = 0; i < int(strlen(keys)); ++i) {
    int x = Key::keyX(i), y = Key::keyY(i);
    uint16_t fg = hit == i ? ink : TFT_WHITE;
    frame.fillRoundRect(x - 24, y - 24, 48, 48, 12, hit == i ? mint : gray);
    if (keys[i] == ' ') {
      frame.fillRect(x - 14, y + 6, 28, 3, fg);
      for (int s : {-1, 1}) frame.fillRect(x + 13 * s, y - 2, 3, 10, fg);
    } else {
      char value[] = {keys[i], 0};
      textLine(value, x, y, 30, fg, hit == i ? mint : gray, 44, -1, Alignment::Key);
    }
  }
  for (int i = Key::First; i <= Key::Erase; ++i) {
    const int x = Key::controlX(i);
    int y = Key::controlsY;
    frame.fillRoundRect(x - 49, y - 31, 98, 62, 17, hit == i ? mint : gray);
    const uint16_t fg = hit == i ? ink : mint;
    if (i == Key::Erase) {
      frame.drawRoundRect(x - 12, y - 13, 33, 26, 5, fg);
      frame.drawLine(x - 23, y, x - 12, y - 12, fg);
      frame.drawLine(x - 23, y, x - 12, y + 12, fg);
      frame.drawLine(x - 2, y - 6, x + 10, y + 6, fg);
      frame.drawLine(x - 2, y + 6, x + 10, y - 6, fg);
    } else textLine(keyboard.modeLabel(i), x, y, 26, fg, hit == i ? mint : gray);
  }
  button(center, 415, 178, Join, keyboard.length >= 8);
}

charm::ClockEditor editor;
int clockError = -1;

void option(int y, int index) {
  frame.fillRoundRect(77, y - 29, 312, 59, 28, gray);
  label(index, center, y, TFT_WHITE, gray);
}

// Drawing and touch handling must agree on which actions are available.
int connectionAction(int row) {
  if (device::link == device::Link::Joining) return -1;
  const bool known = device::saved(selected.c_str());
  if (row == 2) return known ? Forget : -1;
  if (!inRange || !supported || online(selected)) return -1;
  if (row == 0 && (known || unsecured)) return Join;
  if (row == 1 && !unsecured) return Password;
  return -1;
}

void drawConnection() {
  textLine("Wi-Fi", center, 51);
  if (ui.screen == Screen::Forget) {
    networkName(selected, center, 130, 320, TFT_BLACK, 33);
    label(ForgetPrompt, center, 195);
    option(288, Forget);
  } else {
    networkName(selected, center, 102, 322, TFT_BLACK, 32);
    int status = selected == device::activeName ? linkText() : Offline;
    if (inRange && !supported && !online(selected)) status = Unsupported;
    label(forgetFailed ? SaveFailed : status, center, 151, mint);
    for (int row = 0; row < 3; ++row) {
      int action = connectionAction(row);
      if (action >= 0) option(206 + row * 67, action);
    }
  }
  label(Back, center, 405, mint);
}

void clockField(int y, int caption, const char *value) {
  frame.fillRoundRect(61, y - 30, 344, 60, 27, gray);
  const auto &run = labels[ui.language][caption];
  textLine(run.text, 88, y, 26, TFT_WHITE, gray, 104, -1, Alignment::Left);
  if (value) {
    int limit = 353 - 104 - typeface.measure(run.text, ui.language, 26, 104).width;
    textLine(value, 353, y, 25, pale, gray, limit, -1, Alignment::Right);
    for (int i = -1; i <= 1; ++i) {
      frame.drawLine(370 + i, y - 7, 377 + i, y, pale);
      frame.drawLine(377 + i, y, 370 + i, y + 7, pale);
    }
  }
}

void drawClock() {
  label(clockError < 0 ? DateTime : clockError, center, 57);
  clockField(125, Automatic, nullptr);
  drawSwitch(342, 125, device::automatic);
  tm local = {};
  bool valid = device::localTime(local);
  char clock[12] = "--:--", date[20] = "----/--/--";
  if (valid) {
    strftime(clock, sizeof(clock), "%H:%M", &local);
    strftime(date, sizeof(date), "%Y/%m/%d", &local);
  }
  const char *city = device::zone >= 0 ? charm::cityNames[ui.language][device::zone] :
                                        labels[ui.language][ZoneUnset].text;
  if (device::automatic) {
    if (valid) {
      textLine(clock, center, 225, 70);
      textLine(date, center, 290, 28, pale);
    } else label(TimeNotSet, center, 240);
    textLine(city, center, 337, 26, mint, TFT_BLACK, 332);
  } else {
    clockField(196, City, city);
    clockField(267, DateLabel, date);
    clockField(338, TimeLabel, clock);
  }
  label(Back, center, 405, mint);
}

void drawEditor() {
  label(clockError >= 0 ? clockError : (editor.date ? DateLabel : TimeLabel), center, 57);
  const auto &t = editor.value;
  const int values[] = {editor.date ? t.tm_year + 1900 : t.tm_hour,
                        editor.date ? t.tm_mon + 1 : t.tm_min, t.tm_mday};
  for (int i = 0; i < editor.count(); ++i) {
    int x = editor.x(i), w = editor.width(i);
    char number[12];
    snprintf(number, sizeof(number), "%02d", values[i]);
    textLine(number, x, 204, editor.date && i == 0 ? 39 : 44);
    for (int sign : {-1, 1}) {
      int y = 204 + 68 * sign;
      frame.fillRoundRect(x - w / 2, y - 26, w, 52, 24, gray);
      for (int j = -1; j <= 1; ++j) {
        frame.drawLine(x - 10, y - sign * 4 + j, x, y + sign * 6 + j, mint);
        frame.drawLine(x, y + sign * 6 + j, x + 10, y - sign * 4 + j, mint);
      }
    }
  }
  if (editor.date) {
    textLine("/", 181, 204, 27, pale);
    textLine("/", 301, 204, 27, pale);
  } else textLine(":", center, 204, 41);
  frame.fillRoundRect(77, 309, 312, 59, 28, gray);
  label(Done, center, 338, mint, gray);
  label(Back, center, 405, mint);
}

void drawCityMenu() {
  label(clockError >= 0 ? clockError : City, center, 57);
  for (int i = 0; i < 3; ++i) {
    int id = charm::quickCity(i, device::zone);
    int y = 146 + 85 * i;
    bool selectedCity = id == device::zone;
    frame.fillRoundRect(77, y - 29, 312, 59, 28, gray);
    textLine(charm::cityNames[ui.language][id], center, y, 26,
             selectedCity ? mint : TFT_WHITE, gray, 206);
    if (selectedCity) {
      for (int j = -1; j <= 1; ++j) {
        frame.drawLine(343, y + j, 350, y + 7 + j, mint);
        frame.drawLine(350, y + 7 + j, 364, y - 8 + j, mint);
      }
    }
  }
  label(Back, center, 405, mint);
  for (int i = -1; i <= 1; ++i) frame.fillCircle(334 + i * 10, 405, 3, mint);
}

int listCount() {
  if (ui.screen == Screen::WiFi) return device::found;
  if (ui.screen == Screen::Region) return charm::regionCount;
  return ui.screen == Screen::Cities ? charm::regions[region].count : 0;
}

void drawZones() {
  const bool regions = ui.screen == Screen::Region;
  if (clockError >= 0) label(clockError, center, 65);
  else if (regions) label(PickRegion, center, 65);
  else textLine(charm::regions[region].name, center, 65, 27);
  for (int row = 0; row < 3; ++row) {
    int pos = ui.listPage * 3 + row;
    if (pos >= listCount()) break;
    int y = 128 + row * 70;
    int id = regions ? -1 : charm::cities[charm::regions[region].start + pos];
    const char *name = regions ? (pos ? charm::regions[pos].name : "UTC") :
                                charm::cityNames[ui.language][id];
    bool current = id >= 0 && id == device::zone;
    frame.fillRoundRect(66, y - 29, 334, 59, 27, gray);
    textLine(name, center, y, 26, current ? mint : TFT_WHITE, gray, 302);
  }
  pageBar(listCount());
}

void chooseCity(int id) {
  if (device::selectZone(id)) ui.screen = Screen::Clock;
  else clockError = SaveFailed;
}

tm editableTime() {
  tm value = {};
  if (!device::localTime(value)) {
    value.tm_year = atoi(__DATE__ + 7) - 1900;
    value.tm_mday = 1;
  }
  return value;
}

void tapClock(int x, int y) {
  if (y >= 375) {
    if (ui.screen == Screen::CityMenu && x >= 301) {
      ui.listPage = 0;
      ui.screen = Screen::Region;
    } else ui.screen = ui.screen == Screen::Clock ? Screen::Settings : Screen::Clock;
    return;
  }
  if (ui.screen == Screen::CityMenu) {
    for (int i = 0; i < 3; ++i)
      if (abs(x - center) <= 156 && abs(y - 146 - 85 * i) <= 32)
        chooseCity(charm::quickCity(i, device::zone));
    return;
  }
  if (ui.screen == Screen::Clock) {
    if (abs(x - center) > 172) return;
    if (abs(y - 125) <= 30) {
      if (!device::setAutomatic(!device::automatic)) clockError = SaveFailed;
    } else if (!device::automatic) {
      if (abs(y - 196) <= 30) ui.screen = Screen::CityMenu;
      else if (abs(y - 267) <= 30 || abs(y - 338) <= 30) {
        if (device::zone < 0) { ui.screen = Screen::CityMenu; return; }
        editor.start(y < 303, editableTime());
        ui.screen = editor.date ? Screen::EditDate : Screen::EditTime;
      }
    }
    return;
  }
  if (editor.adjust(x, y)) return;
  if (abs(x - center) <= 156 && abs(y - 338) <= 29) {
    time_t utc;
    if (!charm::wallToUtc(editor.apply(editableTime()), device::zone, time(nullptr), utc))
      clockError = InvalidTime;
    else if (!device::setManualUtc(utc)) clockError = SaveFailed;
    else ui.screen = Screen::Clock;
  }
}

#ifdef CHARM_WIRELESS
bool updateBusy() {
  return watchpet::fetching() || voice::active(voice::state()) || device::sync == device::Sync::Busy;
}
uint32_t displayedOffer = 0, pressedOffer = 0;
void drawUpdate() {
  using namespace wireless;
  const auto& text = wireless::copy[ui.language];
  auto s = state();
  const bool offline = !connected() && s != Updated && s != Recovered && s != Current;
  displayedOffer = s == Available && !offline ? offer() : 0;
  if (s == Installing || s == Restart) {
    const bool restart = s == Restart;
    const int done = progress();
    frame.fillArc(center, 160, 78, 69, 0, 360, gray);
    if (restart) {
      frame.fillArc(center, 160, 78, 69, 270, 558, 0x335f);
      frame.fillArc(center, 160, 27, 22, 310, 590, TFT_WHITE);
      frame.fillSmoothRoundRect(center - 3, 130, 6, 33, 3, TFT_WHITE);
    } else {
      char value[8];
      snprintf(value, sizeof(value), "%d%%", done);
      if (done) frame.fillArc(center, 160, 78, 69, 270, 270 + 3.6f * done, 0x335f);
      textLine(value, center, 160, 36);
    }
    textLine(restart ? text.restarting : text.installing, center, 285, 30);
    textLine(text.power, center, 330, 21, pale);
    return;
  }

  constexpr uint16_t accent = 0x335f;
  const bool success = s == Updated || s == Current;
  const bool close = success || s == Recovered;
  const bool problem = !success && (offline || s == Charging || s == Failed || s == Recovered || s == Busy);
  if (success) {
    frame.fillArc(center, 141, 40, 35, 0, 360, mint);
    frame.drawWideLine(center-17, 141, center-5, 153, 6, mint);
    frame.drawWideLine(center-5, 153, center+17, 128, 6, mint);
    textLine(s == Updated ? text.updated : text.current, center, 232, 32);
  } else {
    frame.fillArc(center, 108, 32, 28, 0, 360, accent);
    if (problem) {
      frame.fillSmoothRoundRect(center-2, 92, 5, 20, 2, accent);
      frame.fillSmoothCircle(center, 122, 3, accent);
    } else settingsIcon(Screen::Update, center, 108);
    const char* title = offline ? text.offline : s == Recovered ? text.recovered :
      s == Charging ? text.charge : s == Failed ? text.error : s == Busy ? text.busy : text.title;
    const char* detail = offline ? text.network : s == Recovered ? text.kept :
      s == Charging ? text.chargeHint : s == Failed ? text.errorHint :
      s == Available ? text.found : s == Checking ? text.check : "";
    textLine(title, center, 177, 29, TFT_WHITE, TFT_BLACK, 395);
    textLine(detail, center, 224, 22, pale, TFT_BLACK, 390);
  }
  if (s != Checking || offline) {
    const auto bg = close ? gray : accent;
    const int y = success ? 325 : 298;
    const char* action = close ? text.close : offline ? text.wifi : s == Available ? text.action : text.retry;
    frame.fillSmoothRoundRect(83, y - 30, 300, 60, 30, bg);
    textLine(action, center, y, 25, TFT_WHITE, bg, 268);
  }
  if (!close) label(Back, center, 372, mint);
}
#endif

void tapPanel(int x, int y) {
#ifdef CHARM_WIRELESS
  if (ui.screen == Screen::Update) {
    const auto s = wireless::state();
    if (s == wireless::Installing || s == wireless::Restart) return;
    if (s == wireless::Updated || s == wireless::Current || s == wireless::Recovered) {
      if (abs(x - center) < 150 && abs(y - (s == wireless::Recovered ? 298 : 325)) < 30)
        ui.screen = s == wireless::Current ? Screen::Settings : Screen::Home;
    } else if (abs(x - center) < 112 && abs(y - 372) < 30) ui.screen = Screen::Settings;
    else if (abs(x - center) < 150 && abs(y - 298) < 30) {
      if (!connected()) ui.screen = Screen::WiFi;
      else if (s == wireless::Available) {
        if (pressedOffer && pressedOffer == wireless::offer()) wireless::install(true, updateBusy());
      } else if (s != wireless::Checking) wireless::check(true, updateBusy());
    }
    return;
  }
#endif
  clockError = -1;
  redraw = true;
  if (ui.screen == Screen::Password) {
    if (y >= 360) { ui.screen = Screen::WiFi; return; }
    if (supported && unsecured && y >= 192 && y <= 248 && abs(x - center) < 125) {
      device::connect(selected.c_str(), "");
      ui.screen = Screen::Connection;
    }
    return;
  }
  if (ui.screen == Screen::Clock || ui.screen == Screen::EditDate ||
      ui.screen == Screen::EditTime || ui.screen == Screen::CityMenu) {
    tapClock(x, y);
    return;
  }
  if (ui.screen == Screen::Connection) {
    if (y >= 375) ui.screen = Screen::WiFi;
    else if (abs(x - center) <= 156) {
      for (int row = 0; row < 3; ++row) {
        if (abs(y - (206 + row * 67)) > 29) continue;
        forgetFailed = false;
        switch (connectionAction(row)) {
          case Join:
            if (device::saved(selected.c_str())) device::reconnect(selected.c_str());
            else device::connect(selected.c_str(), "");
            break;
          case Password: ui.screen = Screen::Password; break;
          case Forget: ui.screen = Screen::Forget; break;
        }
      }
    }
    return;
  }
  if (ui.screen == Screen::Forget) {
    if (y >= 375) ui.screen = Screen::Connection;
    else if (abs(y - 288) <= 30 && abs(x - center) <= 156) {
      forgetFailed = !device::forget(selected.c_str());
      ui.screen = forgetFailed ? Screen::Connection : Screen::WiFi;
    }
    return;
  }
  if (ui.screen == Screen::Region || ui.screen == Screen::Cities || ui.screen == Screen::WiFi) {
    if (y >= 370) {
      ui.screen = ui.screen == Screen::WiFi ? Screen::Settings :
                  ui.screen == Screen::Region ? Screen::CityMenu : Screen::Region;
      ui.listPage = ui.screen == Screen::Region ? region / 3 : 0;
    } else if (y >= 312) {
      if (x < 184 || x > 282) ui.turnPage(x < center ? -1 : 1, listCount());
    } else if (ui.screen != Screen::WiFi) {
      if (abs(x - center) > 167 || y < 98 || y > 298) return;
      int row = (y - 93) / 70;
      int pos = ui.listPage * 3 + row;
      if (abs(y - 128 - row * 70) > 30 || pos >= listCount()) return;
      if (ui.screen == Screen::Cities)
        chooseCity(charm::cities[charm::regions[region].start + pos]);
      else if (pos == 0) chooseCity(charm::zoneFromName("UTC"));
      else {
        region = pos;
        ui.screen = Screen::Cities;
        ui.listPage = 0;
      }
    } else if (y >= 76 && y < 134 && abs(x - center) <= 159) {
      device::scan();
      ui.listPage = 0;
    } else if (y >= 134 && abs(x - center) < 178) {
      int pos = ui.listPage * 3 + (y - 134) / 59;
      if (pos >= listCount() || y >= 311) return;
      const auto& network = device::networks.rows[pos];
      selected = network.name;
      unsecured = network.open;
      supported = network.supported;
      inRange = network.visible;
      forgetFailed = false;
      ui.screen = device::saved(network.name) || online(selected) ? Screen::Connection : Screen::Password;
    }
    return;
  }
  ui.tap(x, y);
}

void draw(uint32_t now) {
  frame.fillScreen(TFT_BLACK);
  int pose = (now / 210) % 6;
  switch (ui.screen) {
    case Screen::Update:
#ifdef CHARM_WIRELESS
      drawUpdate();
#endif
      break;
    case Screen::Home: {
      companion(311 - greeting.lift(now), 290, greeting.pose(pose));
      drawStatus(now);
      if (unread) frame.fillArc(center, center, 225, 223, 0, 360, mint);
      tm local = {};
      clockSet = device::localTime(local);
      if (clockSet) {
        char date[40], clock[12];
        charm::standbyDate(date, local, ui.language);
        strftime(clock, sizeof(clock), "%H:%M", &local);
        textLine(date, center, 78, 28, 0xce9b, TFT_BLACK, 280);
        textLine(clock, center, 139, 80);
      } else {
        label(device::needsZone() ? ZoneUnset : TimeNotSet, center, 117);
      }
      break;
    }
    case Screen::Conversation: drawConversation(now); break;
    case Screen::Display:
    case Screen::Settings: drawSettings(pose); break;
    case Screen::AutoOff: {
      const auto& display = charm::displayCopy[ui.language];
      companion(49, 74, pose);
      textLine(display.autoOff, center, 95, 30, TFT_WHITE, TFT_BLACK, 314);
      for (int row = 0; row < 4; ++row) {
        const int y = charm::SettingsMenu::autoOffRowY(row);
        const bool selected = row == ui.autoOff;
        itemBackground(y, selected);
        textLine(display.choices[row], center, y, 27, selected ? mint : TFT_WHITE, gray, 246);
      }
      label(Back, center, charm::SettingsMenu::displayBackY, mint);
      break;
    }
    case Screen::Language:
      companion(50, 83, pose);
      label(Language, center, 106);
      for (int row = 0; row < 3; ++row) {
        int locale = ui.page * 3 + row;
        item(161 + row * 66, Native, locale == ui.language, locale);
      }
      if (ui.page) textLine("<", 160, ui.languagePagerY);
      if (ui.page < 2) textLine(">", 306, ui.languagePagerY);
      textLine(ui.page == 0 ? "1/3" : ui.page == 1 ? "2/3" : "3/3",
               center, ui.languagePagerY, 26, pale);
      label(Back, center, ui.settingsBackY, mint);
      break;
    case Screen::Size:
      companion(63, 102, pose);
      label(TextSize, center, 126);
      for (int row = 0; row < 3; ++row) item(183 + row * 78, Small + row, row == ui.size);
      label(Back, center, ui.settingsBackY, mint);
      break;
    case Screen::WiFi: drawWifi(); break;
    case Screen::Password: drawPassword(); break;
    case Screen::Calibrate: {
      char progress[8];
      snprintf(progress, sizeof(progress), "%d / 4", step + 1);
      textLine(progress, center, center, 40);
      const auto dot = orientation.target(step, frame.width(), frame.height());
      frame.drawCircle(dot.x, dot.y, 28, mint);
      frame.fillCircle(dot.x, dot.y, 8, mint);
      break;
    }
    case Screen::Forget:
    case Screen::Connection: drawConnection(); break;
    case Screen::Clock: drawClock(); break;
    case Screen::CityMenu: drawCityMenu(); break;
    case Screen::EditDate:
    case Screen::EditTime: drawEditor(); break;
    case Screen::Region:
    case Screen::Cities: drawZones(); break;
    case Screen::Level: {
      const auto& speech = voice::copy[ui.language];
      auto status = voice::state();
      if (status == voice::Preparing) {
        companion(203, 256, 6 + pose);
        textLine(speech.state[status], center, 62, 25, pale, TFT_BLACK, 235);
        break;
      }
      const float remaining = ui.recordingArc(now, status == voice::Idle);
      // Keep the end at twelve o'clock and advance the start clockwise.
      if (remaining > 0) frame.fillArc(center, center, 225, 224, 270.0f - remaining, 270.0f, mint);
      companion(203, 256, 6 + pose);
      textLine(status == voice::Idle ? speech.record : "",
               center, 62, 25, mint, TFT_BLACK, 235);
      for (int column = -6; column <= 6; ++column) {
        int height = 4 + level * (9 - abs(column)) / 10;
        frame.fillRoundRect(230 + column * 12, 342 - height / 2, 7, height, 3, mint);
      }
      if (status == voice::Waiting) drawReplyDots(now, center, 388);
      else textLine(status == voice::Idle ? speech.release : speech.state[status],
                    center, 388, 22, pale, TFT_BLACK, 285);
      break;
    }
  }
  // Transfer the driver's full aligned surface, including the panel margin.
  frame.pushSprite(0, 0);
  if (unread && !enlarged && ui.screen == Screen::Conversation && chatReady && chat->count &&
      scroll.position == scroll.end() && (!voice::active(voice::state()) || voice::question())) {
    // Persist only when the owner has opened the latest messages. A failed
    // write leaves the marker recoverable on reboot without rewriting per frame.
    if (persistent) prefs.putUInt("readThrough", unread);
    unread = 0;
  }
}

charm::PanelTouch panel;

// PM1 BTN_CFG_1 bit 0 disables just the single-click reset. Leave the
// double-click shutdown, download mode and all button timings alone.
bool enableRedButton() {
  if (M5.getBoard() != m5::board_t::board_M5StopWatch) return false;
  auto& pm = M5.Power.M5pm1;
  if (!pm.isEnabled()) return false;
  constexpr uint8_t config = 0x49, singleResetDisable = 0x01;
  for (int attempt = 0; attempt < 3; ++attempt) {
    uint8_t value = 0;
    if (pm.bitOn(config, singleResetDisable) && pm.readRegister(config, &value, 1) &&
        (value & singleResetDisable)) {
      redButton.poll(pm, millis());
      return true;
    }
    delay(10);
  }
  return false;
}

void updateOrientation(uint32_t now) {
  if (!M5.Imu.isEnabled() ||
      !orientation.due(now, ui.screen, M5.Touch.getCount() != 0,
                       M5.BtnA.isPressed() || M5.BtnB.isPressed())) return;
  if (!(M5.Imu.update() & m5::IMU_Class::sensor_mask_accel)) {
    orientation.sample(0, 0, 0);
    return;
  }
  const auto& a = M5.Imu.getImuData().accel;
  if (orientation.sample(a.x, a.y, a.z)) {
    frame.setRotation(orientation.inverted ? 2 : 0);
    redraw = true;
  }
}

void handleInput(uint32_t now) {
#ifdef CHARM_WIRELESS
  if (wireless::state() == wireless::Installing || wireless::state() == wireless::Restart) {
    panel.active = false;
    ui.screen = Screen::Update;
    return;
  }
#endif
  if (ui.buttons(now, M5.BtnA.isPressed(), M5.BtnB.isPressed())) {
    panel.active = false;
    scroll.stop();
    imageTap.target = 0;
    keyboard.cancel();
    return;
  }
  auto detail = M5.Touch.getDetail();
  if (ui.screen == Screen::Calibrate) {
    if (detail.wasPressed() && int32_t(now - readyAt) >= 0) {
      alignX[step] = detail.x;
      alignY[step] = detail.y;
      readyAt = now + 250;
      redraw = true;
      if (++step == 4) {
        bool ok = alignment.fit(alignX, alignY);
        if (ok && persistent) prefs.putBytes("alignment", &alignment, sizeof(alignment));
        Serial.printf("charm: calibration=%s\n", ok ? "ok" : "retry");
        step = 0;
        if (ok) ui.home();
      }
    }
    return;
  }
  const auto point = orientation.touch(alignment, detail.x, detail.y, frame.width(), frame.height());
  int x = point.x, y = point.y;
  if (ui.screen == Screen::Conversation) {
    auto target = [&]() -> uint32_t {
      if (enlarged) return enlarged;
      const uint32_t id = chatReady ? chat->imageAt(scroll, x, y) : 0;
      return id && hasImage(id) ? id : 0;
    };
    if (detail.wasPressed()) {
      imageTap.begin(scroll.velocity ? 0 : target(), x, y);
      if (!enlarged) scroll.press(y, now);
    } else if (detail.isPressed()) {
      imageTap.move(x, y);
      if (!enlarged && !imageTap.target) scroll.move(y, now);
    }
    if (detail.wasReleased()) {
      const uint32_t id = target();
      if (imageTap.end(id, x, y)) {
        enlarged = enlarged ? 0 : id;
        scroll.stop();
      } else scroll.release(now);
    }
    if (detail.isPressed() || detail.wasReleased() || scroll.tick(now)) redraw = true;
    return;
  }
  if (ui.screen == Screen::Settings && detail.isPressed() && detail.distanceX() > -25 &&
      detail.distanceX() < 25 && detail.distanceY() > -25 && detail.distanceY() < 25 &&
      y < charm::SettingsMenu::top - 2 && abs(x - center) < 105 && now - detail.base_msec >= 900) {
    ui.screen = Screen::Calibrate;
    step = 0;
    readyAt = now + 250;
    panel.active = false;
    return;
  }
  if (ui.screen == Screen::Password && supported && !unsecured) {
    using Key = charm::Keyboard;
    const int old = keyboard.candidate;
    if (controlFeedback && now - flashStart >= 140) {
      controlFeedback = false;
      redraw = true;
    }
    if (detail.wasPressed()) {
      int touched = keyboard.hit(x, y);
      bool bounce = controlFeedback && touched == flashKey && now - flashStart < 85;
      if (!bounce) {
        keyboard.begin(x, y);
        controlFeedback = Key::isControl(touched);
        if (controlFeedback) {
          flashKey = touched;
          flashStart = now;
        }
      }
    } else if (detail.isPressed()) keyboard.move(x, y);
    if (detail.wasReleased()) {
      int action = keyboard.release();
      if (action == Key::Back) ui.screen = Screen::WiFi;
      if (action == Key::Join) {
        device::connect(selected.c_str(), keyboard.text);
        ui.screen = Screen::Connection;
      }
      redraw = true;
    }
    if (old != keyboard.candidate) redraw = true;
    return;
  }
  if (detail.wasPressed()) {
#ifdef CHARM_WIRELESS
    pressedOffer = ui.screen == Screen::Update ? displayedOffer : 0;
#endif
    if (ui.navigateOnPress(x, y)) {
      panel.active = false;  // The release must not activate the next screen.
      tapPanel(x, y);
      return;
    }
    panel.begin(ui.screen, x, y);
  } else if (panel.active && detail.isPressed()) {
    panel.move(x, y);
  }
  if (detail.wasReleased()) {
    using Touch = charm::PanelTouch;
    auto action = panel.release(ui.screen, x, y);
    if (action == Touch::Tap) tapPanel(panel.x, panel.y);
    else if (action == Touch::Previous || action == Touch::Next) {
      if (ui.screen == Screen::Region || ui.screen == Screen::Cities) clockError = -1;
      ui.turnPage(action == Touch::Next ? 1 : -1, listCount());
    }
  }
}

void displayInput(uint32_t now) {
  const bool red = redReady && redButton.poll(M5.Power.M5pm1, now);
  if (redButton.down) displayIdle.lastInput = now;
  if (red && Serial) Serial.printf("charm: red_click dark_before=%d\n", displayIdle.dark);
  const bool buttons = M5.BtnA.isPressed() || M5.BtnB.isPressed();
  bool busy = ui.buttonHeld || ui.yellowPending || ui.waitForRelease ||
              ui.screen == Screen::Level || ui.screen == Screen::Calibrate ||
              voice::isRecording() || voice::active(voice::state());
#ifdef CHARM_WIRELESS
  busy |= wireless::state() == wireless::Installing || wireless::state() == wireless::Restart;
#endif
  const bool wasDark = displayIdle.dark;
  if (displayIdle.accept(now, ui.autoOff, red, buttons, M5.Touch.getCount() != 0, busy)) {
    updateOrientation(now);
    handleInput(now);
  } else if (!wasDark && displayIdle.dark) {
    panel.active = false;
    scroll.stop();
    imageTap.target = 0;
    keyboard.cancel();
    controlFeedback = false;
    // The StopWatch framebuffer forwards brightness but not panel sleep.
    // Clear it once so neither a stale frame nor a password flashes on wake.
    M5.Display.fillScreen(TFT_BLACK);
    M5.Display.sleep();
  } else if (wasDark && !displayIdle.dark) {
    M5.Display.wakeup();
    redraw = true;
  }
  // The wake press is consumed by DisplayIdle. Any new input takes priority.
  greeting.update(now, wasDark && !displayIdle.dark,
                  !displayIdle.dark && ui.screen == Screen::Home && !busy &&
                  !M5.Touch.getCount() && !redButton.down && (!buttons || displayIdle.waitRelease));
}
}  // namespace

void setup() {
  Serial.begin(115200);
#ifdef CHARM_WIRELESS
  bool validProfile = wireless::begin();
  if (!validProfile) {
    wireless::profile = {};
    wireless::profile.language = 1;
    wireless::fallback = nullptr;
  }
#endif
  auto config = M5.config();
  config.internal_spk = false;
  config.pmic_button = false;  // Read PM1 BTN_STATUS instead of polling IRQ_STATUS3.
  prepareDisplayBus();
  M5.begin(config);
  M5.Mic.end();
  feedback::begin();
  M5.Display.setBrightness(140);
  frame.setPsram(true);
  frame.setColorDepth(16);
  if (!frame.createSprite(M5.Display.width(), M5.Display.height())) {
#ifdef CHARM_WIRELESS
    wireless::booted(false);
#endif
    while (true) { Serial.println("charm: frame allocation failed"); delay(1500); }
  }
  if (!startTypeface()) {
#ifdef CHARM_WIRELESS
    wireless::booted(false);
#endif
    while (true) { Serial.println("charm: font initialization failed"); delay(1500); }
  }
  // The installer supplies only the fallback. A choice made on the watch always wins.
#ifdef CHARM_WIRELESS
  ui.language = wireless::profile.language;
#else
  ui.language = charm_default_language < 9 ? charm_default_language : 1;
#endif
  persistent = prefs.begin(device::settingsName, false);
  if (persistent) {
    charm::Alignment stored;
    if (prefs.getBytesLength("alignment") == sizeof(stored) &&
        prefs.getBytes("alignment", &stored, sizeof(stored)) == sizeof(stored) && stored.valid())
      alignment = stored;
    ui.language = prefs.getUChar("language", ui.language) % 9;
    ui.size = prefs.getUChar("size", 1) % 3;
    ui.autoOff = charm::loadTimeout(prefs);
    ui.loadVibration(prefs);
  }
  device::begin(persistent ? &prefs : nullptr);
  watchpet::begin();
  emoji::begin();
  // Mount once before the first clock frame, including after an update.
  if (const auto* history = device::history())
    unread = history->newestUnread(persistent ? prefs.getUInt("readThrough", 0) : 0);
  restoredPictures = watchimage::begin();
  draw(millis());
  redReady = enableRedButton();
  displayIdle.lastInput = millis();
#ifdef CHARM_WIRELESS
  wireless::booted(validProfile && persistent && device::history() && M5.Touch.isEnabled() &&
                   (watchpet::paired() || !wireless::profile.credentials.host[0]));
  if (wireless::state() == wireless::Updated || wireless::state() == wireless::Recovered) {
    ui.screen = Screen::Update;
    redraw = true;
  }
#endif
}

void loop() {
  static uint32_t lastDraw = 0, reported = 0, sentAt = 0;
  static bool timingVoice = false, validTiming = false;
  static uint32_t audioMs = 0, audioBytes = 0;
  static uint32_t displayMs = 0, connectionMs = 0, uploadedMs = 0, displays = 0;
  static uint32_t answerMs = 0;
  M5.update();
  uint32_t now = millis();
  const auto before = ui;
  const int oldCount = device::found;
  const auto oldLink = device::link;
  const auto oldSync = device::sync;
  const auto oldPet = watchpet::pixels();
  const bool wasInverted = orientation.inverted;
  displayInput(now);
  if (before.screen != ui.screen || before.settingsPage != ui.settingsPage)
    settingSaveFailed = false;
  if (ui.vibration != before.vibration)
    settingSaveFailed = !ui.saveVibration(persistent ? &prefs : nullptr, before.vibration);
  if (ui.autoOff != before.autoOff)
    settingSaveFailed = !charm::saveTimeout(persistent ? &prefs : nullptr, ui.autoOff, before.autoOff);
  const bool idle = !ui.buttonHeld && !ui.yellowPending && !ui.waitForRelease && !M5.Touch.getCount();
  const bool atHome = ui.screen == Screen::Home && idle;
  bool canInstall = atHome;
#ifdef CHARM_WIRELESS
  if (before.screen == Screen::Update && ui.screen != Screen::Update) wireless::leave();
  if (ui.screen == Screen::Update && before.screen != Screen::Update &&
      wireless::state() != wireless::Available && wireless::state() != wireless::Recovered)
    wireless::check(connected(), updateBusy());
  const bool retry = wireless::canRetry(ui.screen == Screen::Update, idle);
  canInstall = atHome || retry;
  wireless::poll(connected(), updateBusy(), atHome, retry);
  if (wireless::state() == wireless::Installing) {
    ui.screen = Screen::Update;
    if (displayIdle.dark) {
      displayIdle.wake(now);
      M5.Display.wakeup();
      redraw = true;
    }
  }
#endif
  const bool updateVisible = ui.screen == Screen::Update && !displayIdle.dark;
  const bool allowVibration = ui.vibration && !ui.buttonHeld && !updateVisible;
  if (!allowVibration) feedback::vibration(false);
  const auto& contact = M5.Touch.getDetail();
  const bool openedMenu = ui.screen != before.screen && (contact.wasPressed() || contact.wasReleased()) &&
                          (ui.screen == Screen::Settings || before.screen == Screen::Settings);
  if (before.screen == Screen::Level && ui.screen != Screen::Level) {
    const auto duration = now - before.recordingSince;
    const bool expired = duration >= ui.limitMs;
    const bool send = voice::submit(voice::state(), before.buttonHeld, M5.BtnB.isPressed(),
                                    M5.BtnA.isPressed(), duration, ui.limitMs);
    voice::finish(send, expired);
    if (voice::state() == voice::Sending) {
      sentAt = now;
      answerMs = 0;
      timingVoice = true;
      validTiming = false;
      audioMs = voice::recordingMs();
    }
    if (send || expired) ui.screen = Screen::Conversation;
  }
  if (ui.screen != before.screen) {
    enlarged = 0;
    imageTap.target = 0;
    if (ui.screen == Screen::Conversation) openConversation();
    if (before.screen == Screen::WiFi) device::leaveScan();
    if (before.screen == Screen::Password) {
      controlFeedback = false;
      keyboard.clear();
    }
    if (ui.screen == Screen::WiFi) {
      ui.listPage = 0;
      device::scan();
    }
    if (ui.screen == Screen::Level) {
      level = 0;
      validTiming = false;
      voice::start(connected());
    }
  }
  if (persistent && ui.language != before.language) prefs.putUChar("language", ui.language);
  if (persistent && ui.size != before.size) prefs.putUChar("size", ui.size);
  device::poll(millis(), ui.screen == Screen::Password || ui.screen == Screen::Connection ||
                         ui.screen == Screen::Forget);
  watchpet::poll(now, connected() && device::sync != device::Sync::Busy,
#ifdef CHARM_WIRELESS
                 wireless::working() ||
#endif
                 voice::active(voice::state()) || ui.screen == Screen::Level, canInstall);
  const auto previousVoice = voice::state();
  bool showAnswer = false;
  // A scheduled Pet fetch owns teardown and replacement of the shared slot.
  if (!watchpet::fetching()) watchnet::expire();
  if (voice::poll()) {
    if (voice::state() == voice::Waiting) {
      waitingSince = now;
      const auto* history = device::history();
      pendingAfter = history ? history->latestSequence() : UINT32_MAX;
    } else {
      pendingAfter = UINT32_MAX;
    }
    if (ui.screen == Screen::Level && previousVoice == voice::Preparing && voice::state() == voice::Idle) {
      // Use the same timestamp for the deadline and the first full ring.
      now = millis();
      ui.recordingSince = now;
    }
    if (ui.screen == Screen::Conversation) {
      const bool newReply = voice::active(previousVoice) && (voice::saved() || voice::answer());
      showAnswer = newReply && !enlarged && scroll.position == scroll.end() && !scroll.dragging;
      openConversation(newReply || enlarged != 0, newReply);
    }
    redraw = true;
  }
  const bool pauseInbox = charm::voiceBlocksInbox(voice::state(), voice::isRecording()) ||
      ui.screen == Screen::Level || updateVisible ||
      device::sync == device::Sync::Busy || watchpet::fetching();
  if (inbox::poll(connected(), pauseInbox)) {
    greeting.active = false;
    displayIdle.received();
    if (allowVibration) feedback::vibration(true);
    unread = device::history()->latestSequence();
    if (ui.screen == Screen::Conversation) openConversation(true);
    redraw = true;
  }
  const bool pauseImages = pauseInbox || voice::active(voice::state());
  if (watchimage::poll(now, connected(), pauseImages) || oldLink != device::link) {
    if (ui.screen == Screen::Conversation) openConversation(true);
    redraw = true;
  }
  if (emoji::poll(now, connected(), pauseImages)) redraw = true;
  feedback::setLight(voice::lightFor(voice::state(), voice::isRecording(), displayIdle.notified));
  if (ui.screen == Screen::Level) level = max(level * 3 / 4, voice::amplitude());
  // A full transfer stalls input polling. Static menus only need a frame
  // when their content or orientation changes.
  const bool staticMenu = ui.screen == Screen::Settings || ui.screen == Screen::Language ||
                          ui.screen == Screen::Size || ui.screen == Screen::Display ||
                          ui.screen == Screen::AutoOff;
  if (!displayIdle.dark &&
      (ui.screen != before.screen || ui.page != before.page || ui.settingsPage != before.settingsPage ||
      redraw || ui.listPage != before.listPage || oldCount != device::found ||
      oldLink != device::link || oldSync != device::sync || oldPet != watchpet::pixels() ||
      (!staticMenu && now - lastDraw >= (ui.screen == Screen::Level ? 78u : 210u)))) {
    draw(now);
    if (showAnswer && chatReady) answerMs = millis() - sentAt;
    if (Serial && wasInverted != orientation.inverted)
      Serial.printf("charm: flip=%d rotation_ms=%lu\n", orientation.inverted,
                    static_cast<unsigned long>(orientation.elapsed(millis())));
    if (Serial && openedMenu)
      Serial.printf("charm: menu_ms=%lu\n", static_cast<unsigned long>(millis() - now));
    if (timingVoice && voice::state() != voice::Sending) {
      timingVoice = false;
      if (ui.screen == Screen::Conversation && chatReady && (voice::question() || voice::saved())) {
        displayMs = millis() - sentAt;
        connectionMs = voice::connectionMs();
        uploadedMs = voice::uploadMs();
        audioBytes = voice::uploadBytes();
        validTiming = true;
        ++displays;
      }
    }
    redraw = false;
    lastDraw = now;
  }
  if (now - reported >= 2500) {
    if (Serial) Serial.printf("charm: reset=%d ioe_ready=%d ioe_wait_ms=%lu\n",
      int(esp_reset_reason()), expanderReady, static_cast<unsigned long>(expanderWaitMs));
    if (Serial) Serial.printf("charm: history=%s\n", device::history() ? "ready" : "unavailable");
    if (Serial) Serial.printf("charm: pictures_restored=%u\n", restoredPictures);
    if (Serial) Serial.printf("charm: red=%d dark=%d timeout_s=%lu indicator=%d\n",
      redReady, displayIdle.dark, static_cast<unsigned long>(charm::DisplayIdle::timeout(ui.autoOff) / 1000),
      displayIdle.notified);
    if (Serial) Serial.printf("charm: ready board=%d %dx%d touch=%d prefs=%d pet=%d screen=%d clock=%s link=%d sync=%d language=%u paired=%d cache=%d fetch=%u voice=%u saved=%u imu=%d flip=%d\n",
      static_cast<int>(M5.getBoard()), M5.Display.width(), M5.Display.height(),
      M5.Touch.isEnabled(), persistent, petAvailable(),
      static_cast<int>(ui.screen), clockSet ? "set" : "unset", int(device::link), int(device::sync),
      static_cast<unsigned>(ui.language), watchpet::paired(), watchpet::pixels() != nullptr, watchpet::status(),
      unsigned(voice::state()), unsigned(voice::saved()), M5.Imu.isEnabled(), orientation.inverted);
    if (Serial && validTiming)
      Serial.printf("charm: voice_display_ms=%lu ready_ms=%lu uploaded_ms=%lu turns=%lu audio_ms=%lu upload_bytes=%lu voice_answer_ms=%lu\n",
                    static_cast<unsigned long>(displayMs), static_cast<unsigned long>(connectionMs),
                    static_cast<unsigned long>(uploadedMs), static_cast<unsigned long>(displays),
                    static_cast<unsigned long>(audioMs), static_cast<unsigned long>(audioBytes),
                    static_cast<unsigned long>(answerMs));
    reported = now;
  }
  delay(6);
}
