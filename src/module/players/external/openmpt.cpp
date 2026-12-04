/**
 *
 * @file
 *
 * @brief  libopenmpt-based formats support implementation
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "module/players/external/openmpt.h"

#include "module/players/external/xmp.h"
#include "module/players/properties_helper.h"
#include "module/players/tracker_voices.h"

#include "core/core_parameters.h"
#include "debug/log.h"
#include "formats/chiptune/container.h"
#include "math/numeric.h"
#include "module/holder.h"
#include "module/renderer.h"
#include "module/voices_scope.h"
#include "parameters/tracking_helper.h"
#include "strings/format.h"
#include "strings/sanitize.h"
#include "strings/split.h"
#include "time/duration.h"
#include "tools/xrange.h"

#include "contract.h"
#include "make_ptr.h"
#include "string_view.h"

#include "3rdparty/openmpt/libopenmpt/libopenmpt_ext.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <memory>
#include <utility>

namespace Module::MPT
{
  const Debug::Stream Dbg("Module::MPT");

  using ModulePtr = std::unique_ptr<openmpt::module_ext>;
  using Controls = std::map<std::string, std::string>;

  Time::Milliseconds ToDuration(double seconds)
  {
    return Time::Milliseconds{static_cast<uint_t>(seconds * Time::Milliseconds::PER_SECOND)};
  }

  ModulePtr LoadModule(const Binary::Data& data, const Controls& controls)
  {
    auto track = std::make_unique<openmpt::module_ext>(data.Start(), data.Size(), nullptr, controls);
    // play all subsongs
    track->select_subsong(-1);
    // use external repeats control
    track->set_repeat_count(-1);
    return track;
  }

  // TODO: implement proper loop-related calculations after https://bugs.openmpt.org/view.php?id=1675 fix
  Information MakeInformation(const openmpt::module_ext& mod)
  {
    TrackLayout track = {.ChannelsCount = static_cast<uint_t>(mod.get_num_channels()),
                         .PositionsCount = static_cast<uint_t>(mod.get_num_orders()),
                         .LoopPosition = 0 /*TODO*/};
    const auto duration = ToDuration(mod.get_duration_seconds());
    return {.Duration = duration, .LoopDuration = duration /*TODO*/, .Track = std::move(track)};
  }

  std::vector<double> GetPositionPoints(openmpt::module& track)
  {
    const auto positions = track.get_num_orders();
    std::vector<double> result(positions);
    for (std::int32_t pos = 0; pos < positions; ++pos)
    {
      result[pos] = track.set_position_order_row(pos, 0);
      Dbg("pos[{}] = {:.2f}s", pos, result[pos]);
    }
    track.set_position_order_row(0, 0);
    return result;
  }

  //! Module type id of libopenmpt ("mod", "xm"...)
  String GetType(const openmpt::module_ext& mod)
  {
    return mod.get_metadata("type");
  }

  //! ProTracker-like modules: 4 voices of Paula, the most of them were made and listened on A500
  bool IsPaulaModule(const openmpt::module_ext& mod)
  {
    return mod.get_num_channels() == 4 && GetType(mod) == "mod";
  }

  class TrackState
  {
  public:
    explicit TrackState(openmpt::module_ext& track)
      : Track(track)
      , TotalDuration(Track.get_duration_seconds())
      , Positions(GetPositionPoints(track))
    {
      Reset();
    }

    Time::AtMillisecond At() const
    {
      return Time::AtMillisecond() + ToDuration(std::min(TotalDuration, Current.Time - AllLoopsDuration));
    }

    Time::Milliseconds Total() const
    {
      return ToDuration(Current.Time);
    }

    Module::State Get() const
    {
      return {.At = At(),
              .Total = Total(),
              .LoopCount = LoopsDone,
              .Track = {{.Position = Current.Position,
                         .Pattern = static_cast<uint_t>(Track.get_current_pattern()),
                         .Line = static_cast<uint_t>(Track.get_current_row()),
                         .Tempo = static_cast<uint_t>(Track.get_current_tempo()),
                         .Channels = static_cast<uint_t>(Track.get_current_playing_channels())}}};
    }

    void Update()
    {
      Current.Position = static_cast<uint_t>(Track.get_current_order());
      Current.Time = Track.get_position_seconds();
      if (Current.Time - AllLoopsDuration > TotalDuration)
      {
        ++LoopsDone;
        AllLoopsDuration = Current.Time - Positions[Current.Position];
        Dbg("Detected loop to {} at {:.2f}s, {} total loops done ({:.2f}s)", Current.Position,
            Positions[Current.Position], LoopsDone, AllLoopsDuration);
      }
    }

    void ForcedLoop()
    {
      ++LoopsDone;
      Dbg("Forced loop, {} total", LoopsDone);
    }

    void Reset()
    {
      LoopsDone = 0;
      AllLoopsDuration = 0.0;
      Update();
    }

  private:
    const openmpt::module_ext& Track;
    const double TotalDuration;
    const std::vector<double> Positions;
    uint_t LoopsDone = 0;
    double AllLoopsDuration = 0.0;

    struct PositionIndex
    {
      uint_t Position = 0;
      double Time;
    };
    PositionIndex Current = {};
  };

  // separate channels are limited the same way as other multichannel chips
  const uint_t MAX_SCOPE_CHANNELS = 32;

  // 27 fractional bits of mixer to 16 bit sample
  const int MIXER_TO_SAMPLE_SHIFT = 12;

  class VoicesTap : public openmpt::ext::zxtune_voices::tap
  {
  public:
    explicit VoicesTap(uint_t channels)
      : Output(channels)
    {}

    void begin(std::size_t count) override
    {
      Output.Begin(count);
    }

    void mixed(std::int32_t channel, const std::int32_t* stereo, std::size_t count) override
    {
      Output.Mixed(static_cast<uint_t>(channel), stereo, count, MIXER_TO_SAMPLE_SHIFT);
    }

    Tracker::ChannelsOutput Output;
  };

  class Renderer
    : public Module::Renderer
    , public VoicesScopeSource
  {
  public:
    Renderer(ModulePtr track, uint_t samplerate, Parameters::Accessor::Ptr params)
      : Track(std::move(track))
      , InteractiveTrack(*static_cast<openmpt::ext::interactive*>(Track->get_interface(openmpt::ext::interactive_id)))
      , Voices(static_cast<openmpt::ext::zxtune_voices*>(Track->get_interface(openmpt::ext::zxtune_voices_id)))
      , State(*Track)
      , Params(std::move(params))
      , SoundFreq(samplerate)
      , IsPaula(IsPaulaModule(*Track))
      , Type(GetType(*Track))
    {}

    ~Renderer() override
    {
      if (Voices)
      {
        Voices->set_voices_tap(nullptr);
      }
    }

    Module::State GetState() const override
    {
      return State.Get();
    }

    Sound::Chunk Render() override
    {
      static_assert(Sound::Sample::CHANNELS == 2, "Incompatible sound channels count");
      static_assert(Sound::Sample::BITS == 16, "Incompatible sound bits count");
      static_assert(Sound::Sample::MID == 0, "Incompatible sound sample type");
      static_assert(sizeof(Sound::Sample) == 4, "Incompatible sound sample size");

      ApplyParameters();
      UpdateVoicesTap();
      const auto samples = SoundFreq / 10;  // TODO
      Sound::Chunk chunk(samples);
      std::size_t done = 0;
      while (done < samples)
      {
        State.Update();
        // channels states are taken each period of scope
        const auto part = Tap ? std::min<std::size_t>(samples - done, std::max<uint_t>(Scope->GetStatePeriod(), 1))
                              : samples - done;
        if (const auto got =
                Track->read_interleaved_stereo(SoundFreq, part, safe_ptr_cast<int16_t*>(chunk.data() + done)))
        {
          if (Tap)
          {
            FeedVoices(got);
          }
          done += got;
        }
        else if (done)
        {
          break;
        }
        else if (State.Total())
        {
          // see XM.cheapchoon%20II%20%20%203-30.gz @ AMP
          Track->set_position_seconds(0);
          State.ForcedLoop();
        }
        else
        {
          return {};
        }
      }
      chunk.resize(done);
      return chunk;
    }

    void Reset() override
    {
      Params.Reset();
      SetPosition({});
    }

    void SetPosition(Time::AtMillisecond request) override
    {
      Track->set_position_seconds(double(request.Get()) / request.PER_SECOND);
      State.Reset();
    }

    bool SetVoicesScope(VoicesScope::Ptr scope) override
    {
      if (!Voices)
      {
        return false;
      }
      Scope = std::move(scope);
      Tap.reset();
      Voices->set_voices_tap(nullptr);
      if (Scope)
      {
        ApplyParameters();
        Scope->SetVoicesGroups({MakeGroup()}, false);
        Scope->SetDescription(Description());
        UpdateVoicesTap();
      }
      return true;
    }

  private:
    void ApplyParameters()
    {
      if (Params.IsChanged())
      {
        using namespace Parameters::ZXTune::Core;
        Engine = Parameters::GetInteger(*Params, Amiga::ENGINE, Amiga::ENGINE_DEFAULT);
        // libxmp plays only ProTracker modules, others are played with Paula emulation if possible
        const bool paula = Engine != Amiga::ENGINE_INTERPOLATED;
        Track->ctl_set_boolean("render.resampler.emulate_amiga", paula);
        Model = Parameters::GetInteger(*Params, Amiga::MODEL, Amiga::MODEL_DEFAULT);
        Track->ctl_set_text("render.resampler.emulate_amiga_type", ModelId());
        // Paula emulation applies to Amiga formats only, others are interpolated
        const auto interpolation =
            Engine == Amiga::ENGINE_INTERPOLATED
                ? Parameters::GetInteger(*Params, Amiga::INTERPOLATION, Amiga::INTERPOLATION_DEFAULT)
                : (Parameters::GetInteger(*Params, DAC::INTERPOLATION, DAC::INTERPOLATION_DEFAULT)
                           != DAC::INTERPOLATION_NO
                       ? Amiga::INTERPOLATION_SINC
                       : Amiga::INTERPOLATION_CUBIC);
        Interpolation = static_cast<int>(interpolation);
        Track->set_render_param(openmpt::module::render_param::RENDER_INTERPOLATIONFILTER_LENGTH, Interpolation);
        Separation = static_cast<int>(Math::Clamp<Parameters::IntType>(
            Parameters::GetInteger(*Params, Amiga::SEPARATION, Amiga::SEPARATION_DEFAULT), Amiga::SEPARATION_MIN,
            Amiga::SEPARATION_MAX));
        Track->set_render_param(openmpt::module::render_param::RENDER_STEREOSEPARATION_PERCENT, Separation);
        ApplyMuting(Parameters::GetInteger(*Params, CHANNELS_MASK, CHANNELS_MASK_DEFAULT));
        if (Scope)
        {
          Scope->SetDescription(Description());
        }
      }
    }

    // model of A500 for ProTracker modules, A1200 for others (as libopenmpt does)
    Parameters::IntType EffectiveModel() const
    {
      using namespace Parameters::ZXTune::Core::Amiga;
      if (Model == MODEL_AUTO)
      {
        return IsPaula ? MODEL_A500 : MODEL_A1200;
      }
      return Model;
    }

    StringView ModelId() const
    {
      using namespace Parameters::ZXTune::Core::Amiga;
      switch (EffectiveModel())
      {
      case MODEL_A500:
        return "a500"sv;
      case MODEL_UNFILTERED:
        return "unfiltered"sv;
      default:
        return "a1200"sv;
      }
    }

    uint8_t EngineCode() const
    {
      using namespace Parameters::ZXTune::Core::Amiga;
      if (Voices && Voices->is_paula_emulated())
      {
        const auto model = EffectiveModel();
        const uint8_t m = model == MODEL_A500         ? VoiceState::TRK_M_A500
                          : model == MODEL_UNFILTERED ? VoiceState::TRK_M_UNFILTERED
                                                      : VoiceState::TRK_M_A1200;
        return (VoiceState::TRK_E_OPENMPT << 4) | m;
      }
      return VoiceState::TRK_E_OPENMPT_INTERPOLATED << 4;
    }

    String Description() const
    {
      String result;
      if (Voices && Voices->is_paula_emulated())
      {
        result = Strings::Format("Paula {}, libopenmpt"sv,
                                 EffectiveModel() == Parameters::ZXTune::Core::Amiga::MODEL_A500 ? "A500"sv
                                 : EffectiveModel() == Parameters::ZXTune::Core::Amiga::MODEL_UNFILTERED
                                     ? "unfiltered"sv
                                     : "A1200"sv);
      }
      else
      {
        result = Strings::Format("libopenmpt, {}"sv, InterpolationName());
      }
      if (Separation == 0)
      {
        result += ", mono"sv;
      }
      else if (Separation != 100)
      {
        result += Strings::Format(", stereo {}%"sv, Separation);
      }
      return result;
    }

    StringView InterpolationName() const
    {
      switch (Interpolation)
      {
      case 1:
        return "nearest"sv;
      case 2:
        return "linear"sv;
      case 4:
        return "cubic"sv;
      default:
        return "sinc 8 taps"sv;
      }
    }

    VoicesGroup MakeGroup() const
    {
      const auto channels = std::min<uint_t>(Track->get_num_channels(), MAX_SCOPE_CHANNELS);
      VoicesGroup group;
      if (IsPaula)
      {
        // hardware channels of Paula: AUD0 and AUD3 are on the left side, AUD1 and AUD2 are on the right
        group.Name = "Paula";
        for (uint_t idx = 0; idx < channels; ++idx)
        {
          group.Voices.emplace_back(Strings::Format("AUD{}"sv, idx));
        }
      }
      else
      {
        group.Name = Type;
        std::transform(group.Name.begin(), group.Name.end(), group.Name.begin(),
                       [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); });
        for (uint_t idx = 0; idx < channels; ++idx)
        {
          group.Voices.emplace_back(Strings::Format("{}"sv, idx + 1));
        }
      }
      return group;
    }

    // separate voices are rendered only while consumed
    void UpdateVoicesTap()
    {
      const bool active = Scope && Scope->IsActive();
      if (active == (Tap != nullptr))
      {
        return;
      }
      if (active)
      {
        Tap = std::make_unique<VoicesTap>(std::min<uint_t>(Track->get_num_channels(), MAX_SCOPE_CHANNELS));
        Voices->set_voices_tap(Tap.get());
      }
      else
      {
        Voices->set_voices_tap(nullptr);
        Tap.reset();
      }
    }

    void FeedVoices(std::size_t frames)
    {
      const auto channels = Tap->Output.GetChannels();
      Scope->Feed(0, channels, Tap->Output.Take(frames), static_cast<uint_t>(frames));
      Voices->get_channels_state(Channels);
      const auto speed = static_cast<uint_t>(Voices->get_current_speed_ticks());
      const auto row = static_cast<uint_t>(Track->get_current_row());
      const auto engine = EngineCode();
      States.resize(channels);
      for (uint_t idx = 0; idx < channels && idx < Channels.size(); ++idx)
      {
        States[idx] = Tracker::MakeVoice(Convert(Channels[idx], idx), speed, row, engine);
      }
      Scope->FeedVoices(0, States.data(), channels);
    }

    Tracker::Channel Convert(const openmpt::ext::zxtune_voices::channel_state& in, uint_t idx) const
    {
      Tracker::Channel out;
      out.Frequency = in.frequency;
      out.Level = in.volume;
      out.Pan = in.panning;
      out.Volume = static_cast<uint_t>(in.channel_volume);
      out.Sample = static_cast<uint_t>(in.sample);
      out.Instrument = static_cast<uint_t>(in.instrument);
      out.Note = static_cast<uint_t>(in.note);
      out.Finetune = in.finetune;
      out.Length = static_cast<uint_t>(in.length);
      out.LoopStart = static_cast<uint_t>(in.loop_start);
      out.LoopEnd = static_cast<uint_t>(in.loop_end);
      out.Position = static_cast<uint_t>(in.position);
      const bool paula = Voices->is_paula_emulated();
      out.Flags = (in.playing ? VoiceState::TRK_F_PLAYING : 0) | (in.looped ? VoiceState::TRK_F_LOOPED : 0)
                  | (in.sixteen_bit ? VoiceState::TRK_F_16BIT : 0)
                  | (in.led_filter && paula ? VoiceState::TRK_F_LED : 0)
                  | (in.surround ? VoiceState::TRK_F_SURROUND : 0) | (paula ? VoiceState::TRK_F_PAULA : 0)
                  | ((MuteMask >> idx) & 1 ? VoiceState::TRK_F_MUTED : 0);
      static_assert(sizeof(out.Rows) == sizeof(in.rows), "Rows layout mismatch");
      std::memcpy(out.Rows, in.rows, sizeof(out.Rows));
      // overview is reduced by peaks
      const std::size_t inParts = sizeof(in.peaks);
      for (std::size_t part = 0; part < VoiceState::TRK_PEAKS_COUNT; ++part)
      {
        const auto begin = part * inParts / VoiceState::TRK_PEAKS_COUNT;
        const auto end = std::max(begin + 1, (part + 1) * inParts / VoiceState::TRK_PEAKS_COUNT);
        out.Peaks[part] = *std::max_element(in.peaks + begin, in.peaks + end);
      }
      std::strncpy(out.Name, in.name, sizeof(out.Name) - 1);
      return out;
    }

    void ApplyMuting(uint_t newMask)
    {
      for (uint_t chan = 0, diff = MuteMask ^ newMask; diff != 0; ++chan, diff >>= 1)
      {
        if (diff & 1)
        {
          InteractiveTrack.set_channel_mute_status(chan, newMask & (1 << chan));
        }
      }
      MuteMask = newMask;
    }

  private:
    const ModulePtr Track;
    openmpt::ext::interactive& InteractiveTrack;
    openmpt::ext::zxtune_voices* const Voices;
    TrackState State;
    Parameters::TrackingHelper<Parameters::Accessor> Params;
    const uint_t SoundFreq;
    const bool IsPaula;
    const String Type;
    uint_t MuteMask = 0;
    Parameters::IntType Engine = Parameters::ZXTune::Core::Amiga::ENGINE_DEFAULT;
    Parameters::IntType Model = Parameters::ZXTune::Core::Amiga::MODEL_DEFAULT;
    int Interpolation = 8;
    int Separation = 100;
    VoicesScope::Ptr Scope;
    std::unique_ptr<VoicesTap> Tap;
    std::vector<openmpt::ext::zxtune_voices::channel_state> Channels;
    std::vector<VoiceState> States;
  };

  /**
   * ProTracker modules may be played by libxmp: replayer is switched while playing at the same position
   */
  class SwitchingRenderer
    : public Module::Renderer
    , public VoicesScopeSource
  {
  public:
    using CreateFunc = std::function<Module::Renderer::Ptr(bool xmp)>;

    SwitchingRenderer(CreateFunc create, Parameters::Accessor::Ptr params)
      : Create(std::move(create))
      , Params(std::move(params))
    {
      ApplyParameters();
    }

    Module::State GetState() const override
    {
      return Current->GetState();
    }

    Sound::Chunk Render() override
    {
      ApplyParameters();
      return Current->Render();
    }

    void Reset() override
    {
      Current->Reset();
    }

    void SetPosition(Time::AtMillisecond request) override
    {
      Current->SetPosition(request);
    }

    bool SetVoicesScope(VoicesScope::Ptr scope) override
    {
      Scope = std::move(scope);
      if (auto* source = dynamic_cast<VoicesScopeSource*>(Current.get()))
      {
        return source->SetVoicesScope(Scope);
      }
      return false;
    }

  private:
    void ApplyParameters()
    {
      if (!Params.IsChanged())
      {
        return;
      }
      using namespace Parameters::ZXTune::Core::Amiga;
      const bool xmp = Parameters::GetInteger(*Params, ENGINE, ENGINE_DEFAULT) == ENGINE_XMP;
      if (Current && xmp == IsXmp)
      {
        return;
      }
      auto next = Create(xmp);
      if (!next)
      {
        // libxmp failed to load: keep libopenmpt
        if (!Current)
        {
          Current = Create(false);
          IsXmp = false;
        }
        return;
      }
      if (Current)
      {
        const auto at = Current->GetState().At;
        if (auto* source = dynamic_cast<VoicesScopeSource*>(Current.get()))
        {
          source->SetVoicesScope({});
        }
        next->SetPosition(at);
        Dbg("Switched to {} at {}ms", xmp ? "libxmp" : "libopenmpt", at.Get());
      }
      Current = std::move(next);
      IsXmp = xmp;
      if (Scope)
      {
        if (auto* source = dynamic_cast<VoicesScopeSource*>(Current.get()))
        {
          source->SetVoicesScope(Scope);
        }
      }
    }

  private:
    const CreateFunc Create;
    Parameters::TrackingHelper<Parameters::Accessor> Params;
    Module::Renderer::Ptr Current;
    bool IsXmp = false;
    VoicesScope::Ptr Scope;
  };

  class Holder : public Module::Holder
  {
  public:
    Holder(Binary::Container::Ptr data, Controls controls, const openmpt::module_ext& track,
           Parameters::Accessor::Ptr props)
      : Data(std::move(data))
      , ModuleControls(std::move(controls))
      , Info(MakeInformation(track))
      , IsPaula(IsPaulaModule(track))
      , Properties(std::move(props))
    {}

    Information GetModuleInformation() const override
    {
      return Info;
    }

    Parameters::Accessor::Ptr GetModuleProperties() const override
    {
      return Properties;
    }

    // each renderer has own module instance, so they can be used in parallel (e.g. video export)
    Renderer::Ptr CreateRenderer(uint_t samplerate, Parameters::Accessor::Ptr params) const override
    {
      if (!IsPaula)
      {
        return MakePtr<Renderer>(LoadModule(*Data, ModuleControls), samplerate, std::move(params));
      }
      auto create = [data = Data, controls = ModuleControls, samplerate, params](bool xmp) -> Module::Renderer::Ptr {
        if (xmp)
        {
          return Xmp::CreateModRenderer(*data, samplerate, params);
        }
        return MakePtr<Renderer>(LoadModule(*data, controls), samplerate, params);
      };
      return MakePtr<SwitchingRenderer>(std::move(create), std::move(params));
    }

  private:
    const Binary::Container::Ptr Data;
    const Controls ModuleControls;
    const Information Info;
    const bool IsPaula;
    const Parameters::Accessor::Ptr Properties;
  };

  void FillMetadata(StringView type, openmpt::module_ext& module, PropertiesHelper& props)
  {
    props.SetTitle(Strings::Sanitize(module.get_metadata("title")));
    props.SetAuthor(Strings::Sanitize(module.get_metadata("artist")));
    const auto tracker = Strings::Sanitize(module.get_metadata("tracker"));
    if (!tracker.empty())
    {
      props.SetProgram(tracker);
    }
    else
    {
      props.SetProgram(Strings::Sanitize(module.get_metadata("type_long")));
    }
    props.SetDate(Strings::Sanitize(module.get_metadata("date")));
    props.SetComment(Strings::SanitizeMultiline(module.get_metadata("message_raw")));
    {
      const auto metadata = module.get_metadata("message_heuristic");
      if (const auto splitted = Strings::Split(metadata, "\r\n"sv); !splitted.empty())
      {
        std::vector<String> strings(splitted.size());
        std::transform(splitted.begin(), splitted.end(), strings.begin(), &Strings::SanitizeKeepPadding);
        props.SetStrings(strings);
      }
    }
    if (module.get_interface(openmpt::ext::interactive_id))
    {
      const auto chans = module.get_num_channels();
      auto names = module.get_channel_names();
      names.resize(chans);
      for (auto i : xrange(chans))
      {
        if (names[i].empty())
        {
          names[i] = Strings::Format("{} {}"sv, type, i + 1);
        }
      }
      props.SetChannels(names);
    }
  }

  const double MIN_DURATION = 0.1;
  const double MAX_DURATION = 3600;  // 1 hour

  class Factory : public ExternalParsingFactory
  {
  public:
    explicit Factory(StringView id)
      : Id(id)
    {
      // In conjunction with set_repeat_count(-1) disables zero rendered samples in general
      ModuleControls.emplace("play.at_end", "continue");
    }

    Module::Holder::Ptr CreateModule(const Parameters::Accessor& /*params*/,
                                     const Formats::Chiptune::Container& container,
                                     Parameters::Container::Ptr properties) const override
    {
      try
      {
        // TODO: specify type filter
        auto track = LoadModule(container, ModuleControls);

        if (!track->get_num_orders() || !Math::InRange(track->get_duration_seconds(), MIN_DURATION, MAX_DURATION))
        {
          return {};
        }

        PropertiesHelper props(*properties);
        FillMetadata(Id, *track, props);

        // renderers load own instances from data
        auto data = container.GetSubcontainer(0, container.Size());
        return MakePtr<Holder>(std::move(data), ModuleControls, *track, std::move(properties));
      }
      catch (const std::exception& e)
      {
        Dbg("Failed to create OpenMPT module: {}", e.what());
      }
      return {};
    }

  private:
    const String Id;
    Controls ModuleControls;
  };

  ExternalParsingFactory::Ptr CreateFactory(StringView id)
  {
    return MakePtr<Factory>(id);
  }
}  // namespace Module::MPT
