/**
 *
 * @file
 *
 * @brief  Containers writers interface
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#pragma once

#include "media/video_export.h"

#include "string_type.h"
#include "types.h"

#include <memory>
#include <vector>

namespace Media
{
  using Bytes = std::vector<uint8_t>;

  struct VideoTrack
  {
    uint_t Width = 0;
    uint_t Height = 0;
    uint_t FrameRate = 0;
    //! AV1CodecConfigurationRecord
    Bytes Av1Config;
  };

  struct AudioTrack
  {
    uint_t SampleRate = 0;
    uint_t Channels = 0;
    //! Samples to discard at start
    uint_t PreSkip = 0;
    uint_t FrameSamples = 0;
  };

  struct Metadata
  {
    String Title;
    String Author;
  };

  //! Packets are passed in nondecreasing timestamps order
  class Muxer
  {
  public:
    using Ptr = std::unique_ptr<Muxer>;
    virtual ~Muxer() = default;

    //! Index of video frame
    virtual void AddVideo(uint64_t frame, const uint8_t* data, std::size_t size, bool keyframe) = 0;
    //! Index of audio packet (of FrameSamples)
    virtual void AddAudio(uint64_t packet, const uint8_t* data, std::size_t size) = 0;
    virtual void Finish(uint64_t videoFrames, uint64_t audioSamples) = 0;
  };

  Muxer::Ptr CreateMatroskaMuxer(Output& out, bool webm, const VideoTrack& video, const AudioTrack& audio,
                                 const Metadata& meta);
  Muxer::Ptr CreateMp4Muxer(Output& out, const VideoTrack& video, const AudioTrack& audio, const Metadata& meta);
}  // namespace Media
