#include "core/TimelineModel.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace tune::core {

namespace {

std::int64_t clipEnd(const Clip &clip) {
  return clip.start.frame() + clip.duration.frames();
}

bool rangesOverlap(const Clip &left, const Clip &right) {
  return left.start.frame() < clipEnd(right) && right.start.frame() < clipEnd(left);
}

bool isPrimaryClip(const Clip &clip, const Timeline &timeline) {
  return clip.storylineId.empty() || clip.storylineId == timeline.metadata().primaryStorylineId;
}

Track *firstCompatibleConnectedTrack(Timeline &timeline, ClipKind kind, ClipConnectionPlacement placement) {
  const auto type = kind == ClipKind::Audio ? TrackType::Audio : TrackType::Video;
  if (placement == ClipConnectionPlacement::AbovePrimary) {
    for (auto &track : timeline.tracks()) {
      if (track.type == type && !track.locked) {
        return &track;
      }
    }
  } else {
    for (auto it = timeline.tracks().rbegin(); it != timeline.tracks().rend(); ++it) {
      if (it->type == type && !it->locked) {
        return &(*it);
      }
    }
  }
  return &timeline.addTrack(type, type == TrackType::Audio ? "Audio Connected" : "Video Connected");
}

void shiftClip(Clip &clip, std::int64_t deltaFrames) {
  const auto nextStart = clip.start.frame() + deltaFrames;
  if (nextStart < 0) {
    throw std::invalid_argument("Timeline shift would move clip before frame zero");
  }
  clip.start = FrameTime(nextStart);
}

} // namespace

bool TimelineSelection::containsClip(const std::string &clipId) const {
  return std::find(clipIds.begin(), clipIds.end(), clipId) != clipIds.end();
}

void TimelineSelection::selectOnly(std::string clipId) {
  clipIds = {std::move(clipId)};
  markerIds.clear();
  range.reset();
}

void TimelineSelection::toggleClip(std::string clipId) {
  const auto it = std::find(clipIds.begin(), clipIds.end(), clipId);
  if (it == clipIds.end()) {
    clipIds.push_back(std::move(clipId));
  } else {
    clipIds.erase(it);
  }
}

void TimelineSelection::selectAllClips(const Timeline &timeline) {
  clipIds.clear();
  for (const auto &track : timeline.tracks()) {
    for (const auto &clip : track.clips) {
      clipIds.push_back(clip.id);
    }
  }
}

void TimelineSelection::clear() {
  clipIds.clear();
  markerIds.clear();
  range.reset();
}

TimelineModel::TimelineModel(Project &project) : project_(project) {
  ensurePrimaryStoryline();
}

Project &TimelineModel::project() {
  return project_;
}

const Project &TimelineModel::project() const {
  return project_;
}

Timeline &TimelineModel::timeline() {
  return project_.timeline();
}

const Timeline &TimelineModel::timeline() const {
  return project_.timeline();
}

Track *TimelineModel::primaryTrack() {
  ensurePrimaryStoryline();
  auto *storyline = timeline().findStoryline(timeline().metadata().primaryStorylineId);
  if (storyline != nullptr && !storyline->trackId.empty()) {
    if (auto *track = timeline().findTrack(storyline->trackId); track != nullptr) {
      return track;
    }
  }
  for (auto &track : timeline().tracks()) {
    if (track.type == TrackType::Video && !track.locked) {
      return &track;
    }
  }
  return &timeline().addTrack(TrackType::Video, "Video 1");
}

const Track *TimelineModel::primaryTrack() const {
  const auto &items = timeline().tracks();
  const auto *storyline = timeline().findStoryline(timeline().metadata().primaryStorylineId);
  if (storyline != nullptr && !storyline->trackId.empty()) {
    if (const auto *track = timeline().findTrack(storyline->trackId); track != nullptr) {
      return track;
    }
  }
  const auto it = std::find_if(items.begin(), items.end(), [](const Track &track) {
    return track.type == TrackType::Video && !track.locked;
  });
  return it == items.end() ? nullptr : &(*it);
}

Clip *TimelineModel::findClipById(const std::string &clipId) {
  return timeline().findClipById(clipId);
}

const Clip *TimelineModel::findClipById(const std::string &clipId) const {
  return timeline().findClipById(clipId);
}

