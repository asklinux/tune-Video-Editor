#pragma once

#include "core/Timeline.hpp"

#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

namespace tune::core {

struct ProjectSettings {
  std::string name = "Untitled";
  std::string eventName = "Media";
  std::string startingTimecode = "00:00:00:00";
  FrameRate frameRate = FrameRate(30, 1);
  std::int32_t width = 1920;
  std::int32_t height = 1080;
  std::string videoFormat = "1080p HD";
  std::string renderCodec = "Apple ProRes 422";
  std::string colorSpace = "Standard - Rec. 709";
  std::string audioChannels = "Stereo";
  std::int32_t audioSampleRate = 48000;
};

struct TimelineMarker {
  std::int64_t frame = 0;
  std::string name;
  bool chapter = false;
};

class Project {
public:
  explicit Project(ProjectSettings settings = {});

  [[nodiscard]] const ProjectSettings &settings() const;
  [[nodiscard]] ProjectSettings &settings();
  [[nodiscard]] const Timeline &timeline() const;
  [[nodiscard]] Timeline &timeline();
  [[nodiscard]] const std::vector<TimelineMarker> &markers() const;
  [[nodiscard]] std::vector<TimelineMarker> &markers();

  void createDefaultTracks();
  void saveDraft(const std::filesystem::path &path) const;
  [[nodiscard]] static Project loadDraft(const std::filesystem::path &path);

private:
  ProjectSettings settings_;
  Timeline timeline_;
  std::vector<TimelineMarker> markers_;
};

} // namespace tune::core
