/**
 *
 * @file
 *
 * @brief  Matroska and WebM writer
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "media/src/muxer.h"

#include <cstring>

namespace Media
{
  namespace Ebml
  {
    const uint32_t HEADER = 0x1A45DFA3;
    const uint32_t VERSION = 0x4286;
    const uint32_t READ_VERSION = 0x42F7;
    const uint32_t MAX_ID_LENGTH = 0x42F2;
    const uint32_t MAX_SIZE_LENGTH = 0x42F3;
    const uint32_t DOC_TYPE = 0x4282;
    const uint32_t DOC_TYPE_VERSION = 0x4287;
    const uint32_t DOC_TYPE_READ_VERSION = 0x4285;

    const uint32_t SEGMENT = 0x18538067;
    const uint32_t SEEK_HEAD = 0x114D9B74;
    const uint32_t SEEK = 0x4DBB;
    const uint32_t SEEK_ID = 0x53AB;
    const uint32_t SEEK_POSITION = 0x53AC;
    const uint32_t INFO = 0x1549A966;
    const uint32_t TIMESTAMP_SCALE = 0x2AD7B1;
    const uint32_t DURATION = 0x4489;
    const uint32_t MUXING_APP = 0x4D80;
    const uint32_t WRITING_APP = 0x5741;
    const uint32_t TITLE = 0x7BA9;
    const uint32_t TRACKS = 0x1654AE6B;
    const uint32_t TRACK_ENTRY = 0xAE;
    const uint32_t TRACK_NUMBER = 0xD7;
    const uint32_t TRACK_UID = 0x73C5;
    const uint32_t TRACK_TYPE = 0x83;
    const uint32_t FLAG_LACING = 0x9C;
    const uint32_t CODEC_ID = 0x86;
    const uint32_t CODEC_PRIVATE = 0x63A2;
    const uint32_t CODEC_DELAY = 0x56AA;
    const uint32_t SEEK_PRE_ROLL = 0x56BB;
    const uint32_t DEFAULT_DURATION = 0x23E383;
    const uint32_t VIDEO = 0xE0;
    const uint32_t PIXEL_WIDTH = 0xB0;
    const uint32_t PIXEL_HEIGHT = 0xBA;
    const uint32_t COLOUR = 0x55B0;
    const uint32_t MATRIX_COEFFICIENTS = 0x55B1;
    const uint32_t RANGE = 0x55B9;
    const uint32_t TRANSFER_CHARACTERISTICS = 0x55BA;
    const uint32_t PRIMARIES = 0x55BB;
    const uint32_t AUDIO = 0xE1;
    const uint32_t SAMPLING_FREQUENCY = 0xB5;
    const uint32_t CHANNELS = 0x9F;
    const uint32_t CLUSTER = 0x1F43B675;
    const uint32_t TIMESTAMP = 0xE7;
    const uint32_t SIMPLE_BLOCK = 0xA3;
    const uint32_t CUES = 0x1C53BB6B;
    const uint32_t CUE_POINT = 0xBB;
    const uint32_t CUE_TIME = 0xB3;
    const uint32_t CUE_TRACK_POSITIONS = 0xB7;
    const uint32_t CUE_TRACK = 0xF7;
    const uint32_t CUE_CLUSTER_POSITION = 0xF1;
    const uint32_t TAGS = 0x1254C367;
    const uint32_t TAG = 0x7373;
    const uint32_t TARGETS = 0x63C0;
    const uint32_t SIMPLE_TAG = 0x67C8;
    const uint32_t TAG_NAME = 0x45A3;
    const uint32_t TAG_STRING = 0x4487;

    // fixed size of patched elements' size fields
    const std::size_t PATCHED_SIZE = 8;
    const uint64_t UNKNOWN_SIZE = 0x01FFFFFFFFFFFFFF;

    class Buffer
    {
    public:
      void Id(uint32_t id)
      {
        if (id > 0xFFFFFF)
        {
          Byte(id >> 24);
        }
        if (id > 0xFFFF)
        {
          Byte(id >> 16);
        }
        if (id > 0xFF)
        {
          Byte(id >> 8);
        }
        Byte(id);
      }

      void Size(uint64_t size)
      {
        std::size_t len = 1;
        while (len < 8 && size >= (uint64_t(1) << (7 * len)) - 1)
        {
          ++len;
        }
        SizeFixed(size, len);
      }

      void SizeFixed(uint64_t size, std::size_t len)
      {
        const uint64_t marked = size | (uint64_t(1) << (7 * len));
        for (std::size_t idx = len; idx > 0; --idx)
        {
          Byte(marked >> (8 * (idx - 1)));
        }
      }

      void Byte(uint64_t value)
      {
        Data.push_back(static_cast<uint8_t>(value));
      }

      void Raw(const void* data, std::size_t size)
      {
        const auto* bytes = static_cast<const uint8_t*>(data);
        Data.insert(Data.end(), bytes, bytes + size);
      }

      void Uint(uint32_t id, uint64_t value)
      {
        std::size_t len = 1;
        while (len < 8 && (value >> (8 * len)) != 0)
        {
          ++len;
        }
        UintFixed(id, value, len);
      }

      void UintFixed(uint32_t id, uint64_t value, std::size_t len)
      {
        Id(id);
        Size(len);
        for (std::size_t idx = len; idx > 0; --idx)
        {
          Byte(value >> (8 * (idx - 1)));
        }
      }

      void Float(uint32_t id, double value)
      {
        uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        Id(id);
        Size(8);
        for (int idx = 7; idx >= 0; --idx)
        {
          Byte(bits >> (8 * idx));
        }
      }

      void Str(uint32_t id, const String& value)
      {
        Id(id);
        Size(value.size());
        Raw(value.data(), value.size());
      }

      void Bin(uint32_t id, const Bytes& value)
      {
        Id(id);
        Size(value.size());
        Raw(value.data(), value.size());
      }

      void Master(uint32_t id, const Buffer& content)
      {
        Id(id);
        Size(content.Data.size());
        Raw(content.Data.data(), content.Data.size());
      }

      std::size_t Size() const
      {
        return Data.size();
      }

      Bytes Data;
    };
  }  // namespace Ebml

  class MatroskaMuxer : public Muxer
  {
  public:
    MatroskaMuxer(Output& out, bool webm, const VideoTrack& video, const AudioTrack& audio, const Metadata& meta)
      : Out(out)
      , Video(video)
      , Audio(audio)
      , IsWebm(webm)
    {
      WriteHeader(meta);
    }

    void AddVideo(uint64_t frame, const uint8_t* data, std::size_t size, bool keyframe) override
    {
      const auto ms = frame * 1000 / Video.FrameRate;
      // clusters start at keyframes, so they are seekable
      if (keyframe || !ClusterOpen || ms - ClusterTimestamp >= MAX_CLUSTER_MS)
      {
        StartCluster(ms);
        if (keyframe)
        {
          Cues.push_back({ms, ClusterPosition - SegmentDataStart});
        }
      }
      WriteBlock(VIDEO_TRACK, ms, data, size, keyframe);
    }

    void AddAudio(uint64_t packet, const uint8_t* data, std::size_t size) override
    {
      const auto ms = packet * Audio.FrameSamples * 1000 / Audio.SampleRate;
      if (!ClusterOpen || ms - ClusterTimestamp >= MAX_CLUSTER_MS)
      {
        StartCluster(ms);
      }
      WriteBlock(AUDIO_TRACK, ms, data, size, true);
    }

    void Finish(uint64_t videoFrames, uint64_t /*audioSamples*/) override
    {
      CloseCluster();
      const auto cuesPos = Out.Position();
      {
        Ebml::Buffer cues;
        for (const auto& cue : Cues)
        {
          Ebml::Buffer pos;
          pos.Uint(Ebml::CUE_TRACK, VIDEO_TRACK);
          pos.Uint(Ebml::CUE_CLUSTER_POSITION, cue.Position);
          Ebml::Buffer point;
          point.Uint(Ebml::CUE_TIME, cue.Time);
          point.Master(Ebml::CUE_TRACK_POSITIONS, pos);
          cues.Master(Ebml::CUE_POINT, point);
        }
        Ebml::Buffer elem;
        elem.Master(Ebml::CUES, cues);
        Write(elem);
      }
      const auto end = Out.Position();
      // segment size
      Patch(SegmentSizePosition, end - SegmentDataStart);
      // cues position in seek head
      PatchUint(CuesSeekPosition, cuesPos - SegmentDataStart);
      // duration in ms (timestamp scale)
      {
        const double duration = double(videoFrames) * 1000 / Video.FrameRate;
        uint64_t bits = 0;
        std::memcpy(&bits, &duration, sizeof(bits));
        PatchUint(DurationPosition, bits);
      }
      Out.Seek(end);
      Out.Flush();
    }

  private:
    struct Cue
    {
      uint64_t Time;
      uint64_t Position;
    };

    void WriteHeader(const Metadata& meta)
    {
      {
        Ebml::Buffer header;
        header.Uint(Ebml::VERSION, 1);
        header.Uint(Ebml::READ_VERSION, 1);
        header.Uint(Ebml::MAX_ID_LENGTH, 4);
        header.Uint(Ebml::MAX_SIZE_LENGTH, 8);
        header.Str(Ebml::DOC_TYPE, IsWebm ? "webm" : "matroska");
        header.Uint(Ebml::DOC_TYPE_VERSION, 4);
        header.Uint(Ebml::DOC_TYPE_READ_VERSION, 2);
        Ebml::Buffer elem;
        elem.Master(Ebml::HEADER, header);
        Write(elem);
      }
      {
        Ebml::Buffer seg;
        seg.Id(Ebml::SEGMENT);
        Write(seg);
        SegmentSizePosition = Out.Position();
        Ebml::Buffer size;
        size.SizeFixed(Ebml::UNKNOWN_SIZE & 0x00FFFFFFFFFFFFFF, Ebml::PATCHED_SIZE);
        Write(size);
        SegmentDataStart = Out.Position();
      }
      // seek head with fixed size positions to be patched
      Ebml::Buffer info;
      info.Uint(Ebml::TIMESTAMP_SCALE, 1000000);
      info.Str(Ebml::MUXING_APP, "ZXTune_LHUNA");
      info.Str(Ebml::WRITING_APP, "ZXTune_LHUNA");
      if (!meta.Title.empty())
      {
        info.Str(Ebml::TITLE, meta.Title);
      }
      const auto durationOffset = info.Size();
      info.Float(Ebml::DURATION, 0);

      Ebml::Buffer tracks;
      {
        Ebml::Buffer entry;
        entry.Uint(Ebml::TRACK_NUMBER, VIDEO_TRACK);
        entry.Uint(Ebml::TRACK_UID, VIDEO_TRACK);
        entry.Uint(Ebml::TRACK_TYPE, 1);
        entry.Uint(Ebml::FLAG_LACING, 0);
        entry.Str(Ebml::CODEC_ID, "V_AV1");
        entry.Bin(Ebml::CODEC_PRIVATE, Video.Av1Config);
        entry.Uint(Ebml::DEFAULT_DURATION, 1000000000ull / Video.FrameRate);
        Ebml::Buffer colour;
        // BT.709 limited range as converted from RGB
        colour.Uint(Ebml::MATRIX_COEFFICIENTS, 1);
        colour.Uint(Ebml::RANGE, 1);
        colour.Uint(Ebml::TRANSFER_CHARACTERISTICS, 1);
        colour.Uint(Ebml::PRIMARIES, 1);
        Ebml::Buffer video;
        video.Uint(Ebml::PIXEL_WIDTH, Video.Width);
        video.Uint(Ebml::PIXEL_HEIGHT, Video.Height);
        video.Master(Ebml::COLOUR, colour);
        entry.Master(Ebml::VIDEO, video);
        tracks.Master(Ebml::TRACK_ENTRY, entry);
      }
      {
        Ebml::Buffer entry;
        entry.Uint(Ebml::TRACK_NUMBER, AUDIO_TRACK);
        entry.Uint(Ebml::TRACK_UID, AUDIO_TRACK);
        entry.Uint(Ebml::TRACK_TYPE, 2);
        entry.Uint(Ebml::FLAG_LACING, 0);
        entry.Str(Ebml::CODEC_ID, "A_OPUS");
        entry.Bin(Ebml::CODEC_PRIVATE, OpusHead());
        entry.Uint(Ebml::CODEC_DELAY, uint64_t(Audio.PreSkip) * 1000000000 / Audio.SampleRate);
        entry.Uint(Ebml::SEEK_PRE_ROLL, 80000000);
        Ebml::Buffer audio;
        audio.Float(Ebml::SAMPLING_FREQUENCY, Audio.SampleRate);
        audio.Uint(Ebml::CHANNELS, Audio.Channels);
        entry.Master(Ebml::AUDIO, audio);
        tracks.Master(Ebml::TRACK_ENTRY, entry);
      }
      Ebml::Buffer tags;
      if (!IsWebm && (!meta.Title.empty() || !meta.Author.empty()))
      {
        Ebml::Buffer tag;
        tag.Master(Ebml::TARGETS, {});
        const auto add = [&tag](const char* name, const String& value) {
          if (!value.empty())
          {
            Ebml::Buffer simple;
            simple.Str(Ebml::TAG_NAME, name);
            simple.Str(Ebml::TAG_STRING, value);
            tag.Master(Ebml::SIMPLE_TAG, simple);
          }
        };
        add("TITLE", meta.Title);
        add("ARTIST", meta.Author);
        tags.Master(Ebml::TAG, tag);
      }

      // SeekHead: entries for Info, Tracks, (Tags), Cues with fixed 8-byte positions
      const auto seekEntry = [](uint32_t id, uint64_t pos) {
        Ebml::Buffer seekId;
        seekId.Id(id);
        Ebml::Buffer seek;
        seek.Bin(Ebml::SEEK_ID, seekId.Data);
        seek.UintFixed(Ebml::SEEK_POSITION, pos, 8);
        return seek;
      };
      const auto buildSeekHead = [&](uint64_t infoPos, uint64_t tracksPos, uint64_t tagsPos, uint64_t cuesPos) {
        Ebml::Buffer content;
        content.Master(Ebml::SEEK, seekEntry(Ebml::INFO, infoPos));
        content.Master(Ebml::SEEK, seekEntry(Ebml::TRACKS, tracksPos));
        if (tags.Size())
        {
          content.Master(Ebml::SEEK, seekEntry(Ebml::TAGS, tagsPos));
        }
        content.Master(Ebml::SEEK, seekEntry(Ebml::CUES, cuesPos));
        Ebml::Buffer elem;
        elem.Master(Ebml::SEEK_HEAD, content);
        return elem;
      };
      const auto seekHeadSize = buildSeekHead(0, 0, 0, 0).Size();
      Ebml::Buffer infoElem;
      infoElem.Master(Ebml::INFO, info);
      Ebml::Buffer tracksElem;
      tracksElem.Master(Ebml::TRACKS, tracks);
      Ebml::Buffer tagsElem;
      if (tags.Size())
      {
        tagsElem.Master(Ebml::TAGS, tags);
      }
      const uint64_t infoPos = seekHeadSize;
      const uint64_t tracksPos = infoPos + infoElem.Size();
      const uint64_t tagsPos = tracksPos + tracksElem.Size();
      const auto seekHead = buildSeekHead(infoPos, tracksPos, tagsPos, 0);
      // last entry is cues: its position is the last 8 bytes of seek head
      CuesSeekPosition = SegmentDataStart + seekHead.Size() - 8;
      Write(seekHead);
      // duration value is the last 8 bytes of float element
      DurationPosition = Out.Position() + (infoElem.Size() - info.Size()) + durationOffset + 2 + 1;
      Write(infoElem);
      Write(tracksElem);
      if (tags.Size())
      {
        Write(tagsElem);
      }
    }

    Bytes OpusHead() const
    {
      Bytes head = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, static_cast<uint8_t>(Audio.Channels)};
      head.push_back(Audio.PreSkip & 0xff);
      head.push_back(Audio.PreSkip >> 8);
      for (int idx = 0; idx < 4; ++idx)
      {
        head.push_back((Audio.SampleRate >> (8 * idx)) & 0xff);
      }
      // gain and mapping family
      head.insert(head.end(), {0, 0, 0});
      return head;
    }

    void StartCluster(uint64_t ms)
    {
      CloseCluster();
      ClusterPosition = Out.Position();
      Ebml::Buffer header;
      header.Id(Ebml::CLUSTER);
      Write(header);
      ClusterSizePosition = Out.Position();
      Ebml::Buffer size;
      size.SizeFixed(0, Ebml::PATCHED_SIZE);
      Write(size);
      ClusterDataStart = Out.Position();
      Ebml::Buffer ts;
      ts.Uint(Ebml::TIMESTAMP, ms);
      Write(ts);
      ClusterTimestamp = ms;
      ClusterOpen = true;
    }

    void CloseCluster()
    {
      if (ClusterOpen)
      {
        const auto end = Out.Position();
        Patch(ClusterSizePosition, end - ClusterDataStart);
        Out.Seek(end);
        ClusterOpen = false;
      }
    }

    void WriteBlock(uint_t track, uint64_t ms, const uint8_t* data, std::size_t size, bool keyframe)
    {
      Ebml::Buffer block;
      block.Id(Ebml::SIMPLE_BLOCK);
      block.Size(size + 4);
      block.Size(track);
      const auto rel = static_cast<int16_t>(int64_t(ms) - int64_t(ClusterTimestamp));
      block.Byte(uint16_t(rel) >> 8);
      block.Byte(uint16_t(rel) & 0xff);
      block.Byte(keyframe ? 0x80 : 0x00);
      Write(block);
      Out.Write(data, size);
    }

    void Write(const Ebml::Buffer& buf)
    {
      Out.Write(buf.Data.data(), buf.Data.size());
    }

    void Patch(uint64_t pos, uint64_t size)
    {
      Ebml::Buffer buf;
      buf.SizeFixed(size, Ebml::PATCHED_SIZE);
      Out.Seek(pos);
      Write(buf);
    }

    void PatchUint(uint64_t pos, uint64_t value)
    {
      uint8_t buf[8];
      for (int idx = 0; idx < 8; ++idx)
      {
        buf[idx] = static_cast<uint8_t>(value >> (8 * (7 - idx)));
      }
      Out.Seek(pos);
      Out.Write(buf, sizeof(buf));
    }

  private:
    static const uint_t VIDEO_TRACK = 1;
    static const uint_t AUDIO_TRACK = 2;
    static const uint64_t MAX_CLUSTER_MS = 5000;

    Output& Out;
    const VideoTrack Video;
    const AudioTrack Audio;
    const bool IsWebm;
    uint64_t SegmentSizePosition = 0;
    uint64_t SegmentDataStart = 0;
    uint64_t CuesSeekPosition = 0;
    uint64_t DurationPosition = 0;
    bool ClusterOpen = false;
    uint64_t ClusterPosition = 0;
    uint64_t ClusterSizePosition = 0;
    uint64_t ClusterDataStart = 0;
    uint64_t ClusterTimestamp = 0;
    std::vector<Cue> Cues;
  };

  Muxer::Ptr CreateMatroskaMuxer(Output& out, bool webm, const VideoTrack& video, const AudioTrack& audio,
                                 const Metadata& meta)
  {
    return std::make_unique<MatroskaMuxer>(out, webm, video, audio, meta);
  }
}  // namespace Media
