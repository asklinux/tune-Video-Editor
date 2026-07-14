#include "core/Timeline.hpp"

#include <algorithm>
#include <functional>
#include <stdexcept>
#include <sstream>

namespace tune::core {

Timeline::Timeline(FrameRate frameRate) : frameRate_(frameRate) {}

const FrameRate &Timeline::frameRate() const {
  return frameRate_;
}

const std::vector<Track> &Timeline::tracks() const {
  return tracks_;
}

std::vector<Track> &Timeline::tracks() {
  return tracks_;
}

const std::vector<Storyline> &Timeline::storylines() const {
  return storylines_;
}

std::vector<Storyline> &Timeline::storylines() {
  return storylines_;
}

const std::vector<Transition> &Timeline::transitions() const {
  return transitions_;
}

std::vector<Transition> &Timeline::transitions() {
  return transitions_;
}

const TimelineMetadata &Timeline::metadata() const {
  return metadata_;
}

TimelineMetadata &Timeline::metadata() {
  return metadata_;
}

Track &Timeline::addTrack(TrackType type, std::string name) {
  Track track;
  track.id = makeTrackId();
  track.name = std::move(name);
  track.type = type;
  tracks_.push_back(std::move(track));
  return tracks_.back();
}

Track &Timeline::insertTrack(std::size_t index, TrackType type, std::string name) {
  Track track;
  track.id = makeTrackId();
  track.name = std::move(name);
  track.type = type;

  const auto clampedIndex = std::min(index, tracks_.size());
  auto it = tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(clampedIndex), std::move(track));
  return *it;
}

bool Timeline::removeTrack(const std::string &trackId) {
  const auto oldSize = tracks_.size();
  tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(), [&](const Track &track) {
                  return track.id == trackId && !track.locked;
                }),
                tracks_.end());
  return oldSize != tracks_.size();
}

bool Timeline::moveTrack(const std::string &trackId, std::int64_t deltaRows) {
  if (deltaRows == 0 || tracks_.empty()) {
    return false;
  }

  auto it = std::find_if(tracks_.begin(), tracks_.end(), [&](const Track &track) {
    return track.id == trackId;
  });
  if (it == tracks_.end() || it->locked) {
    return false;
  }

  const auto oldIndex = static_cast<std::int64_t>(std::distance(tracks_.begin(), it));
  const auto maxIndex = static_cast<std::int64_t>(tracks_.size() - 1);
  const auto newIndex = std::clamp<std::int64_t>(oldIndex + deltaRows, 0, maxIndex);
  if (newIndex == oldIndex) {
    return false;
  }

  Track moved = std::move(*it);
  tracks_.erase(it);
  tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(newIndex), std::move(moved));
  return true;
}

Storyline &Timeline::addStoryline(Storyline storyline) {
  if (storyline.id.empty()) {
    storyline.id = makeStorylineId();
  }
  storylines_.push_back(std::move(storyline));
  return storylines_.back();
}

Transition &Timeline::addTransition(Transition transition) {
  if (transition.id.empty()) {
    transition.id = makeTransitionId();
  }
  transitions_.push_back(std::move(transition));
  return transitions_.back();
}

Clip &Timeline::addClip(const std::string &trackId, Clip clip) {
  return insertClip(trackId, std::move(clip), false);
}

Clip &Timeline::insertClip(const std::string &trackId, Clip clip, bool ripple) {
  auto *track = findTrack(trackId);
  if (track == nullptr) {
    throw std::invalid_argument("Cannot add clip to unknown track: " + trackId);
  }

  if (clip.duration.empty()) {
    throw std::invalid_argument("Clip duration must be greater than zero");
  }

  if (clip.id.empty()) {
    clip.id = makeClipId();
  }
  normalizeClipForTrack(clip, *track);

  if (ripple) {
    const auto insertedStart = clip.start.frame();
    const auto insertedDuration = clip.duration.frames();
    for (auto &existingClip : track->clips) {
      if (existingClip.start.frame() >= insertedStart) {
        existingClip.start = FrameTime(existingClip.start.frame() + insertedDuration);
      }
    }
  }

  track->clips.push_back(std::move(clip));
  return track->clips.back();
}

bool Timeline::removeClip(const std::string &trackId, const std::string &clipId) {
  auto *track = findTrack(trackId);
  if (track == nullptr || track->locked) {
    return false;
  }

  const auto oldSize = track->clips.size();
  track->clips.erase(std::remove_if(track->clips.begin(), track->clips.end(), [&](const Clip &clip) {
                       return clip.id == clipId && !clip.locked;
                     }),
                     track->clips.end());
  return oldSize != track->clips.size();
}

