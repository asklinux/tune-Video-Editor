#pragma once

#include "core/Project.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/TimelineController.hpp"
#include "effects/EffectCatalog.hpp"
#include "media/MediaTypes.hpp"

#include <filesystem>
#include <string>

namespace tune::editor {

class EditingSession {
public:
  EditingSession();

  [[nodiscard]] tune::core::Project &project();
  [[nodiscard]] const tune::core::Project &project() const;
  [[nodiscard]] const CommandRegistry &commands() const;
  [[nodiscard]] CommandManager &timelineCommands();
  [[nodiscard]] TimelineController &timelineController();
  [[nodiscard]] const tune::effects::EffectCatalog &effects() const;

  void newProject(tune::core::ProjectSettings settings);
  void loadProject(const std::filesystem::path &path);
  void saveProject(const std::filesystem::path &path) const;
  tune::core::Clip &appendMediaToFirstCompatibleTrack(const std::filesystem::path &path,
                                                      tune::core::FrameDuration duration);
  tune::core::Clip &insertMedia(const std::string &trackId,
                                const std::filesystem::path &path,
                                tune::core::FrameTime start,
                                tune::core::FrameDuration duration,
                                bool ripple);
  bool bladeClip(const std::string &trackId, const std::string &clipId, tune::core::FrameTime splitAt);
  bool applyEffect(const std::string &trackId, const std::string &clipId, const std::string &effectId);
  bool removeClip(const std::string &trackId, const std::string &clipId);
  bool rippleDeleteClip(const std::string &trackId, const std::string &clipId);
  bool moveClip(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames);
  bool trimClipStart(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames);
  bool trimClipEnd(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames);
  [[nodiscard]] std::string duplicateClip(const std::string &trackId, const std::string &clipId);
  bool scaleClip(const std::string &trackId, const std::string &clipId, double scalePercent);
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
                              tune::core::ClipColorCorrection correction);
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
  bool addClipKeyframe(const std::string &trackId, const std::string &clipId, tune::core::ClipKeyframe keyframe);
  bool undoTimelineCommand();
  bool redoTimelineCommand();

private:
  tune::core::Project project_;
  CommandRegistry commands_;
  CommandManager timelineCommands_;
  TimelineController timelineController_;
  tune::effects::EffectCatalog effects_;

  [[nodiscard]] tune::core::TrackType compatibleTrackType(const std::filesystem::path &path) const;
  [[nodiscard]] tune::core::Track &firstCompatibleTrack(tune::core::TrackType type);
};

} // namespace tune::editor
