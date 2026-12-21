// One bounded utterance per process. No audio, transcript or model paths in argv.
#include <whisper.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <vector>

int main() {
  constexpr size_t rate = 16000;
  std::vector<int16_t> input(30 * rate + 1);
  const auto n = fread(input.data(), sizeof(int16_t), input.size(), stdin);
  if (n < rate / 5 || n >= input.size() || ferror(stdin)) return 1;
  // Reject silence before decoding. Short pauses may otherwise produce subtitles.
  float peak = 0;
  double energy = 0;
  for (size_t i = 0; i < n; ++i) {
    float v = input[i] / 32768.f;
    peak = std::max(peak, std::abs(v));
    energy += v * v;
  }
  if (peak < 0.006f || energy / n < 0.000001) return 0;
  std::vector<float> pcm(std::max(n, rate + rate / 2), 0.f);
  float gain = std::min(12.f, 0.9f / peak);
  for (size_t i = 0; i < n; ++i) pcm[i] = gain * input[i] / 32768.f;

  struct stat st{};
  if (fstat(3, &st) || !S_ISREG(st.st_mode) || st.st_size != 487601967) return 2;
  void* model = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, 3, 0);
  if (model == MAP_FAILED) return 2;
  whisper_log_set([](enum ggml_log_level, const char*, void*){}, nullptr);
  auto params = whisper_context_default_params();
  params.use_gpu = false;
  auto* ctx = whisper_init_from_buffer_with_params(model, st.st_size, params);
  if (!ctx) return 2;
  auto opt = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
  opt.language = "auto";
  opt.translate = false;
  opt.no_context = true;
  opt.no_timestamps = true;
  opt.print_realtime = opt.print_progress = opt.print_timestamps = opt.print_special = false;
  opt.n_threads = 4;
  opt.temperature_inc = 0;
  int result = whisper_full(ctx, opt, pcm.data(), int(pcm.size()));
  std::string text;
  if (!result) {
    for (int i = 0; i < whisper_full_n_segments(ctx); ++i) {
      if (whisper_full_get_segment_no_speech_prob(ctx, i) < 0.60f)
        text += whisper_full_get_segment_text(ctx, i);
    }
  }
  whisper_free(ctx);
  munmap(model, st.st_size);
  if (result || text.size() > 4096) return 3;
  return fwrite(text.data(), 1, text.size(), stdout) == text.size() ? 0 : 4;
}