Track *TimelineModel::findTrackContainingClip(const std::string &clipId) {
  for (auto &track : timeline().tracks()) {
    if (std::any_of(track.clips.begin(), track.clips.end(), [&](const Clip &clip) {
          return clip.id == clipId;
        })) {
      return &track;
    }
  }
  return nullptr;
}

const Track *TimelineModel::findTrackContainingClip(const std::string &clipId) const {
  for (const auto &track : timeline().tracks()) {
    if (std::any_of(track.clips.begin(), track.clips.end(), [&](const Clip &clip) {
          return clip.id == clipId;
        })) {
      return &track;
    }
  }
  return nullptr;
}

std::vector<TimelineValidationIssue> TimelineModel::validate() const {
  std::vector<TimelineValidationIssue> issues;
  std::set<std::string> ids;
  for (const auto &track : timeline().tracks()) {
    for (std::size_t index = 0; index < track.clips.size(); ++index) {
      const auto &clip = track.clips.at(index);
      if (!ids.insert(clip.id).second) {
        issues.push_back({TimelineIssueCode::DuplicateId, clip.id, "Duplicate clip ID"});
      }
      if (clip.duration.empty()) {
        issues.push_back({TimelineIssueCode::NegativeDuration, clip.id, "Clip duration must be positive"});
      }
      if (clip.sourceOut.frame() <= clip.sourceIn.frame()) {
        issues.push_back({TimelineIssueCode::InvalidSourceRange, clip.id, "Source out must be after source in"});
      }
      if (!clip.parentClipId.empty() && timeline().findClipById(clip.parentClipId) == nullptr) {
        issues.push_back({TimelineIssueCode::MissingParent, clip.id, "Connected clip parent does not exist"});
      }
      if (clip.connectionPoint.frame() > clip.start.frame() + clip.duration.frames()) {
        issues.push_back({TimelineIssueCode::BrokenConnectionPoint, clip.id, "Connection point is outside clip range"});
      }
      for (const auto &keyframe : clip.keyframes) {
        if (keyframe.frame < 0 || keyframe.frame >= clip.duration.frames()) {
          issues.push_back({TimelineIssueCode::KeyframeOutOfRange, clip.id, "Keyframe outside clip duration"});
        }
      }
      for (const auto &segment : clip.speedSegments) {
        if (segment.sourceDuration.empty() || segment.timelineDuration.empty() || segment.speedRatio <= 0.0) {
          issues.push_back({TimelineIssueCode::InvalidSpeedSegment, clip.id, "Invalid retime segment"});
        }
      }
      if (track.type == TrackType::Video && isPrimaryClip(clip, timeline())) {
        for (std::size_t otherIndex = index + 1; otherIndex < track.clips.size(); ++otherIndex) {
          const auto &other = track.clips.at(otherIndex);
          if (isPrimaryClip(other, timeline()) && rangesOverlap(clip, other)) {
            issues.push_back({TimelineIssueCode::InvalidOverlap, clip.id, "Primary storyline clips overlap"});
          }
        }
      }
    }
  }
  for (const auto &transition : timeline().transitions()) {
    if (transition.duration.empty() ||
        timeline().findClipById(transition.leftClipId) == nullptr ||
        timeline().findClipById(transition.rightClipId) == nullptr) {
      issues.push_back({TimelineIssueCode::InvalidTransition, transition.id, "Transition references invalid clips"});
    }
  }
  for (const auto &marker : project_.markers()) {
    if (marker.frame < 0 || marker.frame > timeline().duration().frames()) {
      issues.push_back({TimelineIssueCode::MarkerOutOfRange, marker.name, "Marker outside timeline duration"});
    }
  }
  return issues;
}

std::vector<std::string> TimelineModel::connectedClipIds(const std::string &anchorClipId) const {
  std::vector<std::string> result;
  for (const auto &track : timeline().tracks()) {
    for (const auto &clip : track.clips) {
      if (clip.parentClipId == anchorClipId) {
        result.push_back(clip.id);
      }
    }
  }
  return result;
}

