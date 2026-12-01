/**
 *
 * @file
 *
 * @brief  Opus encoder wrapper
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "media/src/encoders.h"

#include "error.h"

#include "3rdparty/opus/include/opus.h"

#include <vector>

namespace Media
{
  class OpusEncoderImpl : public AudioEncoder
  {
  public:
    explicit OpusEncoderImpl(uint_t bitrate)
    {
      int error = 0;
      Handle = opus_encoder_create(SAMPLE_RATE, CHANNELS, OPUS_APPLICATION_AUDIO, &error);
      if (!Handle || error != OPUS_OK)
      {
        throw Error(THIS_LINE, "Failed to create Opus encoder");
      }
      opus_encoder_ctl(Handle, OPUS_SET_BITRATE(static_cast<opus_int32>(bitrate)));
      opus_encoder_ctl(Handle, OPUS_SET_COMPLEXITY(10));
      opus_encoder_ctl(Handle, OPUS_SET_VBR(1));
      // chiptunes are music with sharp transients, never speech
      opus_encoder_ctl(Handle, OPUS_SET_SIGNAL(OPUS_SIGNAL_MUSIC));
      opus_int32 lookahead = 0;
      opus_encoder_ctl(Handle, OPUS_GET_LOOKAHEAD(&lookahead));
      PreSkip = static_cast<uint_t>(lookahead);
      Pending.reserve(FRAME * CHANNELS);
    }

    ~OpusEncoderImpl() override
    {
      opus_encoder_destroy(Handle);
    }

    uint_t GetPreSkip() const override
    {
      return PreSkip;
    }

    uint_t GetFrameSamples() const override
    {
      return FRAME;
    }

    void Encode(const int16_t* samples, std::size_t frames, const PacketSink& sink) override
    {
      const std::size_t total = frames * CHANNELS;
      for (std::size_t pos = 0; pos < total;)
      {
        const auto todo = std::min(total - pos, FRAME * CHANNELS - Pending.size());
        Pending.insert(Pending.end(), samples + pos, samples + pos + todo);
        pos += todo;
        if (Pending.size() == FRAME * CHANNELS)
        {
          EncodeFrame(sink);
        }
      }
      Input += frames;
    }

    void Flush(const PacketSink& sink) override
    {
      // decoder discards PreSkip samples, so the same amount of padding keeps the tail
      std::size_t padding = PreSkip;
      while (!Pending.empty() || padding != 0)
      {
        const auto todo = std::min(padding, FRAME - Pending.size() / CHANNELS);
        Pending.resize(Pending.size() + todo * CHANNELS, 0);
        padding -= todo;
        if (Pending.size() != FRAME * CHANNELS)
        {
          Pending.resize(FRAME * CHANNELS, 0);
        }
        EncodeFrame(sink);
      }
    }

  private:
    void EncodeFrame(const PacketSink& sink)
    {
      const auto size = opus_encode(Handle, Pending.data(), FRAME, Packet, sizeof(Packet));
      if (size < 0)
      {
        throw Error(THIS_LINE, "Opus encoding failed");
      }
      sink(Packets++, Packet, static_cast<std::size_t>(size), true);
      Pending.clear();
    }

  private:
    static const uint_t CHANNELS = 2;
    // 20ms
    static const std::size_t FRAME = 960;

    ::OpusEncoder* Handle = nullptr;
    uint_t PreSkip = 0;
    std::vector<opus_int16> Pending;
    uint64_t Input = 0;
    uint64_t Packets = 0;
    uint8_t Packet[4000];
  };

  AudioEncoder::Ptr AudioEncoder::Create(uint_t bitrate)
  {
    return std::make_unique<OpusEncoderImpl>(bitrate);
  }
}  // namespace Media
