/**
 *
 * @file
 *
 * @brief  XMP support plugin implementation
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "module/players/external/xmp.h"

#include "formats/chiptune/common/decoder.h"
#include "module/players/properties_helper.h"
#include "module/players/tracker_voices.h"

#include "core/core_parameters.h"
#include "math/numeric.h"
#include "module/voices_scope.h"
#include "parameters/tracking_helper.h"
#include "strings/format.h"
#include "strings/sanitize.h"
#include "time/duration.h"

#include "contract.h"
#include "make_ptr.h"

#include "3rdparty/xmp/include/xmp.h"
#include "3rdparty/xmp/src/xmp_private.h"

#include <cstring>
#include <utility>

namespace Module::Xmp
{
  class BaseContext
  {
  public:
    BaseContext()
      : Data(::xmp_create_context())
    {}

    ~BaseContext()
    {
      ::xmp_free_context(Data);
    }

    BaseContext(const BaseContext& rh) = delete;
    BaseContext& operator=(const BaseContext& rh) = delete;

    template<class... P>
    void Call(void (*func)(xmp_context, P...), P... p)
    {
      func(Data, p...);
    }

    template<class... P>
    void Call(int (*func)(xmp_context, P...), P... p)
    {
      CheckError(func(Data, p...));
    }

  private:
    static void CheckError(int code)
    {
      // TODO
      Require(code >= 0);
    }

  public:
    xmp_context Get() const
    {
      return Data;
    }

  protected:
    xmp_context Data;
  };

  class Context : public BaseContext
  {
  public:
    using Ptr = std::shared_ptr<Context>;

    Context(const Binary::Data& rawData, const struct format_loader* loader)
    {
      Call(&::xmp_load_typed_module_from_memory, const_cast<void*>(rawData.Start()), static_cast<long>(rawData.Size()),
           loader);
    }

    ~Context()
    {
      ::xmp_release_module(Data);
    }
  };

  using DurationType = Time::Milliseconds;

  Information MakeInformation(xmp_module info, DurationType duration)
  {
    TrackLayout track{.ChannelsCount = static_cast<uint_t>(info.chn),
                      .PositionsCount = static_cast<uint_t>(info.len),
                      .LoopPosition = static_cast<uint_t>(info.rst)};
    return {.Duration = duration, .LoopDuration = duration /*TODO*/, .Track = std::move(track)};
  }

  State MakeTrackState(const xmp_frame_info& info, Time::Microseconds total)
  {
    return {.At = Time::AtMillisecond() + DurationType(info.time),
            .Total = total.CastTo<Time::Millisecond>(),
            .LoopCount = static_cast<uint_t>(info.loop_count),
            .Track = {{.Position = static_cast<uint_t>(info.pos),
                       .Pattern = static_cast<uint_t>(info.pattern),
                       .Line = static_cast<uint_t>(info.row),
                       .Tempo = static_cast<uint_t>(info.speed),
                       .Quirk = static_cast<uint_t>(info.frame),
                       .Channels = static_cast<uint_t>(info.virt_used)}}};
  }

  class Renderer
    : public Module::Renderer
    , public VoicesScopeSource
  {
  public:
    Renderer(uint_t channels, Context::Ptr ctx, uint_t samplerate, Parameters::Accessor::Ptr params)
      : Ctx(std::move(ctx))
      , Params(std::move(params))
      , SoundFreq(samplerate)
      , ChannelsCount(channels)
    {
      // Required in order to perform initial seeking
      Ctx->Call(&::xmp_start_player, static_cast<int>(samplerate), 0);
      Ctx->Call(&::xmp_get_frame_info, &State);
    }

    ~Renderer() override
    {
      ::xmp_set_voices_tap(Ctx->Get(), nullptr, nullptr, nullptr);
      Ctx->Call(&::xmp_end_player);
    }

    Module::State GetState() const override
    {
      return MakeTrackState(State, TotalDuration);
    }

    Sound::Chunk Render() override
    {
      static_assert(Sound::Sample::CHANNELS == 2, "Incompatible sound channels count");
      static_assert(Sound::Sample::BITS == 16, "Incompatible sound bits count");
      static_assert(Sound::Sample::MID == 0, "Incompatible sound sample type");
      static_assert(sizeof(Sound::Sample) == 4, "Incompatible sound sample size");

      for (;;)
      {
        ApplyParameters();
        UpdateVoicesTap();
        Ctx->Call(&::xmp_play_frame);
        Ctx->Call(&::xmp_get_frame_info, &State);
        if (const std::size_t bytes = State.buffer_size)
        {
          const std::size_t samples = bytes / sizeof(Sound::Sample);
          TotalDuration += Time::Microseconds::FromRatio(samples, SoundFreq);
          Sound::Chunk chunk(samples);
          std::memcpy(chunk.data(), State.buffer, samples * sizeof(Sound::Sample));
          if (Output)
          {
            FeedVoices(samples);
          }
          return chunk;
        }
      }
      return {};
    }

    void Reset() override
    {
      Params.Reset();
      Ctx->Call(&::xmp_restart_module);
      TotalDuration = {};
    }

    void SetPosition(Time::AtMillisecond request) override
    {
      static_assert(request.PER_SECOND == DurationType::PER_SECOND, "Fail");
      Ctx->Call(&::xmp_seek_time, int(request.Get()));
    }

    bool SetVoicesScope(VoicesScope::Ptr scope) override
    {
      Scope = std::move(scope);
      ::xmp_set_voices_tap(Ctx->Get(), nullptr, nullptr, nullptr);
      Output.reset();
      if (Scope)
      {
        ApplyParameters();
        xmp_module_info info;
        Ctx->Call(&::xmp_get_module_info, &info);
        const bool paula = ChannelsCount == 4 && String(info.mod->type).find("Protracker") != String::npos;
        VoicesGroup group;
        group.Name = paula ? "Paula" : "Channels";
        for (uint_t idx = 0; idx < VoicesCount(); ++idx)
        {
          group.Voices.emplace_back(paula ? Strings::Format("AUD{}", idx) : Strings::Format("{}", idx + 1));
        }
        Scope->SetVoicesGroups({group}, false);
        Scope->SetDescription(Description());
        UpdateVoicesTap();
      }
      return true;
    }

  private:
    uint_t VoicesCount() const
    {
      return std::min<uint_t>(ChannelsCount, 32);
    }

    String Description() const
    {
      return Strings::Format("libxmp {}, {}"sv, XMP_VERSION,
                             Interpolation == XMP_INTERP_SPLINE    ? "spline"sv
                             : Interpolation == XMP_INTERP_NEAREST ? "nearest"sv
                                                                   : "linear"sv);
    }

    void ApplyParameters()
    {
      if (Params.IsChanged())
      {
        using namespace Parameters::ZXTune::Core;
        const auto engine = Parameters::GetInteger(*Params, Amiga::ENGINE, Amiga::ENGINE_DEFAULT);
        if (engine == Amiga::ENGINE_XMP)
        {
          // alternative replayer of ProTracker modules: Amiga settings
          const auto interpolation =
              Parameters::GetInteger(*Params, Amiga::INTERPOLATION, Amiga::INTERPOLATION_DEFAULT);
          ApplyInterpolation(interpolation <= Amiga::INTERPOLATION_NEAREST  ? XMP_INTERP_NEAREST
                             : interpolation <= Amiga::INTERPOLATION_LINEAR ? XMP_INTERP_LINEAR
                                                                            : XMP_INTERP_SPLINE);
          const auto separation = Math::Clamp<Parameters::IntType>(
              Parameters::GetInteger(*Params, Amiga::SEPARATION, Amiga::SEPARATION_DEFAULT), 0, 100);
          Ctx->Call(&::xmp_set_player, int(XMP_PLAYER_MIX), static_cast<int>(separation));
        }
        else
        {
          ApplyInterpolation(Parameters::GetInteger(*Params, DAC::INTERPOLATION, DAC::INTERPOLATION_DEFAULT)
                                     != DAC::INTERPOLATION_NO
                                 ? XMP_INTERP_SPLINE
                                 : XMP_INTERP_LINEAR);
        }
        ApplyMuting(Parameters::GetInteger(*Params, CHANNELS_MASK, CHANNELS_MASK_DEFAULT));
        if (Scope)
        {
          Scope->SetDescription(Description());
        }
      }
    }

    void ApplyInterpolation(int interpolation)
    {
      Interpolation = interpolation;
      Ctx->Call(&::xmp_set_player, int(XMP_PLAYER_INTERP), interpolation);
    }

    void ApplyMuting(uint_t mask)
    {
      for (uint_t chan = 0; chan != ChannelsCount; ++chan)
      {
        const int mute = (mask & (1 << chan)) ? 1 : 0;
        Ctx->Call(&::xmp_channel_mute, static_cast<int>(chan), mute);
      }
      MuteMask = mask;
    }

    // separate voices are rendered only while consumed
    void UpdateVoicesTap()
    {
      const bool active = Scope && Scope->IsActive();
      if (active == (Output != nullptr))
      {
        return;
      }
      if (active)
      {
        Output = std::make_unique<Tracker::ChannelsOutput>(VoicesCount());
        ::xmp_set_voices_tap(Ctx->Get(), &TapBegin, &TapMixed, this);
      }
      else
      {
        ::xmp_set_voices_tap(Ctx->Get(), nullptr, nullptr, nullptr);
        Output.reset();
      }
    }

    static void TapBegin(void* self, int count)
    {
      static_cast<Renderer*>(self)->Output->Begin(static_cast<std::size_t>(count));
    }

    static void TapMixed(void* self, int channel, const int* stereo, int count)
    {
      auto& renderer = *static_cast<Renderer*>(self);
      renderer.Output->Mixed(static_cast<uint_t>(channel), stereo, static_cast<std::size_t>(count),
                             ::xmp_get_voices_tap_shift(renderer.Ctx->Get()));
    }

    void FeedVoices(std::size_t frames)
    {
      const auto voices = VoicesCount();
      Scope->Feed(0, voices, Output->Take(frames), static_cast<uint_t>(frames));
      xmp_module_info info;
      Ctx->Call(&::xmp_get_module_info, &info);
      const auto& mod = *info.mod;
      States.resize(voices);
      for (uint_t idx = 0; idx < voices; ++idx)
      {
        const auto& ci = State.channel_info[idx];
        Tracker::Channel chan;
        const bool hasSample = ci.sample < mod.smp;
        if (hasSample)
        {
          const auto& smp = mod.xxs[ci.sample];
          chan.Sample = ci.sample + 1u;
          chan.Length = smp.len;
          chan.LoopStart = smp.lps;
          chan.LoopEnd = smp.lpe;
          const bool looped = (smp.flg & XMP_SAMPLE_LOOP) != 0;
          const bool bits16 = (smp.flg & XMP_SAMPLE_16BIT) != 0;
          chan.Flags |= (looped ? VoiceState::TRK_F_LOOPED : 0) | (bits16 ? VoiceState::TRK_F_16BIT : 0);
          const bool playing = ci.period > 0 && (looped || ci.position < smp.len);
          if (playing)
          {
            chan.Flags |= VoiceState::TRK_F_PLAYING;
            chan.Frequency = ::xmp_get_period_hz(Ctx->Get(), ci.period);
          }
          if (smp.data && smp.len)
          {
            if (bits16)
            {
              Tracker::FillPeaks(reinterpret_cast<const int16_t*>(smp.data), smp.len, 1, 8, chan.Peaks);
            }
            else
            {
              Tracker::FillPeaks(reinterpret_cast<const int8_t*>(smp.data), smp.len, 1, 0, chan.Peaks);
            }
          }
          std::strncpy(chan.Name, smp.name, sizeof(chan.Name) - 1);
          if (ci.instrument < mod.ins)
          {
            if (!*chan.Name)
            {
              // ProTracker samples are named as instruments
              std::strncpy(chan.Name, mod.xxi[ci.instrument].name, sizeof(chan.Name) - 1);
            }
            chan.Instrument = ci.instrument + 1u;
            chan.Finetune = mod.xxi[ci.instrument].nsm > 0 ? mod.xxi[ci.instrument].sub[0].fin / 16 : 0;
          }
        }
        chan.Position = ci.position;
        chan.Volume = ci.volume;
        chan.Level = ci.volume / 64.0;
        chan.Pan = (int(ci.pan) - 128) / 128.0;
        // keys are 0-based, notes of OpenMPT are 1-based (period 428 of ProTracker's C-2 is C-5 in both)
        chan.Note = ci.note < XMP_MAX_KEYS ? ci.note + 1u : 0;
        if ((MuteMask >> idx) & 1)
        {
          chan.Flags |= VoiceState::TRK_F_MUTED;
        }
        FillRows(mod, idx, chan);
        States[idx] = Tracker::MakeVoice(chan, static_cast<uint_t>(State.speed), static_cast<uint_t>(State.row),
                                         VoiceState::TRK_E_XMP << 4);
      }
      Scope->FeedVoices(0, States.data(), voices);
    }

    void FillRows(const xmp_module& mod, uint_t channel, Tracker::Channel& chan) const
    {
      if (State.pattern < 0 || State.pattern >= mod.pat)
      {
        return;
      }
      const auto& pattern = *mod.xxp[State.pattern];
      const auto track = pattern.index[channel];
      if (track < 0 || track >= mod.trk)
      {
        return;
      }
      const auto& trk = *mod.xxt[track];
      for (int line = 0; line < VoiceState::TRK_ROWS_COUNT; ++line)
      {
        const auto row = State.row + line;
        if (row >= trk.rows)
        {
          break;
        }
        const auto& ev = trk.event[row];
        auto& dst = chan.Rows[line];
        dst[0] = ev.note == 0             ? 0
                 : ev.note == XMP_KEY_CUT ? 254
                 : ev.note > XMP_MAX_KEYS ? 255
                                          : static_cast<uint8_t>(ev.note);
        dst[1] = ev.ins;
        // ProTracker effects are kept as is
        dst[2] = ev.fxt == 0 && ev.fxp == 0 ? 0 : ev.fxt < 16 ? static_cast<uint8_t>("0123456789ABCDEF"[ev.fxt]) : '?';
        dst[3] = ev.fxp;
      }
    }

  private:
    const Context::Ptr Ctx;
    xmp_frame_info State = {};
    Time::Microseconds TotalDuration;
    Parameters::TrackingHelper<Parameters::Accessor> Params;
    const uint_t SoundFreq;
    const uint_t ChannelsCount;
    uint_t MuteMask = 0;
    int Interpolation = XMP_INTERP_LINEAR;
    VoicesScope::Ptr Scope;
    std::unique_ptr<Tracker::ChannelsOutput> Output;
    std::vector<VoiceState> States;
  };

  class Holder : public Module::Holder
  {
  public:
    Holder(Context::Ptr ctx, Information info, Parameters::Accessor::Ptr props)
      : Ctx(std::move(ctx))
      , Info(std::move(info))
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

    Renderer::Ptr CreateRenderer(uint_t samplerate, Parameters::Accessor::Ptr params) const override
    {
      return MakePtr<Renderer>(Info.Track->ChannelsCount, Ctx, samplerate, std::move(params));
    }

  private:
    const Context::Ptr Ctx;
    const Information Info;
    const Parameters::Accessor::Ptr Properties;
  };

  void ParseStrings(const xmp_module& mod, PropertiesHelper& props)
  {
    Strings::Array strings;
    for (int idx = 0; idx < mod.smp; ++idx)
    {
      strings.emplace_back(Strings::SanitizeKeepPadding(mod.xxs[idx].name));
    }
    for (int idx = 0; idx < mod.ins; ++idx)
    {
      strings.emplace_back(Strings::SanitizeKeepPadding(mod.xxi[idx].name));
    }
    props.SetStrings(strings);
  }

  class Factory : public ExternalParsingFactory
  {
  public:
    explicit Factory(const format_loader* loader)
      : Loader(loader)
    {}

    Module::Holder::Ptr CreateModule(const Parameters::Accessor& /*params*/,
                                     const Formats::Chiptune::Container& container,
                                     Parameters::Container::Ptr properties) const override
    {
      try
      {
        auto ctx = MakePtr<Context>(container, Loader);
        xmp_module_info modInfo;
        ctx->Call(&::xmp_get_module_info, &modInfo);
        xmp_frame_info frmInfo;
        ctx->Call(&::xmp_get_frame_info, &frmInfo);

        PropertiesHelper props(*properties);
        props.SetTitle(Strings::Sanitize(modInfo.mod->name));
        props.SetAuthor(Strings::Sanitize(modInfo.mod->author));
        props.SetProgram(Strings::Sanitize(modInfo.mod->type));
        if (const char* comment = modInfo.comment)
        {
          props.SetComment(Strings::SanitizeMultiline(comment));
        }
        ParseStrings(*modInfo.mod, props);
        props.SetChannels("Ch"sv, modInfo.mod->chn);
        auto info = MakeInformation(*modInfo.mod, DurationType(frmInfo.total_time));
        return MakePtr<Holder>(std::move(ctx), std::move(info), std::move(properties));
      }
      catch (const std::exception&)
      {}
      return {};
    }

  private:
    const format_loader* const Loader;
  };

  struct Description
  {
    const StringView Format;
    const struct format_loader* const Loader;
  };

  // clang-format off
  //Desktop Tracker
  const Description DTT_DESC =
  {
    "'D's'k'T"sv,
    &dtt_loader
  };

  //Quadra Composer
  const Description EMOD_DESC =
  {
    "'F'O'R'M"
    "????"
    "'E'M'O'D"
    ""sv,
    &emod_loader
  };

  //Funktracker
  const Description FNK_DESC =
  {
    "'F'u'n'k"
    "?"
    "14-ff"     //(year-1980)*2
    "00-79"     //cpu and card (really separate)
    "?"
    ""sv,
    &fnk_loader
  };

  //Liquid Tracker
  const Description LIQ_DESC =
  {
    "'L'i'q'u'i'd' 'M'o'd'u'l'e':"
    ""sv,
    &liq_loader
  };

  //MED 1.12 MED2
  const Description MED2_DESC =
  {
    "'M'E'D"
    "02"
    ""sv,
    &med2_loader
  };

  //MED 2.00 MED3
  const Description MED3_DESC =
  {
    "'M'E'D"
    "03"
    ""sv,
    &med3_loader
  };

  const Description MED4_DESC =
  {
    "'M'E'D"
    "04"
    ""sv,
    &med4_loader
  };

  //Liquid Tracker NO
  const Description LIQ_NO_DESC =
  {
    "'N'O"
    "0000"
    ""sv,
    &no_loader
  };

  //Slamtilt
  const Description STIM_DESC =
  {
    "'S'T'I'M"         //signature
    "00???"            //BE samples offsets (assume 16Mb is enough)
    "?{8}"             //unknown
    "00?"              //BE number of samples (assume 255 is enough)
    "0001-80"          //BE count of positions (1-128)
    "0001-80"          //BE count of saved patterns (1-128)
    ""sv,
    &stim_loader
  };

  //STMIK 0.2
  const Description STX_DESC =
  {
    "?{20}"
    "('!|'B)"
    "('S|'M)"
    "('c|'O)"
    "('r|'D)"
    "('e|'2)"
    "('a|'S)"
    "('m|'T)"
    "('!|'M)"
    //+28
    "?{32}"
    //+60
    "'S'C'R'M"
    ""sv,
    &stx_loader
  };

  // known but not implemented formats
  //{"ARCH"_id, &arch_loader},
  //{"COCO"_id, &coco_loader},
  //{"MFP"_id, &mfp_loader},//requires additional files
  //{"MGT"_id, &mgt_loader},experimental
  //{"MOD"_id, &polly_loader},//rle packed, too weak structure
  //{"MOD"_id, &pw_loader},//requires depacking
  //{"MTP"_id, &mtp_loader},//experimental
  //{"SYM"_id, &sym_loader},
  // clang-format on

  ExternalParsingFactory::Ptr CreateDTTFactory()
  {
    return MakePtr<Factory>(DTT_DESC.Loader);
  }

  ExternalParsingFactory::Ptr CreateEMODFactory()
  {
    return MakePtr<Factory>(EMOD_DESC.Loader);
  }

  ExternalParsingFactory::Ptr CreateFNKFactory()
  {
    return MakePtr<Factory>(FNK_DESC.Loader);
  }

  ExternalParsingFactory::Ptr CreateLIQFactory()
  {
    return MakePtr<Factory>(LIQ_DESC.Loader);
  }

  ExternalParsingFactory::Ptr CreateMED2Factory()
  {
    return MakePtr<Factory>(MED2_DESC.Loader);
  }

  ExternalParsingFactory::Ptr CreateMED3Factory()
  {
    return MakePtr<Factory>(MED3_DESC.Loader);
  }

  ExternalParsingFactory::Ptr CreateMED4Factory()
  {
    return MakePtr<Factory>(MED4_DESC.Loader);
  }

  ExternalParsingFactory::Ptr CreateNOFactory()
  {
    return MakePtr<Factory>(LIQ_NO_DESC.Loader);
  }

  ExternalParsingFactory::Ptr CreateSTIMFactory()
  {
    return MakePtr<Factory>(STIM_DESC.Loader);
  }

  Renderer::Ptr CreateModRenderer(const Binary::Data& data, uint_t samplerate, Parameters::Accessor::Ptr params)
  {
    try
    {
      auto ctx = MakePtr<Context>(data, &mod_loader);
      xmp_module_info info;
      ctx->Call(&::xmp_get_module_info, &info);
      return MakePtr<Renderer>(static_cast<uint_t>(info.mod->chn), std::move(ctx), samplerate, std::move(params));
    }
    catch (const std::exception&)
    {}
    return {};
  }

  ExternalParsingFactory::Ptr CreateSTXFactory()
  {
    return MakePtr<Factory>(STX_DESC.Loader);
  }
}  // namespace Module::Xmp

