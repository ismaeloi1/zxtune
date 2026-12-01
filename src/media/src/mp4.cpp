/**
 *
 * @file
 *
 * @brief  MP4 (ISO BMFF) writer
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "media/src/muxer.h"

#include <cstring>

namespace Media
{
  namespace Iso
  {
    class Box
    {
    public:
      explicit Box(const char* type)
      {
        U32(0);
        Raw(type, 4);
      }

      Box(const char* type, uint_t version, uint_t flags)
        : Box(type)
      {
        U32((version << 24) | flags);
      }

      Box& U8(uint_t v)
      {
        Data.push_back(static_cast<uint8_t>(v));
        return *this;
      }

      Box& U16(uint_t v)
      {
        return U8(v >> 8).U8(v);
      }

      Box& U32(uint32_t v)
      {
        return U16(v >> 16).U16(v & 0xffff);
      }

      Box& U64(uint64_t v)
      {
        return U32(v >> 32).U32(v & 0xffffffff);
      }

      Box& Zeros(std::size_t count)
      {
        Data.resize(Data.size() + count, 0);
        return *this;
      }

      Box& Raw(const void* data, std::size_t size)
      {
        const auto* bytes = static_cast<const uint8_t*>(data);
        Data.insert(Data.end(), bytes, bytes + size);
        return *this;
      }

      Box& Add(const Box& child)
      {
        const auto bytes = child.Finished();
        return Raw(bytes.data(), bytes.size());
      }

      Box& Matrix()
      {
        U32(0x00010000).U32(0).U32(0);
        U32(0).U32(0x00010000).U32(0);
        return U32(0).U32(0).U32(0x40000000);
      }

      Bytes Finished() const
      {
        auto res = Data;
        const auto size = res.size();
        res[0] = size >> 24;
        res[1] = size >> 16;
        res[2] = size >> 8;
        res[3] = size;
        return res;
      }

    private:
      Bytes Data;
    };
  }  // namespace Iso

  class Mp4Muxer : public Muxer
  {
  public:
    Mp4Muxer(Output& out, const VideoTrack& video, const AudioTrack& audio, const Metadata& meta)
      : Out(out)
      , Video(video)
      , Audio(audio)
      , Meta(meta)
    {
      Iso::Box ftyp("ftyp");
      ftyp.Raw("isom", 4).U32(0x200).Raw("isom", 4).Raw("iso6", 4).Raw("av01", 4).Raw("mp41", 4);
      Write(ftyp);
      // 64-bit size, patched at the end
      MdatPosition = Out.Position();
      Iso::Box mdat("mdat");
      mdat.U64(0);
      auto bytes = mdat.Finished();
      bytes[0] = bytes[1] = bytes[2] = 0;
      bytes[3] = 1;
      Out.Write(bytes.data(), bytes.size());
    }

    void AddVideo(uint64_t /*frame*/, const uint8_t* data, std::size_t size, bool keyframe) override
    {
      if (keyframe)
      {
        VideoSamples.Keyframes.push_back(static_cast<uint32_t>(VideoSamples.Sizes.size() + 1));
      }
      AddSample(VideoSamples, data, size);
    }

    void AddAudio(uint64_t /*packet*/, const uint8_t* data, std::size_t size) override
    {
      AddSample(AudioSamples, data, size);
    }

    void Finish(uint64_t videoFrames, uint64_t audioSamples) override
    {
      const auto mdatEnd = Out.Position();
      {
        Out.Seek(MdatPosition + 8);
        const auto size = mdatEnd - MdatPosition;
        uint8_t buf[8];
        for (int idx = 0; idx < 8; ++idx)
        {
          buf[idx] = static_cast<uint8_t>(size >> (8 * (7 - idx)));
        }
        Out.Write(buf, sizeof(buf));
        Out.Seek(mdatEnd);
      }
      const uint64_t durationMs = videoFrames * 1000 / Video.FrameRate;
      Iso::Box moov("moov");
      {
        Iso::Box mvhd("mvhd", 0, 0);
        mvhd.U32(0).U32(0).U32(1000).U32(static_cast<uint32_t>(durationMs));
        mvhd.U32(0x00010000).U16(0x0100).Zeros(10).Matrix().Zeros(24).U32(3);
        moov.Add(mvhd);
      }
      moov.Add(VideoTrak(durationMs));
      moov.Add(AudioTrak(durationMs, audioSamples));
      if (!Meta.Title.empty() || !Meta.Author.empty())
      {
        moov.Add(UserData());
      }
      Write(moov);
      Out.Flush();
    }

  private:
    struct Samples
    {
      std::vector<uint32_t> Sizes;
      std::vector<uint64_t> Offsets;
      std::vector<uint32_t> Keyframes;
    };

    void AddSample(Samples& samples, const uint8_t* data, std::size_t size)
    {
      samples.Offsets.push_back(Out.Position());
      samples.Sizes.push_back(static_cast<uint32_t>(size));
      Out.Write(data, size);
    }

    static Iso::Box Tkhd(uint_t id, uint64_t durationMs, bool audio, uint_t width, uint_t height)
    {
      Iso::Box tkhd("tkhd", 0, 3);
      tkhd.U32(0).U32(0).U32(id).U32(0).U32(static_cast<uint32_t>(durationMs)).Zeros(8);
      tkhd.U16(0).U16(audio ? 1 : 0).U16(audio ? 0x0100 : 0).U16(0).Matrix();
      tkhd.U32(width << 16).U32(height << 16);
      return tkhd;
    }

    static Iso::Box Mdhd(uint_t timescale, uint64_t duration)
    {
      Iso::Box mdhd("mdhd", 0, 0);
      // 'und' language
      mdhd.U32(0).U32(0).U32(timescale).U32(static_cast<uint32_t>(duration)).U16(0x55C4).U16(0);
      return mdhd;
    }

    static Iso::Box Hdlr(const char* type, const char* name)
    {
      Iso::Box hdlr("hdlr", 0, 0);
      hdlr.U32(0).Raw(type, 4).Zeros(12).Raw(name, std::strlen(name) + 1);
      return hdlr;
    }

    static Iso::Box Dinf()
    {
      Iso::Box dref("dref", 0, 0);
      dref.U32(1).Add(Iso::Box("url ", 0, 1));
      Iso::Box dinf("dinf");
      dinf.Add(dref);
      return dinf;
    }

    static Iso::Box SampleTables(const Samples& samples, Iso::Box&& stsd, uint32_t delta, bool sync)
    {
      Iso::Box stbl("stbl");
      stbl.Add(stsd);
      {
        Iso::Box stts("stts", 0, 0);
        stts.U32(1).U32(static_cast<uint32_t>(samples.Sizes.size())).U32(delta);
        stbl.Add(stts);
      }
      if (sync)
      {
        Iso::Box stss("stss", 0, 0);
        stss.U32(static_cast<uint32_t>(samples.Keyframes.size()));
        for (const auto idx : samples.Keyframes)
        {
          stss.U32(idx);
        }
        stbl.Add(stss);
      }
      {
        // chunk per sample: interleaved arbitrarily
        Iso::Box stsc("stsc", 0, 0);
        stsc.U32(1).U32(1).U32(1).U32(1);
        stbl.Add(stsc);
      }
      {
        Iso::Box stsz("stsz", 0, 0);
        stsz.U32(0).U32(static_cast<uint32_t>(samples.Sizes.size()));
        for (const auto size : samples.Sizes)
        {
          stsz.U32(size);
        }
        stbl.Add(stsz);
      }
      {
        Iso::Box co64("co64", 0, 0);
        co64.U32(static_cast<uint32_t>(samples.Offsets.size()));
        for (const auto offset : samples.Offsets)
        {
          co64.U64(offset);
        }
        stbl.Add(co64);
      }
      return stbl;
    }

    Iso::Box VideoTrak(uint64_t durationMs) const
    {
      // timescale of frame rate units
      const uint_t timescale = Video.FrameRate * 1000;
      Iso::Box av01("av01");
      av01.Zeros(6).U16(1).Zeros(16).U16(Video.Width).U16(Video.Height);
      av01.U32(0x00480000).U32(0x00480000).U32(0).U16(1).Zeros(32).U16(0x18).U16(0xffff);
      {
        Iso::Box av1c("av1C");
        // the box header was added by constructor: payload only
        av1c.Raw(Video.Av1Config.data(), Video.Av1Config.size());
        av01.Add(av1c);
      }
      {
        // BT.709 limited range
        Iso::Box colr("colr");
        colr.Raw("nclx", 4).U16(1).U16(1).U16(1).U8(0);
        av01.Add(colr);
      }
      Iso::Box stsd("stsd", 0, 0);
      stsd.U32(1).Add(av01);

      Iso::Box vmhd("vmhd", 0, 1);
      vmhd.Zeros(8);
      Iso::Box minf("minf");
      minf.Add(vmhd).Add(Dinf()).Add(SampleTables(VideoSamples, std::move(stsd), 1000, true));
      Iso::Box mdia("mdia");
      mdia.Add(Mdhd(timescale, uint64_t(VideoSamples.Sizes.size()) * 1000)).Add(Hdlr("vide", "Video")).Add(minf);
      Iso::Box trak("trak");
      trak.Add(Tkhd(1, durationMs, false, Video.Width, Video.Height)).Add(mdia);
      return trak;
    }

    Iso::Box AudioTrak(uint64_t durationMs, uint64_t audioSamples) const
    {
      Iso::Box opus("Opus");
      opus.Zeros(6).U16(1).Zeros(8).U16(Audio.Channels).U16(16).U16(0).U16(0).U32(Audio.SampleRate << 16);
      {
        Iso::Box dops("dOps");
        dops.U8(0).U8(Audio.Channels).U16(Audio.PreSkip).U32(Audio.SampleRate).U16(0).U8(0);
        opus.Add(dops);
      }
      Iso::Box stsd("stsd", 0, 0);
      stsd.U32(1).Add(opus);

      Iso::Box smhd("smhd", 0, 0);
      smhd.U32(0);
      Iso::Box minf("minf");
      minf.Add(smhd).Add(Dinf()).Add(SampleTables(AudioSamples, std::move(stsd), Audio.FrameSamples, false));
      Iso::Box mdia("mdia");
      mdia.Add(Mdhd(Audio.SampleRate, uint64_t(AudioSamples.Sizes.size()) * Audio.FrameSamples))
          .Add(Hdlr("soun", "Sound"))
          .Add(minf);
      // pre-skip is removed by edit list, as Opus in ISOBMFF specifies
      Iso::Box elst("elst", 0, 0);
      const auto shownMs = std::min<uint64_t>(durationMs, audioSamples * 1000 / Audio.SampleRate);
      elst.U32(1).U32(static_cast<uint32_t>(shownMs)).U32(Audio.PreSkip).U16(1).U16(0);
      Iso::Box edts("edts");
      edts.Add(elst);
      Iso::Box trak("trak");
      trak.Add(Tkhd(2, durationMs, true, 0, 0)).Add(edts).Add(mdia);
      return trak;
    }

    Iso::Box UserData() const
    {
      // iTunes-style metadata understood by most players
      Iso::Box ilst("ilst");
      const auto add = [&ilst](const char* type, const String& value) {
        if (value.empty())
        {
          return;
        }
        Iso::Box data("data");
        data.U32(1).U32(0).Raw(value.data(), value.size());
        Iso::Box item(type);
        item.Add(data);
        ilst.Add(item);
      };
      add("\xA9nam", Meta.Title);
      add("\xA9"
          "ART",
          Meta.Author);
      Iso::Box hdlr("hdlr", 0, 0);
      hdlr.U32(0).Raw("mdir", 4).Raw("appl", 4).Zeros(9);
      Iso::Box meta("meta", 0, 0);
      meta.Add(hdlr).Add(ilst);
      Iso::Box udta("udta");
      udta.Add(meta);
      return udta;
    }

    void Write(const Iso::Box& box)
    {
      const auto bytes = box.Finished();
      Out.Write(bytes.data(), bytes.size());
    }

  private:
    Output& Out;
    const VideoTrack Video;
    const AudioTrack Audio;
    const Metadata Meta;
    uint64_t MdatPosition = 0;
    Samples VideoSamples;
    Samples AudioSamples;
  };

  Muxer::Ptr CreateMp4Muxer(Output& out, const VideoTrack& video, const AudioTrack& audio, const Metadata& meta)
  {
    return std::make_unique<Mp4Muxer>(out, video, audio, meta);
  }
}  // namespace Media
