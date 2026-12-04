// Usage: module_test_tracker_voices <file> [seconds] [subpath] [dump prefix] [name=value ...] [switch=name=value]
// Parameters (integer) are applied to global container, switch=... is applied in the middle of rendering
// Dump writes <prefix>.names (voices names by lines), <prefix>.voices (int16 [samples][voices]) and
// <prefix>.master (int16 [samples] of left+right sum / 2) for visual inspection
// Host check: separate channels of tracker modules (libopenmpt, libxmp) match the mixed output
#include "module/players/pipeline.h"
// test real scope implementation too
#include "binary/container_factories.h"
#include "core/core_parameters.h"
#include "core/service.h"
#include "module/holder.h"
#include "module/voices_scope.h"
#include "parameters/container.h"
#include "sound/scope.h"
#include "sound/sound_parameters.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
  const uint_t FREQ = 48000;
  const uint_t MAX_VOICES = 64;

  class TestScope : public Module::VoicesScope
  {
  public:
    void SetVoicesGroups(const std::vector<Module::VoicesGroup>& groups, bool hasRegisters) override
    {
      Names.clear();
      for (const auto& g : groups)
      {
        for (const auto& v : g.Voices)
        {
          Names.push_back(g.Name + " - " + v);
        }
      }
      std::printf("groups=%zu voices=%zu registers=%d\n", groups.size(), Names.size(), int(hasRegisters));
      Samples.assign(Names.size(), {});
      States.assign(Names.size(), {});
    }

    bool IsActive() const override
    {
      return true;
    }

    uint_t GetStatePeriod() const override
    {
      return FREQ / 1000;
    }

    void FeedState(uint_t, const uint8_t*, const uint8_t*, const uint8_t*) override {}
    void FeedChip(uint_t, const uint8_t*, uint_t) override {}

    void FeedVoices(uint_t firstVoice, const Module::VoiceState* states, uint_t count) override
    {
      for (uint_t idx = 0; idx < count; ++idx)
      {
        States[firstVoice + idx].push_back(states[idx]);
      }
    }

    void SetDescription(const String& description) override
    {
      std::printf("description: %s\n", description.c_str());
    }

    void Feed(uint_t firstVoice, uint_t voices, const int16_t* samples, uint_t count) override
    {
      for (uint_t smp = 0; smp < count; ++smp)
      {
        for (uint_t idx = 0; idx < voices; ++idx)
        {
          Samples[firstVoice + idx].push_back(samples[smp * voices + idx]);
        }
      }
    }

    std::vector<String> Names;
    std::vector<std::vector<int16_t>> Samples;
    std::vector<std::vector<Module::VoiceState>> States;
  };

  const char* NoteName(float freq)
  {
    static char buf[16];
    if (freq <= 0)
    {
      return "-";
    }
    static const char* NAMES[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int note = int(std::lround(12 * std::log2(freq / 440.0) + 57));
    std::snprintf(buf, sizeof(buf), "%s%d", NAMES[((note % 12) + 12) % 12], note / 12);
    return buf;
  }
}  // namespace

