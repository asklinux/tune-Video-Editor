#include "editor/TimelineController.hpp"

#include <algorithm>
#include <memory>
#include <utility>

namespace tune::editor {

TimelineController::TimelineController(tune::core::Project &project, CommandManager &commands)
    : project_(project), commands_(commands) {}

tune::core::TimelineModel TimelineController::model() {
  return tune::core::TimelineModel(project_);
}

const tune::core::Project &TimelineController::project() const {
  return project_;
}

tune::core::Project &TimelineController::project() {
  return project_;
}

bool TimelineController::run(std::string name, const std::function<bool(tune::core::TimelineModel &)> &mutation) {
  auto before = project_;
  tune::core::TimelineModel model(project_);
  if (!mutation(model) || !model.validate().empty()) {
    project_ = std::move(before);
    return false;
  }
  auto after = project_;
  project_ = before;
  return commands_.execute(project_, std::make_unique<ProjectSnapshotCommand>(std::move(name), std::move(before), std::move(after)));
}

std::string TimelineController::runReturningClipId(
    std::string name,
    const std::function<std::string(tune::core::TimelineModel &)> &mutation) {
  std::string clipId;
  const bool ok = run(std::move(name), [&](tune::core::TimelineModel &model) {
    clipId = mutation(model);
    return !clipId.empty();
  });
  return ok ? clipId : std::string{};
}

std::string TimelineController::insertClip(const std::string &trackId, tune::core::Clip clip, bool ripple) {
  return runReturningClipId(ripple ? "Insert Clip Ripple" : "Insert Clip", [&](tune::core::TimelineModel &model) {
    auto &created = model.timeline().insertClip(trackId, std::move(clip), ripple);
    return created.id;
  });
}

std::string TimelineController::appendToPrimary(tune::core::Clip clip) {
  return runReturningClipId("Append Clip", [&](tune::core::TimelineModel &model) {
    auto *created = tune::core::PrimaryStoryline(model).appendEdit(std::move(clip));
    return created == nullptr ? std::string{} : created->id;
  });
}

std::string TimelineController::insertIntoPrimary(tune::core::Clip clip, tune::core::FrameTime at) {
  return runReturningClipId("Insert Clip", [&](tune::core::TimelineModel &model) {
    auto *created = tune::core::PrimaryStoryline(model).insertEdit(std::move(clip), at);
    return created == nullptr ? std::string{} : created->id;
  });
}

std::string TimelineController::connectClip(tune::core::Clip clip,
                                            const std::string &anchorClipId,
                                            tune::core::FrameTime connectionTime,
                                            tune::core::ClipConnectionPlacement placement) {
  return runReturningClipId("Connect Clip", [&](tune::core::TimelineModel &model) {
    auto *created = tune::core::PrimaryStoryline(model).connectEdit(std::move(clip), anchorClipId, connectionTime, placement);
    return created == nullptr ? std::string{} : created->id;
  });
}

bool TimelineController::removeClip(const std::string &trackId, const std::string &clipId) {
  return run("Delete Clip", [&](tune::core::TimelineModel &model) {
    return model.timeline().removeClip(trackId, clipId);
  });
}

bool TimelineController::rippleDelete(const std::string &clipId) {
  return run("Ripple Delete", [&](tune::core::TimelineModel &model) {
    return tune::core::PrimaryStoryline(model).rippleDelete(clipId);
  });
}

bool TimelineController::replaceWithGap(const std::string &clipId) {
  return run("Replace With Gap", [&](tune::core::TimelineModel &model) {
    return tune::core::PrimaryStoryline(model).replaceWithGap(clipId);
  });
}

std::string TimelineController::duplicateClip(const std::string &clipId) {
  return runReturningClipId("Duplicate Clip", [&](tune::core::TimelineModel &model) {
    auto *created = tune::core::PrimaryStoryline(model).duplicateClip(clipId);
    return created == nullptr ? std::string{} : created->id;
  });
}

bool TimelineController::moveClip(const std::string &clipId, tune::core::FrameTime newStart) {
  return run("Move Clip", [&](tune::core::TimelineModel &model) {
    return tune::core::PrimaryStoryline(model).moveClip(clipId, newStart);
  });
}

bool TimelineController::moveClipBy(const std::string &trackId, const std::string &clipId, std::int64_t deltaFrames) {
  return run("Move Clip", [&](tune::core::TimelineModel &model) {
    const auto *clip = model.timeline().findClip(trackId, clipId);
    if (clip == nullptr || clip->start.frame() + deltaFrames < 0) {
      return false;
    }
    return model.timeline().moveClip(trackId, clipId, deltaFrames);
  });
}

bool TimelineController::bladeClip(const std::string &clipId, tune::core::FrameTime splitAt) {
  return run("Blade Clip", [&](tune::core::TimelineModel &model) {
    return tune::core::PrimaryStoryline(model).bladeClip(clipId, splitAt);
  });
}

bool TimelineController::trimStart(const std::string &clipId, std::int64_t deltaFrames) {
  return run("Trim Clip Start", [&](tune::core::TimelineModel &model) {
    auto *track = model.findTrackContainingClip(clipId);
    if (track == nullptr) {
      return false;
    }
    const bool changed = model.timeline().trimClipStart(track->id, clipId, deltaFrames);
    if (changed) {
      model.sortTrack(*track);
    }
    return changed;
  });
}

bool TimelineController::trimEnd(const std::string &clipId, std::int64_t deltaFrames) {
  return run("Trim Clip End", [&](tune::core::TimelineModel &model) {
    return tune::core::TrimEngine(model).rippleTrimEnd(clipId, deltaFrames);
  });
}

bool TimelineController::rollEdit(const std::string &leftClipId, const std::string &rightClipId, std::int64_t deltaFrames) {
  return run("Roll Edit", [&](tune::core::TimelineModel &model) {
    return tune::core::TrimEngine(model).rollEdit(leftClipId, rightClipId, deltaFrames);
  });
}

bool TimelineController::slipEdit(const std::string &clipId, std::int64_t deltaFrames) {
  return run("Slip Edit", [&](tune::core::TimelineModel &model) {
    return tune::core::TrimEngine(model).slipEdit(clipId, deltaFrames);
  });
}

bool TimelineController::slideEdit(const std::string &clipId, std::int64_t deltaFrames) {
  return run("Slide Edit", [&](tune::core::TimelineModel &model) {
    return tune::core::TrimEngine(model).slideEdit(clipId, deltaFrames);
  });
}

bool TimelineController::setClipEnabled(const std::string &clipId, bool enabled) {
  return run(enabled ? "Enable Clip" : "Disable Clip", [&](tune::core::TimelineModel &model) {
    auto *clip = model.findClipById(clipId);
    if (clip == nullptr || clip->locked) {
      return false;
    }
    clip->enabled = enabled;
    clip->videoEnabled = enabled;
    clip->audioEnabled = enabled;
    return true;
  });
}

bool TimelineController::assignRole(const std::string &clipId, std::string audioRole, std::string videoRole) {
  return run("Assign Role", [&](tune::core::TimelineModel &model) {
    auto *clip = model.findClipById(clipId);
    if (clip == nullptr || clip->locked) {
      return false;
    }
    clip->audioRole = std::move(audioRole);
    clip->videoRole = std::move(videoRole);
    return true;
  });
}

bool TimelineController::applyEffect(const std::string &clipId, std::string effectId) {
  return run("Add Effect", [&](tune::core::TimelineModel &model) {
    auto *clip = model.findClipById(clipId);
    if (clip == nullptr || clip->locked || effectId.empty()) {
      return false;
    }
    clip->effectIds.push_back(effectId);
    return true;
  });
}

bool TimelineController::addKeyframe(const std::string &clipId, tune::core::ClipKeyframe keyframe) {
  return run("Add Keyframe", [&](tune::core::TimelineModel &model) {
    auto *clip = model.findClipById(clipId);
    if (clip == nullptr || clip->locked || keyframe.property.empty()) {
      return false;
    }
    keyframe.frame = std::clamp<std::int64_t>(keyframe.frame, 0, std::max<std::int64_t>(0, clip->duration.frames() - 1));
    clip->keyframes.push_back(std::move(keyframe));
    return true;
  });
}

bool TimelineController::undo() {
  return commands_.undo(project_);
}

bool TimelineController::redo() {
  return commands_.redo(project_);
}

} // namespace tune::editor
