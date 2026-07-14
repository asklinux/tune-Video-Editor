#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tune::exporting {

struct ExportPreset {
  std::string id;
  std::string name;
  std::string container;
  std::string videoCodec;
  std::string audioCodec;
  std::int32_t width = 1920;
  std::int32_t height = 1080;
  std::int32_t videoBitrateKbps = 12000;
  std::int32_t audioBitrateKbps = 320;
  bool hardwareEncodingPreferred = true;
};

[[nodiscard]] std::vector<ExportPreset> defaultExportPresets();

} // namespace tune::exporting
