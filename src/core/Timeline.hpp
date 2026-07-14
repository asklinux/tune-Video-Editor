#pragma once

#include "core/Time.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tune::core {

enum class TrackType {
  Video,
  Audio
};

enum class ClipKind {
  Video,
  Audio,
  Image,
  Text,
  Subtitle,
  Gap,
  Adjustment
};

enum class StorylineType {
  Primary,
  Connected,
  Secondary,
  Compound
};

enum class AnchorDeleteBehavior {
  ReanchorNearest,
  DeleteConnected,
  ReplaceWithGap,
  KeepAbsolute
};

enum class ClipConnectionPlacement {
  AbovePrimary,
  BelowPrimary
};

enum class TransitionKind {
  Video,
  Audio,
  Plugin
};

struct ClipKeyframe {
  std::int64_t frame = 0;
  std::string property;
  double value = 0.0;
  std::string interpolation = "linear";
};

struct ClipColorCorrection {
  double exposure = 0.0;
  double contrast = 0.0;
  double saturation = 1.0;
  double temperature = 0.0;
  double tint = 0.0;
  double highlights = 0.0;
  double midtones = 0.0;
  double shadows = 0.0;
  std::string lutId;
};

struct ClipSpeedSegment {
  FrameTime sourceStart;
  FrameDuration sourceDuration;
  FrameTime timelineStart;
  FrameDuration timelineDuration;
  double speedRatio = 1.0;
  bool reverse = false;
  std::string interpolation = "linear";
};

struct Clip {
  std::string id;
  std::string mediaAssetId;
  std::string name;
  ClipKind kind = ClipKind::Video;
  FrameTime start;
  FrameDuration duration;
  FrameTime sourceIn;
  FrameTime sourceOut;
  std::int64_t sourceMediaDurationFrames = 0;
  std::optional<std::string> mediaPath;
  std::vector<std::string> effectIds;
  bool enabled = true;
  bool videoEnabled = true;
  bool audioEnabled = true;
  double scalePercent = 100.0;
  double scaleXPercent = 100.0;
  double scaleYPercent = 100.0;
  double positionX = 0.0;
  double positionY = 0.0;
  double rotationDegrees = 0.0;
  double anchorX = 0.0;
  double anchorY = 0.0;
  double cropLeftPercent = 0.0;
  double cropRightPercent = 0.0;
  double cropTopPercent = 0.0;
  double cropBottomPercent = 0.0;
  double opacityPercent = 100.0;
  std::string blendMode = "normal";
  std::string textFontFamily = "Sans";
  std::string textColor = "#ffffff";
  std::string textBorderColor = "#000000";
  double textBorderWidth = 0.0;
  double textOpacityPercent = 100.0;
  std::string textLayout = "straight";
  double playbackRate = 1.0;
  double volumeDb = 0.0;
  double pan = 0.0;
  double audioGainDb = 0.0;
  std::int64_t audioFadeInFrames = 0;
  std::int64_t audioFadeOutFrames = 0;
  bool reverse = false;
  bool locked = false;
  bool muted = false;
  bool offline = false;
  std::string role;
  std::string subrole;
  std::string audioRole = "Dialogue";
  std::string videoRole = "Video";
  std::string storylineId;
  std::string parentClipId;
  FrameTime connectionPoint;
  ClipConnectionPlacement connectionPlacement = ClipConnectionPlacement::AbovePrimary;
  ClipColorCorrection colorCorrection;
  std::vector<ClipSpeedSegment> speedSegments;
  std::vector<ClipKeyframe> keyframes;
};

struct Track {
  std::string id;
  std::string name;
  TrackType type = TrackType::Video;
  bool locked = false;
  bool muted = false;
  bool solo = false;
  std::vector<Clip> clips;
};

struct Storyline {
  std::string id;
  std::string name;
  StorylineType type = StorylineType::Primary;
  std::string trackId;
  std::string parentClipId;
  FrameTime start;
  FrameDuration duration;
  bool locked = false;
  std::vector<std::string> clipIds;
};

struct Transition {
  std::string id;
  std::string name;
  TransitionKind kind = TransitionKind::Video;
  std::string leftClipId;
  std::string rightClipId;
  FrameTime start;
  FrameDuration duration;
  std::string pluginId;
  bool enabled = true;
};

struct TimelineMetadata {
  std::string primaryStorylineId = "storyline-primary";
  AnchorDeleteBehavior anchorDeleteBehavior = AnchorDeleteBehavior::KeepAbsolute;
  std::uint32_t serializationVersion = 2;
};

class Timeline {
public:
  explicit Timeline(FrameRate frameRate = FrameRate(30, 1));

