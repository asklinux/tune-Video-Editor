#include "editor/TimelineView.hpp"

#include <algorithm>
#include <cmath>

namespace tune::editor {

namespace {

std::int64_t clipEnd(const tune::core::Clip &clip) {
  return clip.start.frame() + clip.duration.frames();
}

bool intersectsViewport(const tune::core::Clip &clip, const TimelineViewport &viewport) {
  return clip.start.frame() < viewport.endFrame && clipEnd(clip) > viewport.startFrame;
}

bool containsPoint(const TimelineViewItem &item, double x, double y) {
  return x >= item.x && x <= item.x + item.width && y >= item.y && y <= item.y + item.height;
}

int hitPriority(TimelineViewItemKind kind) {
  switch (kind) {
  case TimelineViewItemKind::ConnectionPoint:
  case TimelineViewItemKind::Keyframe:
  case TimelineViewItemKind::Transition:
  case TimelineViewItemKind::LeftTrimHandle:
  case TimelineViewItemKind::RightTrimHandle:
    return 100;
  case TimelineViewItemKind::Playhead:
  case TimelineViewItemKind::Skimmer:
    return 90;
  case TimelineViewItemKind::AudioWaveform:
  case TimelineViewItemKind::VideoArea:
    return 80;
  case TimelineViewItemKind::ClipBody:
  case TimelineViewItemKind::Gap:
    return 70;
  case TimelineViewItemKind::Marker:
    return 65;
  case TimelineViewItemKind::TrackHeader:
    return 60;
  case TimelineViewItemKind::Storyline:
  case TimelineViewItemKind::Selection:
  case TimelineViewItemKind::ConnectionLine:
  case TimelineViewItemKind::EmptySpace:
    return 10;
  }
  return 0;
}

} // namespace

double TimelineView::frameToX(const TimelineViewport &viewport, std::int64_t frame) const {
  return viewport.labelWidth + (frame - viewport.startFrame) * viewport.pixelsPerFrame;
}

std::int64_t TimelineView::xToFrame(const TimelineViewport &viewport, double x) const {
  return std::max<std::int64_t>(
      0, viewport.startFrame + static_cast<std::int64_t>(std::floor((x - viewport.labelWidth) / viewport.pixelsPerFrame)));
}

std::vector<TimelineViewItem> TimelineView::buildScene(const tune::core::TimelineModel &model,
                                                       const TimelineViewport &viewport,
                                                       std::int64_t playheadFrame,
                                                       std::optional<std::int64_t> skimmerFrame,
                                                       const tune::core::TimelineSelection &selection) const {
  std::vector<TimelineViewItem> items;
  const auto &tracks = model.timeline().tracks();
  const int visibleTracks = std::max(0, std::min(viewport.visibleTrackCount, static_cast<int>(tracks.size()) - viewport.trackOffset));

  for (int visibleIndex = 0; visibleIndex < visibleTracks; ++visibleIndex) {
    const auto trackIndex = viewport.trackOffset + visibleIndex;
    const auto &track = tracks.at(static_cast<std::size_t>(trackIndex));
    const double trackY = viewport.rulerHeight + visibleIndex * viewport.trackHeight;
    items.push_back({TimelineViewItemKind::TrackHeader,
                     track.id,
                     {},
                     {},
                     0.0,
                     trackY,
                     static_cast<double>(viewport.labelWidth),
                     static_cast<double>(viewport.trackHeight),
                     viewport.startFrame,
                     viewport.endFrame});

    for (const auto &clip : track.clips) {
      if (!intersectsViewport(clip, viewport)) {
        continue;
      }
      const double x = frameToX(viewport, clip.start.frame());
      const double width = std::max(1.0, clip.duration.frames() * viewport.pixelsPerFrame);
      const double clipY = trackY + 6.0;
      const double clipH = std::max(1, viewport.trackHeight - 12);
      const auto bodyKind = clip.kind == tune::core::ClipKind::Gap ? TimelineViewItemKind::Gap : TimelineViewItemKind::ClipBody;
      items.push_back({bodyKind, track.id, clip.id, {}, x, clipY, width, clipH, clip.start.frame(), clipEnd(clip)});
      items.push_back({TimelineViewItemKind::LeftTrimHandle, track.id, clip.id, {}, x, clipY, 6.0, clipH, clip.start.frame(), clip.start.frame()});
      items.push_back({TimelineViewItemKind::RightTrimHandle,
                       track.id,
                       clip.id,
                       {},
                       x + width - 6.0,
                       clipY,
                       6.0,
                       clipH,
                       clipEnd(clip),
                       clipEnd(clip)});
      if (track.type == tune::core::TrackType::Audio || clip.kind == tune::core::ClipKind::Audio) {
        items.push_back({TimelineViewItemKind::AudioWaveform,
                         track.id,
                         clip.id,
                         {},
                         x,
                         clipY + clipH * 0.25,
                         width,
                         clipH * 0.5,
                         clip.start.frame(),
                         clipEnd(clip)});
      } else {
        items.push_back({TimelineViewItemKind::VideoArea, track.id, clip.id, {}, x, clipY, width, clipH * 0.7, clip.start.frame(), clipEnd(clip)});
      }
      if (!clip.parentClipId.empty()) {
        const double connectionX = frameToX(viewport, clip.start.frame() + clip.connectionPoint.frame());
        items.push_back({TimelineViewItemKind::ConnectionPoint,
                         track.id,
                         clip.id,
                         {},
                         connectionX - 4.0,
                         clipY,
                         8.0,
                         8.0,
                         clip.start.frame() + clip.connectionPoint.frame(),
                         clip.start.frame() + clip.connectionPoint.frame()});
        items.push_back({TimelineViewItemKind::ConnectionLine,
                         track.id,
                         clip.id,
                         {},
                         connectionX,
                         static_cast<double>(viewport.rulerHeight),
                         1.0,
                         trackY - viewport.rulerHeight,
                         clip.start.frame() + clip.connectionPoint.frame(),
                         clip.start.frame() + clip.connectionPoint.frame()});
      }
      for (const auto &keyframe : clip.keyframes) {
        const double keyX = frameToX(viewport, clip.start.frame() + keyframe.frame);
        items.push_back({TimelineViewItemKind::Keyframe,
                         track.id,
                         clip.id,
                         {},
                         keyX - 3.0,
                         clipY + 4.0,
                         6.0,
                         6.0,
                         clip.start.frame() + keyframe.frame,
                         clip.start.frame() + keyframe.frame});
      }
      if (selection.containsClip(clip.id)) {
        items.push_back({TimelineViewItemKind::Selection, track.id, clip.id, {}, x, clipY, width, clipH, clip.start.frame(), clipEnd(clip)});
      }
    }
  }

  for (const auto &marker : model.project().markers()) {
    if (marker.frame < viewport.startFrame || marker.frame > viewport.endFrame) {
      continue;
    }
    const double x = frameToX(viewport, marker.frame);
    items.push_back({TimelineViewItemKind::Marker,
                     {},
                     {},
                     marker.name,
                     x - 5.0,
                     0.0,
                     10.0,
                     static_cast<double>(viewport.rulerHeight),
                     marker.frame,
                     marker.frame});
  }

  const double playheadX = frameToX(viewport, playheadFrame);
  items.push_back({TimelineViewItemKind::Playhead,
                   {},
                   {},
                   {},
                   playheadX - 2.0,
                   0.0,
                   4.0,
                   static_cast<double>(viewport.rulerHeight + visibleTracks * viewport.trackHeight),
                   playheadFrame,
                   playheadFrame});

  if (skimmerFrame.has_value()) {
    const double skimmerX = frameToX(viewport, *skimmerFrame);
    items.push_back({TimelineViewItemKind::Skimmer,
                     {},
                     {},
                     {},
                     skimmerX - 1.0,
                     0.0,
                     2.0,
                     static_cast<double>(viewport.rulerHeight + visibleTracks * viewport.trackHeight),
                     *skimmerFrame,
                     *skimmerFrame});
  }

  return items;
}

TimelineHitResult TimelineView::hitTest(const std::vector<TimelineViewItem> &scene,
                                        const TimelineViewport &viewport,
                                        double x,
                                        double y) const {
  TimelineHitResult result;
  result.frame = xToFrame(viewport, x);
  result.trackIndex = y < viewport.rulerHeight ? -1 : viewport.trackOffset + static_cast<int>((y - viewport.rulerHeight) / viewport.trackHeight);

  const TimelineViewItem *best = nullptr;
  for (const auto &item : scene) {
    if (!containsPoint(item, x, y)) {
      continue;
    }
    if (best == nullptr || hitPriority(item.kind) >= hitPriority(best->kind)) {
      best = &item;
    }
  }
  if (best != nullptr) {
    result.kind = best->kind;
    result.trackId = best->trackId;
    result.clipId = best->clipId;
    result.markerId = best->markerId;
    result.frame = best->startFrame == best->endFrame ? best->startFrame : result.frame;
  }
  return result;
}

} // namespace tune::editor
