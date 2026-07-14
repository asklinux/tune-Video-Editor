#include "core/Project.hpp"
#include "media/MediaTypes.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <ostream>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace tune::core {

namespace {

std::string clipKindName(ClipKind kind) {
  switch (kind) {
  case ClipKind::Video:
    return "video";
  case ClipKind::Audio:
    return "audio";
  case ClipKind::Image:
    return "image";
  case ClipKind::Text:
    return "text";
  case ClipKind::Subtitle:
    return "subtitle";
  case ClipKind::Gap:
    return "gap";
  case ClipKind::Adjustment:
    return "adjustment";
  }
  return "video";
}

ClipKind clipKindFromName(const std::string &name) {
  if (name == "audio") {
    return ClipKind::Audio;
  }
  if (name == "image") {
    return ClipKind::Image;
  }
  if (name == "text") {
    return ClipKind::Text;
  }
  if (name == "subtitle") {
    return ClipKind::Subtitle;
  }
  if (name == "gap") {
    return ClipKind::Gap;
  }
  if (name == "adjustment") {
    return ClipKind::Adjustment;
  }
  return ClipKind::Video;
}

std::string anchorDeleteBehaviorName(AnchorDeleteBehavior behavior) {
  switch (behavior) {
  case AnchorDeleteBehavior::ReanchorNearest:
    return "reanchor-nearest";
  case AnchorDeleteBehavior::DeleteConnected:
    return "delete-connected";
  case AnchorDeleteBehavior::ReplaceWithGap:
    return "replace-with-gap";
  case AnchorDeleteBehavior::KeepAbsolute:
    return "keep-absolute";
  }
  return "keep-absolute";
}

AnchorDeleteBehavior anchorDeleteBehaviorFromName(const std::string &name) {
  if (name == "reanchor-nearest") {
    return AnchorDeleteBehavior::ReanchorNearest;
  }
  if (name == "delete-connected") {
    return AnchorDeleteBehavior::DeleteConnected;
  }
  if (name == "replace-with-gap") {
    return AnchorDeleteBehavior::ReplaceWithGap;
  }
  return AnchorDeleteBehavior::KeepAbsolute;
}

std::string connectionPlacementName(ClipConnectionPlacement placement) {
  return placement == ClipConnectionPlacement::BelowPrimary ? "below-primary" : "above-primary";
}

ClipConnectionPlacement connectionPlacementFromName(const std::string &name) {
  return name == "below-primary" ? ClipConnectionPlacement::BelowPrimary : ClipConnectionPlacement::AbovePrimary;
}

TrackType trackTypeForClip(ClipKind kind) {
  return kind == ClipKind::Audio ? TrackType::Audio : TrackType::Video;
}

struct AssetExportInfo {
  std::string ref;
  bool hasVideo = false;
  bool hasAudio = false;
};

struct LoadedAssetInfo {
  std::string path;
  bool hasVideo = false;
  bool hasAudio = false;
  bool hasExplicitVideo = false;
  bool hasExplicitAudio = false;
  tune::media::MediaKind inferredKind = tune::media::MediaKind::Unknown;
};

bool xmlFlag(const std::string &value, bool fallback = false) {
  if (value.empty()) {
    return fallback;
  }
  return value == "1" || value == "true" || value == "yes";
}

void mergeClipMediaFlags(AssetExportInfo &asset, const Clip &clip) {
  switch (clip.kind) {
  case ClipKind::Audio:
    asset.hasAudio = true;
    break;
  case ClipKind::Image:
  case ClipKind::Text:
  case ClipKind::Subtitle:
  case ClipKind::Adjustment:
    asset.hasVideo = true;
    break;
  case ClipKind::Gap:
    break;
  case ClipKind::Video:
    asset.hasVideo = true;
    asset.hasAudio = true;
    break;
  }

  if (clip.mediaPath.has_value()) {
    switch (tune::media::guessMediaKind(*clip.mediaPath)) {
    case tune::media::MediaKind::Video:
      asset.hasVideo = true;
      break;
    case tune::media::MediaKind::Audio:
      asset.hasAudio = true;
      break;
    case tune::media::MediaKind::Image:
      asset.hasVideo = true;
      break;
    case tune::media::MediaKind::Subtitle:
    case tune::media::MediaKind::Unknown:
      break;
    }
  }
}

std::string xmlEscape(const std::string &value) {
  std::string escaped;
  escaped.reserve(value.size());
  for (const char ch : value) {
    switch (ch) {
    case '&':
      escaped += "&amp;";
      break;
    case '<':
      escaped += "&lt;";
      break;
    case '>':
      escaped += "&gt;";
      break;
    case '"':
      escaped += "&quot;";
      break;
    case '\'':
      escaped += "&apos;";
      break;
    default:
      escaped += ch;
      break;
    }
  }
  return escaped;
}

std::string xmlUnescape(std::string value) {
  const std::pair<const char *, const char *> replacements[] = {
      {"&quot;", "\""}, {"&apos;", "'"}, {"&gt;", ">"}, {"&lt;", "<"}, {"&amp;", "&"}};
  for (const auto &[from, to] : replacements) {
    std::size_t pos = 0;
    while ((pos = value.find(from, pos)) != std::string::npos) {
      value.replace(pos, std::char_traits<char>::length(from), to);
      pos += std::char_traits<char>::length(to);
    }
  }
  return value;
}

bool isUnreservedUriChar(unsigned char ch) {
  return std::isalnum(ch) != 0 || ch == '-' || ch == '_' || ch == '.' || ch == '/' || ch == '~';
}

std::string fileUriFromPath(const std::string &path) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string uri = "file://";
  for (const unsigned char ch : path) {
    if (isUnreservedUriChar(ch)) {
      uri += static_cast<char>(ch);
    } else {
      uri += '%';
      uri += hex[ch >> 4U];
      uri += hex[ch & 0x0FU];
    }
  }
  return uri;
}

int hexValue(char ch) {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }
  if (ch >= 'a' && ch <= 'f') {
    return ch - 'a' + 10;
  }
  if (ch >= 'A' && ch <= 'F') {
    return ch - 'A' + 10;
  }
  return -1;
}

std::string pathFromFileUri(std::string uri) {
  constexpr const char *prefix = "file://";
  if (uri.rfind(prefix, 0) == 0) {
    uri.erase(0, std::char_traits<char>::length(prefix));
  }

  std::string path;
  for (std::size_t index = 0; index < uri.size(); ++index) {
    if (uri[index] == '%' && index + 2 < uri.size()) {
      const int high = hexValue(uri[index + 1]);
      const int low = hexValue(uri[index + 2]);
      if (high >= 0 && low >= 0) {
        path += static_cast<char>((high << 4) | low);
        index += 2;
        continue;
      }
    }
    path += uri[index];
  }
  return path;
}

