#pragma once

#include "core/TimelineModel.hpp"
#include "editor/CommandManager.hpp"

#include <functional>
#include <string>

namespace tune::editor {

class TimelineController {
public:
  TimelineController(tune::core::Project &project, CommandManager &commands);

  [[nodiscard]] tune::core::TimelineModel model();
  [[nodiscard]] const tune::core::Project &project() const;
  [[nodiscard]] tune::core::Project &project();

  [[nodiscard]] std::string insertClip(const std::string &trackId, tune::core::Clip clip, bool ripple);
  [[nodiscard]] std::string appendToPrimary(tune::core::Clip clip);
  [[nodiscard]] std::string insertIntoPrimary(tune::core::Clip clip, tune::core::FrameTime at);
  [[nodiscard]] std::string connectClip(tune::core::Clip clip,
                                        const std::string &anchorClipId,
                                        tune::core::FrameTime connectionTime,
                                        tune::core::ClipConnectionPlacement placement);
  bool removeClip(const std::string &trackId, const std::string &clipId);
  bool rippleDelete(const std::string &clipId);
  bool replaceWithGap(const std::string &clipId);
  [[nodiscard]] std::string duplicateClip(const std::string &clipId);
  bool moveClip(const std::string &clipId, tune::core::FrameTime newStart);
  bool moveClipBy(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames);
  bool bladeClip(const std::string &clipId, tune::core::FrameTime splitAt);
  bool trimStart(const std::string &clipId, std::int64_t deltaFrames);
  bool trimEnd(const std::string &clipId, std::int64_t deltaFrames);
  bool rollEdit(const std::string &leftClipId, const std::string &rightClipId, std::int64_t deltaFrames);
  bool slipEdit(const std::string &clipId, std::int64_t deltaFrames);
  bool slideEdit(const std::string &clipId, std::int64_t deltaFrames);
  bool setClipEnabled(const std::string &clipId, bool enabled);
  bool assignRole(const std::string &clipId, std::string audioRole, std::string videoRole);
  bool applyEffect(const std::string &clipId, std::string effectId);
  bool addKeyframe(const std::string &clipId, tune::core::ClipKeyframe keyframe);
  bool undo();
  bool redo();

private:
  tune::core::Project &project_;
  CommandManager &commands_;

  bool run(std::string name, const std::function<bool(tune::core::TimelineModel &)> &mutation);
  [[nodiscard]] std::string runReturningClipId(std::string name,
                                               const std::function<std::string(tune::core::TimelineModel &)> &mutation);
};

} // namespace tune::editor
