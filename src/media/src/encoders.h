/**
 *
 * @file
 *
 * @brief  Codecs wrappers interface
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#pragma once

#include "media/src/muxer.h"

#include "string_type.h"
#include "types.h"

#include <functional>
#include <memory>

namespace Media
{
  //! Encoded packet with index of the first frame
  using PacketSink = std::function<void(uint64_t index, const uint8_t* data, std::size_t size, bool keyframe)>;

  class Av1Encoder
  {
  public:
    using Ptr = std::unique_ptr<Av1Encoder>;
    virtual ~Av1Encoder() = default;

    virtual const Bytes& GetConfig() const = 0;
    //! I420 planes
    virtual void Encode(const uint8_t* y, const uint8_t* u, const uint8_t* v, const PacketSink& sink) = 0;
    virtual void Flush(const PacketSink& sink) = 0;

    static Ptr Create(uint_t width, uint_t height, uint_t fps, const String& params);
  };

  class AudioEncoder
  {
  public:
    using Ptr = std::unique_ptr<AudioEncoder>;
    virtual ~AudioEncoder() = default;

    virtual uint_t GetPreSkip() const = 0;
    virtual uint_t GetFrameSamples() const = 0;
    //! Interleaved stereo 48kHz
    virtual void Encode(const int16_t* samples, std::size_t frames, const PacketSink& sink) = 0;
    //! Pads the last packet and the encoder delay
    virtual void Flush(const PacketSink& sink) = 0;

    static Ptr Create(uint_t bitrate);
  };

  //! BT.709 limited range, even dimensions
  void ConvertRgbaToI420(const uint8_t* rgba, std::size_t stride, uint_t width, uint_t height, uint8_t* y, uint8_t* u,
                         uint8_t* v);
}  // namespace Media