int main(int argc, char** argv)
{
  std::ifstream f(argv[1], std::ios::binary);
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), {});
  const uint_t seconds = argc > 2 ? std::atoi(argv[2]) : 20;
  const auto global = Parameters::Container::Create();
  global->SetValue(Parameters::ZXTune::Sound::FREQUENCY, FREQ);
  std::string switchName;
  Parameters::IntType switchValue = 0;
  for (int arg = 5; arg < argc; ++arg)
  {
    std::string param = argv[arg];
    const bool isSwitch = param.rfind("switch=", 0) == 0;
    if (isSwitch)
    {
      param = param.substr(7);
    }
    const auto eq = param.find('=');
    const auto name = param.substr(0, eq);
    const auto value = std::atoll(param.c_str() + eq + 1);
    if (isSwitch)
    {
      switchName = name;
      switchValue = value;
    }
    else
    {
      global->SetValue(Parameters::Identifier(name), value);
    }
  }
  const auto service = ZXTune::Service::Create(global);
  const auto holder = service->OpenModule(Binary::CreateContainer(Binary::View(data.data(), data.size())),
                                          argc > 3 ? argv[3] : "", Parameters::Container::Create());
  std::vector<int32_t> mono;
  double plainMs = 0;
  {
    auto renderer = Module::CreatePipelinedRenderer(*holder, global);
    const auto start = std::chrono::steady_clock::now();
    while (mono.size() < seconds * FREQ)
    {
      const auto chunk = renderer->Render();
      if (chunk.empty())
      {
        break;
      }
      for (const auto& s : chunk)
      {
        mono.push_back(int(s.Left()) + s.Right());
      }
    }
    plainMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  }
  auto renderer = Module::CreatePipelinedRenderer(*holder, global);
  auto scope = std::make_shared<TestScope>();
  auto* source = dynamic_cast<Module::VoicesScopeSource*>(renderer.get());
  if (!source || !source->SetVoicesScope(scope))
  {
    std::printf("voices are not supported\n");
    return 1;
  }
  std::vector<int32_t> mono2;
  const auto start = std::chrono::steady_clock::now();
  bool switched = switchName.empty();
  while (mono2.size() < mono.size())
  {
    if (!switched && mono2.size() > mono.size() / 2)
    {
      global->SetValue(Parameters::Identifier(switchName), switchValue);
      switched = true;
      std::printf("switched %s=%lld at %.2fs, state at %ums\n", switchName.c_str(), (long long)switchValue,
                  double(mono2.size()) / FREQ, renderer->GetState().At.Get());
    }
    const auto chunk = renderer->Render();
    if (chunk.empty())
    {
      break;
    }
    for (const auto& s : chunk)
    {
      mono2.push_back(int(s.Left()) + s.Right());
    }
  }
  const auto tapMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  std::printf("%us rendered: plain %.0fms, with voices %.0fms\n", seconds, plainMs, tapMs);
  std::size_t diffs = 0;
  int maxDiff = 0;
  std::size_t firstDiff = 0;
  for (std::size_t i = 0; i < std::min(mono.size(), mono2.size()); ++i)
  {
    if (mono[i] != mono2[i] && !diffs++)
    {
      firstDiff = i;
    }
    maxDiff = std::max(maxDiff, std::abs(mono[i] - mono2[i]));
  }
  std::printf("output unchanged by tap: %s (%zu diffs, max %d, first at %zu)\n", diffs ? "NO" : "yes", diffs, maxDiff,
              firstDiff);

  const auto count = std::min(mono2.size(), scope->Samples.empty() ? 0 : scope->Samples[0].size());
  std::printf("voices samples %zu of %zu output\n", count, mono2.size());
  // correlation of voices sum with output, with small lag search (resampling latency)
  double best = -1;
  int bestLag = 0;
  for (int lag = -64; lag <= 64; ++lag)
  {
    double sxy = 0, sxx = 0, syy = 0;
    for (std::size_t i = 64; i + 64 < count; ++i)
    {
      double sum = 0;
      for (const auto& v : scope->Samples)
      {
        sum += v[i];
      }
      const double out = mono2[i + lag];
      sxy += sum * out;
      sxx += sum * sum;
      syy += out * out;
    }
    const auto corr = sxy / std::sqrt(sxx * syy + 1);
    if (corr > best)
    {
      best = corr;
      bestLag = lag;
    }
  }
  std::printf("correlation(sum of voices, output) = %.4f at lag %d samples\n", best, bestLag);
  if (argc > 4)
  {
    const std::string prefix = argv[4];
    std::ofstream names(prefix + ".names");
    for (const auto& name : scope->Names)
    {
      names << name << '\n';
    }
    std::ofstream voices(prefix + ".voices", std::ios::binary);
    for (std::size_t i = 0; i < count; ++i)
    {
      for (const auto& v : scope->Samples)
      {
        voices.write(reinterpret_cast<const char*>(&v[i]), sizeof(v[i]));
      }
    }
    std::ofstream master(prefix + ".master", std::ios::binary);
    for (std::size_t i = 0; i < count; ++i)
    {
      const auto smp = static_cast<int16_t>(mono2[i] / 2);
      master.write(reinterpret_cast<const char*>(&smp), sizeof(smp));
    }
  }
  for (std::size_t v = 0; v < scope->Names.size(); ++v)
  {
    const auto& smp = scope->Samples[v];
    double rms = 0;
    int peak = 0;
    for (const auto s : smp)
    {
      rms += double(s) * s;
      peak = std::max(peak, std::abs(int(s)));
    }
    rms = std::sqrt(rms / std::max<std::size_t>(smp.size(), 1));
    const auto& st = scope->States[v];
    std::size_t keyOn = 0, withFreq = 0;
    for (const auto& s : st)
    {
      keyOn += (s.Flags & Module::VoiceState::KEY_ON) != 0;
      withFreq += (s.Flags & Module::VoiceState::HAS_FREQUENCY) != 0;
    }
    std::printf("%-28s rms=%6.0f peak=%6d states=%zu keyon=%3.0f%% freq=%3.0f%%", scope->Names[v].c_str(), rms, peak,
                st.size(), 100.0 * keyOn / std::max<std::size_t>(st.size(), 1),
                100.0 * withFreq / std::max<std::size_t>(st.size(), 1));
    // a few samples of state
    for (std::size_t i = 2000; i < st.size(); i += 3000)
    {
      const auto& s = st[i];
      std::printf(" | %.0fHz %s %.0fdB%s", s.Frequency, NoteName(s.Frequency), s.Level,
                  s.Flags & Module::VoiceState::KEY_ON ? "*" : "");
    }
    std::printf("\n");
    if (!st.empty() && st[st.size() / 4].Kind == Module::VoiceState::TRACKER_CHANNEL)
    {
      using VS = Module::VoiceState;
      for (std::size_t i = st.size() / 8; i < st.size(); i += st.size() / 4)
      {
        const auto& s = st[i];
        const auto& f = s.Fields;
        const auto u32 = [&f](std::size_t at) {
          return f[at] | (f[at + 1] << 8) | (f[at + 2] << 16) | (uint32_t(f[at + 3]) << 24);
        };
        std::printf(
            "  [%zu] flags=%02x vol=%u per=%u pan=%d smp=%u note=%u fine=%d len=%u loop=%u..%u pos=%u lvl=%u speed=%u "
            "row=%u ins=%u engine=%02x name='%.16s' rows:",
            i, f[VS::TRK_FLAGS], f[VS::TRK_VOLUME], f[VS::TRK_PERIOD] | (f[VS::TRK_PERIOD + 1] << 8),
            int(int8_t(f[VS::TRK_PAN])), f[VS::TRK_SAMPLE], f[VS::TRK_NOTE], int(int8_t(f[VS::TRK_FINETUNE])),
            u32(VS::TRK_LENGTH), u32(VS::TRK_LOOP_START), u32(VS::TRK_LOOP_END), u32(VS::TRK_POSITION),
            f[VS::TRK_LEVEL], f[VS::TRK_SPEED], f[VS::TRK_ROW], f[VS::TRK_INSTRUMENT], f[VS::TRK_ENGINE],
            s.Text.data());
        for (uint_t r = 0; r < VS::TRK_ROWS_COUNT; ++r)
        {
          const auto* row = &f[VS::TRK_ROWS + r * 4];
          std::printf(" %u/%u/%c%02X", row[0], row[1], row[2] ? row[2] : '.', row[3]);
        }
        std::printf(" peaks:");
        for (uint_t p = 0; p < VS::TRK_PEAKS_COUNT; ++p)
        {
          std::printf("%s%02x", p ? "" : " ", f[VS::TRK_PEAKS + p]);
        }
        std::printf("\n");
      }
    }
  }
  {
    // Sound::Scope gauges check
    auto r = Module::CreatePipelinedRenderer(*holder, global);
    auto sc = Sound::Scope::Create(FREQ);
    dynamic_cast<Module::VoicesScopeSource*>(r.get())->SetVoicesScope(sc);
    uint64_t played = 0;
    std::vector<int16_t> wave(MAX_VOICES * 512);
    sc->Get(MAX_VOICES, 256, 0, 40, wave.data());  // activate
    while (played < FREQ * 2)
    {
      const auto chunk = r->Render();
      sc->Commit(chunk);
      sc->Played(played, chunk.size());
      played += chunk.size();
    }
    {
      // steady state cost of triggering, as at 120Hz display
      const auto start = std::chrono::steady_clock::now();
      const int frames = 120;
      for (int frame = 0; frame < frames; ++frame)
      {
        sc->Get(MAX_VOICES, 512, played - FREQ + frame * FREQ / 120, 40, wave.data());
      }
      std::printf("trigger: %.2fms per frame\n",
                  std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / frames);
    }
    const auto layout = sc->Get(MAX_VOICES, 256, played - FREQ / 10, 40, wave.data());
    std::printf("scope layout id=%u channels=%u:\n%s\n", layout.Id, layout.Channels, sc->GetLayout().c_str());
    if (argc > 4)
    {
      // traces as displayed: [channels][256] for 40ms window
      std::ofstream traces(std::string(argv[4]) + ".scope", std::ios::binary);
      traces.write(reinterpret_cast<const char*>(wave.data()), layout.Channels * 256 * sizeof(wave.front()));
    }
    std::vector<uint8_t> gauges(MAX_VOICES * Sound::Scope::VOICE_GAUGES_SIZE);
    for (int pass = 0; pass < 20; ++pass)
    {
      sc->GetVoiceGauges(MAX_VOICES, played - FREQ / 10, 10, gauges.data());
    }
    const auto voices = sc->GetVoiceGauges(MAX_VOICES, played - FREQ / 10, 10, gauges.data());
    for (uint_t v = 0; v < voices; ++v)
    {
      const auto* g = gauges.data() + v * Sound::Scope::VOICE_GAUGES_SIZE;
      auto col = [g](uint_t gauge, uint_t c) { return g + (gauge * Sound::Scope::GAUGE_COLUMNS + c) * 2; };
      const auto* st = g + Sound::Scope::VOICE_GAUGES_COUNT * Sound::Scope::GAUGE_COLUMNS * 2;
      float freq, level;
      std::memcpy(&freq, st, 4);
      std::memcpy(&level, st + 4, 4);
      std::printf(
          "voice %u: wave[255]=%d..%d level[255]=%d..%d freq[255]=%d..%d freq[100]=%d state=%.1fHz %.1fdB flags=%d\n",
          v, col(0, 255)[0], col(0, 255)[1], col(1, 255)[0], col(1, 255)[1], col(2, 255)[0], col(2, 255)[1],
          col(2, 100)[1], freq, level, st[8]);
    }
    std::printf("%s\n", sc->GetStatus().c_str());
  }
  return 0;
}
