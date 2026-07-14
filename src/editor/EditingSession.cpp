#include "editor/EditingSession.hpp"

#include <algorithm>
#include <stdexcept>

namespace tune::editor {

EditingSession::EditingSession()
    : project_({.name = "Untitled"}),
      timelineController_(project_, timelineCommands_) {
  project_.createDefaultTracks();
}

tune::core::Project &EditingSession::project() {
  return project_;
}

const tune::core::Project &EditingSession::project() const {
  return project_;
}

const CommandRegistry &EditingSession::commands() const {
  return commands_;
}

CommandManager &EditingSession::timelineCommands() {
  return timelineCommands_;
}

TimelineController &EditingSession::timelineController() {
  return timelineController_;
}

const tune::effects::EffectCatalog &EditingSession::effects() const {
  return effects_;
}

void EditingSession::newProject(tune::core::ProjectSettings settings) {
  project_ = tune::core::Project(std::move(settings));
  project_.createDefaultTracks();
  timelineCommands_.clear();
}

void EditingSession::loadProject(const std::filesystem::path &path) {
  project_ = tune::core::Project::loadDraft(path);
  timelineCommands_.clear();
}

void EditingSession::saveProject(const std::filesystem::path &path) const {
  project_.saveDraft(path);
}

tune::core::Clip &EditingSession::appendMediaToFirstCompatibleTrack(const std::filesystem::path &path,
                                                                    tune::core::FrameDuration duration) {
  auto &track = firstCompatibleTrack(compatibleTrackType(path));
  const auto start = project_.timeline().duration();
  return insertMedia(track.id, path, tune::core::FrameTime(start.frames()), duration, false);
}

tune::core::Clip &EditingSession::insertMedia(const std::string &trackId,
                                              const std::filesystem::path &path,
                                              tune::core::FrameTime start,
                                              tune::core::FrameDuration duration,
                                              bool ripple) {
  const auto mediaKind = tune::media::guessMediaKind(path);
  tune::core::ClipKind clipKind = tune::core::ClipKind::Video;
  if (mediaKind == tune::media::MediaKind::Audio) {
    clipKind = tune::core::ClipKind::Audio;
  } else if (mediaKind == tune::media::MediaKind::Image) {
    clipKind = tune::core::ClipKind::Image;
  } else if (mediaKind == tune::media::MediaKind::Subtitle) {
    clipKind = tune::core::ClipKind::Subtitle;
  }
  if (const auto *track = project_.timeline().findTrack(trackId);
      track != nullptr && track->type == tune::core::TrackType::Audio) {
    clipKind = tune::core::ClipKind::Audio;
  }

  tune::core::Clip clip;
  clip.name = path.filename().string();
  clip.kind = clipKind;
  clip.start = start;
  clip.duration = duration;
  clip.sourceIn = tune::core::FrameTime(0);
  clip.sourceOut = tune::core::FrameTime(duration.frames());
  clip.mediaPath = path.string();
  const auto clipId = timelineController_.insertClip(trackId, std::move(clip), ripple);
  auto *created = project_.timeline().findClip(trackId, clipId);
  if (created == nullptr) {
    throw std::runtime_error("Failed to insert media into timeline");
  }
  return *created;
}

bool EditingSession::bladeClip(const std::string &trackId,
                               const std::string &clipId,
                               tune::core::FrameTime splitAt) {
  (void)trackId;
  return timelineController_.bladeClip(clipId, splitAt);
}

bool EditingSession::applyEffect(const std::string &trackId,
                                 const std::string &clipId,
                                 const std::string &effectId) {
  if (effects_.find(effectId) == nullptr) {
    return false;
  }
  (void)trackId;
  return timelineController_.applyEffect(clipId, effectId);
}

bool EditingSession::removeClip(const std::string &trackId, const std::string &clipId) {
  return timelineController_.removeClip(trackId, clipId);
}

bool EditingSession::rippleDeleteClip(const std::string &trackId, const std::string &clipId) {
  (void)trackId;
  return timelineController_.rippleDelete(clipId);
}

bool EditingSession::moveClip(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames) {
  return timelineController_.moveClipBy(trackId, clipId, deltaFrames);
}

bool EditingSession::trimClipStart(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames) {
  (void)trackId;
  return timelineController_.trimStart(clipId, deltaFrames);
}

bool EditingSession::trimClipEnd(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames) {
  (void)trackId;
  return timelineController_.trimEnd(clipId, deltaFrames);
}

std::string EditingSession::duplicateClip(const std::string &trackId, const std::string &clipId) {
  (void)trackId;
  return timelineController_.duplicateClip(clipId);
}

bool EditingSession::scaleClip(const std::string &trackId, const std::string &clipId, double scalePercent) {
  return project_.timeline().setClipScale(trackId, clipId, scalePercent);
}

bool EditingSession::setClipPosition(const std::string &trackId, const std::string &clipId, double x, double y) {
  return project_.timeline().setClipPosition(trackId, clipId, x, y);
}

bool EditingSession::setClipRotation(const std::string &trackId, const std::string &clipId, double rotationDegrees) {
  return project_.timeline().setClipRotation(trackId, clipId, rotationDegrees);
}

bool EditingSession::setClipCrop(const std::string &trackId,
                                 const std::string &clipId,
                                 double leftPercent,
                                 double rightPercent,
                                 double topPercent,
                                 double bottomPercent) {
  return project_.timeline().setClipCrop(trackId, clipId, leftPercent, rightPercent, topPercent, bottomPercent);
}

bool EditingSession::setClipOpacity(const std::string &trackId, const std::string &clipId, double opacityPercent) {
  return project_.timeline().setClipOpacity(trackId, clipId, opacityPercent);
}

bool EditingSession::setClipBlendMode(const std::string &trackId, const std::string &clipId, std::string blendMode) {
  return project_.timeline().setClipBlendMode(trackId, clipId, std::move(blendMode));
}

bool EditingSession::setClipColorCorrection(const std::string &trackId,
                                            const std::string &clipId,
                                            tune::core::ClipColorCorrection correction) {
  return project_.timeline().setClipColorCorrection(trackId, clipId, std::move(correction));
}

bool EditingSession::setClipTextStyle(const std::string &trackId,
                                      const std::string &clipId,
                                      std::string fontFamily,
                                      std::string color,
                                      std::string borderColor,
                                      double borderWidth,
                                      double opacityPercent,
                                      std::string layout) {
  return project_.timeline().setClipTextStyle(trackId,
                                              clipId,
                                              std::move(fontFamily),
                                              std::move(color),
                                              std::move(borderColor),
                                              borderWidth,
                                              opacityPercent,
                                              std::move(layout));
}

bool EditingSession::setClipPlaybackRate(const std::string &trackId, const std::string &clipId, double rate) {
  return project_.timeline().setClipPlaybackRate(trackId, clipId, rate);
}

bool EditingSession::setClipReverse(const std::string &trackId, const std::string &clipId, bool reverse) {
  return project_.timeline().setClipReverse(trackId, clipId, reverse);
}

bool EditingSession::setClipAudioGain(const std::string &trackId, const std::string &clipId, double gainDb) {
  return project_.timeline().setClipAudioGain(trackId, clipId, gainDb);
}

bool EditingSession::setClipAudioFade(const std::string &trackId,
                                      const std::string &clipId,
                                      std::int64_t fadeInFrames,
                                      std::int64_t fadeOutFrames) {
  return project_.timeline().setClipAudioFade(trackId, clipId, fadeInFrames, fadeOutFrames);
}

bool EditingSession::addClipKeyframe(const std::string &trackId,
                                     const std::string &clipId,
                                     tune::core::ClipKeyframe keyframe) {
  (void)trackId;
  return timelineController_.addKeyframe(clipId, std::move(keyframe));
}

bool EditingSession::undoTimelineCommand() {
  return timelineController_.undo();
}

bool EditingSession::redoTimelineCommand() {
  return timelineController_.redo();
}

tune::core::TrackType EditingSession::compatibleTrackType(const std::filesystem::path &path) const {
  return tune::media::guessMediaKind(path) == tune::media::MediaKind::Audio ? tune::core::TrackType::Audio
                                                                            : tune::core::TrackType::Video;
}

tune::core::Track &EditingSession::firstCompatibleTrack(tune::core::TrackType type) {
  for (auto &track : project_.timeline().tracks()) {
    if (track.type == type && !track.locked) {
      return track;
    }
  }

  return project_.timeline().addTrack(type, type == tune::core::TrackType::Video ? "Video" : "Audio");
}

} // namespace tune::editor