std::string TimelineModel::nearestPrimaryClipId(FrameTime time, const std::string &excludedClipId) const {
  const auto *track = primaryTrack();
  if (track == nullptr) {
    return {};
  }
  std::string best;
  auto bestDistance = std::numeric_limits<std::int64_t>::max();
  for (const auto &clip : track->clips) {
    if (clip.id == excludedClipId || !isPrimaryClip(clip, timeline())) {
      continue;
    }
    const auto center = clip.start.frame() + clip.duration.frames() / 2;
    const auto distance = std::llabs(center - time.frame());
    if (distance < bestDistance) {
      bestDistance = distance;
      best = clip.id;
    }
  }
  return best;
}

void TimelineModel::ensurePrimaryStoryline() {
  if (timeline().findStoryline(timeline().metadata().primaryStorylineId) != nullptr) {
    return;
  }
  Storyline primary;
  primary.id = timeline().metadata().primaryStorylineId;
  primary.name = "Primary Storyline";
  primary.type = StorylineType::Primary;
  for (const auto &track : timeline().tracks()) {
    if (track.type == TrackType::Video) {
      primary.trackId = track.id;
      break;
    }
  }
  if (primary.trackId.empty()) {
    primary.trackId = timeline().addTrack(TrackType::Video, "Video 1").id;
  }
  timeline().addStoryline(std::move(primary));
}

void TimelineModel::sortTrack(Track &track) {
  std::stable_sort(track.clips.begin(), track.clips.end(), [](const Clip &left, const Clip &right) {
    return left.start.frame() < right.start.frame();
  });
}

ConnectedClipManager::ConnectedClipManager(TimelineModel &model) : model_(model) {}

Clip *ConnectedClipManager::connectClip(Clip clip,
                                        const std::string &anchorClipId,
                                        FrameTime connectionTime,
                                        ClipConnectionPlacement placement) {
  const auto *anchor = model_.findClipById(anchorClipId);
  if (anchor == nullptr || anchor->locked) {
    return nullptr;
  }
  clip.parentClipId = anchorClipId;
  clip.storylineId = "connected";
  clip.connectionPlacement = placement;
  clip.connectionPoint = FrameTime(std::max<std::int64_t>(0, connectionTime.frame() - anchor->start.frame()));
  clip.start = connectionTime;
  auto *track = firstCompatibleConnectedTrack(model_.timeline(), clip.kind, placement);
  return &model_.timeline().addClip(track->id, std::move(clip));
}

bool ConnectedClipManager::moveConnectionPoint(const std::string &clipId, FrameTime connectionPoint) {
  auto *clip = model_.findClipById(clipId);
  if (clip == nullptr || clip->locked || clip->parentClipId.empty()) {
    return false;
  }
  clip->connectionPoint = connectionPoint;
  return true;
}

void ConnectedClipManager::moveConnectedWithAnchor(const std::string &anchorClipId, std::int64_t deltaFrames) {
  for (auto &track : model_.timeline().tracks()) {
    for (auto &clip : track.clips) {
      if (clip.parentClipId == anchorClipId && !clip.locked) {
        shiftClip(clip, deltaFrames);
      }
    }
  }
}

void ConnectedClipManager::handleAnchorDeleted(const std::string &anchorClipId,
                                               FrameTime deletedStart,
                                               FrameDuration deletedDuration,
                                               AnchorDeleteBehavior behavior) {
  auto &timeline = model_.timeline();
  if (behavior == AnchorDeleteBehavior::DeleteConnected) {
    for (auto &track : timeline.tracks()) {
      track.clips.erase(std::remove_if(track.clips.begin(), track.clips.end(), [&](const Clip &clip) {
                         return clip.parentClipId == anchorClipId && !clip.locked;
                       }),
                       track.clips.end());
    }
    return;
  }

  if (behavior == AnchorDeleteBehavior::ReanchorNearest) {
    const auto nearest = model_.nearestPrimaryClipId(deletedStart, anchorClipId);
    for (auto &track : timeline.tracks()) {
      for (auto &clip : track.clips) {
        if (clip.parentClipId == anchorClipId && !clip.locked) {
          clip.parentClipId = nearest;
          clip.connectionPoint = FrameTime(nearest.empty() ? 0 : std::max<std::int64_t>(0, clip.start.frame() - deletedStart.frame()));
        }
      }
    }
    return;
  }

  if (behavior == AnchorDeleteBehavior::ReplaceWithGap) {
    auto *primary = model_.primaryTrack();
    if (primary != nullptr) {
      Clip gap;
      gap.name = "Gap";
      gap.kind = ClipKind::Gap;
      gap.start = deletedStart;
      gap.duration = deletedDuration;
      gap.storylineId = timeline.metadata().primaryStorylineId;
      auto &created = timeline.addClip(primary->id, std::move(gap));
      for (auto &track : timeline.tracks()) {
        for (auto &clip : track.clips) {
          if (clip.parentClipId == anchorClipId && !clip.locked) {
            clip.parentClipId = created.id;
          }
        }
      }
    }
    return;
  }

  for (auto &track : timeline.tracks()) {
    for (auto &clip : track.clips) {
      if (clip.parentClipId == anchorClipId && !clip.locked) {
        clip.parentClipId.clear();
      }
    }
  }
}