std::string fcpxmlTime(std::int64_t frames, const FrameRate &rate) {
  if (frames == 0) {
    return "0s";
  }
  return std::to_string(frames * rate.denominator()) + "/" + std::to_string(rate.numerator()) + "s";
}

std::string scaleValue(double scalePercent) {
  std::ostringstream value;
  value << std::fixed << std::setprecision(3) << (scalePercent / 100.0);
  return value.str();
}

std::string doubleValue(double number, int precision = 3) {
  std::ostringstream value;
  value << std::fixed << std::setprecision(precision) << number;
  return value.str();
}

std::string fcpxmlColorValue(const std::string &hexColor, double opacityPercent) {
  int red = 255;
  int green = 255;
  int blue = 255;
  if (hexColor.size() == 7 && hexColor.front() == '#') {
    const int r1 = hexValue(hexColor[1]);
    const int r2 = hexValue(hexColor[2]);
    const int g1 = hexValue(hexColor[3]);
    const int g2 = hexValue(hexColor[4]);
    const int b1 = hexValue(hexColor[5]);
    const int b2 = hexValue(hexColor[6]);
    if (r1 >= 0 && r2 >= 0 && g1 >= 0 && g2 >= 0 && b1 >= 0 && b2 >= 0) {
      red = r1 * 16 + r2;
      green = g1 * 16 + g2;
      blue = b1 * 16 + b2;
    }
  }
  const double opacity = std::clamp(opacityPercent / 100.0, 0.0, 1.0);
  return doubleValue(static_cast<double>(red) / 255.0, 4) + " " +
         doubleValue(static_cast<double>(green) / 255.0, 4) + " " +
         doubleValue(static_cast<double>(blue) / 255.0, 4) + " " +
         doubleValue(opacity, 4);
}

std::string gainValue(double gainDb) {
  std::ostringstream value;
  value << std::fixed << std::setprecision(1) << std::clamp(gainDb, -60.0, 12.0);
  return value.str();
}

std::int64_t framesFromFcpxmlTime(const std::string &value, const FrameRate &rate, std::int64_t fallback = 0) {
  if (value.empty()) {
    return fallback;
  }

  std::string clean = value;
  if (!clean.empty() && clean.back() == 's') {
    clean.pop_back();
  }

  try {
    const auto slash = clean.find('/');
    if (slash == std::string::npos) {
      const auto seconds = std::stod(clean);
      return static_cast<std::int64_t>(std::llround(seconds * rate.asDouble()));
    }

    const auto numerator = std::stod(clean.substr(0, slash));
    const auto denominator = std::stod(clean.substr(slash + 1));
    if (denominator == 0.0) {
      return fallback;
    }
    const auto seconds = numerator / denominator;
    return static_cast<std::int64_t>(std::llround(seconds * rate.asDouble()));
  } catch (const std::exception &) {
    return fallback;
  }
}

