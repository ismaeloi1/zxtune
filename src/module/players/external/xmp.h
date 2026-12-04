#pragma once

#include "module/players/factory.h"
#include "module/renderer.h"

#include "binary/data.h"
#include "parameters/accessor.h"

#include "formats/chiptune/decoder.h"

namespace Module::Xmp
{
  ExternalParsingFactory::Ptr CreateDTTFactory();
  ExternalParsingFactory::Ptr CreateEMODFactory();
  ExternalParsingFactory::Ptr CreateFNKFactory();
  ExternalParsingFactory::Ptr CreateLIQFactory();
  ExternalParsingFactory::Ptr CreateMED2Factory();
  ExternalParsingFactory::Ptr CreateMED3Factory();
  ExternalParsingFactory::Ptr CreateMED4Factory();
  ExternalParsingFactory::Ptr CreateNOFactory();
  ExternalParsingFactory::Ptr CreateSTIMFactory();
  ExternalParsingFactory::Ptr CreateSTXFactory();

  //! Alternative replayer of ProTracker modules (usually played by libopenmpt)
  //! @return nullptr if data is not supported
  Renderer::Ptr CreateModRenderer(const Binary::Data& data, uint_t samplerate, Parameters::Accessor::Ptr params);
}  // namespace Module::Xmp

namespace Formats::Chiptune
{
  Decoder::Ptr CreateDTTDecoder();
  Decoder::Ptr CreateEMODDecoder();
  Decoder::Ptr CreateFNKDecoder();
  Decoder::Ptr CreateLIQDecoder();
  Decoder::Ptr CreateMED2Decoder();
  Decoder::Ptr CreateMED3Decoder();
  Decoder::Ptr CreateMED4Decoder();
  Decoder::Ptr CreateNODecoder();
  Decoder::Ptr CreateSTIMDecoder();
  Decoder::Ptr CreateSTXDecoder();
}  // namespace Formats::Chiptune
