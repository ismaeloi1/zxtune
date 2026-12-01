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
#include <deque>
#include <thread>

namespace Media
{
  void ConvertRgbaToI420Rows(const uint8_t* rgba, std::size_t stride, uint_t width, uint_t rowsBegin, uint_t rowsEnd,
                             uint8_t* y, uint8_t* u, uint8_t* v)
  {
    // BT.709 coefficients scaled to limited range (16..235 for luma, 16..240 for chroma), 16.16 fixed point
    const int32_t YR = 11966, YG = 40254, YB = 4064;
    const int32_t UR = -6597, UG = -22187, UB = 28784;
    const int32_t VR = 28784, VG = -26148, VB = -2636;
    for (uint_t row = rowsBegin; row < rowsEnd; row += 2)
    {
      const auto* line0 = rgba + row * stride;
      const auto* line1 = line0 + stride;
      auto* y0 = y + row * width;
      auto* y1 = y0 + width;
      auto* uRow = u + (row / 2) * (width / 2);
      auto* vRow = v + (row / 2) * (width / 2);
      for (uint_t col = 0; col < width; col += 2)
      {
        int32_t r = 0, g = 0, b = 0;
        const auto pixel = [&](const uint8_t* src, uint8_t* dst) {
          const int32_t pr = src[0], pg = src[1], pb = src[2];
          *dst = static_cast<uint8_t>(((YR * pr + YG * pg + YB * pb + 32768) >> 16) + 16);
          r += pr;
          g += pg;
          b += pb;
        };
        pixel(line0 + col * 4, y0 + col);
        pixel(line0 + col * 4 + 4, y0 + col + 1);
        pixel(line1 + col * 4, y1 + col);
        pixel(line1 + col * 4 + 4, y1 + col + 1);
        // average of 2x2 block
        uRow[col / 2] = static_cast<uint8_t>(((UR * r + UG * g + UB * b + 131072) >> 18) + 128);
        vRow[col / 2] = static_cast<uint8_t>(((VR * r + VG * g + VB * b + 131072) >> 18) + 128);
      }
    }
  }

  void ConvertRgbaToI420(const uint8_t* rgba, std::size_t stride, uint_t width, uint_t height, uint8_t* y, uint8_t* u,
                         uint8_t* v)
  {
    // single thread takes several milliseconds per 1080p picture, comparable with fast presets' frame time
    const uint_t parts = std::clamp<uint_t>(std::thread::hardware_concurrency(), 1, 4);
    const uint_t step = ((height / parts) + 1) & ~1u;
    std::vector<std::thread> workers;
    for (uint_t begin = step; begin < height; begin += step)
    {
      workers.emplace_back(ConvertRgbaToI420Rows, rgba, stride, width, begin, std::min(begin + step, height), y, u, v);
    }
    ConvertRgbaToI420Rows(rgba, stride, width, 0, std::min(step, height), y, u, v);
    for (auto& w : workers)
    {
      w.join();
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
