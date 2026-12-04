/**
 *
 * @file
 *
 * @brief  Separate channels of tracker modules (libopenmpt, libxmp) for visualization
 *
 **/

#pragma once

#include "module/voices_scope.h"

#include "types.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace Module::Tracker
{
  //! PAL Paula clock (7093789.2Hz / 2), AUDxPER = clock / rate
  constexpr double PAULA_CLOCK_PAL = 3546894.6;

  //! Replayer independent state of channel, see VoiceState::TRACKER_CHANNEL
  struct Channel
  {
    double Frequency = 0;
    //! 0..1
    double Level = 0;
    //! -1..1
    double Pan = 0;
    uint_t Volume = 0;
    uint_t Sample = 0;
    uint_t Instrument = 0;
    uint_t Note = 0;
    int_t Finetune = 0;
    uint_t Length = 0;
    uint_t LoopStart = 0;
    uint_t LoopEnd = 0;
    uint_t Position = 0;
    uint8_t Flags = 0;
    //! note, instrument, effect letter, parameter of current and next rows
    uint8_t Rows[VoiceState::TRK_ROWS_COUNT][4] = {};
    //! whole sample overview 0..255
    uint8_t Peaks[VoiceState::TRK_PEAKS_COUNT] = {};
    char Name[VoiceState::TEXT] = {};
  };

  inline void Put32(VoiceState& state, std::size_t field, uint_t value)
  {
    for (std::size_t idx = 0; idx < 4; ++idx)
    {
      state.Fields[field + idx] = static_cast<uint8_t>(value >> (idx * 8));
    }
  }

  //! @param engine VoiceState::TRK_E_* << 4 | VoiceState::TRK_M_*
  inline VoiceState MakeVoice(const Channel& chan, uint_t speed, uint_t row, uint8_t engine)
  {
    VoiceState state;
    state.Kind = VoiceState::TRACKER_CHANNEL;
    const bool playing = (chan.Flags & VoiceState::TRK_F_PLAYING) != 0 && chan.Frequency > 0;
    state.Flags = playing ? VoiceState::KEY_ON | VoiceState::HAS_FREQUENCY | VoiceState::HAS_LEVEL : 0;
    state.Frequency = playing ? static_cast<float>(chan.Frequency) : 0.0f;
    state.Level = playing && chan.Level > 0 ? static_cast<float>(std::max(-96.0, 20 * std::log10(chan.Level))) : -96.0f;
    auto& f = state.Fields;
    f[VoiceState::TRK_FLAGS] = chan.Flags;
    f[VoiceState::TRK_VOLUME] = static_cast<uint8_t>(std::min<uint_t>(chan.Volume, 64));
    const auto period = playing ? std::lround(PAULA_CLOCK_PAL / chan.Frequency) : 0;
    const auto paulaPeriod = static_cast<uint_t>(std::clamp<long>(period, 0, 0xffff));
    f[VoiceState::TRK_PERIOD] = static_cast<uint8_t>(paulaPeriod);
    f[VoiceState::TRK_PERIOD + 1] = static_cast<uint8_t>(paulaPeriod >> 8);
    f[VoiceState::TRK_PAN] =
        static_cast<uint8_t>(static_cast<int8_t>(std::clamp<long>(std::lround(chan.Pan * 127), -128, 127)));
    f[VoiceState::TRK_SAMPLE] = static_cast<uint8_t>(std::min<uint_t>(chan.Sample, 255));
    f[VoiceState::TRK_NOTE] = static_cast<uint8_t>(std::min<uint_t>(chan.Note, 255));
    f[VoiceState::TRK_FINETUNE] =
        static_cast<uint8_t>(static_cast<int8_t>(std::clamp<int_t>(chan.Finetune, -128, 127)));
    Put32(state, VoiceState::TRK_LENGTH, chan.Length);
    Put32(state, VoiceState::TRK_LOOP_START, chan.LoopStart);
    Put32(state, VoiceState::TRK_LOOP_END, chan.LoopEnd);
    Put32(state, VoiceState::TRK_POSITION, chan.Position);
    f[VoiceState::TRK_LEVEL] = static_cast<uint8_t>(std::clamp<long>(std::lround(chan.Level * 255), 0, 255));
    f[VoiceState::TRK_SPEED] = static_cast<uint8_t>(std::min<uint_t>(speed, 255));
    f[VoiceState::TRK_ROW] = static_cast<uint8_t>(row);
    f[VoiceState::TRK_INSTRUMENT] = static_cast<uint8_t>(std::min<uint_t>(chan.Instrument, 255));
    f[VoiceState::TRK_ENGINE] = engine;
    std::memcpy(&f[VoiceState::TRK_ROWS], chan.Rows, sizeof(chan.Rows));
    std::memcpy(&f[VoiceState::TRK_PEAKS], chan.Peaks, sizeof(chan.Peaks));
    std::memcpy(state.Text.data(), chan.Name, std::min(sizeof(chan.Name), state.Text.size()));
    return state;
  }

  //! Overview of whole sample: absolute peaks of equal parts
  template<class T>
  void FillPeaks(const T* data, std::size_t frames, std::size_t step, int shift,
                 uint8_t (&peaks)[VoiceState::TRK_PEAKS_COUNT])
  {
    const std::size_t parts = VoiceState::TRK_PEAKS_COUNT;
    for (std::size_t part = 0; part < parts; ++part)
    {
      const auto begin = frames * part / parts;
      const auto end = std::min(frames, std::max(begin + 1, frames * (part + 1) / parts));
      int peak = 0;
      for (auto pos = begin; pos < end; ++pos)
      {
        peak = std::max(peak, std::abs(int(data[pos * step])));
      }
      peaks[part] = static_cast<uint8_t>(std::min(255, (peak >> shift) * 2));
    }
  }

  //! Collects channels contributions to mix (reported during rendering) as mono 16 bit samples
  class ChannelsOutput
  {
  public:
    explicit ChannelsOutput(uint_t channels)
      : Channels(channels)
    {}

    uint_t GetChannels() const
    {
      return Channels;
    }

    //! New block of count frames, channels not reported for it are silent
    void Begin(std::size_t count)
    {
      BlockStart = Frames;
      Frames += count;
      Samples.resize(Frames * Channels, 0);
    }

    //! @param stereo interleaved [count][2] samples, shift converts to 16 bits
    void Mixed(uint_t channel, const int32_t* stereo, std::size_t count, int shift)
    {
      if (channel >= Channels)
      {
        return;
      }
      count = std::min(count, Frames - BlockStart);
      auto* out = Samples.data() + BlockStart * Channels + channel;
      for (std::size_t idx = 0; idx < count; ++idx, out += Channels)
      {
        // both sides: hard panned voices are not attenuated
        const auto mono = (int64_t(stereo[idx * 2]) + stereo[idx * 2 + 1]) >> shift;
        *out = static_cast<int16_t>(std::clamp<int64_t>(*out + mono, -32768, 32767));
      }
    }

    //! Rendered frames, interleaved [frames][channels], padded with silence or cut to frames
    const int16_t* Take(std::size_t frames)
    {
      Samples.resize(frames * Channels, 0);
      Taken.swap(Samples);
      Samples.clear();
      Frames = BlockStart = 0;
      return Taken.data();
    }

  private:
    const uint_t Channels;
    std::size_t Frames = 0;
    std::size_t BlockStart = 0;
    std::vector<int16_t> Samples;
    std::vector<int16_t> Taken;
  };
}  // namespace Module::Tracker
