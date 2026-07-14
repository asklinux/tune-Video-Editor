#include "core/Project.hpp"
#include "core/TimelineModel.hpp"
#include "editor/CommandManager.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/EditingSession.hpp"
#include "editor/TimelineController.hpp"
#include "editor/TimelineView.hpp"
#include "effects/EffectCatalog.hpp"
#include "export/ExportEngine.hpp"
#include "media/MediaTypes.hpp"
#include "render/RenderPlan.hpp"

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iterator>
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
  assert(effects.find("video.distort") != nullptr);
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
  assert(session.applyEffect(trackId, clipId, "video.distort"));
  assert(!session.moveClip(trackId, clipId, 5));
  assert(session.trimClipEnd(trackId, clipId, 10));
  assert(session.trimClipStart(trackId, clipId, 5));
  assert(session.scaleClip(trackId, clipId, 125.0));
  assert(session.setClipPosition(trackId, clipId, 20.0, -12.0));
  assert(session.setClipRotation(trackId, clipId, 7.5));
  assert(session.setClipCrop(trackId, clipId, 2.0, 3.0, 4.0, 5.0));
  assert(session.setClipOpacity(trackId, clipId, 82.0));
  assert(session.setClipBlendMode(trackId, clipId, "multiply"));
  tune::core::ClipColorCorrection correction;
  correction.exposure = 0.75;
  correction.contrast = 18.0;
  correction.saturation = 1.35;
  correction.temperature = 12.0;
  correction.tint = -8.0;
  correction.highlights = 15.0;
  correction.midtones = -10.0;
  correction.shadows = -12.0;
  assert(session.setClipColorCorrection(trackId, clipId, correction));
  assert(session.setClipPlaybackRate(trackId, clipId, 0.5));
  assert(session.setClipReverse(trackId, clipId, true));
  assert(session.setClipAudioGain(trackId, clipId, -6.5));
  assert(session.setClipAudioFade(trackId, clipId, 12, 18));
  assert(session.addClipKeyframe(trackId, clipId, {10, "scale", 125.0, "linear"}));
  assert(session.addClipKeyframe(trackId, clipId, {20, "audio.volume", -3.0, "curve"}));
  auto *editedClip = session.project().timeline().findClip(trackId, clipId);
  assert(editedClip != nullptr);
  assert(editedClip->start.frame() == 5);
  assert(editedClip->duration.frames() == 55);
  assert(editedClip->sourceIn.frame() == 5);
  assert(editedClip->sourceOut.frame() == 60);
  editedClip->role = "video";
  editedClip->subrole = "angle1";
  const auto duplicateId = session.duplicateClip(trackId, clipId);
  assert(!duplicateId.empty());
  assert(session.project().timeline().tracks().front().clips.size() >= 2);

  tune::core::Clip inspectorTitle;
  inspectorTitle.name = "Inspector Title";
  inspectorTitle.kind = tune::core::ClipKind::Text;
  inspectorTitle.start = tune::core::FrameTime(12);
  inspectorTitle.duration = tune::core::FrameDuration(40);
  inspectorTitle.sourceOut = tune::core::FrameTime(40);
  inspectorTitle.scalePercent = 142.0;
  inspectorTitle.positionX = 120.0;
  inspectorTitle.positionY = -64.0;
  inspectorTitle.opacityPercent = 73.0;
  inspectorTitle.textFontFamily = "Impact";
  inspectorTitle.textColor = "#ffcc00";
  inspectorTitle.textBorderColor = "#101010";
  inspectorTitle.textBorderWidth = 4.0;
  inspectorTitle.textOpacityPercent = 88.0;
  inspectorTitle.textLayout = "rainbow";
  inspectorTitle.effectIds = {"title.basic"};
  session.project().timeline().addClip(session.project().timeline().tracks().at(1).id, std::move(inspectorTitle));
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
  assert(loaded.timeline().tracks().front().clips.front().kind == tune::core::ClipKind::Video);
  assert(!loaded.timeline().tracks().front().clips.front().effectIds.empty());
  assert(std::find(loaded.timeline().tracks().front().clips.front().effectIds.begin(),
                   loaded.timeline().tracks().front().clips.front().effectIds.end(),
                   "video.distort") != loaded.timeline().tracks().front().clips.front().effectIds.end());
  assert(loaded.timeline().tracks().front().clips.front().scalePercent == 125.0);
  assert(loaded.timeline().tracks().front().clips.front().positionX == 20.0);
  assert(loaded.timeline().tracks().front().clips.front().positionY == -12.0);
  assert(loaded.timeline().tracks().front().clips.front().rotationDegrees == 7.5);
  assert(loaded.timeline().tracks().front().clips.front().cropLeftPercent == 2.0);
  assert(loaded.timeline().tracks().front().clips.front().cropRightPercent == 3.0);
  assert(loaded.timeline().tracks().front().clips.front().cropTopPercent == 4.0);
  assert(loaded.timeline().tracks().front().clips.front().cropBottomPercent == 5.0);
  assert(loaded.timeline().tracks().front().clips.front().opacityPercent == 82.0);
  assert(loaded.timeline().tracks().front().clips.front().blendMode == "multiply");
  assert(loaded.timeline().tracks().front().clips.front().colorCorrection.exposure == 0.75);
  assert(loaded.timeline().tracks().front().clips.front().colorCorrection.contrast == 18.0);
  assert(loaded.timeline().tracks().front().clips.front().colorCorrection.saturation == 1.35);
  assert(loaded.timeline().tracks().front().clips.front().colorCorrection.temperature == 12.0);
  assert(loaded.timeline().tracks().front().clips.front().colorCorrection.tint == -8.0);
  assert(loaded.timeline().tracks().front().clips.front().colorCorrection.highlights == 15.0);
  assert(loaded.timeline().tracks().front().clips.front().colorCorrection.midtones == -10.0);
  assert(loaded.timeline().tracks().front().clips.front().colorCorrection.shadows == -12.0);
  assert(loaded.timeline().tracks().front().clips.front().playbackRate == 0.5);
  assert(loaded.timeline().tracks().front().clips.front().reverse);
  assert(loaded.timeline().tracks().front().clips.front().audioGainDb == -6.5);
  assert(loaded.timeline().tracks().front().clips.front().audioFadeInFrames == 12);
  assert(loaded.timeline().tracks().front().clips.front().audioFadeOutFrames == 18);
  assert(!loaded.timeline().tracks().front().clips.front().keyframes.empty());
  const auto &loadedKeyframes = loaded.timeline().tracks().front().clips.front().keyframes;
  assert(std::any_of(loadedKeyframes.begin(), loadedKeyframes.end(), [](const tune::core::ClipKeyframe &keyframe) {
    return keyframe.property == "audio.volume" && keyframe.interpolation == "curve";
  }));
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

  const tune::core::Clip *loadedTitle = nullptr;
  for (const auto &loadedTrack : loaded.timeline().tracks()) {
    const auto titleIt = std::find_if(loadedTrack.clips.begin(), loadedTrack.clips.end(), [](const tune::core::Clip &clip) {
      return clip.kind == tune::core::ClipKind::Text && clip.name == "Inspector Title";
    });
    if (titleIt != loadedTrack.clips.end()) {
      loadedTitle = &(*titleIt);
      break;
    }
  }
  assert(loadedTitle != nullptr);
  assert(loadedTitle->scalePercent == 142.0);
  assert(loadedTitle->positionX == 120.0);
  assert(loadedTitle->positionY == -64.0);
  assert(loadedTitle->opacityPercent == 73.0);
  assert(loadedTitle->textFontFamily == "Impact");
  assert(loadedTitle->textColor == "#ffcc00");
  assert(loadedTitle->textBorderColor == "#101010");
  assert(loadedTitle->textBorderWidth == 4.0);
  assert(loadedTitle->textOpacityPercent == 88.0);
  assert(loadedTitle->textLayout == "rainbow");
  assert(std::find(loadedTitle->effectIds.begin(), loadedTitle->effectIds.end(), "title.basic") != loadedTitle->effectIds.end());
  std::filesystem::remove(draftPath);

  const auto externalPath = std::filesystem::temp_directory_path() / "tune-videoeditor-audiorole-video.fcpxml";
  {
    std::ofstream out(externalPath);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<fcpxml version=\"1.10\">\n"
        << "  <resources>\n"
        << "    <format id=\"r1\" frameDuration=\"1/25s\" width=\"1920\" height=\"1080\"/>\n"
        << "    <asset id=\"r2\" name=\"clip.mp4\" src=\"file:///tmp/clip.mp4\" start=\"0s\" duration=\"100/25s\" hasVideo=\"1\" hasAudio=\"1\"/>\n"
        << "  </resources>\n"
        << "  <library><event name=\"Media\"><project name=\"External\"><sequence format=\"r1\" duration=\"100/25s\" audioRate=\"48k\"><spine>\n"
        << "    <asset-clip name=\"External Video\" ref=\"r2\" lane=\"1\" offset=\"0s\" duration=\"100/25s\" start=\"0s\" audioRole=\"dialogue\"/>\n"
        << "  </spine></sequence></project></event></library>\n"
        << "</fcpxml>\n";
  }
  auto externalLoaded = tune::core::Project::loadDraft(externalPath);
  assert(!externalLoaded.timeline().tracks().empty());
  assert(!externalLoaded.timeline().tracks().front().clips.empty());
  assert(externalLoaded.timeline().tracks().front().clips.front().kind == tune::core::ClipKind::Video);
  std::filesystem::remove(externalPath);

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

  const auto exportPresets = tune::exporting::defaultExportPresets();
  const auto exportPresetIt = std::find_if(exportPresets.begin(), exportPresets.end(), [](const auto &preset) {
    return preset.id == "h264-1080p";
  });
  assert(exportPresetIt != exportPresets.end());
  tune::exporting::ExportSource exportSource;
  exportSource.path = "shot.mp4";
  exportSource.kind = tune::exporting::ExportSourceKind::Video;
  exportSource.durationFrames = 300;
  exportSource.frameRate = 30.0;
  exportSource.hasVideo = true;
  exportSource.hasAudio = true;
  assert(tune::exporting::exportDurationSeconds(exportSource) == 10.0);
  tune::exporting::ExportJobSpec exportJob;
  exportJob.preset = *exportPresetIt;
  exportJob.source = exportSource;
  exportJob.outputPath = "render.mp4";
  tune::exporting::FFmpegExportEngine ffmpegEngine;
  assert(ffmpegEngine.canExport(exportJob));
  const auto exportCommand = ffmpegEngine.buildCommand(exportJob);
  assert(!exportCommand.arguments.empty());
  assert(exportCommand.arguments.front() == "ffmpeg");
  assert(std::find(exportCommand.arguments.begin(), exportCommand.arguments.end(), "-progress") != exportCommand.arguments.end());
  assert(std::find(exportCommand.arguments.begin(), exportCommand.arguments.end(), "libx264") != exportCommand.arguments.end());
  assert(exportCommand.arguments.back() == "render.mp4");

  tune::exporting::ExportTimeline timelineExport;
  timelineExport.durationFrames = 300;
  timelineExport.frameRate = 30.0;
  timelineExport.width = 1920;
  timelineExport.height = 1080;
  tune::exporting::ExportTimelineClip timelineClip;
  timelineClip.path = "shot.mp4";
  timelineClip.kind = tune::exporting::ExportSourceKind::Video;
  timelineClip.timelineStartFrames = 30;
  timelineClip.durationFrames = 120;
  timelineClip.frameRate = 30.0;
  timelineClip.hasVideo = true;
  timelineClip.hasAudio = true;
  timelineClip.opacityPercent = 65.0;
  timelineClip.blendMode = "screen";
  timelineClip.colorExposure = 0.5;
  timelineClip.colorContrast = 12.0;
  timelineClip.colorSaturation = 1.2;
  timelineClip.colorTemperature = 10.0;
  timelineExport.clips.push_back(timelineClip);
  tune::exporting::ExportTimelineClip titleClip;
  titleClip.text = "Title";
  titleClip.textFontFamily = "Impact";
  titleClip.textColor = "#ffcc00";
  titleClip.textBorderColor = "#101010";
  titleClip.textBorderWidth = 4.0;
  titleClip.textOpacityPercent = 88.0;
  titleClip.timelineStartFrames = 45;
  titleClip.durationFrames = 60;
  titleClip.frameRate = 30.0;
  titleClip.hasVideo = true;
  titleClip.hasAudio = false;
  titleClip.layer = 1;
  timelineExport.clips.push_back(titleClip);
  tune::exporting::ExportJobSpec timelineJob;
  timelineJob.preset = *exportPresetIt;
  timelineJob.timeline = timelineExport;
  timelineJob.outputPath = "timeline-render.mp4";
  const auto timelineCommand = ffmpegEngine.buildCommand(timelineJob);
  assert(std::find(timelineCommand.arguments.begin(), timelineCommand.arguments.end(), "-filter_complex") != timelineCommand.arguments.end());
  assert(std::find(timelineCommand.arguments.begin(), timelineCommand.arguments.end(), "[vout]") != timelineCommand.arguments.end());
  const auto filterIt = std::find(timelineCommand.arguments.begin(), timelineCommand.arguments.end(), "-filter_complex");
  assert(filterIt != timelineCommand.arguments.end() && std::next(filterIt) != timelineCommand.arguments.end());
  assert(std::next(filterIt)->find("fontcolor=0xffcc00@0.880") != std::string::npos);
  assert(std::next(filterIt)->find("borderw=4") != std::string::npos);
  assert(std::next(filterIt)->find("blend=all_mode=screen") != std::string::npos);
  assert(std::next(filterIt)->find("all_opacity=0.6500") != std::string::npos);
  assert(std::next(filterIt)->find("eq=brightness=") != std::string::npos);
  assert(timelineCommand.arguments.back() == "timeline-render.mp4");
  return 0;
}
