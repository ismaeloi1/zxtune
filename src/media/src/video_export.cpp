/**
 *
 * @file
 *
 * @brief  Video export implementation
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "media/video_export.h"

#include "media/src/encoders.h"
#include "media/src/muxer.h"

#include "error.h"

#include <unistd.h>

#include <algorithm>

#if defined(__aarch64__)
#  include <arm_neon.h>
#endif
#include <deque>

namespace Media
{
  // BT.709 coefficients scaled to limited range (16..235 for luma, 16..240 for chroma), 8.8 fixed point:
  // the same values in scalar and vector code, so results don't depend on architecture
  const int YR = 47, YG = 157, YB = 16;
  const int UR = -26, UG = -86, UB = 112;
  const int VR = 112, VG = -102, VB = -10;

  void ConvertPairScalar(const uint8_t* line0, const uint8_t* line1, uint_t from, uint_t to, uint8_t* y0, uint8_t* y1,
                         uint8_t* u, uint8_t* v)
  {
    for (uint_t col = from; col < to; col += 2)
    {
      int r = 0, g = 0, b = 0;
      const auto pixel = [&](const uint8_t* src, uint8_t* dst) {
        const int pr = src[0], pg = src[1], pb = src[2];
        *dst = static_cast<uint8_t>(((YR * pr + YG * pg + YB * pb + 128) >> 8) + 16);
        r += pr;
        g += pg;
        b += pb;
      };
      pixel(line0 + col * 4, y0 + col);
      pixel(line0 + col * 4 + 4, y0 + col + 1);
      pixel(line1 + col * 4, y1 + col);
      pixel(line1 + col * 4 + 4, y1 + col + 1);
      // average of 2x2 block
      r = (r + 2) >> 2;
      g = (g + 2) >> 2;
      b = (b + 2) >> 2;
      u[col / 2] = static_cast<uint8_t>(((UR * r + UG * g + UB * b + 128) >> 8) + 128);
      v[col / 2] = static_cast<uint8_t>(((VR * r + VG * g + VB * b + 128) >> 8) + 128);
    }
  }

#if defined(__aarch64__)
  inline uint8x8_t LumaNeon(uint8x8_t r, uint8x8_t g, uint8x8_t b)
  {
    uint16x8_t sum = vmull_u8(r, vdup_n_u8(YR));
    sum = vmlal_u8(sum, g, vdup_n_u8(YG));
    sum = vmlal_u8(sum, b, vdup_n_u8(YB));
    return vadd_u8(vrshrn_n_u16(sum, 8), vdup_n_u8(16));
  }

  inline uint8x8_t ChromaNeon(int16x8_t r, int16x8_t g, int16x8_t b, int cr, int cg, int cb)
  {
    int16x8_t sum = vmulq_n_s16(r, static_cast<int16_t>(cr));
    sum = vmlaq_n_s16(sum, g, static_cast<int16_t>(cg));
    sum = vmlaq_n_s16(sum, b, static_cast<int16_t>(cb));
    return vqmovun_s16(vaddq_s16(vrshrq_n_s16(sum, 8), vdupq_n_s16(128)));
  }

  // 16 pixels of two rows per iteration: no threads required, about a millisecond per 1080p picture
  uint_t ConvertPairNeon(const uint8_t* line0, const uint8_t* line1, uint_t width, uint8_t* y0, uint8_t* y1, uint8_t* u,
                         uint8_t* v)
  {
    uint_t col = 0;
    for (; col + 16 <= width; col += 16)
    {
      const auto top = vld4q_u8(line0 + col * 4);
      const auto bottom = vld4q_u8(line1 + col * 4);
      vst1q_u8(y0 + col,
               vcombine_u8(LumaNeon(vget_low_u8(top.val[0]), vget_low_u8(top.val[1]), vget_low_u8(top.val[2])),
                           LumaNeon(vget_high_u8(top.val[0]), vget_high_u8(top.val[1]), vget_high_u8(top.val[2]))));
      vst1q_u8(
          y1 + col,
          vcombine_u8(LumaNeon(vget_low_u8(bottom.val[0]), vget_low_u8(bottom.val[1]), vget_low_u8(bottom.val[2])),
                      LumaNeon(vget_high_u8(bottom.val[0]), vget_high_u8(bottom.val[1]), vget_high_u8(bottom.val[2]))));
      const auto average = [](uint8x16_t a, uint8x16_t b) {
        return vreinterpretq_s16_u16(vrshrq_n_u16(vaddq_u16(vpaddlq_u8(a), vpaddlq_u8(b)), 2));
      };
      const auto r = average(top.val[0], bottom.val[0]);
      const auto g = average(top.val[1], bottom.val[1]);
      const auto b = average(top.val[2], bottom.val[2]);
      vst1_u8(u + col / 2, ChromaNeon(r, g, b, UR, UG, UB));
      vst1_u8(v + col / 2, ChromaNeon(r, g, b, VR, VG, VB));
    }
    return col;
  }
#endif

  void ConvertRgbaToI420(const uint8_t* rgba, std::size_t stride, uint_t width, uint_t height, uint8_t* y, uint8_t* u,
                         uint8_t* v)
  {
    for (uint_t row = 0; row + 1 < height; row += 2)
    {
      const auto* line0 = rgba + row * stride;
      const auto* line1 = line0 + stride;
      auto* y0 = y + row * width;
      auto* y1 = y0 + width;
      auto* uRow = u + (row / 2) * (width / 2);
      auto* vRow = v + (row / 2) * (width / 2);
#if defined(__aarch64__)
      const uint_t done = ConvertPairNeon(line0, line1, width, y0, y1, uRow, vRow);
#else
      const uint_t done = 0;
#endif
      ConvertPairScalar(line0, line1, done, width, y0, y1, uRow, vRow);
    }
  }

  class FileOutput : public Output
  {
  public:
    explicit FileOutput(int fd)
      : Fd(fd)
    {
      Buffer.reserve(BUFFER_SIZE);
    }

    ~FileOutput() override
    {
      try
      {
        Flush();
      }
      catch (const Error&)
      {}
      ::close(Fd);
    }

    void Write(const void* data, std::size_t size) override
    {
      const auto* bytes = static_cast<const uint8_t*>(data);
      if (Buffer.size() + size > BUFFER_SIZE)
      {
        Flush();
      }
      if (size >= BUFFER_SIZE)
      {
        WriteAll(bytes, size);
      }
      else
      {
        Buffer.insert(Buffer.end(), bytes, bytes + size);
      }
      Pos += size;
    }

    uint64_t Position() const override
    {
      return Pos;
    }

    void Seek(uint64_t pos) override
    {
      Flush();
      if (::lseek(Fd, static_cast<off_t>(pos), SEEK_SET) < 0)
      {
        throw Error(THIS_LINE, "Output is not seekable");
      }
      Pos = pos;
    }

    void Flush() override
    {
      if (!Buffer.empty())
      {
        WriteAll(Buffer.data(), Buffer.size());
        Buffer.clear();
      }
    }

  private:
    void WriteAll(const uint8_t* data, std::size_t size)
    {
      while (size)
      {
        const auto done = ::write(Fd, data, size);
        if (done <= 0)
        {
          throw Error(THIS_LINE, "Failed to write output");
        }
        data += done;
        size -= done;
      }
    }

  private:
    static const std::size_t BUFFER_SIZE = 1 << 20;
    const int Fd;
    std::vector<uint8_t> Buffer;
    uint64_t Pos = 0;
  };

  Output::Ptr CreateFileOutput(int fd)
  {
    return std::make_unique<FileOutput>(fd);
  }

  class VideoExportImpl : public VideoExport
  {
  public:
    VideoExportImpl(const ExportParameters& params, Output::Ptr output)
      : Out(std::move(output))
      , Width(params.Width & ~1u)
      , Height(params.Height & ~1u)
      , FrameRate(params.FrameRate)
      , Video(Av1Encoder::Create(Width, Height, FrameRate, params.VideoParameters))
      , Audio(AudioEncoder::Create(params.AudioBitrate))
      , Luma(Width * Height)
      , Chroma(Width * Height / 2)
    {
      VideoTrack video;
      video.Width = Width;
      video.Height = Height;
      video.FrameRate = FrameRate;
      video.Av1Config = Video->GetConfig();
      AudioTrack audio;
      audio.SampleRate = SAMPLE_RATE;
      audio.Channels = 2;
      audio.PreSkip = Audio->GetPreSkip();
      audio.FrameSamples = Audio->GetFrameSamples();
      Metadata meta;
      meta.Title = params.Title;
      meta.Author = params.Author;
      switch (params.Format)
      {
      case Container::MP4:
        Mux = CreateMp4Muxer(*Out, video, audio, meta);
        break;
      default:
        Mux = CreateMatroskaMuxer(*Out, params.Format == Container::WEBM, video, audio, meta);
        break;
      }
      VideoSink = [this](uint64_t frame, const uint8_t* data, std::size_t size, bool keyframe) {
        // audio up to the moment of video frame keeps packets ordered by time
        const auto videoTime = frame * SAMPLE_RATE / FrameRate;
        while (!PendingAudio.empty() && PendingAudio.front().Time <= videoTime)
        {
          WriteAudio();
        }
        Mux->AddVideo(frame, data, size, keyframe);
      };
      AudioSink = [this](uint64_t packet, const uint8_t* data, std::size_t size, bool) {
        PendingAudio.push_back({packet, packet * Audio->GetFrameSamples(), Bytes(data, data + size)});
      };
    }

    void AddAudio(const int16_t* samples, std::size_t frames) override
    {
      Audio->Encode(samples, frames, AudioSink);
      AudioSamples += frames;
    }

    void AddFrame(const uint8_t* rgba, std::size_t stride) override
    {
      auto* const u = Chroma.data();
      auto* const v = u + Width * Height / 4;
      ConvertRgbaToI420(rgba, stride, Width, Height, Luma.data(), u, v);
      Video->Encode(Luma.data(), u, v, VideoSink);
      ++VideoFrames;
    }

    void Finish() override
    {
      Video->Flush(VideoSink);
      Audio->Flush(AudioSink);
      while (!PendingAudio.empty())
      {
        WriteAudio();
      }
      Mux->Finish(VideoFrames, AudioSamples);
    }

    uint64_t Size() const override
    {
      return Out->Position();
    }

  private:
    struct AudioPacket
    {
      uint64_t Index;
      uint64_t Time;
      Bytes Data;
    };

    void WriteAudio()
    {
      const auto& packet = PendingAudio.front();
      Mux->AddAudio(packet.Index, packet.Data.data(), packet.Data.size());
      PendingAudio.pop_front();
    }

  private:
    const Output::Ptr Out;
    const uint_t Width;
    const uint_t Height;
    const uint_t FrameRate;
    const Av1Encoder::Ptr Video;
    const AudioEncoder::Ptr Audio;
    Muxer::Ptr Mux;
    PacketSink VideoSink;
    PacketSink AudioSink;
    std::vector<uint8_t> Luma;
    std::vector<uint8_t> Chroma;
    std::deque<AudioPacket> PendingAudio;
    uint64_t VideoFrames = 0;
    uint64_t AudioSamples = 0;
  };

  VideoExport::Ptr VideoExport::Create(const ExportParameters& params, Output::Ptr output)
  {
    if (params.Width < 16 || params.Height < 16 || params.FrameRate == 0)
    {
      throw Error(THIS_LINE, "Invalid video export parameters");
    }
    return std::make_unique<VideoExportImpl>(params, std::move(output));
  }
}  // namespace Media
