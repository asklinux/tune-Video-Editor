#include "media/MediaTypes.hpp"

#include <algorithm>

namespace tune::media {

namespace {

std::string lowerExtension(const std::filesystem::path &path) {
  auto ext = path.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return ext;
}

} // namespace

MediaKind guessMediaKind(const std::filesystem::path &path) {
  const auto ext = lowerExtension(path);
  if (ext == ".mp4" || ext == ".mov" || ext == ".mkv" || ext == ".avi" ||
      ext == ".mxf" || ext == ".webm" || ext == ".m4v" || ext == ".3gp" ||
      ext == ".3g2" || ext == ".mj2" || ext == ".ts" || ext == ".mts" ||
      ext == ".m2ts" || ext == ".mpeg" || ext == ".mpg" || ext == ".ogv") {
    return MediaKind::Video;
  }
  if (ext == ".wav" || ext == ".aiff" || ext == ".aif" || ext == ".mp3" ||
      ext == ".flac" || ext == ".aac" || ext == ".opus" || ext == ".ogg") {
    return MediaKind::Audio;
  }
  if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tif" ||
      ext == ".tiff" || ext == ".exr" || ext == ".dpx" || ext == ".webp" ||
      ext == ".bmp" || ext == ".tga") {
    return MediaKind::Image;
  }
  if (ext == ".srt" || ext == ".vtt" || ext == ".ass" || ext == ".ssa" ||
      ext == ".sub" || ext == ".ttml" || ext == ".dfxp") {
    return MediaKind::Subtitle;
  }
  return MediaKind::Unknown;
}

std::string mediaKindName(MediaKind kind) {
  switch (kind) {
  case MediaKind::Video:
    return "video";
  case MediaKind::Audio:
    return "audio";
  case MediaKind::Image:
    return "image";
  case MediaKind::Subtitle:
    return "subtitle";
  case MediaKind::Unknown:
    return "unknown";
  }
  return "unknown";
}

} // namespace tune::media
