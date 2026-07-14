#pragma once

#include "core/Project.hpp"

#include <optional>
#include <string>
#include <vector>

namespace tune::core {

enum class TimelineIssueCode {
  InvalidOverlap,
  NegativeDuration,
  InvalidSourceRange,
  MissingParent,
  DuplicateId,
  BrokenConnectionPoint,
  InvalidTransition,
  InvalidSpeedSegment,
  KeyframeOutOfRange,
  MarkerOutOfRange
};

struct TimelineValidationIssue {
  TimelineIssueCode code = TimelineIssueCode::InvalidOverlap;
  std::string itemId;
  std::string message;
};

struct TimelineRange {
  FrameTime start;
  FrameDuration duration;
};

struct TimelineSelection {
  std::vector<std::string> clipIds;
  std::vector<std::string> markerIds;
  std::optional<TimelineRange> range;

  [[nodiscard]] bool containsClip(const std::string &clipId) const;
  void selectOnly(std::string clipId);
  void toggleClip(std::string clipId);
  void selectAllClips(const Timeline &timeline);
  void clear();
};

class TimelineModel {
public:
  explicit TimelineModel(Project &project);

  [[nodiscard]] Project &project();
  [[nodiscard]] const Project &project() const;
  [[nodiscard]] Timeline &timeline();
  [[nodiscard]] const Timeline &timeline() const;
  [[nodiscard]] Track *primaryTrack();
  [[nodiscard]] const Track *primaryTrack() const;
  [[nodiscard]] Clip *findClipById(const std::string &clipId);
  [[nodiscard]] const Clip *findClipById(const std::string &clipId) const;
  [[nodiscard]] Track *findTrackContainingClip(const std::string &clipId);
  [[nodiscard]] const Track *findTrackContainingClip(const std::string &clipId) const;
  [[nodiscard]] std::vector<TimelineValidationIssue> validate() const;
  [[nodiscard]] std::vector<std::string> connectedClipIds(const std::string &anchorClipId) const;
  [[nodiscard]] std::string nearestPrimaryClipId(FrameTime time, const std::string &excludedClipId = {}) const;

  void ensurePrimaryStoryline();
  void sortTrack(Track &track);

private:
  Project &project_;
};

class ConnectedClipManager {
public:
  explicit ConnectedClipManager(TimelineModel &model);

  [[nodiscard]] Clip *connectClip(Clip clip,
                                  const std::string &anchorClipId,
                                  FrameTime connectionTime,
                                  ClipConnectionPlacement placement);
  bool moveConnectionPoint(const std::string &clipId, FrameTime connectionPoint);
  void moveConnectedWithAnchor(const std::string &anchorClipId, std::int64_t deltaFrames);
  void handleAnchorDeleted(const std::string &anchorClipId,
                           FrameTime deletedStart,
                           FrameDuration deletedDuration,
                           AnchorDeleteBehavior behavior);

private:
  TimelineModel &model_;
};

class MagneticTimelineEngine {
public:
  explicit MagneticTimelineEngine(TimelineModel &model);

  [[nodiscard]] Clip *appendToPrimary(Clip clip);
  [[nodiscard]] Clip *insertIntoPrimary(Clip clip, FrameTime insertAt);
  bool overwritePrimary(Clip clip, FrameTime at);
  bool replacePrimary(const std::string &clipId, Clip replacement);
  bool rippleDelete(const std::string &clipId);
  bool replaceWithGap(const std::string &clipId);
  bool liftFromStoryline(const std::string &clipId);
  bool movePrimaryClip(const std::string &clipId, FrameTime newStart);
  [[nodiscard]] Clip *duplicateClip(const std::string &clipId);

private:
  TimelineModel &model_;
};

class PrimaryStoryline {
public:
  explicit PrimaryStoryline(TimelineModel &model);

  [[nodiscard]] Clip *appendEdit(Clip clip);
  [[nodiscard]] Clip *insertEdit(Clip clip, FrameTime insertAt);
  bool overwriteEdit(Clip clip, FrameTime at);
  bool replaceEdit(const std::string &clipId, Clip replacement);
  [[nodiscard]] Clip *connectEdit(Clip clip,
                                  const std::string &anchorClipId,
                                  FrameTime connectionTime,
                                  ClipConnectionPlacement placement);
  bool rippleDelete(const std::string &clipId);
  bool liftFromStoryline(const std::string &clipId);
  bool replaceWithGap(const std::string &clipId);
  bool moveClip(const std::string &clipId, FrameTime newStart);
  [[nodiscard]] Clip *duplicateClip(const std::string &clipId);
  bool trimClipStart(const std::string &clipId, std::int64_t deltaFrames);
  bool trimClipEnd(const std::string &clipId, std::int64_t deltaFrames);
  bool bladeClip(const std::string &clipId, FrameTime splitAt);

private:
  TimelineModel &model_;
};

class TrimEngine {
public:
  explicit TrimEngine(TimelineModel &model);

  bool rippleTrimStart(const std::string &clipId, std::int64_t deltaFrames);
  bool rippleTrimEnd(const std::string &clipId, std::int64_t deltaFrames);
  bool rollEdit(const std::string &leftClipId, const std::string &rightClipId, std::int64_t deltaFrames);
  bool slipEdit(const std::string &clipId, std::int64_t deltaFrames);
  bool slideEdit(const std::string &clipId, std::int64_t deltaFrames);
  bool trimStartToPlayhead(const std::string &clipId, FrameTime playhead);
  bool trimEndToPlayhead(const std::string &clipId, FrameTime playhead);

private:
  TimelineModel &model_;
};

class CompoundClipEngine {
public:
  explicit CompoundClipEngine(TimelineModel &model);

  [[nodiscard]] bool canCreateCompound(const std::vector<std::string> &clipIds) const;
  [[nodiscard]] Clip *createCompoundClip(const std::vector<std::string> &clipIds, std::string name);
  bool breakApartClipItems(const std::string &compoundClipId);

private:
  TimelineModel &model_;
};

class AuditionEngine {
public:
  explicit AuditionEngine(TimelineModel &model);

  bool addCandidate(const std::string &auditionClipId, Clip candidate);
  bool setActiveCandidate(const std::string &auditionClipId, std::size_t candidateIndex);
  bool finalizeAudition(const std::string &auditionClipId);

private:
  TimelineModel &model_;
};

class MulticamEngine {
public:
  explicit MulticamEngine(TimelineModel &model);

  bool assignVideoAngle(const std::string &clipId, std::string angleId);
  bool assignAudioAngle(const std::string &clipId, std::string angleId);
  bool flattenMulticamClip(const std::string &clipId);

private:
  TimelineModel &model_;
};

} // namespace tune::core
