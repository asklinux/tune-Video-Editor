#pragma once

#include "core/TimelineModel.hpp"

#include <optional>
#include <string>
#include <vector>

namespace tune::editor {

enum class TimelineViewItemKind {
  ClipBody,
  VideoArea,
  AudioWaveform,
  LeftTrimHandle,
  RightTrimHandle,
  Transition,
  Marker,
  Keyframe,
  ConnectionPoint,
  ConnectionLine,
  Gap,
  TrackHeader,
  Storyline,
  EmptySpace,
  Playhead,
  Skimmer,
  Selection
};

struct TimelineViewport {
  std::int64_t startFrame = 0;
  std::int64_t endFrame = 600;
  double pixelsPerFrame = 2.0;
  int trackOffset = 0;
  int visibleTrackCount = 8;
  int labelWidth = 168;
  int rulerHeight = 32;
  int trackHeight = 64;
};

struct TimelineViewItem {
  TimelineViewItemKind kind = TimelineViewItemKind::EmptySpace;
  std::string trackId;
  std::string clipId;
  std::string markerId;
  double x = 0.0;
  double y = 0.0;
  double width = 0.0;
  double height = 0.0;
  std::int64_t startFrame = 0;
  std::int64_t endFrame = 0;
};

struct TimelineHitResult {
  TimelineViewItemKind kind = TimelineViewItemKind::EmptySpace;
  std::string trackId;
  std::string clipId;
  std::string markerId;
  std::int64_t frame = 0;
  int trackIndex = -1;
};

class TimelineView {
public:
  [[nodiscard]] std::vector<TimelineViewItem> buildScene(const tune::core::TimelineModel &model,
                                                         const TimelineViewport &viewport,
                                                         std::int64_t playheadFrame,
                                                         std::optional<std::int64_t> skimmerFrame,
                                                         const tune::core::TimelineSelection &selection) const;

  [[nodiscard]] TimelineHitResult hitTest(const std::vector<TimelineViewItem> &scene,
                                          const TimelineViewport &viewport,
                                          double x,
                                          double y) const;

  [[nodiscard]] double frameToX(const TimelineViewport &viewport, std::int64_t frame) const;
  [[nodiscard]] std::int64_t xToFrame(const TimelineViewport &viewport, double x) const;
};

} // namespace tune::editor