MagneticTimelineEngine::MagneticTimelineEngine(TimelineModel &model) : model_(model) {}

Clip *MagneticTimelineEngine::appendToPrimary(Clip clip) {
  auto *track = model_.primaryTrack();
  if (track == nullptr || track->locked || clip.duration.empty()) {
    return nullptr;
  }
  std::int64_t start = 0;
  for (const auto &existing : track->clips) {
    if (isPrimaryClip(existing, model_.timeline())) {
      start = std::max(start, clipEnd(existing));
    }
  }
  clip.start = FrameTime(start);
  clip.storylineId = model_.timeline().metadata().primaryStorylineId;
  auto &created = model_.timeline().addClip(track->id, std::move(clip));
  const auto createdId = created.id;
  model_.sortTrack(*track);
  return model_.timeline().findClip(track->id, createdId);
}

Clip *MagneticTimelineEngine::insertIntoPrimary(Clip clip, FrameTime insertAt) {
  auto *track = model_.primaryTrack();
  if (track == nullptr || track->locked || clip.duration.empty()) {
    return nullptr;
  }
  for (const auto &existing : track->clips) {
    if (isPrimaryClip(existing, model_.timeline()) &&
        insertAt.frame() > existing.start.frame() &&
        insertAt.frame() < clipEnd(existing)) {
      return nullptr;
    }
  }
  std::vector<std::string> shiftedAnchors;
  for (auto &existing : track->clips) {
    if (isPrimaryClip(existing, model_.timeline()) && existing.start.frame() >= insertAt.frame() && !existing.locked) {
      shiftedAnchors.push_back(existing.id);
      shiftClip(existing, clip.duration.frames());
    }
  }
  ConnectedClipManager connected(model_);
  for (const auto &anchorId : shiftedAnchors) {
    connected.moveConnectedWithAnchor(anchorId, clip.duration.frames());
  }
  clip.start = insertAt;
  clip.storylineId = model_.timeline().metadata().primaryStorylineId;
  auto &created = model_.timeline().addClip(track->id, std::move(clip));
  const auto createdId = created.id;
  model_.sortTrack(*track);
  return model_.timeline().findClip(track->id, createdId);
}

bool MagneticTimelineEngine::overwritePrimary(Clip clip, FrameTime at) {
  auto *track = model_.primaryTrack();
  if (track == nullptr || track->locked || clip.duration.empty()) {
    return false;
  }
  const auto end = at.frame() + clip.duration.frames();
  track->clips.erase(std::remove_if(track->clips.begin(), track->clips.end(), [&](const Clip &existing) {
                       return isPrimaryClip(existing, model_.timeline()) &&
                              !existing.locked &&
                              existing.start.frame() < end &&
                              clipEnd(existing) > at.frame();
                     }),
                     track->clips.end());
  clip.start = at;
  clip.storylineId = model_.timeline().metadata().primaryStorylineId;
  model_.timeline().addClip(track->id, std::move(clip));
  model_.sortTrack(*track);
  return true;
}

bool MagneticTimelineEngine::replacePrimary(const std::string &clipId, Clip replacement) {
  auto *track = model_.findTrackContainingClip(clipId);
  auto *source = model_.findClipById(clipId);
  if (track == nullptr || source == nullptr || source->locked) {
    return false;
  }
  replacement.start = source->start;
  replacement.duration = source->duration;
  replacement.storylineId = source->storylineId;
  const auto trackId = track->id;
  model_.timeline().removeClip(trackId, clipId);
  model_.timeline().addClip(trackId, std::move(replacement));
  model_.sortTrack(*model_.timeline().findTrack(trackId));
  return true;
}

