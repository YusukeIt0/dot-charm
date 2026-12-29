// One verified model per connection. Each length-prefixed turn gets fresh state.
#define __STDC_WANT_LIB_EXT1__ 1
#include <whisper.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#ifdef __linux__
#include <cstdlib>
#endif

constexpr size_t rate = 16000;

// At 20 ms per encoder step, 512 steps cover 10.24 s. Keep ample
// context even for speech right up to release. Zero uses the model default.
constexpr int audioContext(size_t samples) {
  return samples <= 4 * rate ? 512 : 0;
}
static_assert(audioContext(4 * rate) == 512 && audioContext(4 * rate + 1) == 0);

static void wipe(void* data, size_t n) {
  if (!n) return;
#ifdef __linux__
  explicit_bzero(data, n);
#else
  memset_s(data, n, 0, n);
#endif
}

static bool decode(whisper_context* ctx, std::vector<float>& pcm, std::string* text) {
  auto* state = whisper_init_state(ctx);
  if (!state) {
    wipe(pcm.data(), pcm.size() * sizeof(float));
    return false;
  }
  auto opt = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
  opt.language = "auto";
  opt.translate = false;
  opt.no_context = true;
  opt.no_timestamps = true;
  opt.print_realtime = opt.print_progress = opt.print_timestamps = opt.print_special = false;
  opt.audio_ctx = audioContext(pcm.size());
  opt.n_threads = 4;
#ifdef __linux__
  // Only the local relay supplies a budget. Standalone builds keep the default.
  const char* threads = std::getenv("CHARM_SPEECH_THREADS");
  if (threads && threads[0] >= '1' && threads[0] <= '6' && !threads[1])
    opt.n_threads = threads[0] - '0';
#endif
  opt.temperature_inc = 0;
  if (!text) opt.max_tokens = 1;
  int result = whisper_full_with_state(ctx, state, opt, pcm.data(), int(pcm.size()));
  wipe(pcm.data(), pcm.size() * sizeof(float));
  if (!result && text) {
    for (int i = 0; i < whisper_full_n_segments_from_state(state); ++i) {
      if (whisper_full_get_segment_no_speech_prob_from_state(state, i) < 0.60f)
        *text += whisper_full_get_segment_text_from_state(state, i);
    }
  }
  whisper_free_state(state);
  return !result && (!text || text->size() <= 4096);
}

static bool transcribe(whisper_context* ctx, const std::vector<int16_t>& input, std::string& text) {
  const auto n = input.size();
  // Reject silence before decoding. Short pauses may otherwise produce subtitles.
  float peak = 0;
  double energy = 0;
  for (size_t i = 0; i < n; ++i) {
    float v = input[i] / 32768.f;
    peak = std::max(peak, std::abs(v));
    energy += v * v;
  }
  if (peak < 0.006f || energy / n < 0.000001) return true;
  std::vector<float> pcm(std::max(n, rate + rate / 2), 0.f);
  float gain = std::min(12.f, 0.9f / peak);
  for (size_t i = 0; i < n; ++i) pcm[i] = gain * input[i] / 32768.f;

  return decode(ctx, pcm, &text);
}

static int serve(whisper_context* ctx) {
  setvbuf(stdin, nullptr, _IONBF, 0);
  setvbuf(stdout, nullptr, _IONBF, 0);
  // Private pipes on the same host. Both ends use little-endian byte counts.
  for (;;) {
    uint32_t length = 0;
    size_t bytes = fread(&length, 1, sizeof(length), stdin);
    if (!bytes && feof(stdin)) return 0;
    if (bytes != sizeof(length) || length % 2 || length < rate * 2 / 5 || length > 60 * rate) return 1;
    std::vector<int16_t> input(length / 2);
    if (fread(input.data(), 1, length, stdin) != length) return 1;
    std::string text;
    bool ok = transcribe(ctx, input, text);
    wipe(input.data(), length);
    if (!ok) return 3;
    length = uint32_t(text.size());
    if (fwrite(&length, 1, sizeof(length), stdout) != sizeof(length) ||
        fwrite(text.data(), 1, length, stdout) != length || fflush(stdout)) return 4;
    wipe(text.data(), length);
  }
}

int main(int argc, char** argv) {
  if (argc > 2 || (argc == 2 && strcmp(argv[1], "--cpu"))) return 1;
  struct stat st{};
  if (fstat(3, &st) || !S_ISREG(st.st_mode) || st.st_size != 487601967) return 2;
  void* model = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, 3, 0);
  close(3);
  if (model == MAP_FAILED) return 2;
  whisper_log_set([](enum ggml_log_level, const char*, void*){}, nullptr);
  auto params = whisper_context_default_params();
#ifdef __APPLE__
  params.use_gpu = argc == 1;
#else
  params.use_gpu = false;
#endif
  auto* ctx = whisper_init_from_buffer_with_params_no_state(model, st.st_size, params);
  munmap(model, st.st_size);
  if (!ctx) return 2;
  // Compile Metal kernels before the first question. Never publish a warm-up turn.
  bool ready = true;
  if (params.use_gpu) {
    std::vector<float> silence(rate + rate / 2);
    ready = decode(ctx, silence, nullptr);
  }
  int result = ready ? serve(ctx) : 3;
  whisper_free(ctx);
  return result;
}
