/**
 *
 * @file
 *
 * @brief  Parallel video export: chunks encoding and assembly
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "media/src/encoders.h"
#include "media/src/muxer.h"
#include "media/video_export.h"

#include "error.h"

#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>

namespace Media
{
  namespace ChunkFormat
  {
    // magic, u32 config size, config, then records: u32 size, u8 keyframe, u32 frame (in chunk), data
    const char MAGIC[8] = {'Z', 'X', 'A', 'V', '1', 'C', 'H', '1'};

    inline void PutU32(Output& out, uint32_t value)
    {
      const uint8_t bytes[4] = {static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8),
                                static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 24)};
      out.Write(bytes, sizeof(bytes));
    }

    class Reader
    {
    public:
      explicit Reader(const String& path)
        : File(std::fopen(path.c_str(), "rb"))
      {
        if (!File)
        {
          throw Error(THIS_LINE, "Failed to open video chunk");
        }
        char magic[sizeof(MAGIC)];
        if (!Read(magic, sizeof(magic)) || std::memcmp(magic, MAGIC, sizeof(MAGIC)) != 0)
        {
          throw Error(THIS_LINE, "Invalid video chunk");
        }
        Config.resize(ReadU32());
        if (!Read(Config.data(), Config.size()))
        {
          throw Error(THIS_LINE, "Truncated video chunk");
        }
      }

      ~Reader()
      {
        std::fclose(File);
      }

      const Bytes& GetConfig() const
      {
        return Config;
      }

      struct Packet
      {
        Bytes Data;
        bool Keyframe = false;
        uint32_t Frame = 0;
      };

      bool Next(Packet& packet)
      {
        uint8_t header[9];
        if (!Read(header, sizeof(header)))
        {
          return false;
        }
        const auto size = header[0] | (header[1] << 8) | (header[2] << 16) | (uint32_t(header[3]) << 24);
        packet.Keyframe = header[4] != 0;
        packet.Frame = header[5] | (header[6] << 8) | (header[7] << 16) | (uint32_t(header[8]) << 24);
        packet.Data.resize(size);
        if (!Read(packet.Data.data(), size))
        {
          throw Error(THIS_LINE, "Truncated video chunk");
        }
        return true;
      }

    private:
      bool Read(void* data, std::size_t size)
      {
        return std::fread(data, 1, size, File) == size;
      }

      uint32_t ReadU32()
      {
        uint8_t bytes[4] = {};
        if (!Read(bytes, sizeof(bytes)))
        {
          throw Error(THIS_LINE, "Truncated video chunk");
        }
        return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (uint32_t(bytes[3]) << 24);
      }

    private:
      std::FILE* const File;
      Bytes Config;
    };
  }  // namespace ChunkFormat

  class VideoChunkImpl : public VideoChunk
  {
  public:
    VideoChunkImpl(const ExportParameters& params, Output::Ptr output)
      : Out(std::move(output))
      , Width(params.Width & ~1u)
      , Height(params.Height & ~1u)
      , Video(Av1Encoder::Create(Width, Height, params.FrameRate, params.VideoParameters))
      , Luma(Width * Height)
      , Chroma(Width * Height / 2)
    {
      Out->Write(ChunkFormat::MAGIC, sizeof(ChunkFormat::MAGIC));
      const auto& config = Video->GetConfig();
      ChunkFormat::PutU32(*Out, static_cast<uint32_t>(config.size()));
      Out->Write(config.data(), config.size());
      Sink = [this](uint64_t frame, const uint8_t* data, std::size_t size, bool keyframe) {
        ChunkFormat::PutU32(*Out, static_cast<uint32_t>(size));
        const uint8_t key = keyframe ? 1 : 0;
        Out->Write(&key, 1);
        ChunkFormat::PutU32(*Out, static_cast<uint32_t>(frame));
        Out->Write(data, size);
      };
    }

    void AddFrame(const uint8_t* rgba, std::size_t stride) override
    {
      auto* const u = Chroma.data();
      auto* const v = u + Width * Height / 4;
      ConvertRgbaToI420(rgba, stride, Width, Height, Luma.data(), u, v);
      Video->Encode(Luma.data(), u, v, Sink);
    }

    void Finish() override
    {
      Video->Flush(Sink);
      Out->Flush();
    }

    uint64_t Size() const override
    {
      return Out->Position();
    }

  private:
    const Output::Ptr Out;
    const uint_t Width;
    const uint_t Height;
    const Av1Encoder::Ptr Video;
    std::vector<uint8_t> Luma;
    std::vector<uint8_t> Chroma;
    PacketSink Sink;
  };

  VideoChunk::Ptr VideoChunk::Create(const ExportParameters& params, Output::Ptr output)
  {
    if (params.Width < 16 || params.Height < 16 || params.FrameRate == 0)
    {
      throw Error(THIS_LINE, "Invalid video export parameters");
    }
    return std::make_unique<VideoChunkImpl>(params, std::move(output));
  }

  class Assembler
  {
  public:
    Assembler(const ExportParameters& params, Output& out, const Bytes& av1Config, const String& audio)
      : FrameRate(params.FrameRate)
      , Audio(AudioEncoder::Create(params.AudioBitrate))
      , Pcm(std::fopen(audio.c_str(), "rb"))
    {
      if (!Pcm)
      {
        throw Error(THIS_LINE, "Failed to open audio");
      }
      VideoTrack video;
      video.Width = params.Width & ~1u;
      video.Height = params.Height & ~1u;
      video.FrameRate = FrameRate;
      video.Av1Config = av1Config;
      AudioTrack track;
      track.SampleRate = SAMPLE_RATE;
      track.Channels = 2;
      track.PreSkip = Audio->GetPreSkip();
      track.FrameSamples = Audio->GetFrameSamples();
      Metadata meta;
      meta.Title = params.Title;
      meta.Author = params.Author;
      Mux = params.Format == Container::MP4
                ? CreateMp4Muxer(out, video, track, meta)
                : CreateMatroskaMuxer(out, params.Format == Container::WEBM, video, track, meta);
      AudioSink = [this](uint64_t packet, const uint8_t* data, std::size_t size, bool) {
        PendingAudio.push_back({packet, packet * Audio->GetFrameSamples(), Bytes(data, data + size)});
      };
    }

    ~Assembler()
    {
      std::fclose(Pcm);
    }

    void AddVideo(uint64_t frame, const ChunkFormat::Reader::Packet& packet)
    {
      // audio up to the moment of video frame keeps packets ordered by time
      const auto videoTime = frame * SAMPLE_RATE / FrameRate;
      EncodeAudioUntil(videoTime + Audio->GetFrameSamples());
      while (!PendingAudio.empty() && PendingAudio.front().Time <= videoTime)
      {
        WriteAudio();
      }
      Mux->AddVideo(frame, packet.Data.data(), packet.Data.size(), packet.Keyframe);
    }

    void Finish(uint64_t frames)
    {
      EncodeAudioUntil(~uint64_t(0));
      Audio->Flush(AudioSink);
      while (!PendingAudio.empty())
      {
        WriteAudio();
      }
      Mux->Finish(frames, AudioSamples);
    }

  private:
    void EncodeAudioUntil(uint64_t samples)
    {
      while (!AudioEof && AudioSamples < samples)
      {
        const auto done = std::fread(Buffer, 4, BLOCK, Pcm);
        if (done == 0)
        {
          AudioEof = true;
          break;
        }
        Audio->Encode(Buffer, done, AudioSink);
        AudioSamples += done;
      }
    }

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
    static const std::size_t BLOCK = 4800;
    const uint_t FrameRate;
    const AudioEncoder::Ptr Audio;
    std::FILE* const Pcm;
    Muxer::Ptr Mux;
    PacketSink AudioSink;
    std::deque<AudioPacket> PendingAudio;
    int16_t Buffer[BLOCK * 2];
    uint64_t AudioSamples = 0;
    bool AudioEof = false;
  };

  uint64_t AssembleVideo(const ExportParameters& params, Output::Ptr output, const std::vector<String>& chunks,
                         const String& audio)
  {
    if (chunks.empty())
    {
      throw Error(THIS_LINE, "No video chunks");
    }
    std::unique_ptr<Assembler> assembler;
    uint64_t base = 0;
    for (const auto& path : chunks)
    {
      ChunkFormat::Reader reader(path);
      if (!assembler)
      {
        // the same parameters give the same sequence header for all the chunks
        assembler = std::make_unique<Assembler>(params, *output, reader.GetConfig(), audio);
      }
      ChunkFormat::Reader::Packet packet;
      uint64_t frames = 0;
      while (reader.Next(packet))
      {
        assembler->AddVideo(base + packet.Frame, packet);
        frames = std::max<uint64_t>(frames, packet.Frame + 1);
      }
      base += frames;
    }
    assembler->Finish(base);
    return output->Position();
  }
}  // namespace Media
