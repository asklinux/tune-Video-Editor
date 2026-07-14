#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace tune::media {

enum class MediaKind {
  Video,
  Audio,
  Image,
  Subtitle,
  Unknown
};

struct MediaAsset {
  std::filesystem::path path;
  MediaKind kind = MediaKind::Unknown;
  std::optional<std::int32_t> width;
  std::optional<std::int32_t> height;
  std::optional<double> frameRate;
  std::optional<double> durationSeconds;
  bool proxyAvailable = false;
};

[[nodiscard]] MediaKind guessMediaKind(const std::filesystem::path &path);
[[nodiscard]] std::string mediaKindName(MediaKind kind);

} // namespace tune::media
