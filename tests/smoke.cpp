#include "core/Project.hpp"
#include "core/TimelineModel.hpp"
#include "editor/CommandManager.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/EditingSession.hpp"
#include "editor/TimelineController.hpp"
#include "editor/TimelineView.hpp"
#include "effects/EffectCatalog.hpp"
#include "media/MediaTypes.hpp"
#include "render/RenderPlan.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <utility>

int main() {
  tune::core::Project project({.name = "Smoke"});
  project.createDefaultTracks();
  assert(project.timeline().tracks().size() == 4);
  auto &insertedTrack = project.timeline().insertTrack(0, tune::core::TrackType::Video, "Video Top");
  const auto insertedTrackId = insertedTrack.id;
  assert(project.timeline().tracks().front().id == insertedTrackId);
  assert(project.timeline().moveTrack(insertedTrackId, 1));
  assert(project.timeline().tracks().at(1).id == insertedTrackId);
  assert(project.timeline().removeTrack(insertedTrackId));
  assert(project.timeline().tracks().size() == 4);

  const auto &track = project.timeline().tracks().front();
  tune::core::Clip smokeClip;
  smokeClip.name = "Clip";
  smokeClip.kind = tune::core::ClipKind::Video;
  smokeClip.start = tune::core::FrameTime(10);
  smokeClip.duration = tune::core::FrameDuration(20);
  smokeClip.sourceOut = tune::core::FrameTime(20);
  smokeClip.mediaPath = "clip.mp4";
  project.timeline().addClip(track.id, std::move(smokeClip));

  assert(project.timeline().duration().frames() == 30);
  assert(tune::media::guessMediaKind("movie.mov") == tune::media::MediaKind::Video);
  assert(tune::media::guessMediaKind("captions.srt") == tune::media::MediaKind::Subtitle);

  const auto plan = tune::render::buildPreviewPlan(project.timeline());
  assert(plan.steps().size() == 4);

  tune::editor::CommandRegistry commands;
  assert(commands.findByShortcut("B") != nullptr);
  assert(commands.conflicts().empty());

  tune::effects::EffectCatalog effects;
  assert(effects.find("video.chroma_key") != nullptr);
  assert(!effects.byKind(tune::effects::AssetKind::Transition).empty());

  tune::editor::EditingSession session;
  session.project().settings().eventName = "Media";
  session.project().settings().startingTimecode = "00:00:00:00";
  session.project().settings().videoFormat = "1080p HD";
  session.project().settings().renderCodec = "Apple ProRes 422";
  session.project().settings().colorSpace = "Standard - Rec. 709";
  session.project().settings().audioChannels = "Stereo";
  auto &addedClip = session.appendMediaToFirstCompatibleTrack("shot.mp4", tune::core::FrameDuration(100));
  const auto clipId = addedClip.id;
  const auto trackId = session.project().timeline().tracks().front().id;
  assert(session.bladeClip(trackId, clipId, tune::core::FrameTime(50)));
  assert(session.applyEffect(trackId, clipId, "video.chroma_key"));
  assert(!session.moveClip(trackId, clipId, 5));
  assert(session.trimClipEnd(trackId, clipId, 10));
  assert(session.trimClipStart(trackId, clipId, 5));
  assert(session.scaleClip(trackId, clipId, 125.0));
  assert(session.setClipPosition(trackId, clipId, 20.0, -12.0));
  assert(session.setClipRotation(trackId, clipId, 7.5));
  assert(session.setClipCrop(trackId, clipId, 2.0, 3.0, 4.0, 5.0));
  assert(session.setClipOpacity(trackId, clipId, 82.0));
  assert(session.setClipPlaybackRate(trackId, clipId, 0.5));
  assert(session.setClipReverse(trackId, clipId, true));
  assert(session.setClipAudioGain(trackId, clipId, -6.5));
  assert(session.setClipAudioFade(trackId, clipId, 12, 18));
  assert(session.addClipKeyframe(trackId, clipId, {10, "scale", 125.0, "linear"}));
  auto *editedClip = session.project().timeline().findClip(trackId, clipId);
  assert(editedClip != nullptr);
  editedClip->role = "video";
  editedClip->subrole = "angle1";
  const auto duplicateId = session.duplicateClip(trackId, clipId);
  assert(!duplicateId.empty());
  assert(session.project().timeline().tracks().front().clips.size() >= 2);
  session.project().markers().push_back({12, "Intro", true});

  const auto draftPath = std::filesystem::temp_directory_path() / "tune-videoeditor-smoke.fcpxml";
  session.saveProject(draftPath);
  std::ifstream savedFile(draftPath);
  std::ostringstream savedText;
  savedText << savedFile.rdbuf();
  assert(savedText.str().find("<fcpxml") != std::string::npos);
  assert(savedText.str().find("<asset-clip") != std::string::npos);
  auto loaded = tune::core::Project::loadDraft(draftPath);
  assert(!loaded.timeline().tracks().empty());
  assert(!loaded.timeline().tracks().front().clips.empty());
  assert(!loaded.timeline().tracks().front().clips.front().effectIds.empty());
  assert(loaded.timeline().tracks().front().clips.front().scalePercent == 125.0);
  assert(loaded.timeline().tracks().front().clips.front().positionX == 20.0);
  assert(loaded.timeline().tracks().front().clips.front().positionY == -12.0);
  assert(loaded.timeline().tracks().front().clips.front().rotationDegrees == 7.5);
  assert(loaded.timeline().tracks().front().clips.front().cropLeftPercent == 2.0);
  assert(loaded.timeline().tracks().front().clips.front().cropRightPercent == 3.0);
  assert(loaded.timeline().tracks().front().clips.front().cropTopPercent == 4.0);
  assert(loaded.timeline().tracks().front().clips.front().cropBottomPercent == 5.0);
  assert(loaded.timeline().tracks().front().clips.front().opacityPercent == 82.0);
  assert(loaded.timeline().tracks().front().clips.front().playbackRate == 0.5);
  assert(loaded.timeline().tracks().front().clips.front().reverse);
  assert(loaded.timeline().tracks().front().clips.front().audioGainDb == -6.5);
  assert(loaded.timeline().tracks().front().clips.front().audioFadeInFrames == 12);
  assert(loaded.timeline().tracks().front().clips.front().audioFadeOutFrames == 18);
  assert(!loaded.timeline().tracks().front().clips.front().keyframes.empty());
  assert(loaded.timeline().tracks().front().clips.front().role == "video");
  assert(loaded.timeline().tracks().front().clips.front().subrole == "angle1");
  assert(loaded.settings().eventName == "Media");
  assert(loaded.settings().startingTimecode == "00:00:00:00");
  assert(loaded.settings().videoFormat == "1080p HD");
  assert(loaded.settings().renderCodec == "Apple ProRes 422");
  assert(loaded.settings().colorSpace == "Standard - Rec. 709");
  assert(loaded.settings().audioChannels == "Stereo");
  assert(!loaded.markers().empty());
  assert(loaded.markers().front().chapter);
  std::filesystem::remove(draftPath);

  tune::core::Project timelineProject({.name = "Timeline Engines"});
  timelineProject.createDefaultTracks();
  tune::editor::CommandManager timelineCommands;
  tune::editor::TimelineController controller(timelineProject, timelineCommands);

  tune::core::Clip a;
  a.name = "A";
  a.kind = tune::core::ClipKind::Video;
  a.duration = tune::core::FrameDuration(10);
  a.sourceOut = tune::core::FrameTime(10);
  const auto aId = controller.appendToPrimary(a);
  assert(!aId.empty());

  tune::core::Clip b;
  b.name = "B";
  b.kind = tune::core::ClipKind::Video;
  b.duration = tune::core::FrameDuration(10);
  b.sourceOut = tune::core::FrameTime(10);
  const auto bId = controller.appendToPrimary(b);
  assert(!bId.empty());
  assert(timelineProject.timeline().findClipById(bId)->start.frame() == 10);

  tune::core::Clip insert;
  insert.name = "Insert";
  insert.kind = tune::core::ClipKind::Video;
  insert.duration = tune::core::FrameDuration(5);
  insert.sourceOut = tune::core::FrameTime(5);
  const auto insertId = controller.insertIntoPrimary(insert, tune::core::FrameTime(10));
  assert(!insertId.empty());
  assert(timelineProject.timeline().findClipById(bId)->start.frame() == 15);

  tune::core::Clip title;
  title.name = "Connected Title";
  title.kind = tune::core::ClipKind::Text;
  title.duration = tune::core::FrameDuration(6);
  title.sourceOut = tune::core::FrameTime(6);
  const auto titleId = controller.connectClip(title,
                                             bId,
                                             tune::core::FrameTime(16),
                                             tune::core::ClipConnectionPlacement::AbovePrimary);
  assert(!titleId.empty());
  assert(timelineProject.timeline().findClipById(titleId)->parentClipId == bId);

  assert(controller.rippleDelete(insertId));
  assert(timelineProject.timeline().findClipById(bId)->start.frame() == 10);
  assert(timelineProject.timeline().findClipById(titleId)->start.frame() == 11);

  assert(controller.bladeClip(bId, tune::core::FrameTime(15)));
  auto *bClip = timelineProject.timeline().findClipById(bId);
  assert(bClip != nullptr);
  assert(bClip->duration.frames() == 5);
  assert(!timelineProject.timeline().findTrack(timelineProject.timeline().tracks().front().id)->clips.empty());

  assert(controller.undo());
  assert(timelineProject.timeline().findClipById(bId)->duration.frames() == 10);
  assert(controller.redo());
  assert(timelineProject.timeline().findClipById(bId)->duration.frames() == 5);

  tune::core::TimelineModel model(timelineProject);
  assert(model.validate().empty());
  tune::core::TimelineSelection selection;
  selection.selectOnly(bId);
  tune::editor::TimelineView view;
  tune::editor::TimelineViewport viewport;
  viewport.startFrame = 0;
  viewport.endFrame = 40;
  viewport.pixelsPerFrame = 4.0;
  const auto scene = view.buildScene(model, viewport, 15, std::nullopt, selection);
  assert(!scene.empty());
  const auto hit = view.hitTest(scene, viewport, view.frameToX(viewport, 12), viewport.rulerHeight + 8);
  assert(!hit.clipId.empty());
  return 0;
}
