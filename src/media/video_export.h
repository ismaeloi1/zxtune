/**
 *
 * @file
 *
 * @brief  Video export: AV1 (SVT-AV1) and Opus encoding into Matroska, WebM or MP4
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#pragma once

#include "string_type.h"
#include "types.h"

#include <memory>
#include <vector>

namespace Media
{
  enum class Container
  {
    MATROSKA,
    WEBM,
    MP4,
  };

  //! Seekable output (headers are patched at the end)
  class Output
  {
  public:
    using Ptr = std::unique_ptr<Output>;
    virtual ~Output() = default;

    virtual void Write(const void* data, std::size_t size) = 0;
    virtual uint64_t Position() const = 0;
    virtual void Seek(uint64_t pos) = 0;
    virtual void Flush() = 0;
  };

  //! Takes ownership of descriptor
  Output::Ptr CreateFileOutput(int fd);

  struct ExportParameters
  {
    Container Format = Container::MATROSKA;
    //! Even dimensions
    uint_t Width = 0;
    uint_t Height = 0;
    uint_t FrameRate = 60;
    //! SVT-AV1 parameters as in its command line without dashes: "preset=8:crf=35:scm=1"
    String VideoParameters;
    //! Opus, interleaved stereo 16-bit samples at 48kHz
    uint_t AudioBitrate = 192000;
    String Title;
    String Author;
  };

  class VideoExport
  {
  public:
    using Ptr = std::unique_ptr<VideoExport>;
    virtual ~VideoExport() = default;

    //! Interleaved stereo samples at 48kHz
    virtual void AddAudio(const int16_t* samples, std::size_t frames) = 0;
    //! RGBA (byte order) picture of Width x Height, stride in bytes
    virtual void AddFrame(const uint8_t* rgba, std::size_t stride) = 0;
    //! Flushes encoders and finalizes container
    virtual void Finish() = 0;
    //! Encoded bytes so far
    virtual uint64_t Size() const = 0;

    static Ptr Create(const ExportParameters& params, Output::Ptr output);
  };

  /*
   * Parallel export: each range of frames is encoded by own instance into intermediate file of AV1 packets (every
   * chunk starts by keyframe and all the instances have the same sequence header), then AssembleVideo joins them with
   * audio. Encoders scale imperfectly on big.LITTLE phones, and the whole pipeline (emulation, pictures, encoding)
   * runs in parallel this way.
   */
  class VideoChunk
  {
  public:
    using Ptr = std::unique_ptr<VideoChunk>;
    virtual ~VideoChunk() = default;

    //! RGBA (byte order) picture of Width x Height, stride in bytes
    virtual void AddFrame(const uint8_t* rgba, std::size_t stride) = 0;
    virtual void Finish() = 0;
    //! Encoded bytes so far
    virtual uint64_t Size() const = 0;

    //! Only Width, Height, FrameRate and VideoParameters are used
    static Ptr Create(const ExportParameters& params, Output::Ptr output);
  };

  /**
   * @param chunks paths of VideoChunk outputs in order
   * @param audio path of raw interleaved stereo 16-bit samples at SAMPLE_RATE of the whole track
   * @return output size
   */
  uint64_t AssembleVideo(const ExportParameters& params, Output::Ptr output, const std::vector<String>& chunks,
                         const String& audio);

  //! Audio sample rate required by Opus
  const uint_t SAMPLE_RATE = 48000;
}  // namespace Media
