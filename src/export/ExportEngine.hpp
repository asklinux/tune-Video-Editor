#pragma once

#include "export/ExportPreset.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace tune::exporting {

enum class ExportSourceKind {
  Video,
  Audio,
  Image
};

struct ExportSource {
  std::filesystem::path path;
  ExportSourceKind kind = ExportSourceKind::Video;
  std::int64_t sourceInFrames = 0;
  std::int64_t durationFrames = 0;
  double frameRate = 30.0;
  bool hasVideo = true;
  bool hasAudio = true;
};

struct ExportTimelineClip {
  std::filesystem::path path;
  ExportSourceKind kind = ExportSourceKind::Video;
  std::string text;
  std::string textFontFamily = "Sans";
  std::string textColor = "#ffffff";
  std::string textBorderColor = "#000000";
  double textBorderWidth = 0.0;
  double textOpacityPercent = 100.0;
  std::string textLayout = "straight";
  std::int64_t timelineStartFrames = 0;
  std::int64_t durationFrames = 0;
  std::int64_t sourceInFrames = 0;
  double frameRate = 30.0;
  bool hasVideo = true;
  bool hasAudio = true;
  bool muted = false;
  int layer = 0;
  double scaleXPercent = 100.0;
  double scaleYPercent = 100.0;
  double positionX = 0.0;
  double positionY = 0.0;
  double rotationDegrees = 0.0;
  double cropLeftPercent = 0.0;
  double cropRightPercent = 0.0;
  double cropTopPercent = 0.0;
  double cropBottomPercent = 0.0;
  double opacityPercent = 100.0;
  std::string blendMode = "normal";
  double colorExposure = 0.0;
  double colorContrast = 0.0;
  double colorSaturation = 1.0;
  double colorTemperature = 0.0;
  double colorTint = 0.0;
  double colorHighlights = 0.0;
  double colorMidtones = 0.0;
  double colorShadows = 0.0;
  double audioGainDb = 0.0;
  std::int64_t audioFadeInFrames = 0;
  std::int64_t audioFadeOutFrames = 0;
};

struct ExportTimeline {
  std::vector<ExportTimelineClip> clips;
  std::int64_t durationFrames = 0;
  double frameRate = 30.0;
  std::int32_t width = 1920;
  std::int32_t height = 1080;
  std::int32_t audioSampleRate = 48000;
};

struct ExportJobSpec {
  ExportPreset preset;
  ExportSource source;
  ExportTimeline timeline;
  std::filesystem::path outputPath;
};

struct ExportCommand {
  std::vector<std::string> arguments;
  std::string engineId;
  std::string description;
};

class ExportEngine {
public:
  virtual ~ExportEngine() = default;

  [[nodiscard]] virtual std::string id() const = 0;
  [[nodiscard]] virtual bool canExport(const ExportJobSpec &job) const = 0;
  [[nodiscard]] virtual ExportCommand buildCommand(const ExportJobSpec &job) const = 0;
};

class FFmpegExportEngine final : public ExportEngine {
public:
  [[nodiscard]] std::string id() const override;
  [[nodiscard]] bool canExport(const ExportJobSpec &job) const override;
  [[nodiscard]] ExportCommand buildCommand(const ExportJobSpec &job) const override;
};

class MltExportEngine final : public ExportEngine {
public:
  [[nodiscard]] std::string id() const override;
  [[nodiscard]] bool canExport(const ExportJobSpec &job) const override;
  [[nodiscard]] ExportCommand buildCommand(const ExportJobSpec &job) const override;
};

[[nodiscard]] double exportDurationSeconds(const ExportSource &source);
[[nodiscard]] double exportDurationSeconds(const ExportTimeline &timeline);
[[nodiscard]] std::vector<std::unique_ptr<ExportEngine>> defaultExportEngines();

} // namespace tune::exporting