std::string attrValue(const std::string &attrs, const std::string &name, const std::string &fallback = {}) {
  const std::regex pattern(name + R"REGEX(\s*=\s*"([^"]*)")REGEX");
  std::smatch match;
  if (std::regex_search(attrs, match, pattern)) {
    return xmlUnescape(match[1].str());
  }
  return fallback;
}

std::int32_t attrInt(const std::string &attrs, const std::string &name, std::int32_t fallback) {
  const auto value = attrValue(attrs, name);
  if (value.empty()) {
    return fallback;
  }
  try {
    return std::stoi(value);
  } catch (const std::exception &) {
    return fallback;
  }
}

double attrDouble(const std::string &attrs, const std::string &name, double fallback) {
  auto value = attrValue(attrs, name);
  if (value.empty()) {
    return fallback;
  }
  if (value.size() >= 2 && value.substr(value.size() - 2) == "dB") {
    value.resize(value.size() - 2);
  }
  try {
    return std::stod(value);
  } catch (const std::exception &) {
    return fallback;
  }
}

std::string firstTagAttrs(const std::string &text, const std::string &tag) {
  const std::regex pattern("<" + tag + R"(\b([^>]*)>)");
  std::smatch match;
  return std::regex_search(text, match, pattern) ? match[1].str() : std::string{};
}

std::vector<std::string> tagAttrsList(const std::string &text, const std::string &tag) {
  std::vector<std::string> attrs;
  const std::regex pattern("<" + tag + R"(\b([^>]*)/?>)");
  for (std::sregex_iterator it(text.begin(), text.end(), pattern), end; it != end; ++it) {
    attrs.push_back((*it)[1].str());
  }
  return attrs;
}

FrameRate frameRateFromFormatAttrs(const std::string &attrs) {
  const auto frameDuration = attrValue(attrs, "frameDuration");
  if (frameDuration.empty()) {
    return FrameRate(30, 1);
  }

  std::string clean = frameDuration;
  if (!clean.empty() && clean.back() == 's') {
    clean.pop_back();
  }
  const auto slash = clean.find('/');
  if (slash == std::string::npos) {
    return FrameRate(30, 1);
  }

  try {
    const auto numerator = std::stoi(clean.substr(0, slash));
    const auto denominator = std::stoi(clean.substr(slash + 1));
    if (numerator <= 0 || denominator <= 0) {
      return FrameRate(30, 1);
    }
    return FrameRate(denominator, numerator);
  } catch (const std::exception &) {
    return FrameRate(30, 1);
  }
}

std::string audioRateName(std::int32_t sampleRate) {
  if (sampleRate == 44100) {
    return "44.1k";
  }
  if (sampleRate == 96000) {
    return "96k";
  }
  return "48k";
}

int laneForTrackIndex(std::size_t index, TrackType type) {
  const auto lane = static_cast<int>(index) + 1;
  return type == TrackType::Audio ? -lane : lane;
}

std::string trackNameForLane(int lane, TrackType type) {
  const auto number = std::max(1, std::abs(lane));
  return std::string(type == TrackType::Audio ? "Audio " : "Video ") + std::to_string(number);
}

Track &trackForLane(Project &project, std::map<std::pair<TrackType, int>, std::string> &trackIds, TrackType type, int lane) {
  const auto key = std::make_pair(type, lane);
  const auto existing = trackIds.find(key);
  if (existing != trackIds.end()) {
    auto *track = project.timeline().findTrack(existing->second);
    if (track != nullptr) {
      return *track;
    }
  }

  auto &track = project.timeline().addTrack(type, trackNameForLane(lane, type));
  trackIds[key] = track.id;
  return track;
}

struct ParsedElement {
  std::string tag;
  std::string attrs;
  std::string body;
};

std::vector<ParsedElement> spineElements(const std::string &text) {
  std::vector<ParsedElement> elements;
  std::size_t cursor = 0;

  while (cursor < text.size()) {
    const auto assetPos = text.find("<asset-clip", cursor);
    const auto titlePos = text.find("<title", cursor);
    if (assetPos == std::string::npos && titlePos == std::string::npos) {
      break;
    }

    const bool titleNext = titlePos != std::string::npos && (assetPos == std::string::npos || titlePos < assetPos);
    const auto tag = titleNext ? std::string("title") : std::string("asset-clip");
    const auto start = titleNext ? titlePos : assetPos;
    const auto openEnd = text.find('>', start);
    if (openEnd == std::string::npos) {
      break;
    }

    const auto attrsStart = start + tag.size() + 1;
    auto attrs = text.substr(attrsStart, openEnd - attrsStart);
    if (!attrs.empty() && attrs.back() == '/') {
      attrs.pop_back();
    }

    ParsedElement element{tag, attrs, {}};
    if (openEnd > start && text[openEnd - 1] == '/') {
      cursor = openEnd + 1;
    } else {
      const auto closeTag = "</" + tag + ">";
      const auto closeStart = text.find(closeTag, openEnd + 1);
      if (closeStart == std::string::npos) {
        break;
      }
      element.body = text.substr(openEnd + 1, closeStart - openEnd - 1);
      cursor = closeStart + closeTag.size();
    }
    elements.push_back(std::move(element));
  }

  return elements;
}

std::vector<std::string> filterEffectIds(const std::string &body, const std::unordered_map<std::string, std::string> &effectNames) {
  std::vector<std::string> effectIds;
  const std::regex pattern(R"(<filter-video\b([^>]*)/?>)");
  for (std::sregex_iterator it(body.begin(), body.end(), pattern), end; it != end; ++it) {
    const auto attrs = (*it)[1].str();
    const auto ref = attrValue(attrs, "ref");
    const auto name = attrValue(attrs, "name");
    const auto mapped = effectNames.find(ref);
    if (mapped != effectNames.end()) {
      effectIds.push_back(mapped->second);
    } else if (!name.empty()) {
      effectIds.push_back(name);
    } else if (!ref.empty()) {
      effectIds.push_back(ref);
    }
  }
  return effectIds;
}

double scaleFromBody(const std::string &body) {
  const auto attrs = firstTagAttrs(body, "adjust-transform");
  const auto scale = attrValue(attrs, "scale");
  if (scale.empty()) {
    return 100.0;
  }
  std::istringstream input(scale);
  double xScale = 1.0;
  input >> xScale;
  return std::clamp(xScale * 100.0, 10.0, 800.0);
}

double firstNumber(const std::string &value, double fallback) {
  if (value.empty()) {
    return fallback;
  }
  std::istringstream input(value);
  double number = fallback;
  input >> number;
  return input.fail() ? fallback : number;
}

double secondNumber(const std::string &value, double fallback) {
  if (value.empty()) {
    return fallback;
  }
  std::istringstream input(value);
  double first = fallback;
  double second = fallback;
  input >> first >> second;
  return input.fail() ? fallback : second;
}

double metadataDouble(const std::string &body, const std::string &key, double fallback) {
  const std::regex pattern(R"(<md\b([^>]*)>)");
  for (std::sregex_iterator it(body.begin(), body.end(), pattern), end; it != end; ++it) {
    const auto attrs = (*it)[1].str();
    if (attrValue(attrs, "key") != key) {
      continue;
    }
    try {
      return std::stod(attrValue(attrs, "value"));
    } catch (const std::exception &) {
      return fallback;
    }
  }
  return fallback;
}

std::string metadataString(const std::string &body, const std::string &key, const std::string &fallback = {}) {
  const std::regex pattern(R"(<md\b([^>]*)>)");
  for (std::sregex_iterator it(body.begin(), body.end(), pattern), end; it != end; ++it) {
    const auto attrs = (*it)[1].str();
    if (attrValue(attrs, "key") == key) {
      return attrValue(attrs, "value", fallback);
    }
  }
  return fallback;
}

std::vector<std::string> metadataValues(const std::string &body, const std::string &key) {
  std::vector<std::string> values;
  const std::regex pattern(R"(<md\b([^>]*)>)");
  for (std::sregex_iterator it(body.begin(), body.end(), pattern), end; it != end; ++it) {
    const auto attrs = (*it)[1].str();
    if (attrValue(attrs, "key") == key) {
      values.push_back(attrValue(attrs, "value"));
    }
  }
  return values;
}

bool metadataBool(const std::string &body, const std::string &key, bool fallback) {
  const auto value = metadataString(body, key);
  if (value.empty()) {
    return fallback;
  }
  return value == "1" || value == "true" || value == "yes";
}

double audioGainFromBody(const std::string &body) {
  const auto volumeAttrs = firstTagAttrs(body, "adjust-volume");
  const auto fromVolume = attrDouble(volumeAttrs, "amount", std::numeric_limits<double>::quiet_NaN());
  if (!std::isnan(fromVolume)) {
    return std::clamp(fromVolume, -60.0, 12.0);
  }
  return std::clamp(metadataDouble(body, "com.tune.audioGainDb", 0.0), -60.0, 12.0);
}

std::string keyframeValue(const ClipKeyframe &keyframe) {
  return std::to_string(keyframe.frame) + ";" + keyframe.property + ";" +
         doubleValue(keyframe.value, 6) + ";" + keyframe.interpolation;
}

std::string speedSegmentValue(const ClipSpeedSegment &segment) {
  return std::to_string(segment.sourceStart.frame()) + ";" +
         std::to_string(segment.sourceDuration.frames()) + ";" +
         std::to_string(segment.timelineStart.frame()) + ";" +
         std::to_string(segment.timelineDuration.frames()) + ";" +
         doubleValue(segment.speedRatio, 6) + ";" +
         (segment.reverse ? "1" : "0") + ";" +
         segment.interpolation;
}

std::optional<ClipSpeedSegment> speedSegmentFromValue(const std::string &value) {
  std::vector<std::string> parts;
  std::size_t start = 0;
  while (start <= value.size()) {
    const auto end = value.find(';', start);
    parts.push_back(value.substr(start, end == std::string::npos ? std::string::npos : end - start));
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  if (parts.size() < 7) {
    return std::nullopt;
  }
  try {
    ClipSpeedSegment segment;
    segment.sourceStart = FrameTime(std::max<std::int64_t>(0, std::stoll(parts.at(0))));
    segment.sourceDuration = FrameDuration(std::max<std::int64_t>(1, std::stoll(parts.at(1))));
    segment.timelineStart = FrameTime(std::max<std::int64_t>(0, std::stoll(parts.at(2))));
    segment.timelineDuration = FrameDuration(std::max<std::int64_t>(1, std::stoll(parts.at(3))));
    segment.speedRatio = std::clamp(std::stod(parts.at(4)), 0.01, 100.0);
    segment.reverse = parts.at(5) == "1" || parts.at(5) == "true";
    segment.interpolation = parts.at(6).empty() ? "linear" : parts.at(6);
    return segment;
  } catch (const std::exception &) {
    return std::nullopt;
  }
}

std::optional<ClipKeyframe> keyframeFromValue(const std::string &value) {
  const auto first = value.find(';');
  const auto second = first == std::string::npos ? std::string::npos : value.find(';', first + 1);
  const auto third = second == std::string::npos ? std::string::npos : value.find(';', second + 1);
  if (first == std::string::npos || second == std::string::npos || third == std::string::npos) {
    return std::nullopt;
  }

  try {
    ClipKeyframe keyframe;
    keyframe.frame = std::max<std::int64_t>(0, std::stoll(value.substr(0, first)));
    keyframe.property = value.substr(first + 1, second - first - 1);
    keyframe.value = std::stod(value.substr(second + 1, third - second - 1));
    keyframe.interpolation = value.substr(third + 1);
    if (keyframe.property.empty()) {
      return std::nullopt;
    }
    if (keyframe.interpolation.empty()) {
      keyframe.interpolation = "linear";
    }
    return keyframe;
  } catch (const std::exception &) {
    return std::nullopt;
  }
}

void writeClipMetadata(std::ostream &out, const Clip &clip, const std::string &indent) {
  out << indent << "<metadata>\n";
  out << indent << "  <md key=\"com.tune.kind\" value=\"" << clipKindName(clip.kind) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.mediaAssetId\" value=\"" << xmlEscape(clip.mediaAssetId) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.sourceIn\" value=\"" << clip.sourceIn.frame() << "\"/>\n";
  out << indent << "  <md key=\"com.tune.sourceOut\" value=\"" << clip.sourceOut.frame() << "\"/>\n";
  out << indent << "  <md key=\"com.tune.sourceMediaDurationFrames\" value=\"" << clip.sourceMediaDurationFrames << "\"/>\n";
  out << indent << "  <md key=\"com.tune.enabled\" value=\"" << (clip.enabled ? "1" : "0") << "\"/>\n";
  out << indent << "  <md key=\"com.tune.videoEnabled\" value=\"" << (clip.videoEnabled ? "1" : "0") << "\"/>\n";
  out << indent << "  <md key=\"com.tune.audioEnabled\" value=\"" << (clip.audioEnabled ? "1" : "0") << "\"/>\n";
  out << indent << "  <md key=\"com.tune.positionX\" value=\"" << doubleValue(clip.positionX) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.positionY\" value=\"" << doubleValue(clip.positionY) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.scaleXPercent\" value=\"" << doubleValue(clip.scaleXPercent) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.scaleYPercent\" value=\"" << doubleValue(clip.scaleYPercent) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.rotationDegrees\" value=\"" << doubleValue(clip.rotationDegrees) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.anchorX\" value=\"" << doubleValue(clip.anchorX) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.anchorY\" value=\"" << doubleValue(clip.anchorY) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.cropLeftPercent\" value=\"" << doubleValue(clip.cropLeftPercent) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.cropRightPercent\" value=\"" << doubleValue(clip.cropRightPercent) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.cropTopPercent\" value=\"" << doubleValue(clip.cropTopPercent) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.cropBottomPercent\" value=\"" << doubleValue(clip.cropBottomPercent) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.opacityPercent\" value=\"" << doubleValue(clip.opacityPercent) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.blendMode\" value=\"" << xmlEscape(clip.blendMode) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.text.fontFamily\" value=\"" << xmlEscape(clip.textFontFamily) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.text.color\" value=\"" << xmlEscape(clip.textColor) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.text.borderColor\" value=\"" << xmlEscape(clip.textBorderColor) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.text.borderWidth\" value=\"" << doubleValue(clip.textBorderWidth) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.text.opacityPercent\" value=\"" << doubleValue(clip.textOpacityPercent) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.text.layout\" value=\"" << xmlEscape(clip.textLayout) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.playbackRate\" value=\"" << doubleValue(clip.playbackRate, 4) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.volumeDb\" value=\"" << gainValue(clip.volumeDb) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.pan\" value=\"" << doubleValue(clip.pan) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.reverse\" value=\"" << (clip.reverse ? "1" : "0") << "\"/>\n";
  out << indent << "  <md key=\"com.tune.audioGainDb\" value=\"" << gainValue(clip.audioGainDb) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.audioFadeInFrames\" value=\"" << clip.audioFadeInFrames << "\"/>\n";
  out << indent << "  <md key=\"com.tune.audioFadeOutFrames\" value=\"" << clip.audioFadeOutFrames << "\"/>\n";
  if (!clip.role.empty()) {
    out << indent << "  <md key=\"com.tune.role\" value=\"" << xmlEscape(clip.role) << "\"/>\n";
  }
  if (!clip.subrole.empty()) {
    out << indent << "  <md key=\"com.tune.subrole\" value=\"" << xmlEscape(clip.subrole) << "\"/>\n";
  }
  out << indent << "  <md key=\"com.tune.audioRole\" value=\"" << xmlEscape(clip.audioRole) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.videoRole\" value=\"" << xmlEscape(clip.videoRole) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.storylineId\" value=\"" << xmlEscape(clip.storylineId) << "\"/>\n";
  if (!clip.parentClipId.empty()) {
    out << indent << "  <md key=\"com.tune.parentClipId\" value=\"" << xmlEscape(clip.parentClipId) << "\"/>\n";
  }
  out << indent << "  <md key=\"com.tune.connectionPoint\" value=\"" << clip.connectionPoint.frame() << "\"/>\n";
  out << indent << "  <md key=\"com.tune.connectionPlacement\" value=\"" << connectionPlacementName(clip.connectionPlacement) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.locked\" value=\"" << (clip.locked ? "1" : "0") << "\"/>\n";
  out << indent << "  <md key=\"com.tune.offline\" value=\"" << (clip.offline ? "1" : "0") << "\"/>\n";
  out << indent << "  <md key=\"com.tune.color.exposure\" value=\"" << doubleValue(clip.colorCorrection.exposure) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.color.contrast\" value=\"" << doubleValue(clip.colorCorrection.contrast) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.color.saturation\" value=\"" << doubleValue(clip.colorCorrection.saturation) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.color.temperature\" value=\"" << doubleValue(clip.colorCorrection.temperature) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.color.tint\" value=\"" << doubleValue(clip.colorCorrection.tint) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.color.highlights\" value=\"" << doubleValue(clip.colorCorrection.highlights) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.color.midtones\" value=\"" << doubleValue(clip.colorCorrection.midtones) << "\"/>\n";
  out << indent << "  <md key=\"com.tune.color.shadows\" value=\"" << doubleValue(clip.colorCorrection.shadows) << "\"/>\n";
  if (!clip.colorCorrection.lutId.empty()) {
    out << indent << "  <md key=\"com.tune.color.lutId\" value=\"" << xmlEscape(clip.colorCorrection.lutId) << "\"/>\n";
  }
  for (const auto &keyframe : clip.keyframes) {
    out << indent << "  <md key=\"com.tune.keyframe\" value=\"" << xmlEscape(keyframeValue(keyframe)) << "\"/>\n";
  }
  for (const auto &segment : clip.speedSegments) {
    out << indent << "  <md key=\"com.tune.speedSegment\" value=\"" << xmlEscape(speedSegmentValue(segment)) << "\"/>\n";
  }
  out << indent << "</metadata>\n";
}

std::string markerValue(const TimelineMarker &marker) {
  return std::to_string(marker.frame) + ";" + (marker.chapter ? "1" : "0") + ";" + marker.name;
}

std::optional<TimelineMarker> markerFromValue(const std::string &value) {
  const auto first = value.find(';');
  const auto second = first == std::string::npos ? std::string::npos : value.find(';', first + 1);
  if (first == std::string::npos || second == std::string::npos) {
    return std::nullopt;
  }
  try {
    TimelineMarker marker;
    marker.frame = std::max<std::int64_t>(0, std::stoll(value.substr(0, first)));
    marker.chapter = value.substr(first + 1, second - first - 1) == "1";
    marker.name = value.substr(second + 1);
    if (marker.name.empty()) {
      marker.name = marker.chapter ? "Chapter" : "Marker";
    }
    return marker;
  } catch (const std::exception &) {
    return std::nullopt;
  }
}

std::string frameDurationName(const ProjectSettings &settings) {
  const auto fps = settings.frameRate.asDouble();
  if (std::abs(fps - 23.976) < 0.01) {
    return "23.98p";
  }
  if (std::abs(fps - std::round(fps)) < 0.01) {
    return std::to_string(static_cast<int>(std::round(fps))) + "p";
  }
  return doubleValue(fps, 2) + "p";
}

} // namespace

Project::Project(ProjectSettings settings)
    : settings_(std::move(settings)), timeline_(settings_.frameRate) {}

const ProjectSettings &Project::settings() const {
  return settings_;
}

ProjectSettings &Project::settings() {
  return settings_;
}

const Timeline &Project::timeline() const {
  return timeline_;
}

Timeline &Project::timeline() {
  return timeline_;
}

const std::vector<TimelineMarker> &Project::markers() const {
  return markers_;
}

std::vector<TimelineMarker> &Project::markers() {
  return markers_;
}

void Project::createDefaultTracks() {
  if (!timeline_.tracks().empty()) {
    return;
  }

  timeline_.addTrack(TrackType::Video, "Video 1");
  timeline_.addTrack(TrackType::Video, "Video 2");
  timeline_.addTrack(TrackType::Audio, "Audio 1");
  timeline_.addTrack(TrackType::Audio, "Audio 2");

  Storyline primary;
  primary.id = timeline_.metadata().primaryStorylineId;
  primary.name = "Primary Storyline";
  primary.type = StorylineType::Primary;
  primary.trackId = timeline_.tracks().front().id;
  timeline_.addStoryline(std::move(primary));
}

void Project::saveDraft(const std::filesystem::path &path) const {
  std::ofstream out(path);
  if (!out) {
    throw std::runtime_error("Cannot write FCPXML project: " + path.string());
  }

  const auto &rate = settings_.frameRate;
  const auto duration = std::max<std::int64_t>(timeline_.duration().frames(), 1);

  std::map<std::string, AssetExportInfo> assetRefs;
  std::map<std::string, std::string> effectRefs;
  int nextResource = 2;

  for (const auto &track : timeline_.tracks()) {
    for (const auto &clip : track.clips) {
      if (clip.mediaPath.has_value()) {
        auto &asset = assetRefs[*clip.mediaPath];
        if (asset.ref.empty()) {
          asset.ref = "r" + std::to_string(nextResource++);
        }
        mergeClipMediaFlags(asset, clip);
      }
      for (const auto &effectId : clip.effectIds) {
        if (effectRefs.find(effectId) == effectRefs.end()) {
          effectRefs[effectId] = "r" + std::to_string(nextResource++);
        }
      }
    }
  }

  out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
  out << "<!DOCTYPE fcpxml>\n";
  out << "<fcpxml version=\"1.10\">\n";
  out << "  <resources>\n";
  out << "    <format id=\"r1\" name=\"TuneVideoFormat\" frameDuration=\""
      << rate.denominator() << "/" << rate.numerator() << "s\" width=\""
      << settings_.width << "\" height=\"" << settings_.height
      << "\" colorSpace=\"1-1-1 (Rec. 709)\"/>\n";

  for (const auto &[mediaPath, asset] : assetRefs) {
    const std::filesystem::path fsPath(mediaPath);
    out << "    <asset id=\"" << asset.ref << "\" name=\"" << xmlEscape(fsPath.filename().string())
        << "\" src=\"" << xmlEscape(fileUriFromPath(mediaPath))
        << "\" start=\"0s\" duration=\"" << fcpxmlTime(duration, rate)
        << "\" hasVideo=\"" << (asset.hasVideo ? "1" : "0")
        << "\" hasAudio=\"" << (asset.hasAudio ? "1" : "0") << "\"/>\n";
  }

  for (const auto &[effectId, ref] : effectRefs) {
    out << "    <effect id=\"" << ref << "\" name=\"" << xmlEscape(effectId)
        << "\" uid=\"tune:effect:" << xmlEscape(effectId) << "\"/>\n";
  }

  out << "  </resources>\n";
  out << "  <library>\n";
  out << "    <event name=\"" << xmlEscape(settings_.eventName.empty() ? std::string("Media") : settings_.eventName) << "\">\n";
  out << "      <project name=\"" << xmlEscape(settings_.name) << "\">\n";
  out << "        <sequence format=\"r1\" duration=\"" << fcpxmlTime(duration, rate)
      << "\" tcStart=\"0s\" tcFormat=\"NDF\" audioLayout=\"stereo\" audioRate=\""
      << audioRateName(settings_.audioSampleRate) << "\">\n";
  out << "          <metadata>\n";
  out << "            <md key=\"com.tune.project.eventName\" value=\"" << xmlEscape(settings_.eventName) << "\"/>\n";
  out << "            <md key=\"com.tune.project.startingTimecode\" value=\"" << xmlEscape(settings_.startingTimecode) << "\"/>\n";
  out << "            <md key=\"com.tune.project.videoFormat\" value=\"" << xmlEscape(settings_.videoFormat) << "\"/>\n";
  out << "            <md key=\"com.tune.project.frameRateName\" value=\"" << xmlEscape(frameDurationName(settings_)) << "\"/>\n";
  out << "            <md key=\"com.tune.project.renderCodec\" value=\"" << xmlEscape(settings_.renderCodec) << "\"/>\n";
  out << "            <md key=\"com.tune.project.colorSpace\" value=\"" << xmlEscape(settings_.colorSpace) << "\"/>\n";
  out << "            <md key=\"com.tune.project.audioChannels\" value=\"" << xmlEscape(settings_.audioChannels) << "\"/>\n";
  out << "            <md key=\"com.tune.timeline.version\" value=\"" << timeline_.metadata().serializationVersion << "\"/>\n";
  out << "            <md key=\"com.tune.timeline.primaryStorylineId\" value=\"" << xmlEscape(timeline_.metadata().primaryStorylineId) << "\"/>\n";
  out << "            <md key=\"com.tune.timeline.anchorDeleteBehavior\" value=\""
      << anchorDeleteBehaviorName(timeline_.metadata().anchorDeleteBehavior) << "\"/>\n";
  for (const auto &marker : markers_) {
    out << "            <md key=\"com.tune.marker\" value=\"" << xmlEscape(markerValue(marker)) << "\"/>\n";
  }
  out << "          </metadata>\n";
  out << "          <spine>\n";

  for (std::size_t trackIndex = 0; trackIndex < timeline_.tracks().size(); ++trackIndex) {
    const auto &track = timeline_.tracks().at(trackIndex);
    const auto lane = laneForTrackIndex(trackIndex, track.type);
    for (const auto &clip : track.clips) {
      if (clip.kind == ClipKind::Text) {
        out << "            <title name=\"" << xmlEscape(clip.name)
            << "\" lane=\"" << lane
            << "\" offset=\"" << fcpxmlTime(clip.start.frame(), rate)
            << "\" duration=\"" << fcpxmlTime(clip.duration.frames(), rate)
            << "\" start=\"0s\">\n";
        out << "              <adjust-transform position=\"" << doubleValue(clip.positionX)
            << " " << doubleValue(clip.positionY) << "\" scale=\"" << scaleValue(clip.scalePercent)
            << " " << scaleValue(clip.scalePercent) << "\" rotation=\""
            << doubleValue(clip.rotationDegrees) << "\"/>\n";
        out << "              <text><text-style ref=\"ts1\">" << xmlEscape(clip.name)
            << "</text-style></text>\n";
        out << "              <text-style-def id=\"ts1\"><text-style font=\"" << xmlEscape(clip.textFontFamily)
            << "\" fontSize=\"" << doubleValue(clip.scalePercent)
            << "\" fontColor=\"" << fcpxmlColorValue(clip.textColor, clip.textOpacityPercent) << "\"";
        if (clip.textBorderWidth > 0.0) {
          out << " strokeColor=\"" << fcpxmlColorValue(clip.textBorderColor, clip.textOpacityPercent)
              << "\" strokeWidth=\"" << doubleValue(clip.textBorderWidth) << "\"";
        }
        out << "/></text-style-def>\n";
        writeClipMetadata(out, clip, "              ");
        for (const auto &effectId : clip.effectIds) {
          out << "              <filter-video ref=\"" << effectRefs.at(effectId)
              << "\" name=\"" << xmlEscape(effectId) << "\"/>\n";
        }
        out << "            </title>\n";
        continue;
      }

      out << "            <asset-clip name=\"" << xmlEscape(clip.name) << "\"";
      if (clip.mediaPath.has_value()) {
        out << " ref=\"" << assetRefs.at(*clip.mediaPath).ref << "\"";
      }
      out << " lane=\"" << lane
          << "\" offset=\"" << fcpxmlTime(clip.start.frame(), rate)
          << "\" duration=\"" << fcpxmlTime(clip.duration.frames(), rate)
          << "\" start=\"0s\" format=\"r1\" tcFormat=\"NDF\"";
      if (clip.kind == ClipKind::Audio) {
        out << " audioRole=\"" << xmlEscape(clip.audioRole.empty() ? std::string("Dialogue") : clip.audioRole) << "\"";
      }
      out << ">\n";
      out << "              <adjust-transform position=\"" << doubleValue(clip.positionX)
          << " " << doubleValue(clip.positionY) << "\" scale=\"" << scaleValue(clip.scalePercent)
          << " " << scaleValue(clip.scalePercent) << "\" rotation=\""
          << doubleValue(clip.rotationDegrees) << "\"/>\n";
      if (clip.cropLeftPercent > 0.0 || clip.cropRightPercent > 0.0 ||
          clip.cropTopPercent > 0.0 || clip.cropBottomPercent > 0.0) {
        out << "              <adjust-crop mode=\"trim\">\n";
        out << "                <trim-rect left=\"" << doubleValue(clip.cropLeftPercent)
            << "\" right=\"" << doubleValue(clip.cropRightPercent)
            << "\" top=\"" << doubleValue(clip.cropTopPercent)
            << "\" bottom=\"" << doubleValue(clip.cropBottomPercent) << "\"/>\n";
        out << "              </adjust-crop>\n";
      }
      if (clip.kind == ClipKind::Audio || clip.kind == ClipKind::Video) {
        out << "              <adjust-volume amount=\"" << gainValue(clip.audioGainDb) << "dB\"/>\n";
      }
      writeClipMetadata(out, clip, "              ");
      for (const auto &effectId : clip.effectIds) {
        out << "              <filter-video ref=\"" << effectRefs.at(effectId)
            << "\" name=\"" << xmlEscape(effectId) << "\"/>\n";
      }
      out << "            </asset-clip>\n";
    }
  }

  out << "          </spine>\n";
  out << "        </sequence>\n";
  out << "      </project>\n";
  out << "    </event>\n";
  out << "  </library>\n";
  out << "</fcpxml>\n";
}

Project Project::loadDraft(const std::filesystem::path &path) {
  std::ifstream input(path);
  if (!input) {
    throw std::runtime_error("Cannot open FCPXML project: " + path.string());
  }

  std::ostringstream buffer;
  buffer << input.rdbuf();
  const auto text = buffer.str();
  if (text.find("<fcpxml") == std::string::npos) {
    throw std::runtime_error("Unsupported project file. Expected .fcpxml");
  }

  ProjectSettings settings;
  settings.name = attrValue(firstTagAttrs(text, "project"), "name", path.stem().string());
  settings.eventName = attrValue(firstTagAttrs(text, "event"), "name", "Media");

  const auto formatAttrs = firstTagAttrs(text, "format");
  settings.width = attrInt(formatAttrs, "width", 1920);
  settings.height = attrInt(formatAttrs, "height", 1080);
  settings.frameRate = frameRateFromFormatAttrs(formatAttrs);

  const auto sequenceAttrs = firstTagAttrs(text, "sequence");
  const auto audioRate = attrValue(sequenceAttrs, "audioRate", "48k");
  settings.audioSampleRate = audioRate == "44.1k" ? 44100 : (audioRate == "96k" ? 96000 : 48000);

  for (const auto &attrs : tagAttrsList(text, "md")) {
    const auto key = attrValue(attrs, "key");
    const auto value = attrValue(attrs, "value");
    if (key == "com.tune.project.eventName") {
      settings.eventName = value.empty() ? settings.eventName : value;
    } else if (key == "com.tune.project.startingTimecode") {
      settings.startingTimecode = value.empty() ? settings.startingTimecode : value;
    } else if (key == "com.tune.project.videoFormat") {
      settings.videoFormat = value.empty() ? settings.videoFormat : value;
    } else if (key == "com.tune.project.renderCodec") {
      settings.renderCodec = value.empty() ? settings.renderCodec : value;
    } else if (key == "com.tune.project.colorSpace") {
      settings.colorSpace = value.empty() ? settings.colorSpace : value;
    } else if (key == "com.tune.project.audioChannels") {
      settings.audioChannels = value.empty() ? settings.audioChannels : value;
    }
  }

  std::unordered_map<std::string, LoadedAssetInfo> assets;
  for (const auto &attrs : tagAttrsList(text, "asset")) {
    const auto id = attrValue(attrs, "id");
    const auto src = attrValue(attrs, "src");
    if (!id.empty() && !src.empty()) {
      LoadedAssetInfo asset;
      asset.path = pathFromFileUri(src);
      asset.inferredKind = tune::media::guessMediaKind(asset.path);
      const auto hasVideo = attrValue(attrs, "hasVideo");
      const auto hasAudio = attrValue(attrs, "hasAudio");
      asset.hasExplicitVideo = !hasVideo.empty();
      asset.hasExplicitAudio = !hasAudio.empty();
      asset.hasVideo = xmlFlag(hasVideo);
      asset.hasAudio = xmlFlag(hasAudio);
      if (!asset.hasExplicitVideo &&
          (asset.inferredKind == tune::media::MediaKind::Video ||
           asset.inferredKind == tune::media::MediaKind::Image)) {
        asset.hasVideo = true;
      }
      if (!asset.hasExplicitAudio && asset.inferredKind == tune::media::MediaKind::Audio) {
        asset.hasAudio = true;
      }
      assets[id] = std::move(asset);
    }
  }

  std::unordered_map<std::string, std::string> effectNames;
  for (const auto &attrs : tagAttrsList(text, "effect")) {
    const auto id = attrValue(attrs, "id");
    const auto name = attrValue(attrs, "name");
    if (!id.empty()) {
      effectNames[id] = name.empty() ? id : name;
    }
  }

  Project project(settings);
  for (const auto &attrs : tagAttrsList(text, "md")) {
    const auto key = attrValue(attrs, "key");
    const auto value = attrValue(attrs, "value");
    if (key == "com.tune.marker") {
      if (auto marker = markerFromValue(value)) {
        project.markers().push_back(*marker);
      }
    } else if (key == "com.tune.timeline.primaryStorylineId" && !value.empty()) {
      project.timeline().metadata().primaryStorylineId = value;
    } else if (key == "com.tune.timeline.anchorDeleteBehavior") {
      project.timeline().metadata().anchorDeleteBehavior = anchorDeleteBehaviorFromName(value);
    } else if (key == "com.tune.timeline.version") {
      try {
        project.timeline().metadata().serializationVersion = static_cast<std::uint32_t>(std::max(1, std::stoi(value)));
      } catch (const std::exception &) {
        project.timeline().metadata().serializationVersion = 1;
      }
    }
  }

  std::map<std::pair<TrackType, int>, std::string> trackIds;
  for (const auto &element : spineElements(text)) {
    Clip clip;
    clip.name = attrValue(element.attrs, "name", element.tag == "title" ? "Title" : "Clip");
    const auto savedKind = metadataString(element.body, "com.tune.kind");
    clip.kind = element.tag == "title" ? ClipKind::Text
                                        : clipKindFromName(savedKind.empty() ? std::string("video") : savedKind);
    clip.start = FrameTime(framesFromFcpxmlTime(attrValue(element.attrs, "offset"), settings.frameRate, 0));
    clip.duration = FrameDuration(std::max<std::int64_t>(
        1, framesFromFcpxmlTime(attrValue(element.attrs, "duration"), settings.frameRate, 1)));
    clip.mediaAssetId = metadataString(element.body, "com.tune.mediaAssetId");
    clip.sourceIn = FrameTime(std::max<std::int64_t>(0, static_cast<std::int64_t>(metadataDouble(element.body, "com.tune.sourceIn", 0.0))));
    clip.sourceOut = FrameTime(std::max<std::int64_t>(
        clip.sourceIn.frame() + 1,
        static_cast<std::int64_t>(metadataDouble(element.body, "com.tune.sourceOut", clip.sourceIn.frame() + clip.duration.frames()))));
    clip.sourceMediaDurationFrames = std::max<std::int64_t>(
        0, static_cast<std::int64_t>(metadataDouble(element.body, "com.tune.sourceMediaDurationFrames", 0.0)));
    const auto ref = attrValue(element.attrs, "ref");
    const auto asset = assets.find(ref);
    if (asset != assets.end()) {
      clip.mediaPath = asset->second.path;
    }

    if (element.tag == "asset-clip" && savedKind.empty() && asset != assets.end()) {
      if (asset->second.inferredKind == tune::media::MediaKind::Audio ||
          (asset->second.hasAudio && !asset->second.hasVideo)) {
        clip.kind = ClipKind::Audio;
      } else if (asset->second.inferredKind == tune::media::MediaKind::Image) {
        clip.kind = ClipKind::Image;
      } else if (asset->second.inferredKind == tune::media::MediaKind::Subtitle) {
        clip.kind = ClipKind::Subtitle;
      } else if (asset->second.hasVideo) {
        clip.kind = ClipKind::Video;
      }
    }

    clip.enabled = metadataBool(element.body, "com.tune.enabled", true);
    clip.videoEnabled = metadataBool(element.body, "com.tune.videoEnabled", clip.kind != ClipKind::Audio);
    clip.audioEnabled = metadataBool(element.body, "com.tune.audioEnabled", clip.kind == ClipKind::Audio || clip.kind == ClipKind::Video);

    clip.effectIds = filterEffectIds(element.body, effectNames);
    clip.scalePercent = scaleFromBody(element.body);
    clip.scaleXPercent = metadataDouble(element.body, "com.tune.scaleXPercent", clip.scalePercent);
    clip.scaleYPercent = metadataDouble(element.body, "com.tune.scaleYPercent", clip.scalePercent);
    clip.audioGainDb = audioGainFromBody(element.body);
    clip.volumeDb = metadataDouble(element.body, "com.tune.volumeDb", clip.audioGainDb);
    clip.pan = std::clamp(metadataDouble(element.body, "com.tune.pan", 0.0), -1.0, 1.0);
    const auto transformAttrs = firstTagAttrs(element.body, "adjust-transform");
    const auto position = attrValue(transformAttrs, "position");
    clip.positionX = metadataDouble(element.body, "com.tune.positionX", firstNumber(position, 0.0));
    clip.positionY = metadataDouble(element.body, "com.tune.positionY", secondNumber(position, 0.0));
    clip.rotationDegrees = metadataDouble(element.body, "com.tune.rotationDegrees", attrDouble(transformAttrs, "rotation", 0.0));
    clip.anchorX = metadataDouble(element.body, "com.tune.anchorX", 0.0);
    clip.anchorY = metadataDouble(element.body, "com.tune.anchorY", 0.0);
    const auto cropAttrs = firstTagAttrs(element.body, "trim-rect");
    clip.cropLeftPercent = metadataDouble(element.body, "com.tune.cropLeftPercent", attrDouble(cropAttrs, "left", 0.0));
    clip.cropRightPercent = metadataDouble(element.body, "com.tune.cropRightPercent", attrDouble(cropAttrs, "right", 0.0));
    clip.cropTopPercent = metadataDouble(element.body, "com.tune.cropTopPercent", attrDouble(cropAttrs, "top", 0.0));
    clip.cropBottomPercent = metadataDouble(element.body, "com.tune.cropBottomPercent", attrDouble(cropAttrs, "bottom", 0.0));
    clip.opacityPercent = std::clamp(metadataDouble(element.body, "com.tune.opacityPercent", 100.0), 0.0, 100.0);
    clip.blendMode = metadataString(element.body, "com.tune.blendMode", "normal");
    const auto textStyleAttrs = firstTagAttrs(element.body, "text-style");
    clip.textFontFamily = metadataString(element.body, "com.tune.text.fontFamily", attrValue(textStyleAttrs, "font", "Sans"));
    clip.textColor = metadataString(element.body, "com.tune.text.color", "#ffffff");
    clip.textBorderColor = metadataString(element.body, "com.tune.text.borderColor", "#000000");
    clip.textBorderWidth = std::clamp(metadataDouble(element.body, "com.tune.text.borderWidth", 0.0), 0.0, 24.0);
    clip.textOpacityPercent = std::clamp(metadataDouble(element.body, "com.tune.text.opacityPercent", 100.0), 0.0, 100.0);
    clip.textLayout = metadataString(element.body, "com.tune.text.layout", "straight");
    clip.playbackRate = std::clamp(metadataDouble(element.body, "com.tune.playbackRate", 1.0), 0.05, 16.0);
    clip.reverse = metadataBool(element.body, "com.tune.reverse", false);
    clip.audioFadeInFrames = static_cast<std::int64_t>(
        std::max(0.0, metadataDouble(element.body, "com.tune.audioFadeInFrames", 0.0)));
    clip.audioFadeOutFrames = static_cast<std::int64_t>(
        std::max(0.0, metadataDouble(element.body, "com.tune.audioFadeOutFrames", 0.0)));
    clip.role = metadataString(element.body, "com.tune.role");
    clip.subrole = metadataString(element.body, "com.tune.subrole");
    clip.audioRole = metadataString(element.body, "com.tune.audioRole", attrValue(element.attrs, "audioRole", "Dialogue"));
    clip.videoRole = metadataString(element.body, "com.tune.videoRole", clip.kind == ClipKind::Text ? "Titles" : "Video");
    clip.storylineId = metadataString(element.body, "com.tune.storylineId", project.timeline().metadata().primaryStorylineId);
    clip.parentClipId = metadataString(element.body, "com.tune.parentClipId");
    clip.connectionPoint = FrameTime(std::max<std::int64_t>(
        0, static_cast<std::int64_t>(metadataDouble(element.body, "com.tune.connectionPoint", 0.0))));
    clip.connectionPlacement = connectionPlacementFromName(metadataString(element.body, "com.tune.connectionPlacement", "above-primary"));
    clip.locked = metadataBool(element.body, "com.tune.locked", false);
    clip.offline = metadataBool(element.body, "com.tune.offline", clip.mediaPath.has_value() && !std::filesystem::exists(*clip.mediaPath));
    clip.colorCorrection.exposure = metadataDouble(element.body, "com.tune.color.exposure", 0.0);
    clip.colorCorrection.contrast = metadataDouble(element.body, "com.tune.color.contrast", 0.0);
    clip.colorCorrection.saturation = metadataDouble(element.body, "com.tune.color.saturation", 1.0);
    clip.colorCorrection.temperature = metadataDouble(element.body, "com.tune.color.temperature", 0.0);
    clip.colorCorrection.tint = metadataDouble(element.body, "com.tune.color.tint", 0.0);
    clip.colorCorrection.highlights = metadataDouble(element.body, "com.tune.color.highlights", 0.0);
    clip.colorCorrection.midtones = metadataDouble(element.body, "com.tune.color.midtones", 0.0);
    clip.colorCorrection.shadows = metadataDouble(element.body, "com.tune.color.shadows", 0.0);
    clip.colorCorrection.lutId = metadataString(element.body, "com.tune.color.lutId");
    for (const auto &value : metadataValues(element.body, "com.tune.keyframe")) {
      if (auto keyframe = keyframeFromValue(value)) {
        clip.keyframes.push_back(*keyframe);
      }
    }
    for (const auto &value : metadataValues(element.body, "com.tune.speedSegment")) {
      if (auto segment = speedSegmentFromValue(value)) {
        clip.speedSegments.push_back(*segment);
      }
    }
    const auto type = trackTypeForClip(clip.kind);
    const auto fallbackLane = type == TrackType::Audio ? -1 : 1;
    const auto lane = attrInt(element.attrs, "lane", fallbackLane);
    auto &track = trackForLane(project, trackIds, type, lane);
    project.timeline().addClip(track.id, std::move(clip));
  }

  if (project.timeline().tracks().empty()) {
    project.createDefaultTracks();
  }
  if (project.timeline().storylines().empty()) {
    Storyline primary;
    primary.id = project.timeline().metadata().primaryStorylineId;
    primary.name = "Primary Storyline";
    primary.type = StorylineType::Primary;
    for (const auto &track : project.timeline().tracks()) {
      if (track.type == TrackType::Video) {
        primary.trackId = track.id;
        break;
      }
    }
    project.timeline().addStoryline(std::move(primary));
  }

  return project;
}

} // namespace tune::core