bool Timeline::splitClip(const std::string &trackId, const std::string &clipId, FrameTime splitAt) {
  auto *track = findTrack(trackId);
  if (track == nullptr || track->locked) {
    return false;
  }

  for (auto &clip : track->clips) {
    const auto start = clip.start.frame();
    const auto end = start + clip.duration.frames();
    if (clip.id != clipId || clip.locked || splitAt.frame() <= start || splitAt.frame() >= end) {
      continue;
    }

    const auto leftDuration = splitAt.frame() - start;
    const auto rightDuration = end - splitAt.frame();
    const auto oldSourceOut = clip.sourceOut.frame();
    const auto rightSourceIn = clip.sourceIn.frame() + leftDuration;
    clip.duration = FrameDuration(leftDuration);
    clip.sourceOut = FrameTime(std::max<std::int64_t>(clip.sourceIn.frame() + 1, rightSourceIn));

    Clip right = clip;
    right.id = makeClipId();
    right.name = clip.name + " B";
    right.start = splitAt;
    right.duration = FrameDuration(rightDuration);
    right.sourceIn = FrameTime(std::max<std::int64_t>(0, rightSourceIn));
    right.sourceOut = FrameTime(std::max<std::int64_t>(right.sourceIn.frame() + rightDuration, oldSourceOut));
    track->clips.push_back(std::move(right));
    return true;
  }

  return false;
}

bool Timeline::moveClip(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  const auto nextStart = clip->start.frame() + deltaFrames;
  if (nextStart < 0) {
    return false;
  }

  clip->start = FrameTime(nextStart);
  return true;
}

bool Timeline::trimClipStart(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  const auto nextStart = clip->start.frame() + deltaFrames;
  const auto nextDuration = clip->duration.frames() - deltaFrames;
  const auto nextSourceIn = clip->sourceIn.frame() + deltaFrames;
  if (nextStart < 0 || nextDuration < 1 || nextSourceIn < 0 || nextSourceIn >= clip->sourceOut.frame()) {
    return false;
  }

  clip->start = FrameTime(nextStart);
  clip->duration = FrameDuration(nextDuration);
  clip->sourceIn = FrameTime(nextSourceIn);
  return true;
}

bool Timeline::trimClipEnd(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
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

  clip->duration = FrameDuration(nextDuration);
  clip->sourceOut = FrameTime(nextSourceOut);
  return true;
}

Clip *Timeline::duplicateClip(const std::string &trackId, const std::string &clipId) {
  auto *track = findTrack(trackId);
  const auto *source = findClip(trackId, clipId);
  if (track == nullptr || source == nullptr || source->locked) {
    return nullptr;
  }

  Clip copy = *source;
  copy.id = makeClipId();
  copy.name = source->name + " Copy";
  copy.start = FrameTime(source->start.frame() + source->duration.frames());
  track->clips.push_back(std::move(copy));
  return &track->clips.back();
}

bool Timeline::addEffectToClip(const std::string &trackId, const std::string &clipId, std::string effectId) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->effectIds.push_back(std::move(effectId));
  return true;
}

bool Timeline::setClipScale(const std::string &trackId, const std::string &clipId, double scalePercent) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->scalePercent = std::clamp(scalePercent, 10.0, 800.0);
  return true;
}

bool Timeline::setClipPosition(const std::string &trackId, const std::string &clipId, double x, double y) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->positionX = std::clamp(x, -16384.0, 16384.0);
  clip->positionY = std::clamp(y, -16384.0, 16384.0);
  return true;
}

bool Timeline::setClipRotation(const std::string &trackId, const std::string &clipId, double rotationDegrees) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->rotationDegrees = std::clamp(rotationDegrees, -3600.0, 3600.0);
  return true;
}

bool Timeline::setClipCrop(const std::string &trackId,
                           const std::string &clipId,
                           double leftPercent,
                           double rightPercent,
                           double topPercent,
                           double bottomPercent) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->cropLeftPercent = std::clamp(leftPercent, 0.0, 100.0);
  clip->cropRightPercent = std::clamp(rightPercent, 0.0, 100.0);
  clip->cropTopPercent = std::clamp(topPercent, 0.0, 100.0);
  clip->cropBottomPercent = std::clamp(bottomPercent, 0.0, 100.0);
  return true;
}

bool Timeline::setClipOpacity(const std::string &trackId, const std::string &clipId, double opacityPercent) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->opacityPercent = std::clamp(opacityPercent, 0.0, 100.0);
  return true;
}