bool MagneticTimelineEngine::rippleDelete(const std::string &clipId) {
  auto *track = model_.findTrackContainingClip(clipId);
  const auto *clip = model_.findClipById(clipId);
  if (track == nullptr || clip == nullptr || clip->locked) {
    return false;
  }
  const auto removedStart = clip->start;
  const auto removedDuration = clip->duration;
  const auto trackId = track->id;
  ConnectedClipManager connected(model_);
  connected.handleAnchorDeleted(clipId, removedStart, removedDuration, model_.timeline().metadata().anchorDeleteBehavior);
  if (!model_.timeline().removeClip(trackId, clipId)) {
    return false;
  }
  auto *updatedTrack = model_.timeline().findTrack(trackId);
  if (updatedTrack == nullptr) {
    return true;
  }
  std::vector<std::string> shiftedAnchors;
  for (auto &nextClip : updatedTrack->clips) {
    if (isPrimaryClip(nextClip, model_.timeline()) && nextClip.start.frame() > removedStart.frame() && !nextClip.locked) {
      shiftedAnchors.push_back(nextClip.id);
      shiftClip(nextClip, -removedDuration.frames());
    }
  }
  for (const auto &anchorId : shiftedAnchors) {
    connected.moveConnectedWithAnchor(anchorId, -removedDuration.frames());
  }
  model_.sortTrack(*updatedTrack);
  return true;
}

bool MagneticTimelineEngine::replaceWithGap(const std::string &clipId) {
  Clip gap;
  gap.name = "Gap";
  gap.kind = ClipKind::Gap;
  return replacePrimary(clipId, std::move(gap));
}

bool MagneticTimelineEngine::liftFromStoryline(const std::string &clipId) {
  auto *clip = model_.findClipById(clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }
  clip->storylineId = "connected";
  clip->parentClipId.clear();
  return true;
}

bool MagneticTimelineEngine::movePrimaryClip(const std::string &clipId, FrameTime newStart) {
  auto *track = model_.findTrackContainingClip(clipId);
  auto *clip = model_.findClipById(clipId);
  if (track == nullptr || clip == nullptr || clip->locked) {
    return false;
  }
  const auto delta = newStart.frame() - clip->start.frame();
  clip->start = newStart;
  ConnectedClipManager(model_).moveConnectedWithAnchor(clipId, delta);
  model_.sortTrack(*track);
  return model_.validate().empty();
}

Clip *MagneticTimelineEngine::duplicateClip(const std::string &clipId) {
  auto *track = model_.findTrackContainingClip(clipId);
  const auto *clip = model_.findClipById(clipId);
  if (track == nullptr || clip == nullptr || clip->locked) {
    return nullptr;
  }
  Clip copy = *clip;
  copy.id.clear();
  copy.name = clip->name + " Copy";
  copy.start = FrameTime(clipEnd(*clip));
  if (isPrimaryClip(*clip, model_.timeline())) {
    std::vector<std::string> shiftedAnchors;
    for (auto &candidate : track->clips) {
      if (candidate.id != clipId &&
          isPrimaryClip(candidate, model_.timeline()) &&
          candidate.start.frame() >= copy.start.frame() &&
          !candidate.locked) {
        shiftedAnchors.push_back(candidate.id);
        shiftClip(candidate, copy.duration.frames());
      }
    }
    ConnectedClipManager connected(model_);
    for (const auto &anchorId : shiftedAnchors) {
      connected.moveConnectedWithAnchor(anchorId, copy.duration.frames());
    }
  }
  auto &created = model_.timeline().addClip(track->id, std::move(copy));
  const auto createdId = created.id;
  model_.sortTrack(*track);
  return model_.timeline().findClip(track->id, createdId);
}

PrimaryStoryline::PrimaryStoryline(TimelineModel &model) : model_(model) {}

Clip *PrimaryStoryline::appendEdit(Clip clip) {
  return MagneticTimelineEngine(model_).appendToPrimary(std::move(clip));
}