namespace Formats::Chiptune
{
  Decoder::Ptr CreateDecoder(const Module::Xmp::Description& desc)
  {
    return CreateFormatDecoder(desc.Format, ::xmp_get_loader_name(desc.Loader));
  }

  Decoder::Ptr CreateDTTDecoder()
  {
    return CreateDecoder(Module::Xmp::DTT_DESC);
  }

  Decoder::Ptr CreateEMODDecoder()
  {
    return CreateDecoder(Module::Xmp::EMOD_DESC);
  }

  Decoder::Ptr CreateFNKDecoder()
  {
    return CreateDecoder(Module::Xmp::FNK_DESC);
  }

  Decoder::Ptr CreateLIQDecoder()
  {
    return CreateDecoder(Module::Xmp::LIQ_DESC);
  }

  Decoder::Ptr CreateMED2Decoder()
  {
    return CreateDecoder(Module::Xmp::MED2_DESC);
  }

  Decoder::Ptr CreateMED3Decoder()
  {
    return CreateDecoder(Module::Xmp::MED3_DESC);
  }

  Decoder::Ptr CreateMED4Decoder()
  {
    return CreateDecoder(Module::Xmp::MED4_DESC);
  }

  Decoder::Ptr CreateNODecoder()
  {
    return CreateDecoder(Module::Xmp::LIQ_NO_DESC);
  }

  Decoder::Ptr CreateSTIMDecoder()
  {
    return CreateDecoder(Module::Xmp::STIM_DESC);
  }

  Decoder::Ptr CreateSTXDecoder()
  {
    return CreateDecoder(Module::Xmp::STX_DESC);
  }
}  // namespace Formats::Chiptune