bool Timeline::setClipBlendMode(const std::string &trackId, const std::string &clipId, std::string blendMode) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  static const std::vector<std::string> supportedModes = {
      "normal", "multiply", "screen", "overlay", "darken", "lighten",
      "addition", "difference", "exclusion", "softlight", "hardlight"};
  if (std::find(supportedModes.begin(), supportedModes.end(), blendMode) == supportedModes.end()) {
    blendMode = "normal";
  }
  clip->blendMode = std::move(blendMode);
  return true;
}

bool Timeline::setClipColorCorrection(const std::string &trackId,
                                      const std::string &clipId,
                                      ClipColorCorrection correction) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  correction.exposure = std::clamp(correction.exposure, -5.0, 5.0);
  correction.contrast = std::clamp(correction.contrast, -100.0, 100.0);
  correction.saturation = std::clamp(correction.saturation, 0.0, 4.0);
  correction.temperature = std::clamp(correction.temperature, -100.0, 100.0);
  correction.tint = std::clamp(correction.tint, -100.0, 100.0);
  correction.highlights = std::clamp(correction.highlights, -100.0, 100.0);
  correction.midtones = std::clamp(correction.midtones, -100.0, 100.0);
  correction.shadows = std::clamp(correction.shadows, -100.0, 100.0);
  clip->colorCorrection = std::move(correction);
  return true;
}

bool Timeline::setClipTextStyle(const std::string &trackId,
                                const std::string &clipId,
                                std::string fontFamily,
                                std::string color,
                                std::string borderColor,
                                double borderWidth,
                                double opacityPercent,
                                std::string layout) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->textFontFamily = fontFamily.empty() ? "Sans" : std::move(fontFamily);
  clip->textColor = color.empty() ? "#ffffff" : std::move(color);
  clip->textBorderColor = borderColor.empty() ? "#000000" : std::move(borderColor);
  clip->textBorderWidth = std::clamp(borderWidth, 0.0, 24.0);
  clip->textOpacityPercent = std::clamp(opacityPercent, 0.0, 100.0);
  clip->textLayout = layout.empty() ? "straight" : std::move(layout);
  return true;
}

bool Timeline::setClipPlaybackRate(const std::string &trackId, const std::string &clipId, double rate) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->playbackRate = std::clamp(rate, 0.05, 16.0);
  return true;
}

bool Timeline::setClipReverse(const std::string &trackId, const std::string &clipId, bool reverse) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->reverse = reverse;
  return true;
}

bool Timeline::setClipAudioGain(const std::string &trackId, const std::string &clipId, double gainDb) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  clip->audioGainDb = std::clamp(gainDb, -60.0, 12.0);
  return true;
}

bool Timeline::setClipAudioFade(const std::string &trackId,
                                const std::string &clipId,
                                std::int64_t fadeInFrames,
                                std::int64_t fadeOutFrames) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked) {
    return false;
  }

  const auto maxFade = std::max<std::int64_t>(0, clip->duration.frames() / 2);
  clip->audioFadeInFrames = std::clamp<std::int64_t>(fadeInFrames, 0, maxFade);
  clip->audioFadeOutFrames = std::clamp<std::int64_t>(fadeOutFrames, 0, maxFade);
  return true;
}

bool Timeline::addClipKeyframe(const std::string &trackId, const std::string &clipId, ClipKeyframe keyframe) {
  auto *clip = findClip(trackId, clipId);
  if (clip == nullptr || clip->locked || keyframe.property.empty()) {
    return false;
  }

  keyframe.frame = std::clamp<std::int64_t>(keyframe.frame, 0, std::max<std::int64_t>(0, clip->duration.frames() - 1));
  clip->keyframes.push_back(std::move(keyframe));
  return true;
}

const Track *Timeline::findTrack(const std::string &trackId) const {
  const auto it = std::find_if(tracks_.begin(), tracks_.end(), [&](const Track &track) {
    return track.id == trackId;
  });
  return it == tracks_.end() ? nullptr : &(*it);
}

Track *Timeline::findTrack(const std::string &trackId) {
  auto it = std::find_if(tracks_.begin(), tracks_.end(), [&](const Track &track) {
    return track.id == trackId;
  });
  return it == tracks_.end() ? nullptr : &(*it);
}

const Storyline *Timeline::findStoryline(const std::string &storylineId) const {
  const auto it = std::find_if(storylines_.begin(), storylines_.end(), [&](const Storyline &storyline) {
    return storyline.id == storylineId;
  });
  return it == storylines_.end() ? nullptr : &(*it);
}