Clip *PrimaryStoryline::insertEdit(Clip clip, FrameTime insertAt) {
  return MagneticTimelineEngine(model_).insertIntoPrimary(std::move(clip), insertAt);
}

bool PrimaryStoryline::overwriteEdit(Clip clip, FrameTime at) {
  return MagneticTimelineEngine(model_).overwritePrimary(std::move(clip), at);
}

bool PrimaryStoryline::replaceEdit(const std::string &clipId, Clip replacement) {
  return MagneticTimelineEngine(model_).replacePrimary(clipId, std::move(replacement));
}

Clip *PrimaryStoryline::connectEdit(Clip clip,
                                    const std::string &anchorClipId,
                                    FrameTime connectionTime,
                                    ClipConnectionPlacement placement) {
  return ConnectedClipManager(model_).connectClip(std::move(clip), anchorClipId, connectionTime, placement);
}

bool PrimaryStoryline::rippleDelete(const std::string &clipId) {
  return MagneticTimelineEngine(model_).rippleDelete(clipId);
}

bool PrimaryStoryline::liftFromStoryline(const std::string &clipId) {
  return MagneticTimelineEngine(model_).liftFromStoryline(clipId);
}

bool PrimaryStoryline::replaceWithGap(const std::string &clipId) {
  return MagneticTimelineEngine(model_).replaceWithGap(clipId);
}

bool PrimaryStoryline::moveClip(const std::string &clipId, FrameTime newStart) {
  return MagneticTimelineEngine(model_).movePrimaryClip(clipId, newStart);
}

Clip *PrimaryStoryline::duplicateClip(const std::string &clipId) {
  return MagneticTimelineEngine(model_).duplicateClip(clipId);
}

bool PrimaryStoryline::trimClipStart(const std::string &clipId, std::int64_t deltaFrames) {
  return TrimEngine(model_).rippleTrimStart(clipId, deltaFrames);
}

bool PrimaryStoryline::trimClipEnd(const std::string &clipId, std::int64_t deltaFrames) {
  return TrimEngine(model_).rippleTrimEnd(clipId, deltaFrames);
}

bool PrimaryStoryline::bladeClip(const std::string &clipId, FrameTime splitAt) {
  auto *track = model_.findTrackContainingClip(clipId);
  if (track == nullptr) {
    return false;
  }
  return model_.timeline().splitClip(track->id, clipId, splitAt);
}

TrimEngine::TrimEngine(TimelineModel &model) : model_(model) {}

bool TrimEngine::rippleTrimStart(const std::string &clipId, std::int64_t deltaFrames) {
  auto *track = model_.findTrackContainingClip(clipId);
  auto *clip = model_.findClipById(clipId);
  if (track == nullptr || clip == nullptr || clip->locked || deltaFrames == 0) {
    return false;
  }
  const auto oldDuration = clip->duration.frames();
  const auto nextDuration = oldDuration - deltaFrames;
  const auto nextSourceIn = clip->sourceIn.frame() + deltaFrames;
  if (nextDuration < 1 || nextSourceIn < 0 || nextSourceIn >= clip->sourceOut.frame()) {
    return false;
  }
  clip->duration = FrameDuration(nextDuration);
  clip->sourceIn = FrameTime(nextSourceIn);
  for (auto &candidate : track->clips) {
    if (candidate.id != clipId && candidate.start.frame() > clip->start.frame() && !candidate.locked) {
      shiftClip(candidate, -deltaFrames);
    }
  }
  model_.sortTrack(*track);
  return true;
}

bool TrimEngine::rippleTrimEnd(const std::string &clipId, std::int64_t deltaFrames) {
  auto *track = model_.findTrackContainingClip(clipId);
  auto *clip = model_.findClipById(clipId);
  if (track == nullptr || clip == nullptr || clip->locked || deltaFrames == 0) {
    return false;
  }
  const auto nextDuration = clip->duration.frames() + deltaFrames;
  const auto nextSourceOut = clip->sourceOut.frame() + deltaFrames;
  if (nextDuration < 1 || nextSourceOut <= clip->sourceIn.frame()) {
    return false;
  }
  if (clip->sourceMediaDurationFrames > 0 && nextSourceOut > clip->sourceMediaDurationFrames) {
    return false;
  }
  const auto oldEnd = clipEnd(*clip);
  clip->duration = FrameDuration(nextDuration);
  clip->sourceOut = FrameTime(nextSourceOut);
  for (auto &candidate : track->clips) {
    if (candidate.id != clipId && candidate.start.frame() >= oldEnd && !candidate.locked) {
      shiftClip(candidate, deltaFrames);
    }
  }
  model_.sortTrack(*track);
  return true;
}

