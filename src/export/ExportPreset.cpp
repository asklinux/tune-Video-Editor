#include "export/ExportPreset.hpp"

namespace tune::exporting {

std::vector<ExportPreset> defaultExportPresets() {
  return {
      {"h264-1080p", "H.264 MP4 1080p", "mp4", "h264", "aac", 1920, 1080, 12000, 320, true},
      {"h264-4k", "H.264 MP4 4K", "mp4", "h264", "aac", 3840, 2160, 45000, 320, true},
      {"h265-4k", "H.265 MP4 4K", "mp4", "hevc", "aac", 3840, 2160, 35000, 320, true},
      {"h265-mov-4k", "H.265 MOV 4K", "mov", "hevc", "aac", 3840, 2160, 35000, 320, true},
      {"av1-4k", "AV1 MP4 4K", "mp4", "av1", "opus", 3840, 2160, 24000, 256, true},
      {"av1-mkv-4k", "AV1 MKV 4K", "mkv", "av1", "opus", 3840, 2160, 24000, 256, true},
      {"av1-webm-1440p", "AV1 WebM 1440p", "webm", "av1", "opus", 2560, 1440, 14000, 192, true},
      {"prores-422", "ProRes 422 MOV", "mov", "prores_ks", "pcm_s24le", 3840, 2160, 0, 0, false},
      {"dnxhr-hq", "DNxHR HQ MOV", "mov", "dnxhr", "pcm_s24le", 3840, 2160, 0, 0, false},
  };
}

} // namespace tune::exporting