Storyline *Timeline::findStoryline(const std::string &storylineId) {
  auto it = std::find_if(storylines_.begin(), storylines_.end(), [&](const Storyline &storyline) {
    return storyline.id == storylineId;
  });
  return it == storylines_.end() ? nullptr : &(*it);
}

const Clip *Timeline::findClip(const std::string &trackId, const std::string &clipId) const {
  const auto *track = findTrack(trackId);
  if (track == nullptr) {
    return nullptr;
  }

  const auto it = std::find_if(track->clips.begin(), track->clips.end(), [&](const Clip &clip) {
    return clip.id == clipId;
  });
  return it == track->clips.end() ? nullptr : &(*it);
}

Clip *Timeline::findClip(const std::string &trackId, const std::string &clipId) {
  auto *track = findTrack(trackId);
  if (track == nullptr) {
    return nullptr;
  }

  auto it = std::find_if(track->clips.begin(), track->clips.end(), [&](const Clip &clip) {
    return clip.id == clipId;
  });
  return it == track->clips.end() ? nullptr : &(*it);
}

const Clip *Timeline::findClipById(const std::string &clipId) const {
  for (const auto &track : tracks_) {
    const auto it = std::find_if(track.clips.begin(), track.clips.end(), [&](const Clip &clip) {
      return clip.id == clipId;
    });
    if (it != track.clips.end()) {
      return &(*it);
    }
  }
  return nullptr;
}

Clip *Timeline::findClipById(const std::string &clipId) {
  for (auto &track : tracks_) {
    auto it = std::find_if(track.clips.begin(), track.clips.end(), [&](const Clip &clip) {
      return clip.id == clipId;
    });
    if (it != track.clips.end()) {
      return &(*it);
    }
  }
  return nullptr;
}

FrameDuration Timeline::duration() const {
  std::int64_t maxFrame = 0;
  for (const auto &track : tracks_) {
    for (const auto &clip : track.clips) {
      maxFrame = std::max(maxFrame, clip.start.frame() + clip.duration.frames());
    }
  }
  return FrameDuration(maxFrame);
}

std::string Timeline::makeTrackId() {
  return "track-" + std::to_string(nextTrackId_++);
}

std::string Timeline::makeClipId() {
  return "clip-" + std::to_string(nextClipId_++);
}

std::string Timeline::makeStorylineId() {
  return "storyline-" + std::to_string(nextStorylineId_++);
}

std::string Timeline::makeTransitionId() {
  return "transition-" + std::to_string(nextTransitionId_++);
}

void Timeline::normalizeClipForTrack(Clip &clip, const Track &track) const {
  if (clip.mediaAssetId.empty() && clip.mediaPath.has_value()) {
    std::ostringstream id;
    id << "asset-" << std::hex << std::hash<std::string>{}(*clip.mediaPath);
    clip.mediaAssetId = id.str();
  }
  if (clip.sourceOut.frame() <= clip.sourceIn.frame()) {
    clip.sourceOut = FrameTime(clip.sourceIn.frame() + clip.duration.frames());
  }
  if (clip.sourceMediaDurationFrames > 0 && clip.sourceOut.frame() > clip.sourceMediaDurationFrames) {
    clip.sourceOut = FrameTime(clip.sourceMediaDurationFrames);
  }
  if (clip.scaleXPercent == 100.0 && clip.scaleYPercent == 100.0 && clip.scalePercent != 100.0) {
    clip.scaleXPercent = clip.scalePercent;
    clip.scaleYPercent = clip.scalePercent;
  }
  if (clip.volumeDb == 0.0 && clip.audioGainDb != 0.0) {
    clip.volumeDb = clip.audioGainDb;
  }
  if (clip.audioGainDb == 0.0 && clip.volumeDb != 0.0) {
    clip.audioGainDb = clip.volumeDb;
  }
  if (track.type == TrackType::Audio) {
    clip.audioEnabled = true;
    clip.videoEnabled = false;
    if (clip.kind != ClipKind::Audio) {
      clip.kind = ClipKind::Audio;
    }
    if (clip.audioRole.empty()) {
      clip.audioRole = "Dialogue";
    }
  } else if (clip.kind != ClipKind::Audio) {
    clip.videoEnabled = true;
    if (clip.videoRole.empty()) {
      clip.videoRole = clip.kind == ClipKind::Text || clip.kind == ClipKind::Subtitle ? "Titles" : "Video";
    }
  }
  if (clip.storylineId.empty() && track.type == TrackType::Video) {
    clip.storylineId = metadata_.primaryStorylineId;
  }
}

} // namespace tune::core