bool TrimEngine::rollEdit(const std::string &leftClipId, const std::string &rightClipId, std::int64_t deltaFrames) {
  auto *left = model_.findClipById(leftClipId);
  auto *right = model_.findClipById(rightClipId);
  if (left == nullptr || right == nullptr || left->locked || right->locked || deltaFrames == 0) {
    return false;
  }
  if (clipEnd(*left) != right->start.frame()) {
    return false;
  }
  const auto leftDuration = left->duration.frames() + deltaFrames;
  const auto rightDuration = right->duration.frames() - deltaFrames;
  if (leftDuration < 1 || rightDuration < 1) {
    return false;
  }
  left->duration = FrameDuration(leftDuration);
  left->sourceOut = FrameTime(left->sourceOut.frame() + deltaFrames);
  right->start = FrameTime(right->start.frame() + deltaFrames);
  right->duration = FrameDuration(rightDuration);
  right->sourceIn = FrameTime(std::max<std::int64_t>(0, right->sourceIn.frame() + deltaFrames));
  return true;
}

bool TrimEngine::slipEdit(const std::string &clipId, std::int64_t deltaFrames) {
  auto *clip = model_.findClipById(clipId);
  if (clip == nullptr || clip->locked || deltaFrames == 0) {
    return false;
  }
  const auto nextIn = clip->sourceIn.frame() + deltaFrames;
  const auto nextOut = clip->sourceOut.frame() + deltaFrames;
  if (nextIn < 0 || nextOut <= nextIn) {
    return false;
  }
  if (clip->sourceMediaDurationFrames > 0 && nextOut > clip->sourceMediaDurationFrames) {
    return false;
  }
  clip->sourceIn = FrameTime(nextIn);
  clip->sourceOut = FrameTime(nextOut);
  return true;
}

bool TrimEngine::slideEdit(const std::string &clipId, std::int64_t deltaFrames) {
  auto *track = model_.findTrackContainingClip(clipId);
  auto *clip = model_.findClipById(clipId);
  if (track == nullptr || clip == nullptr || clip->locked || deltaFrames == 0) {
    return false;
  }
  model_.sortTrack(*track);
  auto it = std::find_if(track->clips.begin(), track->clips.end(), [&](const Clip &candidate) {
    return candidate.id == clipId;
  });
  if (it == track->clips.end() || it == track->clips.begin() || std::next(it) == track->clips.end()) {
    return false;
  }
  auto &previous = *std::prev(it);
  auto &current = *it;
  auto &next = *std::next(it);
  const auto previousDuration = previous.duration.frames() + deltaFrames;
  const auto nextDuration = next.duration.frames() - deltaFrames;
  const auto currentStart = current.start.frame() + deltaFrames;
  if (previousDuration < 1 || nextDuration < 1 || currentStart < 0) {
    return false;
  }
  previous.duration = FrameDuration(previousDuration);
  current.start = FrameTime(currentStart);
  next.start = FrameTime(clipEnd(current));
  next.duration = FrameDuration(nextDuration);
  return true;
}

bool TrimEngine::trimStartToPlayhead(const std::string &clipId, FrameTime playhead) {
  const auto *clip = model_.findClipById(clipId);
  if (clip == nullptr || playhead.frame() <= clip->start.frame() || playhead.frame() >= clipEnd(*clip)) {
    return false;
  }
  return rippleTrimStart(clipId, playhead.frame() - clip->start.frame());
}

bool TrimEngine::trimEndToPlayhead(const std::string &clipId, FrameTime playhead) {
  const auto *clip = model_.findClipById(clipId);
  if (clip == nullptr || playhead.frame() <= clip->start.frame() || playhead.frame() >= clipEnd(*clip)) {
    return false;
  }
  return rippleTrimEnd(clipId, playhead.frame() - clipEnd(*clip));
}

