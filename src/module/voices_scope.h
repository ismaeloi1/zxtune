/**
 *
 * @file
 *
 * @brief  Separate voices output interface for visualization
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#pragma once

#include "strings/array.h"

#include "string_type.h"
#include "types.h"

#include <array>
#include <memory>
#include <vector>

namespace Module
{
  //! @brief Voices of single chip (device)
  struct VoicesGroup
  {
    String Name;
    Strings::Array Voices;
  };

  //! @brief State of single voice of chip without SID-like registers
  struct VoiceState
  {
    enum : uint8_t
    {
      KEY_ON = 1,
      HAS_FREQUENCY = 2,
      HAS_LEVEL = 4,
      NOISE = 8,
    };

    //! Chip specific voice kinds, define meaning of Fields
    enum Kind : uint8_t
    {
      GENERIC = 0,
      //! algorithm, feedback, op1..4 levels, carriers mask, pan (L=2, R=1), AMS, PMS, keys mask, block
      OPN_FM = 1,
      //! enabled, last value (unsigned)
      OPN_DAC = 2,
      //! attenuation 0..15, period low, period high, stereo (L=2, R=1)
      PSG_TONE = 3,
      //! attenuation 0..15, white, rate 0..3 (3 - tone 3 period), stereo
      PSG_NOISE = 4,
      //! connection (1 - additive), feedback, op1..2 levels, op1..2 waveforms, key, pan, block
      OPL_2OP = 5,
      //! algorithm 0..3, feedback, op1..4 levels, op1..4 waveforms, key, pan
      OPL_4OP = 6,
      //! instrument (0 BD, 1 SD, 2 TT, 3 CY, 4 HH), level, key, rhythm mode enabled
      OPL_RHYTHM = 7,
      //! ENVX 0..127, envelope mode (0 release, 1 attack, 2 decay, 3 sustain, 4 gain), ADSR1, ADSR2, GAIN, SRCN,
      //! volume left, volume right (signed), pitch low, pitch high (14 bit), flags (1 echo, 2 pitch modulation, 4 noise)
      //! sample flags (1 info valid, 2 loops, 4 end reached (ENDX), 8 position valid), sample length, loop start and
      //! current position in 9-byte BRR blocks (16 bit LE each, loop is 0xffff if outside of sample), global registers
      //! MVOLL MVOLR EVOLL EVOLR EFB EDL FLG ESA FIR0..FIR7 DIR NON EON PMON KON KOFF ENDX (same in all voices)
      SPC_DSP = 8,
      //! active notes count, up to 8 keys (0 - none), partials used; Text is patch name
      MT32_PART = 9,
      //! state (0 inactive, 1 attack, 2 sustain, 3 release), owner part + 1, key
      MT32_PARTIAL = 10,
      //! duty 0..3, volume 0..15, constant volume, period low, period high (11 bit), length counter active, sweep
      NES_PULSE = 11,
      //! linear counter active, period low, period high, length counter active
      NES_TRIANGLE = 12,
      //! volume 0..15, short mode, period index 0..15, length counter active
      NES_NOISE = 13,
      //! output level 0..127, rate index 0..15, active, loop
      NES_DMC = 14,
      //! slot of wavetable chip (YMW258/MultiPCM, SCSP), see PCM_* fields
      PCM_SLOT = 15,
      //! HuC6280 (PC Engine) channel, see PCE_* fields
      PCE_WAVE = 16,
      //! channel of tracker module (Amiga Paula voice for 4 channels formats), see TRK_* fields
      TRACKER_CHANNEL = 17,
    };

    //! TRACKER_CHANNEL fields:
    //! - TRK_FLAGS: TRK_F_* flags
    //! - TRK_VOLUME: channel volume 0..64 as set by pattern (Amiga AUDxVOL register)
    //! - TRK_PERIOD: 16 bit Paula period (PAL clock 3546895Hz / playback rate, AUDxPER), 0 if not playing
    //! - TRK_PAN: signed -128 (left)..127 (right) final panning
    //! - TRK_SAMPLE, TRK_INSTRUMENT: 1-based numbers (0 is none), Text is sample name
    //! - TRK_NOTE: last triggered note 1..120 (1 is C-0), TRK_FINETUNE: signed
    //! - TRK_LENGTH, TRK_LOOP_START, TRK_LOOP_END, TRK_POSITION: 32 bit LE in sample frames
    //! - TRK_LEVEL: final volume 0..255 (sample, channel, global and envelopes)
    //! - TRK_SPEED: ticks per row, TRK_ROW: current row (low 8 bits)
    //! - TRK_ENGINE: replayer (TRK_E_*) << 4 | Amiga model of Paula emulation (TRK_M_*)
    //! - TRK_ROWS: current and 4 next rows of pattern by 4 bytes: note (0 none, 254 cut, 255 off), instrument,
    //!   effect as letter in module's format (0 none), parameter
    //! - TRK_PEAKS: 16 bytes of whole sample overview, absolute peaks 0..255
    enum TrkField : uint8_t
    {
      TRK_FLAGS = 0,
      TRK_VOLUME = 1,
      TRK_PERIOD = 2,
      TRK_PAN = 4,
      TRK_SAMPLE = 5,
      TRK_NOTE = 6,
      TRK_FINETUNE = 7,
      TRK_LENGTH = 8,
      TRK_LOOP_START = 12,
      TRK_LOOP_END = 16,
      TRK_POSITION = 20,
      TRK_LEVEL = 24,
      TRK_SPEED = 25,
      TRK_ROW = 26,
      TRK_INSTRUMENT = 27,
      TRK_ENGINE = 28,
      TRK_ROWS = 29,
      TRK_ROWS_COUNT = 5,
      TRK_PEAKS = 49,
      TRK_PEAKS_COUNT = 15,
    };

    enum : uint8_t
    {
      TRK_F_PLAYING = 0x01,
      TRK_F_LOOPED = 0x02,
      TRK_F_16BIT = 0x04,
      TRK_F_LED = 0x08,
      TRK_F_SURROUND = 0x10,
      TRK_F_PAULA = 0x20,
      TRK_F_MUTED = 0x40,
      TRK_E_OPENMPT = 0,
      TRK_E_OPENMPT_INTERPOLATED = 1,
      TRK_E_XMP = 2,
      TRK_M_NONE = 0,
      TRK_M_A500 = 1,
      TRK_M_A1200 = 2,
      TRK_M_UNFILTERED = 3,
    };

    //! PCE_WAVE fields, registers as written:
    //! - PCE_WAVE: 32 bytes of waveform RAM 0..31, PCE_POS: position being played 0..31
    //! - PCE_FREQ: 16 bit LE 12 bit frequency divider (tone is clock / 32 / divider)
    //! - PCE_VOLUME: 0..31 (1.5dB step), PCE_BALANCE and PCE_MAIN: left << 4 | right (3dB step)
    //! - PCE_MODE: PCE_M_* flags, PCE_NOISE: noise frequency 0..31, PCE_DDA: last direct value 0..31
    //! - PCE_LFO_FREQ, PCE_LFO_CTRL: LFO of channel 1 by channel 2 (0 is off)
    enum PceField : uint8_t
    {
      PCE_WAVE_DATA = 0,
      PCE_POS = 32,
      PCE_FREQ = 33,
      PCE_VOLUME = 35,
      PCE_BALANCE = 36,
      PCE_MODE = 37,
      PCE_NOISE = 38,
      PCE_DDA = 39,
      PCE_MAIN = 40,
      PCE_LFO_FREQ = 41,
      PCE_LFO_CTRL = 42,
    };

    enum PceMode : uint8_t
    {
      PCE_M_ON = 1,
      PCE_M_DDA = 2,
      PCE_M_NOISE = 4,
      PCE_M_LFO = 8,
    };

    //! PCM_SLOT fields, raw registers are in units of chip (PCM_CHIP):
    //! - PCM_CHIP: PCM_CHIP_YMW258 or PCM_CHIP_SCSP
    //! - PCM_STATE: envelope stage (0 off, 1 attack, 2 decay 1, 3 decay 2, 4 release) | PCM_ST_* flags
    //! - PCM_EG: envelope level 0..255 (96dB range)
    //! - PCM_TONE: 16 bit tone number (YMW258 sample header), PCM_START: 24 bit start address in bytes,
    //!   PCM_LOOP, PCM_END, PCM_POS: 16 bit loop start, loop end and current position in samples
    //! - PCM_FORMAT: bits 0..1 sample format (0 8 bit, 1 12 bit, 2 16 bit), bits 2..3 loop mode (0 none,
    //!   1 forward, 2 reverse, 3 ping-pong), bits 4..5 source (0 memory, 1 noise, 2 silence)
    //! - PCM_OCT: signed octave, PCM_FNUM: 16 bit F-number (10 bits)
    //! - PCM_TL: total level (YMW258 0..127 by 0.375dB, SCSP 0..255 with bits of 0.4..48dB)
    //! - PCM_PAN: YMW258 0..15 (0 center, 1..7 right louder, 9..15 left louder, 8 muted), SCSP DIPAN 0..31
    //! - PCM_SEND: direct output level 0..7 (SCSP DISDL, always 7 for YMW258)
    //! - PCM_AR, PCM_D1R, PCM_DL, PCM_D2R, PCM_RR, PCM_KRS: envelope registers (YMW258 0..15, SCSP 0..31)
    //! - PCM_RATES: 4 bytes of effective (key scaled) rates 0..63 of AR, D1R, D2R, RR (0 is infinite)
    //! - PCM_LFOF: LFO frequency (YMW258 0..7, SCSP 0..31), PCM_PLFO/PCM_ALFO: pitch/amplitude depth 0..7 |
    //!   waveform 0..3 << 4 (SCSP)
    //! - PCM_MODE: PCM_MODE_* flags, PCM_MDL: modulation level 0..15, PCM_MDXSL/PCM_MDYSL: modulation sources
    //!   (slot + N of ring buffer), PCM_ISEL/PCM_IMXL: DSP input mixer register and send level,
    //!   PCM_EFSDL/PCM_EFPAN: effect return level and pan of DSP output with slot's number, PCM_SBCTL: bits inversion
    //! - chip-wide (same in all slots): PCM_CLOCK: 32 bit clock in Hz, PCM_RATE: 16 bit output rate in Hz,
    //!   PCM_MVOL: master volume 0..15, PCM_GLOBAL: PCM_GL_* flags, PCM_BANK0/PCM_BANK1: 16 bit YMW258 Sega banks
    //!   addresses >> 16, PCM_ACTIVE: playing slots count
    //! Multibyte values are little endian. Mirrors DEVVOICE_PCM_* of libvgm
    enum : uint8_t
    {
      PCM_CHIP = 0,
      PCM_STATE = 1,
      PCM_EG = 2,
      PCM_TONE = 3,
      PCM_START = 5,
      PCM_LOOP = 8,
      PCM_END = 10,
      PCM_POS = 12,
      PCM_FORMAT = 14,
      PCM_OCT = 15,
      PCM_FNUM = 16,
      PCM_TL = 18,
      PCM_PAN = 19,
      PCM_SEND = 20,
      PCM_AR = 21,
      PCM_D1R = 22,
      PCM_DL = 23,
      PCM_D2R = 24,
      PCM_RR = 25,
      PCM_KRS = 26,
      PCM_RATES = 27,
      PCM_LFOF = 31,
      PCM_PLFO = 32,
      PCM_ALFO = 33,
      PCM_MODE = 34,
      PCM_MDL = 35,
      PCM_MDXSL = 36,
      PCM_MDYSL = 37,
      PCM_ISEL = 38,
      PCM_IMXL = 39,
      PCM_EFSDL = 40,
      PCM_EFPAN = 41,
      PCM_SBCTL = 42,
      PCM_CLOCK = 48,
      PCM_RATE = 52,
      PCM_MVOL = 54,
      PCM_GLOBAL = 55,
      PCM_BANK0 = 56,
      PCM_BANK1 = 58,
      PCM_ACTIVE = 60,
    };

    enum PcmChip : uint8_t
    {
      PCM_CHIP_YMW258 = 1,
      PCM_CHIP_SCSP = 2,
    };

    enum : uint8_t
    {
      PCM_ST_KEY = 0x08,
      PCM_ST_PLAYING = 0x10,
      PCM_ST_REVERSE = 0x20,
      PCM_ST_LOOPED = 0x40,
      PCM_MODE_FM = 0x01,
      PCM_MODE_NOTRING = 0x02,
      PCM_MODE_DIRECT = 0x04,
      PCM_MODE_EGHOLD = 0x08,
      PCM_MODE_LPSLNK = 0x10,
      PCM_MODE_INTERP = 0x20,
      PCM_GL_DSP = 0x01,
      PCM_GL_DAC18B = 0x02,
      PCM_GL_MEM4MB = 0x04,
      PCM_GL_BANKING = 0x10,
    };

    //! FM kinds (OPN_FM, OPL_2OP, OPL_4OP) fields extension, zero if not provided (FM_CHIP is FM_CHIP_NONE):
    //! - FM_OPS: 8 bytes per operator in levels order: multiplier, TL, AR, DR (D1R),
    //!   OPN/OPM SR (D2R) | KS << 5 or OPL KSL, SL | RR << 4, envelope stage (0 off, 1 attack, 2 decay, 3 sustain,
    //!   4 release) | FM_OPF_* flags, OPN detune | SSG-EG << 3 or OPM DT1 | DT2 << 3 or OPL waveform
    //! - FM_EG: 4 bytes of operators envelope output without TL (0..255 as levels)
    //! - FM_FNUM: 2 bytes of frequency number (OPN 11 bits, OPL 10 bits and block at bits 12..14) or OPM key code
    //!   and key fraction
    //! - FM_GLOBAL: chip state, OPN: LFO frequency 0..7 | LFO on 0x08 | CH3 mode (1 special, 2 CSM) << 4 |
    //!   DAC on 0x40; OPL: rhythm 0x01 | AM depth 0x02 | VIB depth 0x04 | OPL3 0x08 | CSM 0x10 | NTS 0x20 |
    //!   WSE 0x40; OPM: LFO waveform 0..3 | noise on 0x04
    //! - FM_GLOBAL2: OPM LFO frequency, OPL3 4 operators connections (register 0x104)
    //! - FM_AMD, FM_PMD, FM_NOISE: OPM LFO depths and noise frequency
    //! - FM_CHIP: chip type, FM_EG_RATE: 16 bit envelope generator clock in Hz, FM_TIMER_A: 16 bit timer A value
    //! Mirrors DEVVOICE_FM_* of libvgm
    enum : uint8_t
    {
      FM_OPS = 16,
      FM_OP_SIZE = 8,
      FM_EG = 48,
      FM_FNUM = 52,
      FM_GLOBAL = 54,
      FM_GLOBAL2 = 55,
      FM_AMD = 56,
      FM_PMD = 57,
      FM_NOISE = 58,
      FM_CHIP = 59,
      FM_EG_RATE = 60,
      FM_TIMER_A = 62,
    };

    enum : uint8_t
    {
      FM_OPF_AM = 0x08,
      FM_OPF_VIB = 0x10,
      FM_OPF_EGT = 0x20,
      FM_OPF_KSR = 0x40,
    };

    enum FmChip : uint8_t
    {
      FM_CHIP_NONE = 0,
      FM_CHIP_OPN = 1,
      FM_CHIP_OPN2 = 2,
      FM_CHIP_OPNA = 3,
      FM_CHIP_OPNB = 4,
      FM_CHIP_OPM = 5,
      FM_CHIP_OPL = 6,
      FM_CHIP_OPL2 = 7,
      FM_CHIP_OPL3 = 8,
    };

    static const std::size_t FIELDS = 64;
    static const std::size_t TEXT = 16;

    //! Hz
    float Frequency = 0;
    //! dB relative to maximal voice level (0 or negative)
    float Level = 0;
    uint8_t Flags = 0;
    uint8_t Kind = GENERIC;
    //! chip specific, operator levels are 0..255 (255 is maximal)
    std::array<uint8_t, FIELDS> Fields = {};
    //! zero terminated if shorter
    std::array<char, TEXT> Text = {};
  };

  //! @brief Receiver of separate voices waveforms (e.g. for oscilloscope)
  //! @note Called from rendering thread
  class VoicesScope
  {
  public:
    using Ptr = std::shared_ptr<VoicesScope>;
    virtual ~VoicesScope() = default;

    //! @brief Voices layout, called before any Feed call and on its change
    //! @param groups voices are enumerated group by group
    //! @param hasRegisters SID-like chips state is provided via FeedState/FeedChip
    virtual void SetVoicesGroups(const std::vector<VoicesGroup>& groups, bool hasRegisters) = 0;

    //! @brief Check if data is consumed now, so separate voices rendering may be skipped to save resources
    virtual bool IsActive() const = 0;

    //! @brief Chip state snapshots period in samples
    virtual uint_t GetStatePeriod() const = 0;

    //! @brief Store chip state snapshot, taken each GetStatePeriod() samples of chip's voices
    //! @param registers last values written to registers of SID-like chip (0x00..0x18)
    //! @param osc oscillator outputs of each voice (as OSC3)
    //! @param env envelope outputs of each voice (as ENV3)
    virtual void FeedState(uint_t chip, const uint8_t* registers, const uint8_t* osc, const uint8_t* env) = 0;

    //! @brief Store high resolution chip data aligned with voices samples
    //! @param data interleaved [count][4]: oscillator outputs of 3 voices (as OSC3), master volume (0..15)
    virtual void FeedChip(uint_t chip, const uint8_t* data, uint_t count) = 0;

    //! @brief Store voices state snapshot (for chips without registers), taken each GetStatePeriod() samples
    //! @param firstVoice index of the first voice in block
    virtual void FeedVoices(uint_t firstVoice, const VoiceState* states, uint_t count) = 0;

    //! @brief Human readable description of emulation parameters, e.g. "PAL, MOS8580, reSIDfp"
    virtual void SetDescription(const String& description) = 0;

    //! @brief Store part of rendered voices
    //! @param firstVoice index of the first voice in block
    //! @param voices voices count in block
    //! @param samples interleaved samples [count][voices] at render samplerate
    virtual void Feed(uint_t firstVoice, uint_t voices, const int16_t* samples, uint_t count) = 0;
  };

  //! @brief Optional Renderer extension, query via dynamic_cast
  class VoicesScopeSource
  {
  public:
    virtual ~VoicesScopeSource() = default;

    //! @param scope receiver or nullptr to disable
    //! @return false if separate voices output is not supported
    virtual bool SetVoicesScope(VoicesScope::Ptr scope) = 0;
  };
}  // namespace Module
