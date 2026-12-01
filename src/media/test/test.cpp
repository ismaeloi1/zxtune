/**
 *
 * @file
 *
 * @brief  Video export test: synthetic oscilloscope-like pictures and tone
 *
 * @author vitamin.caig@gmail.com
 *
 **/

// Usage: media_test <output> <mkv|webm|mp4> [seconds] [fps] [svt-av1 parameters]

#include "media/video_export.h"

#include "error.h"

#include <fcntl.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char** argv)
{
  if (argc < 3)
  {
    std::printf("Usage: %s <output> <mkv|webm|mp4> [seconds] [fps] [parameters]\n", argv[0]);
    return 1;
  }
  try
  {
    Media::ExportParameters params;
    const std::string format = argv[2];
    params.Format = format == "mp4" ? Media::Container::MP4
                                    : (format == "webm" ? Media::Container::WEBM : Media::Container::MATROSKA);
    const auto seconds = argc > 3 ? std::atoi(argv[3]) : 3;
    params.FrameRate = argc > 4 ? std::atoi(argv[4]) : 60;
    params.VideoParameters = argc > 5 ? argv[5] : "preset=10:crf=35";
    params.Width = 640;
    params.Height = 360;
    params.Title = "Test tone";
    params.Author = "ZXTune";
    const int fd = ::open(argv[1], O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0)
    {
      std::printf("Failed to open output\n");
      return 1;
    }
    // <output> <format> <seconds> <fps> <params> <chunks>: parallel export by chunks
    const int chunks = argc > 6 ? std::atoi(argv[6]) : 0;
    const auto draw = [&params](uint_t frame, std::vector<uint8_t>& target) {
      std::memset(target.data(), 0, target.size());
      for (uint_t x = 0; x < params.Width; ++x)
      {
        const auto y = static_cast<uint_t>(params.Height / 2 + params.Height / 3 * std::sin(0.05 * x + 0.2 * frame));
        auto* px = &target[(y * params.Width + x) * 4];
        px[1] = 229;
        px[2] = 255;
        px[3] = 255;
      }
    };
    if (chunks > 0)
    {
      const uint_t total = seconds * params.FrameRate;
      const std::string base = argv[1];
      std::vector<String> paths;
      std::vector<std::thread> workers;
      const auto start = std::chrono::steady_clock::now();
      for (int chunk = 0; chunk < chunks; ++chunk)
      {
        paths.push_back(base + ".chunk" + std::to_string(chunk));
        const uint_t first = total * chunk / chunks;
        const uint_t last = total * (chunk + 1) / chunks;
        workers.emplace_back([&params, &draw, path = paths.back(), first, last]() {
          auto encoder = Media::VideoChunk::Create(
              params, Media::CreateFileOutput(::open(path.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0644)));
          std::vector<uint8_t> rgba(params.Width * params.Height * 4);
          for (uint_t frame = first; frame < last; ++frame)
          {
            draw(frame, rgba);
            encoder->AddFrame(rgba.data(), params.Width * 4);
          }
          encoder->Finish();
        });
      }
      for (auto& w : workers)
      {
        w.join();
      }
      const auto encoded = std::chrono::steady_clock::now();
      const auto audio = base + ".pcm";
      {
        std::FILE* pcm = std::fopen(audio.c_str(), "wb");
        for (uint64_t sample = 0; sample < uint64_t(total) * Media::SAMPLE_RATE / params.FrameRate; ++sample)
        {
          const auto v = static_cast<int16_t>(8000 * std::sin(2 * M_PI * 440 * sample / Media::SAMPLE_RATE));
          const int16_t pair[2] = {v, v};
          std::fwrite(pair, sizeof(pair), 1, pcm);
        }
        std::fclose(pcm);
      }
      const auto size = Media::AssembleVideo(params, Media::CreateFileOutput(fd), paths, audio);
      const auto end = std::chrono::steady_clock::now();
      std::printf("%s: %llu bytes, %d chunks, encoding %.0f ms, assembly %.0f ms\n", argv[1],
                  static_cast<unsigned long long>(size), chunks,
                  std::chrono::duration<double, std::milli>(encoded - start).count(),
                  std::chrono::duration<double, std::milli>(end - encoded).count());
      return 0;
    }
    auto exporter = Media::VideoExport::Create(params, Media::CreateFileOutput(fd));
    std::vector<uint8_t> picture(params.Width * params.Height * 4);
    const auto samplesPerFrame = Media::SAMPLE_RATE / params.FrameRate;
    std::vector<int16_t> sound(samplesPerFrame * 2);
    uint64_t sample = 0;
    for (uint_t frame = 0; frame < seconds * params.FrameRate; ++frame)
    {
      for (auto& s : sound)
      {
        s = 0;
      }
      for (std::size_t idx = 0; idx < samplesPerFrame; ++idx, ++sample)
      {
        const auto v = static_cast<int16_t>(8000 * std::sin(2 * M_PI * 440 * sample / Media::SAMPLE_RATE));
        sound[idx * 2] = sound[idx * 2 + 1] = v;
      }
      exporter->AddAudio(sound.data(), samplesPerFrame);
      std::memset(picture.data(), 0, picture.size());
      for (uint_t x = 0; x < params.Width; ++x)
      {
        const auto y = static_cast<uint_t>(params.Height / 2 + params.Height / 3 * std::sin(0.05 * x + 0.2 * frame));
        auto* px = &picture[(y * params.Width + x) * 4];
        px[0] = 0;
        px[1] = 229;
        px[2] = 255;
        px[3] = 255;
      }
      exporter->AddFrame(picture.data(), params.Width * 4);
    }
    exporter->Finish();
    std::printf("%s: %llu bytes\n", argv[1], static_cast<unsigned long long>(exporter->Size()));
    return 0;
  }
  catch (const Error& e)
  {
    std::printf("Error: %s\n", e.ToString().c_str());
    return 1;
  }
}