CompoundClipEngine::CompoundClipEngine(TimelineModel &model) : model_(model) {}

bool CompoundClipEngine::canCreateCompound(const std::vector<std::string> &clipIds) const {
  if (clipIds.empty()) {
    return false;
  }
  for (const auto &clipId : clipIds) {
    const auto *clip = model_.findClipById(clipId);
    if (clip == nullptr || clip->locked || clip->kind == ClipKind::Gap) {
      return false;
    }
  }
  return true;
}

Clip *CompoundClipEngine::createCompoundClip(const std::vector<std::string> &clipIds, std::string name) {
  if (!canCreateCompound(clipIds)) {
    return nullptr;
  }
  auto *track = model_.findTrackContainingClip(clipIds.front());
  if (track == nullptr) {
    return nullptr;
  }
  auto start = std::numeric_limits<std::int64_t>::max();
  std::int64_t end = 0;
  for (const auto &clipId : clipIds) {
    const auto *clip = model_.findClipById(clipId);
    start = std::min(start, clip->start.frame());
    end = std::max(end, clipEnd(*clip));
  }
  Storyline nested;
  nested.name = name.empty() ? "Compound Clip" : name;
  nested.type = StorylineType::Compound;
  nested.trackId = track->id;
  nested.start = FrameTime(start);
  nested.duration = FrameDuration(end - start);
  nested.clipIds = clipIds;
  auto &storyline = model_.timeline().addStoryline(std::move(nested));
  Clip compound;
  compound.name = storyline.name;
  compound.kind = ClipKind::Adjustment;
  compound.start = FrameTime(start);
  compound.duration = storyline.duration;
  compound.storylineId = storyline.id;
  for (const auto &clipId : clipIds) {
    model_.timeline().removeClip(track->id, clipId);
  }
  auto &created = model_.timeline().addClip(track->id, std::move(compound));
  const auto createdId = created.id;
  model_.sortTrack(*track);
  return model_.timeline().findClip(track->id, createdId);
}

bool CompoundClipEngine::breakApartClipItems(const std::string &compoundClipId) {
  const auto *compound = model_.findClipById(compoundClipId);
  if (compound == nullptr || compound->locked) {
    return false;
  }
  auto *storyline = model_.timeline().findStoryline(compound->storylineId);
  return storyline != nullptr && storyline->type == StorylineType::Compound;
}

AuditionEngine::AuditionEngine(TimelineModel &model) : model_(model) {}

bool AuditionEngine::addCandidate(const std::string &auditionClipId, Clip candidate) {
  auto *clip = model_.findClipById(auditionClipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }
  candidate.start = clip->start;
  candidate.duration = clip->duration;
  clip->effectIds.push_back("audition:candidate:" + candidate.name);
  return true;
}

bool AuditionEngine::setActiveCandidate(const std::string &auditionClipId, std::size_t candidateIndex) {
  auto *clip = model_.findClipById(auditionClipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }
  clip->subrole = "audition-active-" + std::to_string(candidateIndex);
  return true;
}

bool AuditionEngine::finalizeAudition(const std::string &auditionClipId) {
  auto *clip = model_.findClipById(auditionClipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }
  clip->effectIds.erase(std::remove_if(clip->effectIds.begin(), clip->effectIds.end(), [](const std::string &effectId) {
                        return effectId.rfind("audition:", 0) == 0;
                      }),
                      clip->effectIds.end());
  return true;
}

MulticamEngine::MulticamEngine(TimelineModel &model) : model_(model) {}

bool MulticamEngine::assignVideoAngle(const std::string &clipId, std::string angleId) {
  auto *clip = model_.findClipById(clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }
  clip->videoRole = "Angle:" + std::move(angleId);
  return true;
}

bool MulticamEngine::assignAudioAngle(const std::string &clipId, std::string angleId) {
  auto *clip = model_.findClipById(clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }
  clip->audioRole = "Angle:" + std::move(angleId);
  return true;
}

bool MulticamEngine::flattenMulticamClip(const std::string &clipId) {
  auto *clip = model_.findClipById(clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }
  clip->effectIds.erase(std::remove(clip->effectIds.begin(), clip->effectIds.end(), "video.multicam"), clip->effectIds.end());
  return true;
}

} // namespace tune::core