  [[nodiscard]] const FrameRate &frameRate() const;
  [[nodiscard]] const std::vector<Track> &tracks() const;
  [[nodiscard]] std::vector<Track> &tracks();
  [[nodiscard]] const std::vector<Storyline> &storylines() const;
  [[nodiscard]] std::vector<Storyline> &storylines();
  [[nodiscard]] const std::vector<Transition> &transitions() const;
  [[nodiscard]] std::vector<Transition> &transitions();
  [[nodiscard]] const TimelineMetadata &metadata() const;
  [[nodiscard]] TimelineMetadata &metadata();

  Track &addTrack(TrackType type, std::string name);
  Track &insertTrack(std::size_t index, TrackType type, std::string name);
  bool removeTrack(const std::string &trackId);
  bool moveTrack(const std::string &trackId, std::int64_t deltaRows);
  Storyline &addStoryline(Storyline storyline);
  Transition &addTransition(Transition transition);
  Clip &addClip(const std::string &trackId, Clip clip);
  Clip &insertClip(const std::string &trackId, Clip clip, bool ripple);
  bool removeClip(const std::string &trackId, const std::string &clipId);
  bool splitClip(const std::string &trackId, const std::string &clipId, FrameTime splitAt);
  bool moveClip(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames);
  bool trimClipStart(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames);
  bool trimClipEnd(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames);
  Clip *duplicateClip(const std::string &trackId, const std::string &clipId);
  bool addEffectToClip(const std::string &trackId, const std::string &clipId, std::string effectId);
  bool setClipScale(const std::string &trackId, const std::string &clipId, double scalePercent);
  bool setClipPosition(const std::string &trackId, const std::string &clipId, double x, double y);
  bool setClipRotation(const std::string &trackId, const std::string &clipId, double rotationDegrees);
  bool setClipCrop(const std::string &trackId,
                   const std::string &clipId,
	                   double leftPercent,
	                   double rightPercent,
	                   double topPercent,
	                   double bottomPercent);
  bool setClipOpacity(const std::string &trackId, const std::string &clipId, double opacityPercent);
  bool setClipBlendMode(const std::string &trackId, const std::string &clipId, std::string blendMode);
  bool setClipColorCorrection(const std::string &trackId,
                              const std::string &clipId,
                              ClipColorCorrection correction);
  bool setClipTextStyle(const std::string &trackId,
                        const std::string &clipId,
                        std::string fontFamily,
                        std::string color,
                        std::string borderColor,
                        double borderWidth,
                        double opacityPercent,
                        std::string layout);
  bool setClipPlaybackRate(const std::string &trackId, const std::string &clipId, double rate);
  bool setClipReverse(const std::string &trackId, const std::string &clipId, bool reverse);
  bool setClipAudioGain(const std::string &trackId, const std::string &clipId, double gainDb);
  bool setClipAudioFade(const std::string &trackId,
                        const std::string &clipId,
                        std::int64_t fadeInFrames,
                        std::int64_t fadeOutFrames);
  bool addClipKeyframe(const std::string &trackId, const std::string &clipId, ClipKeyframe keyframe);
  [[nodiscard]] const Track *findTrack(const std::string &trackId) const;
  [[nodiscard]] Track *findTrack(const std::string &trackId);
  [[nodiscard]] const Storyline *findStoryline(const std::string &storylineId) const;
  [[nodiscard]] Storyline *findStoryline(const std::string &storylineId);
  [[nodiscard]] const Clip *findClip(const std::string &trackId, const std::string &clipId) const;
  [[nodiscard]] Clip *findClip(const std::string &trackId, const std::string &clipId);
  [[nodiscard]] const Clip *findClipById(const std::string &clipId) const;
  [[nodiscard]] Clip *findClipById(const std::string &clipId);
  [[nodiscard]] FrameDuration duration() const;

private:
  FrameRate frameRate_;
  std::vector<Track> tracks_;
  std::vector<Storyline> storylines_;
  std::vector<Transition> transitions_;
  TimelineMetadata metadata_;
  std::uint64_t nextTrackId_ = 1;
  std::uint64_t nextClipId_ = 1;
  std::uint64_t nextStorylineId_ = 1;
  std::uint64_t nextTransitionId_ = 1;

  [[nodiscard]] std::string makeTrackId();
  [[nodiscard]] std::string makeClipId();
  [[nodiscard]] std::string makeStorylineId();
  [[nodiscard]] std::string makeTransitionId();
  void normalizeClipForTrack(Clip &clip, const Track &track) const;
};

} // namespace tune::core
