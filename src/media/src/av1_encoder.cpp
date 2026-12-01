/**
 *
 * @file
 *
 * @brief  SVT-AV1 encoder wrapper
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "media/src/encoders.h"

#include "error.h"

#include "3rdparty/svtav1/Source/API/EbSvtAv1Enc.h"

#include <cstring>
#include <vector>

namespace Media
{
  namespace Obu
  {
    const uint_t SEQUENCE_HEADER = 1;
    const uint_t TEMPORAL_DELIMITER = 2;

    struct Unit
    {
      uint_t Type = 0;
      //! whole unit including header
      const uint8_t* Start = nullptr;
      std::size_t Size = 0;
      //! payload
      const uint8_t* Payload = nullptr;
      std::size_t PayloadSize = 0;
    };

    inline bool ReadLeb128(const uint8_t*& pos, const uint8_t* end, uint64_t& value)
    {
      value = 0;
      for (uint_t idx = 0; idx < 8 && pos < end; ++idx)
      {
        const auto byte = *pos++;
        value |= uint64_t(byte & 0x7f) << (7 * idx);
        if (!(byte & 0x80))
        {
          return true;
        }
      }
      return false;
    }

    //! Units with size fields as SVT-AV1 produces
    template<class Visitor>
    void Parse(const uint8_t* data, std::size_t size, Visitor&& visitor)
    {
      const auto* const end = data + size;
      for (const auto* pos = data; pos < end;)
      {
        Unit unit;
        unit.Start = pos;
        const auto header = *pos++;
        unit.Type = (header >> 3) & 15;
        if (header & 4)
        {
          ++pos;
        }
        uint64_t payload = end - pos;
        if ((header & 2) && !ReadLeb128(pos, end, payload))
        {
          break;
        }
        if (payload > uint64_t(end - pos))
        {
          break;
        }
        unit.Payload = pos;
        unit.PayloadSize = static_cast<std::size_t>(payload);
        pos += payload;
        unit.Size = pos - unit.Start;
        visitor(unit);
      }
    }

    class BitReader
    {
    public:
      BitReader(const uint8_t* data, std::size_t size)
        : Data(data)
        , Size(size)
      {}

      uint32_t Read(uint_t bits)
      {
        uint32_t res = 0;
        for (uint_t idx = 0; idx < bits; ++idx, ++Pos)
        {
          const auto byte = Pos / 8 < Size ? Data[Pos / 8] : 0;
          res = (res << 1) | ((byte >> (7 - Pos % 8)) & 1);
        }
        return res;
      }

      void Uvlc()
      {
        uint_t zeros = 0;
        while (!Read(1) && zeros < 32)
        {
          ++zeros;
        }
        Read(zeros);
      }

    private:
      const uint8_t* const Data;
      const std::size_t Size;
      std::size_t Pos = 0;
    };

    struct SequenceInfo
    {
      uint_t Profile = 0;
      uint_t Level = 0;
      uint_t Tier = 0;
    };

    // AV1 spec 5.5: only the fields up to the first operating point are required for av1C
    inline SequenceInfo ParseSequenceHeader(const uint8_t* data, std::size_t size)
    {
      BitReader bits(data, size);
      SequenceInfo res;
      res.Profile = bits.Read(3);
      bits.Read(1);      // still_picture
      if (bits.Read(1))  // reduced_still_picture_header
      {
        res.Level = bits.Read(5);
        return res;
      }
      if (bits.Read(1))  // timing_info_present_flag
      {
        bits.Read(32);
        bits.Read(32);
        if (bits.Read(1))
        {
          bits.Uvlc();
        }
        if (const auto decoderModel = bits.Read(1))
        {
          bits.Read(5);
          bits.Read(32);
          bits.Read(5);
          bits.Read(5);
          (void)decoderModel;
        }
      }
      bits.Read(1);   // initial_display_delay_present_flag
      bits.Read(5);   // operating_points_cnt_minus_1
      bits.Read(12);  // operating_point_idc[0]
      res.Level = bits.Read(5);
      res.Tier = res.Level > 7 ? bits.Read(1) : 0;
      return res;
    }
  }  // namespace Obu

  class SvtAv1Encoder : public Av1Encoder
  {
  public:
    SvtAv1Encoder(uint_t width, uint_t height, uint_t fps, const String& params)
    {
      if (svt_av1_enc_init_handle(&Handle, &Config) != EB_ErrorNone)
      {
        throw Error(THIS_LINE, "Failed to create AV1 encoder");
      }
      Set("width", std::to_string(width));
      Set("height", std::to_string(height));
      Set("fps-num", std::to_string(fps));
      Set("fps-denom", "1");
      Set("input-depth", "8");
      // matches RGB conversion
      Set("color-primaries", "1");
      Set("transfer-characteristics", "1");
      Set("matrix-coefficients", "1");
      Set("color-range", "0");
#if defined(__aarch64__)
      // SVE/SVE2 kernels are measured slower than Neon ones on Snapdragon 8+ Gen 1 (128-bit vectors)
      if (params.find("asm=") == String::npos)
      {
        Set("asm", "neon_i8mm");
      }
#endif
      for (std::size_t pos = 0; pos < params.size();)
      {
        auto end = params.find(':', pos);
        if (end == String::npos)
        {
          end = params.size();
        }
        const auto pair = params.substr(pos, end - pos);
        if (const auto eq = pair.find('='); eq != String::npos)
        {
          Set(pair.substr(0, eq), pair.substr(eq + 1));
        }
        pos = end + 1;
      }
      if (svt_av1_enc_set_parameter(Handle, &Config) != EB_ErrorNone || svt_av1_enc_init(Handle) != EB_ErrorNone)
      {
        svt_av1_enc_deinit_handle(Handle);
        throw Error(THIS_LINE, "Invalid AV1 encoder parameters");
      }
      MakeConfig();
      Input.size = sizeof(Input);
      Input.p_buffer = reinterpret_cast<uint8_t*>(&Planes);
      Input.n_filled_len = width * height * 3 / 2;
      Input.n_alloc_len = Input.n_filled_len;
      Planes.y_stride = width;
      Planes.cb_stride = width / 2;
      Planes.cr_stride = width / 2;
    }

    ~SvtAv1Encoder() override
    {
      svt_av1_enc_deinit(Handle);
      svt_av1_enc_deinit_handle(Handle);
    }

    const Bytes& GetConfig() const override
    {
      return Config1;
    }

    void Encode(const uint8_t* y, const uint8_t* u, const uint8_t* v, const PacketSink& sink) override
    {
      Planes.luma = const_cast<uint8_t*>(y);
      Planes.cb = const_cast<uint8_t*>(u);
      Planes.cr = const_cast<uint8_t*>(v);
      Input.pts = static_cast<int64_t>(Frames++);
      Input.flags = 0;
      Input.pic_type = EB_AV1_INVALID_PICTURE;
      if (svt_av1_enc_send_picture(Handle, &Input) != EB_ErrorNone)
      {
        throw Error(THIS_LINE, "AV1 encoding failed");
      }
      Receive(sink, false);
    }

    void Flush(const PacketSink& sink) override
    {
      EbBufferHeaderType eos = {};
      eos.size = sizeof(eos);
      eos.flags = EB_BUFFERFLAG_EOS;
      eos.pic_type = EB_AV1_INVALID_PICTURE;
      svt_av1_enc_send_picture(Handle, &eos);
      Receive(sink, true);
    }

  private:
    void Set(const String& name, const String& value)
    {
      if (svt_av1_enc_parse_parameter(&Config, name.c_str(), value.c_str()) != EB_ErrorNone)
      {
        throw Error(THIS_LINE, "Invalid AV1 encoder parameter: " + name + "=" + value);
      }
    }

    void MakeConfig()
    {
      EbBufferHeaderType* header = nullptr;
      if (svt_av1_enc_stream_header(Handle, &header) != EB_ErrorNone || !header)
      {
        throw Error(THIS_LINE, "Failed to get AV1 sequence header");
      }
      Bytes sequence;
      Obu::SequenceInfo info;
      Obu::Parse(header->p_buffer, header->n_filled_len, [&](const Obu::Unit& unit) {
        if (unit.Type == Obu::SEQUENCE_HEADER)
        {
          sequence.assign(unit.Start, unit.Start + unit.Size);
          info = Obu::ParseSequenceHeader(unit.Payload, unit.PayloadSize);
        }
      });
      svt_av1_enc_stream_header_release(header);
      if (sequence.empty())
      {
        throw Error(THIS_LINE, "No AV1 sequence header");
      }
      // AV1CodecConfigurationRecord: 8-bit 4:2:0
      Config1 = {0x81, static_cast<uint8_t>((info.Profile << 5) | info.Level),
                 static_cast<uint8_t>((info.Tier << 7) | 0x0C), 0};
      Config1.insert(Config1.end(), sequence.begin(), sequence.end());
    }

    void Receive(const PacketSink& sink, bool done)
    {
      for (;;)
      {
        EbBufferHeaderType* packet = nullptr;
        const auto res = svt_av1_enc_get_packet(Handle, &packet, done ? 1 : 0);
        if (res == EB_NoErrorEmptyQueue || !packet)
        {
          return;
        }
        if (res != EB_ErrorNone)
        {
          throw Error(THIS_LINE, "AV1 encoding failed");
        }
        const bool eos = packet->flags & EB_BUFFERFLAG_EOS;
        if (packet->n_filled_len)
        {
          Strip(packet->p_buffer, packet->n_filled_len);
          sink(static_cast<uint64_t>(packet->pts), Stripped.data(), Stripped.size(),
               packet->pic_type == EB_AV1_KEY_PICTURE);
        }
        svt_av1_enc_release_out_buffer(&packet);
        if (eos)
        {
          return;
        }
      }
    }

    // Matroska and ISOBMFF mappings: temporal delimiters should be removed
    void Strip(const uint8_t* data, std::size_t size)
    {
      Stripped.clear();
      Obu::Parse(data, size, [this](const Obu::Unit& unit) {
        if (unit.Type != Obu::TEMPORAL_DELIMITER)
        {
          Stripped.insert(Stripped.end(), unit.Start, unit.Start + unit.Size);
        }
      });
    }

  private:
    EbComponentType* Handle = nullptr;
    EbSvtAv1EncConfiguration Config = {};
    Bytes Config1;
    EbBufferHeaderType Input = {};
    EbSvtIOFormat Planes = {};
    uint64_t Frames = 0;
    Bytes Stripped;
  };

  Av1Encoder::Ptr Av1Encoder::Create(uint_t width, uint_t height, uint_t fps, const String& params)
  {
    return std::make_unique<SvtAv1Encoder>(width, height, fps, params);
  }
}  // namespace Media
