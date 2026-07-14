#include "editor/EditingSession.hpp"
#include "effects/EffectCatalog.hpp"
#include "export/ExportPreset.hpp"
#include "media/MediaTypes.hpp"

#include <gst/gst.h>
#include <gst/pbutils/pbutils.h>
#include <gtk/gtk.h>

#include <algorithm>
#include <ctime>
#include <cmath>
#include <cstdlib>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

constexpr int kDefaultClipFrames = 180;
constexpr int kTimelineRulerHeight = 22;
constexpr int kTimelineLabelWidth = 102;
constexpr int kTimelineTrackHeight = 54;
constexpr int kTimelineThumbnailWidth = 82;
constexpr double kAudioGainMinDb = -60.0;
constexpr double kAudioGainMaxDb = 12.0;
constexpr int kToolbarIconSize = 13;
constexpr int kTransportIconSize = 12;
constexpr int kTimelineEdgeHitPx = 7;
constexpr guint kTimelinePlaybackTickMs = 33;
constexpr guint kPreviewPlayFlags = 0x00000001U | 0x00000002U | 0x00000010U | 0x00000200U |
                                    0x00000400U | 0x00001000U;

#ifndef TUNE_SOURCE_DIR
#define TUNE_SOURCE_DIR "."
#endif

GtkTargetEntry kMediaDragTargets[] = {
    {const_cast<gchar *>("application/x-tune-media-index"), GTK_TARGET_SAME_APP, 0},
    {const_cast<gchar *>("text/uri-list"), 0, 1},
};

enum class ToolMode {
  Select,
  Blade,
  Trim,
  Text,
  Keyer
};

enum class TimelineDragMode {
  None,
  Move,
  TrimStart,
  TrimEnd,
  AudioGain,
  Range,
  Playhead,
  TrackReorder
};

enum class PlaybackQuality {
  Full,
  BetterQuality,
  BetterPerformance,
  Proxy
};

enum class ViewerScope {
  None,
  Waveform,
  RgbParade,
  Vectorscope,
  Histogram,
  Luma
};

struct MediaItem {
  std::filesystem::path path;
  tune::media::MediaKind kind = tune::media::MediaKind::Unknown;
};

struct ProjectSnapshot {
  tune::core::Project project;
  std::string label;
};

struct ClipAttributeClipboard {
  bool valid = false;
  double scalePercent = 100.0;
  double positionX = 0.0;
  double positionY = 0.0;
  double rotationDegrees = 0.0;
  double cropLeftPercent = 0.0;
  double cropRightPercent = 0.0;
  double cropTopPercent = 0.0;
  double cropBottomPercent = 0.0;
  double opacityPercent = 100.0;
  double playbackRate = 1.0;
  double audioGainDb = 0.0;
  std::int64_t audioFadeInFrames = 0;
  std::int64_t audioFadeOutFrames = 0;
  bool reverse = false;
  std::string role;
  std::string subrole;
  std::vector<std::string> effectIds;
  std::vector<tune::core::ClipKeyframe> keyframes;
};

struct ClipSelection {
  std::string trackId;
  std::string clipId;

  [[nodiscard]] bool valid() const {
    return !trackId.empty() && !clipId.empty();
  }

  void clear() {
    trackId.clear();
    clipId.clear();
  }
};

struct AppState {
  GtkWidget *window = nullptr;
  GtkWidget *statusLabel = nullptr;
  GtkWidget *projectLabel = nullptr;
  GtkWidget *mediaList = nullptr;
  GtkWidget *effectsList = nullptr;
  GtkWidget *timelineIndexList = nullptr;
  GtkWidget *timelineArea = nullptr;
  GtkWidget *inspectorText = nullptr;
  GtkWidget *videoHost = nullptr;
  GtkWidget *videoWidget = nullptr;
  GtkWidget *imagePreviewWidget = nullptr;
  GtkWidget *textPreviewWidget = nullptr;

  GstElement *playbin = nullptr;

  tune::editor::EditingSession session;
  std::filesystem::path currentProjectPath;
  std::vector<MediaItem> media;
  int selectedMedia = -1;
  ClipSelection selectedClip;
  std::string selectedTrackId;
  std::string selectedEffectId = "video.transform";
  ToolMode tool = ToolMode::Select;
  bool modified = false;
  bool fullscreen = false;
  std::int64_t playheadFrame = 0;
  double timelineZoom = 1.0;
  std::int64_t timelineViewStartFrame = 0;
  int timelineTrackOffset = 0;
  bool timelinePlaying = false;
  guint timelineTimerId = 0;
  guint autosaveTimerId = 0;
  ClipSelection loadedTimelineClip;
  std::filesystem::path loadedPreviewPath;
  std::string lastPreviewError;
  std::set<std::string> proxyFailures;
  std::map<std::string, GdkPixbuf *> timelineThumbnails;
  std::set<std::string> timelineThumbnailFailures;
  std::map<std::string, GdkPixbuf *> timelineWaveforms;
  std::set<std::string> timelineWaveformFailures;
  bool pendingPreviewSeek = false;
  gint64 pendingPreviewSeekNs = 0;
  TimelineDragMode dragMode = TimelineDragMode::None;
  ClipSelection dragClip;
  std::string dragTrackId;
  int dragTrackStartIndex = -1;
  int dragTrackTargetIndex = -1;
  std::int64_t dragStartFrame = 0;
  std::int64_t dragAppliedDelta = 0;
  bool dragChanged = false;
  bool magneticTimeline = true;
  bool snapping = true;
  bool skimming = false;
  bool audioSkimming = false;
  bool trackLanes = true;
  bool loopPlayback = false;
  bool safeArea = false;
  bool centerGuides = false;
  bool gridGuides = false;
  bool comparisonViewer = false;
  bool alphaChannelView = false;
  bool rangeActive = false;
  std::int64_t rangeStartFrame = 0;
  std::int64_t rangeEndFrame = 0;
  PlaybackQuality playbackQuality = PlaybackQuality::Proxy;
  ViewerScope viewerScope = ViewerScope::None;
  std::vector<ProjectSnapshot> undoHistory;
  std::vector<ProjectSnapshot> redoHistory;
  std::vector<std::string> editHistory;
  ClipAttributeClipboard clipClipboard;
};

double timelinePixelsPerFrame(const AppState *state, int width);
bool loadPreviewMedia(AppState *state, const std::filesystem::path &path);
void pauseTimelinePlayback(AppState *state);
void stopTimelinePlayback(AppState *state, bool resetPlayhead);
gboolean onTimelinePlaybackTick(gpointer userData);
void rebuildTimelineIndex(AppState *state);
void refreshProjectLabel(AppState *state);
std::string activeTrackId(const AppState *state);
std::string trackTypeName(tune::core::TrackType type);
bool requireSelectedClip(AppState *state, const char *message);
void onImportMedia(GtkWidget *, gpointer userData);
void onAddMediaToTimeline(GtkWidget *, gpointer userData);
void onAddVideoTimeline(GtkWidget *, gpointer userData);
void onAddAudioTimeline(GtkWidget *, gpointer userData);
void onRemoveSelectedTimeline(GtkWidget *, gpointer userData);
void onMoveSelectedTimelineUp(GtkWidget *, gpointer userData);
void onMoveSelectedTimelineDown(GtkWidget *, gpointer userData);
void onMoveSelectedClipToTimelineUp(GtkWidget *, gpointer userData);
void onMoveSelectedClipToTimelineDown(GtkWidget *, gpointer userData);
void onAddTextTitle(GtkWidget *, gpointer userData);
void onAutoSubtitleDraft(GtkWidget *, gpointer userData);
void onPreviewSelectedClip(GtkWidget *, gpointer userData);
void onBladeSelected(GtkWidget *, gpointer userData);
void onBladeAllAtPlayhead(GtkWidget *, gpointer userData);
void onTrimStartToPlayhead(GtkWidget *, gpointer userData);
void onTrimEndToPlayhead(GtkWidget *, gpointer userData);
void onJoinThroughEdit(GtkWidget *, gpointer userData);
void onCopyAttributes(GtkWidget *, gpointer userData);
void onPasteAttributes(GtkWidget *, gpointer userData);
void onPasteEffects(GtkWidget *, gpointer userData);
void onDuplicateSelected(GtkWidget *, gpointer userData);
void onReplaceWithGap(GtkWidget *, gpointer userData);
void onDeleteSelected(GtkWidget *, gpointer userData);
void onRippleDeleteSelected(GtkWidget *, gpointer userData);
void onDetachAudio(GtkWidget *, gpointer userData);
void onExpandAudioComponents(GtkWidget *, gpointer userData);
void onCollapseAudioComponents(GtkWidget *, gpointer userData);
void onAddMarker(GtkWidget *, gpointer userData);
void onAddChapter(GtkWidget *, gpointer userData);
void onAddTransformKeyframe(GtkWidget *, gpointer userData);
void onHalfSpeed(GtkWidget *, gpointer userData);
void onDoubleSpeed(GtkWidget *, gpointer userData);
void onToggleReverse(GtkWidget *, gpointer userData);
void onToggleSnapping(GtkWidget *, gpointer userData);
void onToggleSkimming(GtkWidget *, gpointer userData);
void onZoomToFit(GtkWidget *, gpointer userData);
void onMediaDragDataGet(GtkWidget *widget,
                        GdkDragContext *context,
                        GtkSelectionData *selectionData,
                        guint info,
                        guint time,
                        gpointer userData);
void onTimelineDragDataReceived(GtkWidget *widget,
                                GdkDragContext *context,
                                gint x,
                                gint y,
                                GtkSelectionData *selectionData,
                                guint info,
                                guint time,
                                gpointer userData);
gboolean onTimelineButtonPress(GtkWidget *widget, GdkEventButton *event, gpointer userData);
gboolean onTimelineMotion(GtkWidget *widget, GdkEventMotion *event, gpointer userData);
gboolean onTimelineButtonRelease(GtkWidget *widget, GdkEventButton *event, gpointer userData);
gboolean onTimelineScroll(GtkWidget *widget, GdkEventScroll *event, gpointer userData);

std::string toolName(ToolMode tool) {
  switch (tool) {
  case ToolMode::Select:
    return "Select";
  case ToolMode::Blade:
    return "Blade";
  case ToolMode::Trim:
    return "Trim";
  case ToolMode::Text:
    return "Text";
  case ToolMode::Keyer:
    return "Keyer";
  }
  return "Select";
}

std::string clipKindName(tune::core::ClipKind kind) {
  switch (kind) {
  case tune::core::ClipKind::Video:
    return "Video";
  case tune::core::ClipKind::Audio:
    return "Audio";
  case tune::core::ClipKind::Image:
    return "Image";
  case tune::core::ClipKind::Text:
    return "Text";
  case tune::core::ClipKind::Subtitle:
    return "Subtitle";
  case tune::core::ClipKind::Gap:
    return "Gap";
  case tune::core::ClipKind::Adjustment:
    return "Adjustment";
  }
  return "Clip";
}

bool isSupportedTimelineMedia(tune::media::MediaKind kind) {
  return kind == tune::media::MediaKind::Video ||
         kind == tune::media::MediaKind::Audio ||
         kind == tune::media::MediaKind::Image ||
         kind == tune::media::MediaKind::Subtitle;
}

const char *supportedMediaText() {
  return "Supported media: mp4, mov, mkv, avi, mxf, webm, m4v, ts, m2ts, wav, aiff, mp3, flac, aac, opus, ogg, png, jpg, tiff, exr, dpx, webp, bmp, tga, srt, vtt, ass, ssa";
}

std::string lowerExtension(const std::filesystem::path &path) {
  auto ext = path.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return ext;
}

std::vector<unsigned char> readPrefix(const std::filesystem::path &path, std::size_t limit = 4096) {
  std::vector<unsigned char> data(limit);
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    return {};
  }
  input.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(data.size()));
  data.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, input.gcount())));
  return data;
}

bool prefixContainsAscii(const std::vector<unsigned char> &data, const char *needle, std::size_t searchLimit = 128) {
  const auto length = std::char_traits<char>::length(needle);
  if (data.size() < length) {
    return false;
  }
  const auto end = std::min(data.size(), searchLimit);
  for (std::size_t index = 0; index + length <= end; ++index) {
    bool match = true;
    for (std::size_t offset = 0; offset < length; ++offset) {
      if (data[index + offset] != static_cast<unsigned char>(needle[offset])) {
        match = false;
        break;
      }
    }
    if (match) {
      return true;
    }
  }
  return false;
}

bool prefixLooksTextLike(const std::vector<unsigned char> &data) {
  if (data.empty()) {
    return false;
  }

  std::size_t printable = 0;
  std::size_t inspected = 0;
  for (const auto byte : data) {
    if (inspected++ >= 512) {
      break;
    }
    if (byte == 0) {
      return false;
    }
    if (byte == '\n' || byte == '\r' || byte == '\t' || (byte >= 32 && byte <= 126)) {
      ++printable;
    }
  }

  std::size_t first = 0;
  while (first < data.size() && std::isspace(static_cast<unsigned char>(data[first])) != 0) {
    ++first;
  }
  if (first < data.size() && (data[first] == '{' || data[first] == '[' || data[first] == '<')) {
    return true;
  }

  return inspected > 0 && printable > inspected * 9 / 10;
}

bool hasVideoSignature(const std::filesystem::path &path) {
  if (!std::filesystem::exists(path)) {
    return false;
  }

  try {
    if (std::filesystem::file_size(path) < 1024) {
      return false;
    }
  } catch (const std::exception &) {
    return false;
  }

  const auto prefix = readPrefix(path);
  if (prefix.empty() || prefixLooksTextLike(prefix)) {
    return false;
  }

  const auto ext = lowerExtension(path);
  if (ext == ".mp4" || ext == ".mov" || ext == ".m4v" || ext == ".3gp" || ext == ".3g2" || ext == ".mj2") {
    return prefixContainsAscii(prefix, "ftyp") || prefixContainsAscii(prefix, "moov");
  }
  if (ext == ".mkv" || ext == ".webm") {
    return prefix.size() >= 4 && prefix[0] == 0x1A && prefix[1] == 0x45 && prefix[2] == 0xDF && prefix[3] == 0xA3;
  }
  if (ext == ".avi") {
    return prefix.size() >= 12 &&
           prefix[0] == 'R' && prefix[1] == 'I' && prefix[2] == 'F' && prefix[3] == 'F' &&
           prefix[8] == 'A' && prefix[9] == 'V' && prefix[10] == 'I';
  }
  if (ext == ".mxf") {
    return prefix.size() >= 4 && prefix[0] == 0x06 && prefix[1] == 0x0E && prefix[2] == 0x2B && prefix[3] == 0x34;
  }
  return true;
}

bool mediaFileLooksValid(const std::filesystem::path &path, tune::media::MediaKind kind) {
  if (kind == tune::media::MediaKind::Video) {
    return hasVideoSignature(path);
  }
  return true;
}

std::string invalidMediaReason(const std::filesystem::path &path, tune::media::MediaKind kind) {
  if (kind == tune::media::MediaKind::Video) {
    const auto prefix = readPrefix(path);
    if (prefixLooksTextLike(prefix)) {
      return "file content is text/JSON, not video";
    }
    return "video header is invalid or file is incomplete";
  }
  return "unsupported media file";
}

std::string cannotUseMediaMessage(const std::filesystem::path &path) {
  return "Cannot use " + path.filename().string() + ": " +
         invalidMediaReason(path, tune::media::guessMediaKind(path));
}

std::string projectPathLabel(const AppState *state) {
  return state->currentProjectPath.empty() ? "Unsaved Project" : state->currentProjectPath.string();
}

std::filesystem::path iconPath(const std::string &name) {
  const auto sourcePath = std::filesystem::path(TUNE_SOURCE_DIR) / "assets" / "icons" / "fontawesome" / (name + ".svg");
  if (std::filesystem::exists(sourcePath)) {
    return sourcePath;
  }
  return std::filesystem::path("assets") / "icons" / "fontawesome" / (name + ".svg");
}

void setStatus(AppState *state, const std::string &message) {
  gtk_label_set_text(GTK_LABEL(state->statusLabel), message.c_str());
  gtk_widget_set_tooltip_text(state->statusLabel, message.c_str());
}

void setPreviewError(AppState *state, const std::string &message) {
  state->lastPreviewError = message;
  setStatus(state, message);
}

void showVideoPreviewWidget(AppState *state) {
  if (state->imagePreviewWidget != nullptr) {
    gtk_widget_hide(state->imagePreviewWidget);
  }
  if (state->textPreviewWidget != nullptr) {
    gtk_widget_hide(state->textPreviewWidget);
  }
  if (state->videoWidget != nullptr) {
    gtk_widget_show(state->videoWidget);
  }
}

void showImagePreviewWidget(AppState *state) {
  if (state->videoWidget != nullptr) {
    gtk_widget_hide(state->videoWidget);
  }
  if (state->textPreviewWidget != nullptr) {
    gtk_widget_hide(state->textPreviewWidget);
  }
  if (state->imagePreviewWidget != nullptr) {
    gtk_widget_show(state->imagePreviewWidget);
  }
}

void showTextPreviewWidget(AppState *state) {
  if (state->videoWidget != nullptr) {
    gtk_widget_hide(state->videoWidget);
  }
  if (state->imagePreviewWidget != nullptr) {
    gtk_widget_hide(state->imagePreviewWidget);
  }
  if (state->textPreviewWidget != nullptr) {
    gtk_widget_show(state->textPreviewWidget);
  }
}

std::filesystem::path appStateDirectory(const char *leaf) {
  std::filesystem::path base;
  if (const char *xdgState = std::getenv("XDG_STATE_HOME"); xdgState != nullptr && *xdgState != '\0') {
    base = std::filesystem::path(xdgState);
  } else if (const char *home = std::getenv("HOME"); home != nullptr && *home != '\0') {
    base = std::filesystem::path(home) / ".local" / "state";
  } else {
    base = std::filesystem::temp_directory_path();
  }
  return base / "tune-videoeditor" / leaf;
}

std::filesystem::path autosavePath() {
  return appStateDirectory("autosave") / "current-recovery.fcpxml";
}

std::filesystem::path snapshotsDirectory() {
  return appStateDirectory("snapshots");
}

void recordProjectSnapshot(AppState *state, const std::string &label) {
  if (!state->undoHistory.empty()) {
    state->redoHistory.clear();
  }
  state->undoHistory.push_back({state->session.project(), label});
  if (state->undoHistory.size() > 100) {
    state->undoHistory.erase(state->undoHistory.begin());
  }
  state->editHistory.push_back(label);
  if (state->editHistory.size() > 200) {
    state->editHistory.erase(state->editHistory.begin());
  }
}

void resetEditHistory(AppState *state, const std::string &label) {
  state->undoHistory.clear();
  state->redoHistory.clear();
  state->editHistory.clear();
  recordProjectSnapshot(state, label);
}

bool saveCurrentProjectFile(AppState *state, std::string *errorMessage = nullptr) {
  if (state->currentProjectPath.empty()) {
    return false;
  }

  try {
    state->session.saveProject(state->currentProjectPath);
    state->modified = false;
    return true;
  } catch (const std::exception &error) {
    if (errorMessage != nullptr) {
      *errorMessage = error.what();
    }
    return false;
  }
}

void markModified(AppState *state, const std::string &message) {
  state->modified = true;
  recordProjectSnapshot(state, message);
  std::string saveError;
  if (saveCurrentProjectFile(state, &saveError)) {
    setStatus(state, message + " - project saved");
  } else if (!state->currentProjectPath.empty()) {
    setStatus(state, message + " - project save failed: " + saveError);
  } else {
    setStatus(state, message);
  }
  refreshProjectLabel(state);
}

const tune::core::Clip *selectedClip(const AppState *state) {
  if (!state->selectedClip.valid()) {
    return nullptr;
  }
  return state->session.project().timeline().findClip(state->selectedClip.trackId, state->selectedClip.clipId);
}

tune::core::Clip *selectedClip(AppState *state) {
  if (!state->selectedClip.valid()) {
    return nullptr;
  }
  return state->session.project().timeline().findClip(state->selectedClip.trackId, state->selectedClip.clipId);
}

struct TimelineClipRef {
  ClipSelection selection;
  const tune::core::Clip *clip = nullptr;

  [[nodiscard]] bool valid() const {
    return clip != nullptr && selection.valid();
  }
};

struct TimelineHit {
  std::int64_t frame = 0;
  int trackIndex = -1;
  ClipSelection selection;
  bool onRuler = false;
  bool onClip = false;
  bool onLeftEdge = false;
  bool onRightEdge = false;
  bool onPlayhead = false;
  bool onAudioGainLine = false;
};

std::int64_t timelineViewTotalFrames(const AppState *state) {
  return std::max<std::int64_t>(state->session.project().timeline().duration().frames() + 90, 360);
}

void clampTimelineView(AppState *state, int width) {
  const auto totalFrames = timelineViewTotalFrames(state);
  const int availableWidth = std::max(1, width - kTimelineLabelWidth - 32);
  const double pxPerFrame = timelinePixelsPerFrame(state, width);
  const auto visibleFrames = static_cast<std::int64_t>(std::ceil(availableWidth / std::max(0.01, pxPerFrame)));
  const auto maxStart = std::max<std::int64_t>(0, totalFrames - visibleFrames);
  state->timelineViewStartFrame = std::clamp<std::int64_t>(state->timelineViewStartFrame, 0, maxStart);
}

std::int64_t snapTimelineFrame(const AppState *state, std::int64_t frame, int width) {
  if (!state->snapping) {
    return frame;
  }

  const double pxPerFrame = timelinePixelsPerFrame(state, width);
  const auto threshold = std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(8.0 / std::max(0.05, pxPerFrame))));
  std::int64_t best = frame;
  auto bestDistance = threshold + 1;
  auto consider = [&](std::int64_t candidate) {
    const auto distance = std::llabs(candidate - frame);
    if (distance < bestDistance && distance <= threshold) {
      bestDistance = distance;
      best = candidate;
    }
  };

  consider(state->playheadFrame);
  for (const auto &marker : state->session.project().markers()) {
    consider(marker.frame);
  }
  for (const auto &track : state->session.project().timeline().tracks()) {
    for (const auto &clip : track.clips) {
      consider(clip.start.frame());
      consider(clip.start.frame() + clip.duration.frames());
    }
  }
  return std::max<std::int64_t>(0, best);
}

std::int64_t frameFromTimelineX(const AppState *state, GtkWidget *widget, double x) {
  const int width = gtk_widget_get_allocated_width(widget);
  const double pxPerFrame = timelinePixelsPerFrame(state, width);
  const double rawFrame = state->timelineViewStartFrame + ((x - kTimelineLabelWidth) / pxPerFrame);
  const auto frame = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::floor(rawFrame)));
  return snapTimelineFrame(state, frame, width);
}

double timelineFrameToX(const AppState *state, std::int64_t frame, double pxPerFrame) {
  return kTimelineLabelWidth + (frame - state->timelineViewStartFrame) * pxPerFrame;
}

bool isVisualTimelineClip(const tune::core::Clip &clip) {
  return clip.kind == tune::core::ClipKind::Video ||
         clip.kind == tune::core::ClipKind::Image ||
         clip.kind == tune::core::ClipKind::Text ||
         clip.kind == tune::core::ClipKind::Subtitle;
}

bool isPlayableTimelineClip(const tune::core::Clip &clip) {
  return clip.kind == tune::core::ClipKind::Video ||
         clip.kind == tune::core::ClipKind::Audio ||
         clip.kind == tune::core::ClipKind::Image ||
         clip.kind == tune::core::ClipKind::Text ||
         clip.kind == tune::core::ClipKind::Subtitle;
}

bool clipHasStandalonePreviewMedia(const tune::core::Clip &clip) {
  if (clip.kind == tune::core::ClipKind::Text || clip.kind == tune::core::ClipKind::Subtitle) {
    return true;
  }
  return clip.mediaPath.has_value();
}

bool clipContainsFrame(const tune::core::Clip &clip, std::int64_t frame) {
  const auto start = clip.start.frame();
  const auto end = start + clip.duration.frames();
  return frame >= start && frame < end;
}

double audioGainToLineY(const tune::core::Clip &clip, double clipY, double clipH) {
  const double drawableTop = clipY + 7.0;
  const double drawableBottom = clipY + clipH - 7.0;
  const double gain = std::clamp(clip.audioGainDb, kAudioGainMinDb, kAudioGainMaxDb);
  const double ratio = (kAudioGainMaxDb - gain) / (kAudioGainMaxDb - kAudioGainMinDb);
  return drawableTop + ratio * (drawableBottom - drawableTop);
}

double audioGainFromLineY(double y, double clipY, double clipH) {
  const double drawableTop = clipY + 7.0;
  const double drawableBottom = clipY + clipH - 7.0;
  const double ratio = std::clamp((y - drawableTop) / std::max(1.0, drawableBottom - drawableTop), 0.0, 1.0);
  const double gain = kAudioGainMaxDb - ratio * (kAudioGainMaxDb - kAudioGainMinDb);
  return std::clamp(std::round(gain * 2.0) / 2.0, -60.0, 12.0);
}

double audioGainToLinear(double gainDb) {
  if (gainDb <= -59.9) {
    return 0.0;
  }
  return std::pow(10.0, gainDb / 20.0);
}

TimelineClipRef findPlayableClipAtFrame(const AppState *state, std::int64_t frame, bool allowFuture) {
  const auto &tracks = state->session.project().timeline().tracks();

  auto findClip = [&](bool visualOnly) {
    TimelineClipRef future;
    auto futureStart = std::numeric_limits<std::int64_t>::max();

    for (const auto &track : tracks) {
      if (track.muted) {
        continue;
      }
      for (const auto &clip : track.clips) {
        if (!clipHasStandalonePreviewMedia(clip) ||
            !isPlayableTimelineClip(clip) ||
            clip.muted ||
            (visualOnly && !isVisualTimelineClip(clip))) {
          continue;
        }
        if (clipContainsFrame(clip, frame)) {
          return TimelineClipRef{{track.id, clip.id}, &clip};
        }
        if (allowFuture && clip.start.frame() >= frame && clip.start.frame() < futureStart) {
          futureStart = clip.start.frame();
          future = {{track.id, clip.id}, &clip};
        }
      }
    }

    return future;
  };

  auto clip = findClip(true);
  if (clip.valid()) {
    return clip;
  }
  return findClip(false);
}

TimelineHit hitTestTimeline(GtkWidget *widget, AppState *state, double x, double y) {
  TimelineHit hit;
  hit.frame = frameFromTimelineX(state, widget, x);
  hit.onRuler = y < kTimelineRulerHeight;
  const int width = gtk_widget_get_allocated_width(widget);
  const double pxPerFrame = timelinePixelsPerFrame(state, width);
  const double playheadX = timelineFrameToX(state, state->playheadFrame, pxPerFrame);
  hit.onPlayhead = std::abs(x - playheadX) <= 6.0 || (hit.onRuler && std::abs(x - playheadX) <= 12.0);

  const auto &tracks = state->session.project().timeline().tracks();
  hit.trackIndex = state->timelineTrackOffset + static_cast<int>((y - kTimelineRulerHeight) / kTimelineTrackHeight);
  if (hit.onRuler || hit.trackIndex < 0 || hit.trackIndex >= static_cast<int>(tracks.size())) {
    return hit;
  }

  const auto &track = tracks.at(static_cast<std::size_t>(hit.trackIndex));
  for (auto it = track.clips.rbegin(); it != track.clips.rend(); ++it) {
    const auto &clip = *it;
    const double clipX = timelineFrameToX(state, clip.start.frame(), pxPerFrame);
    const double clipW = std::max(18.0, clip.duration.frames() * pxPerFrame);
    const bool insideVisualClip = x >= clipX && x <= clipX + clipW;
    if (!insideVisualClip && !clipContainsFrame(clip, hit.frame)) {
      continue;
    }

    hit.selection = {track.id, clip.id};
    hit.onClip = true;
    hit.onLeftEdge = std::abs(x - clipX) <= kTimelineEdgeHitPx;
    hit.onRightEdge = std::abs(x - (clipX + clipW)) <= kTimelineEdgeHitPx;
    if (clip.kind == tune::core::ClipKind::Audio) {
      const double clipY = kTimelineRulerHeight + hit.trackIndex * kTimelineTrackHeight + 6.0;
      const double clipH = kTimelineTrackHeight - 12.0;
      hit.onAudioGainLine = std::abs(y - audioGainToLineY(clip, clipY, clipH)) <= 6.0;
    }
    return hit;
  }

  return hit;
}

gint64 timelineFrameToNs(const AppState *state, const tune::core::Clip &clip, std::int64_t frame) {
  auto localFrame = std::clamp<std::int64_t>(frame - clip.start.frame(), 0, std::max<std::int64_t>(0, clip.duration.frames() - 1));
  if (clip.reverse) {
    localFrame = std::max<std::int64_t>(0, clip.duration.frames() - 1 - localFrame);
  }
  const double mediaFrame = static_cast<double>(localFrame) * std::max(0.05, clip.playbackRate);
  const double fps = std::max(1.0, state->session.project().settings().frameRate.asDouble());
  return static_cast<gint64>((mediaFrame / fps) * GST_SECOND);
}

bool seekPreviewToNs(AppState *state, gint64 positionNs) {
  if (state->playbin == nullptr || positionNs < 0) {
    return true;
  }

  return gst_element_seek_simple(state->playbin,
                                 GST_FORMAT_TIME,
                                 static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE),
                                 positionNs) == TRUE;
}

void queuePreviewSeek(AppState *state, gint64 positionNs, bool waitForPreroll) {
  state->pendingPreviewSeek = false;
  state->pendingPreviewSeekNs = 0;

  if (positionNs < 0) {
    return;
  }

  if (!waitForPreroll && seekPreviewToNs(state, positionNs)) {
    return;
  }

  state->pendingPreviewSeek = true;
  state->pendingPreviewSeekNs = positionNs;
}

void applyPendingPreviewSeek(AppState *state) {
  if (!state->pendingPreviewSeek) {
    return;
  }

  const auto positionNs = state->pendingPreviewSeekNs;
  state->pendingPreviewSeek = false;
  state->pendingPreviewSeekNs = 0;
  if (!seekPreviewToNs(state, positionNs)) {
    setStatus(state, "Preview seek unavailable for this media");
  }
}

std::string shellQuote(const std::string &value) {
  std::string quoted = "'";
  for (const char ch : value) {
    if (ch == '\'') {
      quoted += "'\\''";
    } else {
      quoted += ch;
    }
  }
  quoted += "'";
  return quoted;
}

bool commandAvailable(const char *command) {
  const std::string check = "command -v " + std::string(command) + " >/dev/null 2>&1";
  return std::system(check.c_str()) == 0;
}

std::string sanitizedStem(const std::filesystem::path &path) {
  auto stem = path.stem().string();
  if (stem.empty()) {
    stem = "media";
  }
  for (char &ch : stem) {
    const auto uch = static_cast<unsigned char>(ch);
    if (std::isalnum(uch) == 0 && ch != '-' && ch != '_') {
      ch = '_';
    }
  }
  if (stem.size() > 48) {
    stem.resize(48);
  }
  return stem;
}

std::filesystem::path previewCacheDirectory() {
  if (const char *xdgCache = std::getenv("XDG_CACHE_HOME"); xdgCache != nullptr && *xdgCache != '\0') {
    return std::filesystem::path(xdgCache) / "tune-videoeditor" / "proxies";
  }
  if (const char *home = std::getenv("HOME"); home != nullptr && *home != '\0') {
    return std::filesystem::path(home) / ".cache" / "tune-videoeditor" / "proxies";
  }
  return std::filesystem::temp_directory_path() / "tune-videoeditor" / "proxies";
}

std::string previewCacheKey(const std::filesystem::path &source) {
  std::ostringstream fingerprint;
  fingerprint << source.string();
  try {
    fingerprint << "|" << std::filesystem::file_size(source);
    fingerprint << "|" << std::filesystem::last_write_time(source).time_since_epoch().count();
  } catch (const std::exception &) {
    fingerprint << "|unknown";
  }

  std::ostringstream key;
  key << std::hex << std::hash<std::string>{}(fingerprint.str());
  return key.str();
}

std::filesystem::path previewProxyPath(const std::filesystem::path &source) {
  return previewCacheDirectory() / (sanitizedStem(source) + "-" + previewCacheKey(source) + ".preview-av.mp4");
}

std::filesystem::path timelineThumbnailDirectory() {
  return previewCacheDirectory().parent_path() / "timeline-thumbnails";
}

std::filesystem::path timelineWaveformDirectory() {
  return previewCacheDirectory().parent_path() / "audio-waveforms";
}

std::filesystem::path timelineThumbnailPath(const std::filesystem::path &source, std::int64_t frame) {
  return timelineThumbnailDirectory() /
         (sanitizedStem(source) + "-" + previewCacheKey(source) + "-f" + std::to_string(frame) + ".jpg");
}

std::filesystem::path timelineWaveformPath(const std::filesystem::path &source) {
  return timelineWaveformDirectory() / (sanitizedStem(source) + "-" + previewCacheKey(source) + ".waveform.png");
}

std::string timelineThumbnailMemoryKey(const std::filesystem::path &source,
                                       tune::core::ClipKind kind,
                                       std::int64_t frame) {
  return previewCacheKey(source) + "|" + clipKindName(kind) + "|" + std::to_string(frame);
}

bool usableProxyFile(const std::filesystem::path &path);

bool usableProxyFile(const std::filesystem::path &path) {
  try {
    return std::filesystem::exists(path) && std::filesystem::file_size(path) > 1024;
  } catch (const std::exception &) {
    return false;
  }
}

bool usableThumbnailFile(const std::filesystem::path &path) {
  std::error_code error;
  if (!std::filesystem::exists(path, error)) {
    return false;
  }
  const auto size = std::filesystem::file_size(path, error);
  return !error && size > 512;
}

bool usableWaveformFile(const std::filesystem::path &path) {
  std::error_code error;
  if (!std::filesystem::exists(path, error)) {
    return false;
  }
  const auto size = std::filesystem::file_size(path, error);
  return !error && size > 512;
}

std::int64_t quantizeThumbnailFrame(std::int64_t frame, double fps) {
  const auto step = std::max<std::int64_t>(1, static_cast<std::int64_t>(std::llround(std::max(1.0, fps) * 0.5)));
  return std::max<std::int64_t>(0, (frame / step) * step);
}

bool generateTimelineThumbnailFile(const std::filesystem::path &source,
                                   std::int64_t frame,
                                   double fps,
                                   const std::filesystem::path &output) {
  if (usableThumbnailFile(output)) {
    return true;
  }
  if (!commandAvailable("ffmpeg") ||
      tune::media::guessMediaKind(source) != tune::media::MediaKind::Video ||
      !mediaFileLooksValid(source, tune::media::MediaKind::Video)) {
    return false;
  }

  std::error_code error;
  std::filesystem::create_directories(output.parent_path(), error);
  if (error) {
    return false;
  }

  const auto proxy = previewProxyPath(source);
  const auto input = usableProxyFile(proxy) ? proxy : source;
  const auto tempOutput = output.string() + ".tmp.jpg";
  std::filesystem::remove(tempOutput, error);

  std::ostringstream seconds;
  seconds << std::fixed << std::setprecision(3) << (static_cast<double>(frame) / std::max(1.0, fps));
  const std::string command =
      "ffmpeg -y -hide_banner -loglevel error -ss " + seconds.str() + " -i " + shellQuote(input.string()) +
      " -map 0:v:0 -frames:v 1 -vf scale=180:-1 -q:v 5 " + shellQuote(tempOutput);

  if (std::system(command.c_str()) == 0 && usableThumbnailFile(tempOutput)) {
    std::filesystem::rename(tempOutput, output, error);
    return !error && usableThumbnailFile(output);
  }

  std::filesystem::remove(tempOutput, error);
  return false;
}

GdkPixbuf *timelineThumbnailPixbuf(AppState *state,
                                   const std::filesystem::path &source,
                                   tune::core::ClipKind kind,
                                   std::int64_t frame,
                                   double fps) {
  const auto thumbnailFrame = kind == tune::core::ClipKind::Image ? 0 : quantizeThumbnailFrame(frame, fps);
  const auto key = timelineThumbnailMemoryKey(source, kind, thumbnailFrame);
  if (const auto cached = state->timelineThumbnails.find(key); cached != state->timelineThumbnails.end()) {
    return cached->second;
  }
  if (state->timelineThumbnailFailures.count(key) != 0) {
    return nullptr;
  }

  std::filesystem::path loadPath = source;
  if (kind == tune::core::ClipKind::Video) {
    loadPath = timelineThumbnailPath(source, thumbnailFrame);
    if (!generateTimelineThumbnailFile(source, thumbnailFrame, fps, loadPath)) {
      state->timelineThumbnailFailures.insert(key);
      return nullptr;
    }
  } else if (kind != tune::core::ClipKind::Image || !std::filesystem::exists(source)) {
    state->timelineThumbnailFailures.insert(key);
    return nullptr;
  }

  GError *error = nullptr;
  auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(loadPath.string().c_str(), 180, 96, TRUE, &error);
  if (pixbuf == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    state->timelineThumbnailFailures.insert(key);
    return nullptr;
  }

  state->timelineThumbnails[key] = pixbuf;
  return pixbuf;
}

bool generateTimelineWaveformFile(const std::filesystem::path &source, const std::filesystem::path &output) {
  if (usableWaveformFile(output)) {
    return true;
  }
  if (!std::filesystem::exists(source) || !commandAvailable("ffmpeg")) {
    return false;
  }
  if (tune::media::guessMediaKind(source) == tune::media::MediaKind::Video &&
      !mediaFileLooksValid(source, tune::media::MediaKind::Video)) {
    return false;
  }

  std::error_code error;
  std::filesystem::create_directories(output.parent_path(), error);
  if (error) {
    return false;
  }

  const auto tempOutput = output.string() + ".tmp.png";
  std::filesystem::remove(tempOutput, error);
  const std::string command =
      "ffmpeg -y -hide_banner -loglevel error -i " + shellQuote(source.string()) +
      " -filter_complex " + shellQuote("aformat=channel_layouts=mono,showwavespic=s=1600x128:colors=white") +
      " -frames:v 1 " + shellQuote(tempOutput);

  if (std::system(command.c_str()) == 0 && usableWaveformFile(tempOutput)) {
    std::filesystem::rename(tempOutput, output, error);
    return !error && usableWaveformFile(output);
  }

  std::filesystem::remove(tempOutput, error);
  return false;
}

GdkPixbuf *timelineWaveformPixbuf(AppState *state, const std::filesystem::path &source) {
  const auto key = previewCacheKey(source);
  if (const auto cached = state->timelineWaveforms.find(key); cached != state->timelineWaveforms.end()) {
    return cached->second;
  }
  if (state->timelineWaveformFailures.count(key) != 0) {
    return nullptr;
  }

  const auto waveform = timelineWaveformPath(source);
  if (!generateTimelineWaveformFile(source, waveform)) {
    state->timelineWaveformFailures.insert(key);
    return nullptr;
  }

  GError *error = nullptr;
  auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(waveform.string().c_str(), 1600, 128, FALSE, &error);
  if (pixbuf == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    state->timelineWaveformFailures.insert(key);
    return nullptr;
  }

  state->timelineWaveforms[key] = pixbuf;
  return pixbuf;
}

int clearTimelineThumbnailCacheForSource(AppState *state, const std::filesystem::path &source) {
  const auto sourceKey = previewCacheKey(source);
  const auto memoryPrefix = sourceKey + "|";
  for (auto it = state->timelineThumbnails.begin(); it != state->timelineThumbnails.end();) {
    if (it->first.starts_with(memoryPrefix)) {
      if (it->second != nullptr) {
        g_object_unref(it->second);
      }
      it = state->timelineThumbnails.erase(it);
    } else {
      ++it;
    }
  }
  for (auto it = state->timelineThumbnailFailures.begin(); it != state->timelineThumbnailFailures.end();) {
    if (it->starts_with(memoryPrefix)) {
      it = state->timelineThumbnailFailures.erase(it);
    } else {
      ++it;
    }
  }

  int removed = 0;
  const auto prefix = sanitizedStem(source) + "-" + sourceKey + "-f";
  std::error_code error;
  const auto directory = timelineThumbnailDirectory();
  if (!std::filesystem::exists(directory, error)) {
    return removed;
  }
  for (const auto &entry : std::filesystem::directory_iterator(directory, error)) {
    if (error) {
      break;
    }
    const auto filename = entry.path().filename().string();
    if (filename.starts_with(prefix)) {
      std::filesystem::remove(entry.path(), error);
      if (!error) {
        ++removed;
      }
    }
  }
  return removed;
}

int clearTimelineWaveformCacheForSource(AppState *state, const std::filesystem::path &source) {
  const auto sourceKey = previewCacheKey(source);
  if (const auto waveform = state->timelineWaveforms.find(sourceKey); waveform != state->timelineWaveforms.end()) {
    if (waveform->second != nullptr) {
      g_object_unref(waveform->second);
    }
    state->timelineWaveforms.erase(waveform);
  }
  state->timelineWaveformFailures.erase(sourceKey);

  std::error_code error;
  const auto waveformPath = timelineWaveformPath(source);
  const bool removed = std::filesystem::remove(waveformPath, error);
  std::filesystem::remove(waveformPath.string() + ".tmp.png", error);
  return removed ? 1 : 0;
}

void flushGtkEvents() {
  while (gtk_events_pending() != 0) {
    gtk_main_iteration_do(FALSE);
  }
}

bool ensurePreviewProxy(AppState *state, const std::filesystem::path &source) {
  if (tune::media::guessMediaKind(source) != tune::media::MediaKind::Video) {
    return false;
  }
  if (!std::filesystem::exists(source) || state->proxyFailures.count(source.string()) != 0) {
    return false;
  }
  if (!mediaFileLooksValid(source, tune::media::MediaKind::Video)) {
    state->proxyFailures.insert(source.string());
    setPreviewError(state, "Cannot create preview cache for " + source.filename().string() + ": " +
                               invalidMediaReason(source, tune::media::MediaKind::Video));
    return false;
  }

  const auto proxy = previewProxyPath(source);
  if (usableProxyFile(proxy)) {
    return true;
  }
  if (!commandAvailable("ffmpeg")) {
    state->proxyFailures.insert(source.string());
    return false;
  }

  try {
    std::filesystem::create_directories(proxy.parent_path());
  } catch (const std::exception &) {
    state->proxyFailures.insert(source.string());
    return false;
  }

  const auto tempProxy = proxy.string() + ".tmp.mp4";
  std::filesystem::remove(tempProxy);
  setStatus(state, "Creating preview cache: " + source.filename().string());
  flushGtkEvents();

  const std::string command =
      "ffmpeg -y -hide_banner -loglevel error -i " + shellQuote(source.string()) +
      " -map 0:v:0 -map 0:a? -sn -dn -vf scale=960:-2,fps=30"
      " -c:v libx264 -preset ultrafast -tune fastdecode -crf 30"
      " -pix_fmt yuv420p -c:a aac -b:a 128k -ar 48000 -ac 2 -movflags +faststart " +
      shellQuote(tempProxy);

  if (std::system(command.c_str()) == 0 && usableProxyFile(tempProxy)) {
    std::filesystem::rename(tempProxy, proxy);
    setStatus(state, "Preview cache ready: " + proxy.filename().string());
    return true;
  }

  std::filesystem::remove(tempProxy);
  state->proxyFailures.insert(source.string());
  setPreviewError(state, "Preview cache failed for " + source.filename().string() + ". Source may be corrupt or unsupported.");
  return false;
}

std::filesystem::path previewPlaybackPath(AppState *state, const std::filesystem::path &source) {
  if (state->playbackQuality == PlaybackQuality::Full) {
    return source;
  }
  if (ensurePreviewProxy(state, source)) {
    return previewProxyPath(source);
  }
  return source;
}

std::string discovererResultName(GstDiscovererResult result) {
  switch (result) {
  case GST_DISCOVERER_OK:
    return "ok";
  case GST_DISCOVERER_URI_INVALID:
    return "invalid media URI";
  case GST_DISCOVERER_ERROR:
    return "media discovery error";
  case GST_DISCOVERER_TIMEOUT:
    return "media discovery timed out";
  case GST_DISCOVERER_BUSY:
    return "media discovery busy";
  case GST_DISCOVERER_MISSING_PLUGINS:
    return "missing GStreamer plugin";
  }
  return "unknown discovery result";
}

struct MediaPreflight {
  bool ok = false;
  std::string message;
};

MediaPreflight preflightMediaUri(const std::filesystem::path &path, const char *uri) {
  const auto byExtension = tune::media::guessMediaKind(path);
  if (isSupportedTimelineMedia(byExtension)) {
    return {true, "Media ready by extension"};
  }

  GError *error = nullptr;
  GstDiscoverer *discoverer = gst_discoverer_new(5 * GST_SECOND, &error);
  if (discoverer == nullptr) {
    std::string message = "Media discovery unavailable";
    if (error != nullptr) {
      message += ": ";
      message += error->message;
      g_error_free(error);
    }
    return {true, message};
  }

  GstDiscovererInfo *info = gst_discoverer_discover_uri(discoverer, uri, &error);
  if (info == nullptr) {
    std::string message = "Cannot inspect media";
    if (error != nullptr) {
      message += ": ";
      message += error->message;
      g_error_free(error);
    }
    gst_object_unref(discoverer);
    return {false, message};
  }

  const auto result = gst_discoverer_info_get_result(info);
  if (result != GST_DISCOVERER_OK) {
    std::string message = discovererResultName(result);
    if (error != nullptr) {
      message += ": ";
      message += error->message;
      g_error_free(error);
    }
    const gchar **missing = gst_discoverer_info_get_missing_elements_installer_details(info);
    if (missing != nullptr && missing[0] != nullptr) {
      message += ". Install the missing GStreamer codec/plugin package.";
    }
    gst_discoverer_info_unref(info);
    gst_object_unref(discoverer);
    return {false, message};
  }

  GList *videoStreams = gst_discoverer_info_get_streams(info, GST_TYPE_DISCOVERER_VIDEO_INFO);
  GList *audioStreams = gst_discoverer_info_get_streams(info, GST_TYPE_DISCOVERER_AUDIO_INFO);
  const bool hasPlayableStream = videoStreams != nullptr || audioStreams != nullptr;
  if (videoStreams != nullptr) {
    gst_discoverer_stream_info_list_free(videoStreams);
  }
  if (audioStreams != nullptr) {
    gst_discoverer_stream_info_list_free(audioStreams);
  }

  gst_discoverer_info_unref(info);
  gst_object_unref(discoverer);

  if (!hasPlayableStream) {
    const auto kind = tune::media::guessMediaKind(path);
    if (isSupportedTimelineMedia(kind)) {
      return {true, "Media ready by extension"};
    }
    return {false, "No playable video or audio stream found. " + std::string(supportedMediaText())};
  }
  return {true, "Media ready"};
}

tune::media::MediaKind detectMediaKind(const std::filesystem::path &path) {
  const auto byExtension = tune::media::guessMediaKind(path);
  if (isSupportedTimelineMedia(byExtension)) {
    if (!std::filesystem::exists(path) || mediaFileLooksValid(path, byExtension)) {
      return byExtension;
    }
    return tune::media::MediaKind::Unknown;
  }
  if (!std::filesystem::exists(path)) {
    return byExtension;
  }

  GError *error = nullptr;
  gchar *uri = g_filename_to_uri(path.string().c_str(), nullptr, &error);
  if (uri == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    return byExtension;
  }

  GstDiscoverer *discoverer = gst_discoverer_new(5 * GST_SECOND, &error);
  if (discoverer == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    g_free(uri);
    return byExtension;
  }

  GstDiscovererInfo *info = gst_discoverer_discover_uri(discoverer, uri, &error);
  g_free(uri);
  if (error != nullptr) {
    g_error_free(error);
  }
  if (info == nullptr) {
    gst_object_unref(discoverer);
    return byExtension;
  }

  tune::media::MediaKind detected = byExtension;
  if (gst_discoverer_info_get_result(info) == GST_DISCOVERER_OK) {
    GList *videoStreams = gst_discoverer_info_get_streams(info, GST_TYPE_DISCOVERER_VIDEO_INFO);
    GList *audioStreams = gst_discoverer_info_get_streams(info, GST_TYPE_DISCOVERER_AUDIO_INFO);
    if (videoStreams != nullptr) {
      detected = tune::media::MediaKind::Video;
    } else if (audioStreams != nullptr) {
      detected = tune::media::MediaKind::Audio;
    }
    if (videoStreams != nullptr) {
      gst_discoverer_stream_info_list_free(videoStreams);
    }
    if (audioStreams != nullptr) {
      gst_discoverer_stream_info_list_free(audioStreams);
    }
  }

  gst_discoverer_info_unref(info);
  gst_object_unref(discoverer);
  return detected;
}

bool mediaHasAudioStream(const std::filesystem::path &path) {
  if (!std::filesystem::exists(path)) {
    return false;
  }

  GError *error = nullptr;
  gchar *uri = g_filename_to_uri(path.string().c_str(), nullptr, &error);
  if (uri == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    return false;
  }

  GstDiscoverer *discoverer = gst_discoverer_new(5 * GST_SECOND, &error);
  if (discoverer == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    g_free(uri);
    return false;
  }

  GstDiscovererInfo *info = gst_discoverer_discover_uri(discoverer, uri, &error);
  g_free(uri);
  if (error != nullptr) {
    g_error_free(error);
  }
  if (info == nullptr) {
    gst_object_unref(discoverer);
    return false;
  }

  GList *audioStreams = gst_discoverer_info_get_streams(info, GST_TYPE_DISCOVERER_AUDIO_INFO);
  const bool hasAudio = audioStreams != nullptr;
  if (audioStreams != nullptr) {
    gst_discoverer_stream_info_list_free(audioStreams);
  }
  gst_discoverer_info_unref(info);
  gst_object_unref(discoverer);
  return hasAudio;
}

void setPreviewAudioGain(AppState *state, double gainDb) {
  if (state->playbin == nullptr) {
    return;
  }
  if (g_object_class_find_property(G_OBJECT_GET_CLASS(state->playbin), "mute") != nullptr) {
    g_object_set(state->playbin, "mute", FALSE, nullptr);
  }
  if (g_object_class_find_property(G_OBJECT_GET_CLASS(state->playbin), "volume") != nullptr) {
    g_object_set(state->playbin, "volume", audioGainToLinear(gainDb), nullptr);
  }
}

bool loadTextTimelinePreview(AppState *state, const tune::core::Clip &clip) {
  if (state->textPreviewWidget == nullptr) {
    setPreviewError(state, "Text preview widget unavailable");
    return false;
  }

  if (state->playbin != nullptr) {
    gst_element_set_state(state->playbin, GST_STATE_READY);
  }

  std::string text = clip.name.empty() ? clipKindName(clip.kind) : clip.name;
  if (clip.kind == tune::core::ClipKind::Subtitle) {
    text = "CC\n" + text;
  }
  gtk_label_set_text(GTK_LABEL(state->textPreviewWidget), text.c_str());
  showTextPreviewWidget(state);
  state->loadedPreviewPath.clear();
  state->lastPreviewError.clear();
  state->pendingPreviewSeek = false;
  state->pendingPreviewSeekNs = 0;
  setStatus(state, clipKindName(clip.kind) + " preview loaded: " + text);
  return true;
}

bool loadTimelineClipPreview(AppState *state, const TimelineClipRef &ref, bool autoplay) {
  state->lastPreviewError.clear();
  if (!ref.valid()) {
    return false;
  }

  if (ref.clip->kind == tune::core::ClipKind::Text || ref.clip->kind == tune::core::ClipKind::Subtitle) {
    state->loadedTimelineClip = ref.selection;
    state->selectedClip = ref.selection;
    state->selectedTrackId = ref.selection.trackId;
    return loadTextTimelinePreview(state, *ref.clip);
  }

  if (!ref.clip->mediaPath.has_value()) {
    return false;
  }

  const bool needsLoad = state->loadedTimelineClip.trackId != ref.selection.trackId ||
                         state->loadedTimelineClip.clipId != ref.selection.clipId;
  if (needsLoad) {
    if (!loadPreviewMedia(state, previewPlaybackPath(state, *ref.clip->mediaPath))) {
      return false;
    }
  }

  state->loadedTimelineClip = ref.selection;
  state->selectedClip = ref.selection;
  state->selectedTrackId = ref.selection.trackId;
  if (ref.clip->kind == tune::core::ClipKind::Image) {
    return true;
  }
  setPreviewAudioGain(state, ref.clip->audioGainDb);
  queuePreviewSeek(state, timelineFrameToNs(state, *ref.clip, state->playheadFrame), needsLoad);

  if (autoplay && state->playbin != nullptr) {
    gst_element_set_state(state->playbin, GST_STATE_PLAYING);
  }
  return true;
}

bool loadTimelineClipAtPlayhead(AppState *state, bool allowFuture, bool autoplay) {
  auto ref = findPlayableClipAtFrame(state, state->playheadFrame, allowFuture);
  if (!ref.valid()) {
    return false;
  }

  if (state->playheadFrame < ref.clip->start.frame()) {
    state->playheadFrame = ref.clip->start.frame();
  }
  return loadTimelineClipPreview(state, ref, autoplay);
}

bool syncViewerToPlayhead(AppState *state, bool allowFuture, bool autoplay, bool preserveSelection) {
  const auto selection = state->selectedClip;
  const bool loaded = loadTimelineClipAtPlayhead(state, allowFuture, autoplay);
  if (preserveSelection) {
    state->selectedClip = selection;
  }
  return loaded;
}

std::int64_t playbackStepFrames(const AppState *state) {
  const double fps = std::max(1.0, state->session.project().settings().frameRate.asDouble());
  return std::max<std::int64_t>(1, static_cast<std::int64_t>(std::llround(fps * kTimelinePlaybackTickMs / 1000.0)));
}

void clearTimelineDrag(AppState *state) {
  state->dragMode = TimelineDragMode::None;
  state->dragClip.clear();
  state->dragTrackId.clear();
  state->dragTrackStartIndex = -1;
  state->dragTrackTargetIndex = -1;
  state->dragStartFrame = 0;
  state->dragAppliedDelta = 0;
  state->dragChanged = false;
}

void resetTimelineView(AppState *state) {
  state->timelineZoom = 1.0;
  state->timelineViewStartFrame = 0;
  state->timelineTrackOffset = 0;
  state->selectedTrackId.clear();
}

void refreshProjectLabel(AppState *state) {
  auto text = "Project: " + projectPathLabel(state);
  if (state->modified) {
    text += " *";
  }
  gtk_label_set_text(GTK_LABEL(state->projectLabel), text.c_str());
  gtk_widget_set_tooltip_text(state->projectLabel, text.c_str());
}

void refreshInspector(AppState *state) {
  std::ostringstream out;
  const auto &settings = state->session.project().settings();
  const auto &timeline = state->session.project().timeline();

  out << "Project\n";
  out << "Name: " << settings.name << "\n";
  out << "Path: " << projectPathLabel(state) << "\n";
  out << "Event: " << settings.eventName << "\n";
  out << "Timecode: " << settings.startingTimecode << "\n";
  out << "Format: " << settings.width << "x" << settings.height << " @ "
      << settings.frameRate.asDouble() << " fps\n";
  out << "Rendering: " << settings.renderCodec << "\n";
  out << "Color: " << settings.colorSpace << "\n";
  out << "Audio: " << settings.audioChannels << " @ " << settings.audioSampleRate << " Hz\n";
  out << "Duration: " << timeline.duration().frames() << " frames\n\n";

  if (state->selectedMedia >= 0 && state->selectedMedia < static_cast<int>(state->media.size())) {
    const auto &item = state->media.at(static_cast<std::size_t>(state->selectedMedia));
    out << "Selected Media\n";
    out << item.path.filename().string() << "\n";
    out << tune::media::mediaKindName(item.kind) << "\n\n";
  }

  const auto activeTimelineId = activeTrackId(state);
  const auto *activeTimeline = timeline.findTrack(activeTimelineId);
  if (activeTimeline != nullptr) {
    out << "Selected Timeline\n";
    out << activeTimeline->name << " [" << trackTypeName(activeTimeline->type) << "]\n";
    out << "Clips: " << activeTimeline->clips.size() << "\n\n";
  }

  const auto *clip = selectedClip(state);
  if (clip != nullptr) {
    out << "Selected Clip\n";
    out << clip->name << "\n";
    out << "Kind: " << clipKindName(clip->kind) << "\n";
    out << "Start: " << clip->start.frame() << "\n";
    out << "Duration: " << clip->duration.frames() << "\n";
    out << "Scale: " << clip->scalePercent << "%\n";
    out << "Position: " << clip->positionX << ", " << clip->positionY << "\n";
    out << "Rotation: " << clip->rotationDegrees << " deg\n";
    out << "Opacity: " << clip->opacityPercent << "%\n";
    out << "Crop L/R/T/B: " << clip->cropLeftPercent << "/"
        << clip->cropRightPercent << "/" << clip->cropTopPercent << "/"
        << clip->cropBottomPercent << "%\n";
    out << "Speed: " << clip->playbackRate << "x" << (clip->reverse ? " reverse" : "") << "\n";
    out << "Audio Gain: " << std::showpos << std::fixed << std::setprecision(1) << clip->audioGainDb << std::noshowpos
        << std::defaultfloat << " dB\n";
    out << "Audio Fade: " << clip->audioFadeInFrames << " in / " << clip->audioFadeOutFrames << " out\n";
    if (!clip->role.empty() || !clip->subrole.empty()) {
      out << "Role: " << (clip->role.empty() ? "-" : clip->role)
          << " / " << (clip->subrole.empty() ? "-" : clip->subrole) << "\n";
    }
    out << "Keyframes: " << clip->keyframes.size() << "\n";
    out << "Effects: " << clip->effectIds.size() << "\n";
    for (const auto &effectId : clip->effectIds) {
      const auto *definition = state->session.effects().find(effectId);
      out << "  - " << (definition == nullptr ? effectId : definition->name) << "\n";
    }
  } else {
    out << "Selected Clip\n";
    out << "None\n";
  }

  out << "\nTool: " << toolName(state->tool) << "\n";
  out << "Selected Effect: ";
  const auto *effect = state->session.effects().find(state->selectedEffectId);
  out << (effect == nullptr ? state->selectedEffectId : effect->name) << "\n";
  out << "Snapping: " << (state->snapping ? "On" : "Off") << "\n";
  out << "Magnetic: " << (state->magneticTimeline ? "On" : "Off") << "\n";
  out << "Lanes: " << (state->trackLanes ? "Track" : "Clip") << "\n";
  out << "Skimming: " << (state->skimming ? "On" : "Off") << "\n";
  out << "Audio Skim: " << (state->audioSkimming ? "On" : "Off") << "\n";
  out << "Loop: " << (state->loopPlayback ? "On" : "Off") << "\n";
  if (state->rangeActive) {
    out << "Range: " << std::min(state->rangeStartFrame, state->rangeEndFrame) << "-"
        << std::max(state->rangeStartFrame, state->rangeEndFrame) << "\n";
  }
  out << "History: " << state->undoHistory.size() << " undo, " << state->redoHistory.size() << " redo\n";

  gtk_label_set_text(GTK_LABEL(state->inspectorText), out.str().c_str());
}

void refreshTimeline(AppState *state) {
  gtk_widget_queue_draw(state->timelineArea);
}

void refreshAll(AppState *state) {
  refreshProjectLabel(state);
  refreshInspector(state);
  refreshTimeline(state);
  rebuildTimelineIndex(state);
}

void clearListBox(GtkWidget *list) {
  if (list == nullptr) {
    return;
  }
  GList *children = gtk_container_get_children(GTK_CONTAINER(list));
  for (GList *item = children; item != nullptr; item = item->next) {
    gtk_widget_destroy(GTK_WIDGET(item->data));
  }
  g_list_free(children);
}

GtkWidget *makeListRow(const std::string &text) {
  auto *row = gtk_list_box_row_new();
  auto *label = gtk_label_new(text.c_str());
  gtk_label_set_xalign(GTK_LABEL(label), 0.0F);
  gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
  gtk_label_set_single_line_mode(GTK_LABEL(label), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(label), 34);
  gtk_widget_set_hexpand(label, TRUE);
  gtk_widget_set_tooltip_text(row, text.c_str());
  gtk_widget_set_margin_start(label, 10);
  gtk_widget_set_margin_end(label, 10);
  gtk_widget_set_margin_top(label, 4);
  gtk_widget_set_margin_bottom(label, 4);
  gtk_container_add(GTK_CONTAINER(row), label);
  return row;
}

void rebuildMediaList(AppState *state) {
  clearListBox(state->mediaList);
  for (std::size_t index = 0; index < state->media.size(); ++index) {
    const auto &item = state->media.at(index);
    auto text = item.path.filename().string() + "   [" + tune::media::mediaKindName(item.kind) + "]";
    auto *row = makeListRow(text);
    g_object_set_data(G_OBJECT(row), "media-index", GINT_TO_POINTER(static_cast<int>(index)));
    gtk_drag_source_set(row, GDK_BUTTON1_MASK, kMediaDragTargets, 1, GDK_ACTION_COPY);
    g_signal_connect(row, "drag-data-get", G_CALLBACK(onMediaDragDataGet), state);
    gtk_list_box_insert(GTK_LIST_BOX(state->mediaList), row, -1);
  }
  gtk_widget_show_all(state->mediaList);
}

void collectMediaFromTimeline(AppState *state) {
  state->media.clear();
  std::set<std::string> seen;
  for (const auto &track : state->session.project().timeline().tracks()) {
    for (const auto &clip : track.clips) {
      if (!clip.mediaPath.has_value() ||
          seen.count(*clip.mediaPath) != 0) {
        continue;
      }
      seen.insert(*clip.mediaPath);
      state->media.push_back({*clip.mediaPath, detectMediaKind(*clip.mediaPath)});
    }
  }
  state->selectedMedia = state->media.empty() ? -1 : 0;
  rebuildMediaList(state);
}

void rebuildEffectsList(AppState *state) {
  clearListBox(state->effectsList);
  for (const auto &effect : state->session.effects().items()) {
    const auto text = effect.name + "   [" + tune::effects::assetKindName(effect.kind) + "]";
    auto *row = makeListRow(text);
    g_object_set_data_full(G_OBJECT(row), "effect-id", g_strdup(effect.id.c_str()), g_free);
    gtk_list_box_insert(GTK_LIST_BOX(state->effectsList), row, -1);
  }
  gtk_widget_show_all(state->effectsList);
}

void rebuildTimelineIndex(AppState *state) {
  if (state->timelineIndexList == nullptr) {
    return;
  }

  clearListBox(state->timelineIndexList);
  const auto &project = state->session.project();
  for (const auto &marker : project.markers()) {
    const auto text = std::string(marker.chapter ? "Chapter  " : "Marker   ") +
                      std::to_string(marker.frame) + "  " + marker.name;
    auto *row = makeListRow(text);
    g_object_set_data(G_OBJECT(row), "timeline-frame", GINT_TO_POINTER(static_cast<int>(marker.frame)));
    gtk_list_box_insert(GTK_LIST_BOX(state->timelineIndexList), row, -1);
  }

  for (const auto &track : project.timeline().tracks()) {
    for (const auto &clip : track.clips) {
      const auto text = "Clip     " + std::to_string(clip.start.frame()) + "  " + track.name + " / " + clip.name;
      auto *row = makeListRow(text);
      g_object_set_data(G_OBJECT(row), "timeline-frame", GINT_TO_POINTER(static_cast<int>(clip.start.frame())));
      gtk_list_box_insert(GTK_LIST_BOX(state->timelineIndexList), row, -1);
    }
  }

  if (!state->editHistory.empty()) {
    auto *separatorRow = makeListRow("Recent Edits");
    gtk_list_box_insert(GTK_LIST_BOX(state->timelineIndexList), separatorRow, -1);
    const auto start = state->editHistory.size() > 8 ? state->editHistory.size() - 8 : 0;
    for (std::size_t index = start; index < state->editHistory.size(); ++index) {
      auto *row = makeListRow("History  " + state->editHistory.at(index));
      gtk_list_box_insert(GTK_LIST_BOX(state->timelineIndexList), row, -1);
    }
  }

  gtk_widget_show_all(state->timelineIndexList);
}

void onTimelineIndexActivated(GtkListBox *, GtkListBoxRow *row, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (row == nullptr) {
    return;
  }

  state->playheadFrame = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "timeline-frame"));
  syncViewerToPlayhead(state, true, false, true);
  setStatus(state, "Timeline index jumped to frame " + std::to_string(state->playheadFrame));
  refreshAll(state);
}

tune::core::TrackType requiredTrackType(const MediaItem &item) {
  return item.kind == tune::media::MediaKind::Audio ? tune::core::TrackType::Audio : tune::core::TrackType::Video;
}

std::string trackForDrop(AppState *state, tune::core::TrackType requiredType, int y) {
  auto &timeline = state->session.project().timeline();
  auto &tracks = timeline.tracks();
  const int trackIndex = static_cast<int>((y - kTimelineRulerHeight) / kTimelineTrackHeight);
  if (trackIndex >= 0 && trackIndex < static_cast<int>(tracks.size()) && tracks.at(static_cast<std::size_t>(trackIndex)).type == requiredType) {
    return tracks.at(static_cast<std::size_t>(trackIndex)).id;
  }

  for (const auto &track : tracks) {
    if (track.type == requiredType && !track.locked) {
      return track.id;
    }
  }

  auto &track = timeline.addTrack(requiredType, requiredType == tune::core::TrackType::Audio ? "Audio" : "Video");
  return track.id;
}

std::string firstTrackForType(AppState *state, tune::core::TrackType requiredType) {
  auto &timeline = state->session.project().timeline();
  for (const auto &track : timeline.tracks()) {
    if (track.type == requiredType && !track.locked) {
      return track.id;
    }
  }
  auto &track = timeline.addTrack(requiredType, requiredType == tune::core::TrackType::Audio ? "Audio" : "Video");
  return track.id;
}

int trackIndexById(const AppState *state, const std::string &trackId) {
  const auto &tracks = state->session.project().timeline().tracks();
  for (std::size_t index = 0; index < tracks.size(); ++index) {
    if (tracks.at(index).id == trackId) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

int timelineTrackIndexFromY(AppState *state, GtkWidget *widget, double y) {
  const auto &tracks = state->session.project().timeline().tracks();
  if (tracks.empty()) {
    return -1;
  }

  const int height = gtk_widget_get_allocated_height(widget);
  const int visibleTracks = std::max(1, (height - kTimelineRulerHeight) / kTimelineTrackHeight);
  const int maxOffset = std::max(0, static_cast<int>(tracks.size()) - visibleTracks);
  state->timelineTrackOffset = std::clamp(state->timelineTrackOffset, 0, maxOffset);

  int localIndex = static_cast<int>(std::floor((y - kTimelineRulerHeight) / kTimelineTrackHeight));
  if (y < kTimelineRulerHeight) {
    localIndex = 0;
  }
  const auto lastVisible = std::max(0, visibleTracks - 1);
  localIndex = std::clamp(localIndex, 0, lastVisible);

  return std::clamp(state->timelineTrackOffset + localIndex, 0, static_cast<int>(tracks.size()) - 1);
}

std::string trackTypeName(tune::core::TrackType type) {
  return type == tune::core::TrackType::Audio ? "Audio" : "Video";
}

tune::core::TrackType trackTypeForClip(const tune::core::Clip &clip) {
  return clip.kind == tune::core::ClipKind::Audio ? tune::core::TrackType::Audio : tune::core::TrackType::Video;
}

bool clipCanMoveToTrack(const tune::core::Clip &clip, const tune::core::Track &track) {
  return !track.locked && track.type == trackTypeForClip(clip);
}

bool moveClipToTrack(AppState *state, const ClipSelection &selection, const std::string &targetTrackId) {
  if (!selection.valid() || selection.trackId == targetTrackId) {
    return false;
  }

  auto &timeline = state->session.project().timeline();
  const auto *sourceClip = timeline.findClip(selection.trackId, selection.clipId);
  auto *targetTrack = timeline.findTrack(targetTrackId);
  if (sourceClip == nullptr || targetTrack == nullptr || sourceClip->locked || !clipCanMoveToTrack(*sourceClip, *targetTrack)) {
    return false;
  }

  auto moved = *sourceClip;
  const auto primaryStoryline = timeline.findStoryline(timeline.metadata().primaryStorylineId);
  if (targetTrack->type == tune::core::TrackType::Video) {
    if (primaryStoryline != nullptr && primaryStoryline->trackId == targetTrackId) {
      moved.storylineId = timeline.metadata().primaryStorylineId;
    } else if (moved.storylineId.empty() || moved.storylineId == timeline.metadata().primaryStorylineId) {
      moved.storylineId = "connected";
    }
  }
  if (!timeline.removeClip(selection.trackId, selection.clipId)) {
    return false;
  }

  auto &created = timeline.addClip(targetTrackId, std::move(moved));
  const ClipSelection movedSelection{targetTrackId, created.id};
  state->selectedClip = movedSelection;
  state->selectedTrackId = targetTrackId;
  state->dragClip = movedSelection;
  if (state->loadedTimelineClip.trackId == selection.trackId && state->loadedTimelineClip.clipId == selection.clipId) {
    state->loadedTimelineClip = movedSelection;
  }
  return true;
}

std::string activeTrackId(const AppState *state) {
  if (state->selectedClip.valid()) {
    return state->selectedClip.trackId;
  }
  if (!state->selectedTrackId.empty()) {
    return state->selectedTrackId;
  }
  const auto &tracks = state->session.project().timeline().tracks();
  return tracks.empty() ? std::string() : tracks.front().id;
}

std::string nextTrackName(const AppState *state, tune::core::TrackType type) {
  const auto &tracks = state->session.project().timeline().tracks();
  const auto count = std::count_if(tracks.begin(), tracks.end(), [&](const tune::core::Track &track) {
    return track.type == type;
  });
  return trackTypeName(type) + " " + std::to_string(count + 1);
}

std::size_t insertionIndexForNewTrack(AppState *state, tune::core::TrackType type) {
  const auto &tracks = state->session.project().timeline().tracks();
  const int activeIndex = trackIndexById(state, activeTrackId(state));
  if (activeIndex >= 0 && tracks.at(static_cast<std::size_t>(activeIndex)).type == type) {
    if (type == tune::core::TrackType::Audio) {
      return std::min<std::size_t>(tracks.size(), static_cast<std::size_t>(activeIndex + 1));
    }
    return static_cast<std::size_t>(activeIndex);
  }

  if (type == tune::core::TrackType::Video) {
    for (std::size_t index = 0; index < tracks.size(); ++index) {
      if (tracks.at(index).type == tune::core::TrackType::Video) {
        return index;
      }
    }
    return 0;
  }

  std::size_t lastAudio = tracks.size();
  for (std::size_t index = 0; index < tracks.size(); ++index) {
    if (tracks.at(index).type == tune::core::TrackType::Audio) {
      lastAudio = index;
    }
  }
  return lastAudio == tracks.size() ? tracks.size() : lastAudio + 1;
}

void addTimelineTrack(AppState *state, tune::core::TrackType type) {
  auto &timeline = state->session.project().timeline();
  auto &track = timeline.insertTrack(insertionIndexForNewTrack(state, type), type, nextTrackName(state, type));
  state->selectedTrackId = track.id;
  state->selectedClip.clear();
  markModified(state, trackTypeName(type) + " timeline added");
  refreshAll(state);
}

void onAddVideoTimeline(GtkWidget *, gpointer userData) {
  addTimelineTrack(static_cast<AppState *>(userData), tune::core::TrackType::Video);
}

void onAddAudioTimeline(GtkWidget *, gpointer userData) {
  addTimelineTrack(static_cast<AppState *>(userData), tune::core::TrackType::Audio);
}

void onRemoveSelectedTimeline(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto &timeline = state->session.project().timeline();
  const auto trackId = activeTrackId(state);
  auto *track = timeline.findTrack(trackId);
  if (track == nullptr) {
    setStatus(state, "Select a timeline to remove");
    return;
  }

  const auto label = track->name;
  if (!timeline.removeTrack(trackId)) {
    setStatus(state, "Cannot remove locked timeline");
    return;
  }

  if (state->selectedClip.trackId == trackId) {
    state->selectedClip.clear();
  }
  if (state->loadedTimelineClip.trackId == trackId) {
    state->loadedTimelineClip.clear();
  }
  state->selectedTrackId.clear();
  markModified(state, "Timeline removed: " + label);
  refreshAll(state);
}

void moveSelectedTimeline(AppState *state, std::int64_t deltaRows) {
  auto &timeline = state->session.project().timeline();
  const auto trackId = activeTrackId(state);
  auto *track = timeline.findTrack(trackId);
  if (track == nullptr) {
    setStatus(state, "Select a timeline to move");
    return;
  }

  const auto label = track->name;
  if (!timeline.moveTrack(trackId, deltaRows)) {
    setStatus(state, deltaRows < 0 ? "Timeline is already at the top" : "Timeline is already at the bottom");
    return;
  }

  state->selectedTrackId = trackId;
  markModified(state, "Timeline moved " + std::string(deltaRows < 0 ? "up: " : "down: ") + label);
  refreshAll(state);
}

void onMoveSelectedTimelineUp(GtkWidget *, gpointer userData) {
  moveSelectedTimeline(static_cast<AppState *>(userData), -1);
}

void onMoveSelectedTimelineDown(GtkWidget *, gpointer userData) {
  moveSelectedTimeline(static_cast<AppState *>(userData), 1);
}

std::string trackForClipMove(AppState *state, const tune::core::Clip &clip, std::int64_t deltaRows) {
  auto &timeline = state->session.project().timeline();
  auto &tracks = timeline.tracks();
  const auto type = trackTypeForClip(clip);
  const int currentIndex = trackIndexById(state, state->selectedClip.trackId);
  if (currentIndex < 0) {
    return {};
  }

  if (deltaRows < 0) {
    for (int index = currentIndex - 1; index >= 0; --index) {
      const auto &candidate = tracks.at(static_cast<std::size_t>(index));
      if (candidate.type == type && !candidate.locked) {
        return candidate.id;
      }
    }
    auto &created = timeline.insertTrack(static_cast<std::size_t>(currentIndex), type, nextTrackName(state, type));
    return created.id;
  }

  for (std::size_t index = static_cast<std::size_t>(currentIndex + 1); index < tracks.size(); ++index) {
    const auto &candidate = tracks.at(index);
    if (candidate.type == type && !candidate.locked) {
      return candidate.id;
    }
  }
  auto &created = timeline.insertTrack(std::min<std::size_t>(tracks.size(), static_cast<std::size_t>(currentIndex + 1)),
                                       type,
                                       nextTrackName(state, type));
  return created.id;
}

void moveSelectedClipToTimeline(AppState *state, std::int64_t deltaRows) {
  if (!requireSelectedClip(state, "Select a clip to move between timelines")) {
    return;
  }

  auto &timeline = state->session.project().timeline();
  const auto *sourceClip = selectedClip(state);
  if (sourceClip == nullptr || sourceClip->locked) {
    setStatus(state, "Cannot move locked clip");
    return;
  }

  auto moved = *sourceClip;
  const auto sourceTrackId = state->selectedClip.trackId;
  const auto sourceClipId = state->selectedClip.clipId;
  const auto targetTrackId = trackForClipMove(state, moved, deltaRows);
  if (targetTrackId.empty() || targetTrackId == sourceTrackId) {
    setStatus(state, "No compatible timeline found");
    return;
  }

  if (!timeline.removeClip(sourceTrackId, sourceClipId)) {
    setStatus(state, "Cannot move clip from locked timeline");
    return;
  }

  auto &created = timeline.addClip(targetTrackId, std::move(moved));
  state->selectedClip = {targetTrackId, created.id};
  state->selectedTrackId = targetTrackId;
  markModified(state, "Clip moved to timeline " + std::string(deltaRows < 0 ? "above" : "below"));
  refreshAll(state);
}

void onMoveSelectedClipToTimelineUp(GtkWidget *, gpointer userData) {
  moveSelectedClipToTimeline(static_cast<AppState *>(userData), -1);
}

void onMoveSelectedClipToTimelineDown(GtkWidget *, gpointer userData) {
  moveSelectedClipToTimeline(static_cast<AppState *>(userData), 1);
}

std::string audioTrackBelowVideo(AppState *state, const std::string &videoTrackId) {
  auto &timeline = state->session.project().timeline();
  auto &tracks = timeline.tracks();
  const int videoIndex = trackIndexById(state, videoTrackId);
  if (videoIndex < 0) {
    return firstTrackForType(state, tune::core::TrackType::Audio);
  }

  const auto belowIndex = static_cast<std::size_t>(videoIndex + 1);
  if (belowIndex < tracks.size() &&
      tracks.at(belowIndex).type == tune::core::TrackType::Audio &&
      !tracks.at(belowIndex).locked) {
    return tracks.at(belowIndex).id;
  }

  const auto audioNumber = std::count_if(tracks.begin(), tracks.end(), [](const tune::core::Track &track) {
                             return track.type == tune::core::TrackType::Audio;
                           }) +
                           1;
  auto &created = timeline.addTrack(tune::core::TrackType::Audio, "Audio " + std::to_string(audioNumber));
  const auto createdId = created.id;
  auto &updatedTracks = timeline.tracks();
  if (belowIndex < updatedTracks.size() - 1) {
    auto newTrack = std::move(updatedTracks.back());
    updatedTracks.pop_back();
    updatedTracks.insert(updatedTracks.begin() + static_cast<std::ptrdiff_t>(belowIndex), std::move(newTrack));
  }
  return createdId;
}

ClipSelection findAudioCompanion(const AppState *state,
                                 const std::string &mediaPath,
                                 tune::core::FrameTime start,
                                 tune::core::FrameDuration duration) {
  for (const auto &track : state->session.project().timeline().tracks()) {
    for (const auto &clip : track.clips) {
      if (clip.kind == tune::core::ClipKind::Audio &&
          clip.mediaPath.has_value() &&
          *clip.mediaPath == mediaPath &&
          clip.start.frame() == start.frame() &&
          clip.duration.frames() == duration.frames()) {
        return {track.id, clip.id};
      }
    }
  }
  return {};
}

struct AudioCompanionResult {
  bool ok = false;
  bool changed = false;
  ClipSelection audioSelection;
  std::string message;
};

AudioCompanionResult ensureAudioCompanionForVideo(AppState *state, const ClipSelection &videoSelection, bool selectAudio) {
  auto &timeline = state->session.project().timeline();
  const auto *videoClip = timeline.findClip(videoSelection.trackId, videoSelection.clipId);
  if (videoClip == nullptr || videoClip->kind != tune::core::ClipKind::Video || !videoClip->mediaPath.has_value()) {
    return {false, false, {}, "Select a video clip first"};
  }
  if (!mediaHasAudioStream(*videoClip->mediaPath)) {
    return {false, false, {}, "Selected video has no audio stream"};
  }

  const auto mediaPath = *videoClip->mediaPath;
  const auto start = videoClip->start;
  const auto duration = videoClip->duration;
  const auto clipName = videoClip->name;
  const auto targetTrackId = audioTrackBelowVideo(state, videoSelection.trackId);

  auto existing = findAudioCompanion(state, mediaPath, start, duration);
  if (existing.valid()) {
    if (existing.trackId != targetTrackId) {
      const auto *existingClip = timeline.findClip(existing.trackId, existing.clipId);
      if (existingClip == nullptr) {
        return {false, false, {}, "Audio companion is missing"};
      }
      auto movedAudio = *existingClip;
      if (!timeline.removeClip(existing.trackId, existing.clipId)) {
        return {false, false, existing, "Cannot move locked audio companion"};
      }
      auto &audioClip = timeline.addClip(targetTrackId, std::move(movedAudio));
      existing = {targetTrackId, audioClip.id};
      if (selectAudio) {
        state->selectedClip = existing;
        state->selectedTrackId = existing.trackId;
      }
      return {true, true, existing, "Audio moved below video"};
    }

    if (selectAudio) {
      state->selectedClip = existing;
      state->selectedTrackId = existing.trackId;
    }
    return {true, false, existing, "Audio already separated below video"};
  }

  tune::core::Clip audioClip;
  audioClip.name = std::filesystem::path(mediaPath).stem().string();
  if (audioClip.name.empty()) {
    audioClip.name = clipName;
  }
  audioClip.name += " audio";
  audioClip.kind = tune::core::ClipKind::Audio;
  audioClip.start = start;
  audioClip.duration = duration;
  audioClip.mediaPath = mediaPath;
  auto &created = timeline.addClip(targetTrackId, std::move(audioClip));
  const ClipSelection createdSelection{targetTrackId, created.id};
  if (selectAudio) {
    state->selectedClip = createdSelection;
    state->selectedTrackId = createdSelection.trackId;
  }
  return {true, true, createdSelection, "Audio separated below video"};
}

bool addMediaToTimelineAt(AppState *state, std::size_t mediaIndex, int x, int y) {
  if (mediaIndex >= state->media.size()) {
    setStatus(state, "Invalid media drop");
    return false;
  }

  const auto &item = state->media.at(mediaIndex);
  if (!isSupportedTimelineMedia(item.kind)) {
    setStatus(state, cannotUseMediaMessage(item.path));
    return false;
  }

  const int width = gtk_widget_get_allocated_width(state->timelineArea);
  clampTimelineView(state, width);
  const auto frame = frameFromTimelineX(state, state->timelineArea, x);
  const auto trackId = trackForDrop(state, requiredTrackType(item), y);
  auto &clip = state->session.insertMedia(trackId,
                                          item.path,
                                          tune::core::FrameTime(frame),
                                          tune::core::FrameDuration(kDefaultClipFrames),
                                          false);
  const auto clipId = clip.id;
  const auto audioResult = ensureAudioCompanionForVideo(state, {trackId, clipId}, false);
  state->selectedClip = {trackId, clipId};
  state->selectedTrackId = trackId;
  state->selectedMedia = static_cast<int>(mediaIndex);
  state->playheadFrame = frame;
  if (item.kind == tune::media::MediaKind::Subtitle) {
    setStatus(state, "Subtitle added to timeline");
  } else {
    loadPreviewMedia(state, previewPlaybackPath(state, item.path));
  }
  markModified(state, audioResult.changed ? "Media dropped on timeline with audio" : "Media dropped on timeline");
  refreshAll(state);
  return true;
}

void importExternalUriToTimeline(AppState *state, const char *uri, int x, int y) {
  if (uri == nullptr) {
    return;
  }

  GError *error = nullptr;
  char *filename = g_filename_from_uri(uri, nullptr, &error);
  if (filename == nullptr) {
    if (error != nullptr) {
      setStatus(state, std::string("Drop import failed: ") + error->message);
      g_error_free(error);
    }
    return;
  }

  std::filesystem::path path(filename);
  g_free(filename);
  const auto kind = detectMediaKind(path);
  if (!isSupportedTimelineMedia(kind)) {
    setStatus(state, cannotUseMediaMessage(path));
    return;
  }
  state->media.push_back({path, kind});
  const auto mediaIndex = state->media.size() - 1;
  rebuildMediaList(state);
  addMediaToTimelineAt(state, mediaIndex, x, y);
}

bool loadPreviewMedia(AppState *state, const std::filesystem::path &path) {
  if (path.empty()) {
    state->lastPreviewError = "Preview media path is empty";
    return false;
  }

  if (!std::filesystem::exists(path)) {
    state->loadedTimelineClip.clear();
    state->loadedPreviewPath.clear();
    state->pendingPreviewSeek = false;
    state->pendingPreviewSeekNs = 0;
    setPreviewError(state, "Preview media missing: " + path.string());
    return false;
  }

  const auto extensionKind = tune::media::guessMediaKind(path);
  if (extensionKind == tune::media::MediaKind::Image) {
    if (state->imagePreviewWidget == nullptr) {
      setPreviewError(state, "Image preview widget unavailable");
      return false;
    }

    if (state->playbin != nullptr) {
      gst_element_set_state(state->playbin, GST_STATE_READY);
    }
    const int hostWidth = std::max(320, gtk_widget_get_allocated_width(state->videoHost));
    const int hostHeight = std::max(180, gtk_widget_get_allocated_height(state->videoHost));
    GError *error = nullptr;
    auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(path.string().c_str(), hostWidth, hostHeight, TRUE, &error);
    if (pixbuf == nullptr) {
      std::string message = "Cannot preview image";
      if (error != nullptr) {
        message += ": ";
        message += error->message;
        g_error_free(error);
      }
      setPreviewError(state, message);
      return false;
    }
    gtk_image_set_from_pixbuf(GTK_IMAGE(state->imagePreviewWidget), pixbuf);
    g_object_unref(pixbuf);
    showImagePreviewWidget(state);
    state->loadedTimelineClip.clear();
    state->loadedPreviewPath = path;
    state->lastPreviewError.clear();
    state->pendingPreviewSeek = false;
    state->pendingPreviewSeekNs = 0;
    setStatus(state, "Image preview loaded: " + path.filename().string());
    return true;
  }

  if (state->playbin == nullptr) {
    state->lastPreviewError = "Preview engine unavailable";
    return false;
  }

  if (extensionKind == tune::media::MediaKind::Subtitle) {
    setPreviewError(state, "Subtitle media is editable on the timeline but is not a standalone preview stream");
    return false;
  }

  const auto detectedKind = detectMediaKind(path);
  if (!isSupportedTimelineMedia(detectedKind)) {
    setPreviewError(state, "Cannot preview " + path.filename().string() + ": " +
                               invalidMediaReason(path, tune::media::guessMediaKind(path)));
    return false;
  }

  GError *error = nullptr;
  gchar *uri = g_filename_to_uri(path.string().c_str(), nullptr, &error);
  if (uri == nullptr) {
    std::string message = "Cannot preview media";
    if (error != nullptr) {
      message += ": ";
      message += error->message;
      g_error_free(error);
    }
    setPreviewError(state, message);
    return false;
  }

  const auto preflight = preflightMediaUri(path, uri);
  if (!preflight.ok) {
    state->loadedTimelineClip.clear();
    state->loadedPreviewPath.clear();
    state->pendingPreviewSeek = false;
    state->pendingPreviewSeekNs = 0;
    setPreviewError(state, "Cannot preview " + path.filename().string() + ": " + preflight.message);
    g_free(uri);
    return false;
  }

  gst_element_set_state(state->playbin, GST_STATE_NULL);
  showVideoPreviewWidget(state);
  g_object_set(state->playbin, "uri", uri, nullptr);
  setPreviewAudioGain(state, 0.0);
  gst_element_set_state(state->playbin, GST_STATE_PAUSED);
  g_free(uri);
  state->loadedTimelineClip.clear();
  state->loadedPreviewPath = path;
  state->lastPreviewError.clear();
  state->pendingPreviewSeek = false;
  state->pendingPreviewSeekNs = 0;
  setStatus(state, "Preview loaded: " + path.filename().string());
  return true;
}

void saveProjectToPath(AppState *state, const std::filesystem::path &path) {
  state->session.saveProject(path);
  state->currentProjectPath = path;
  state->modified = false;
  refreshAll(state);
  setStatus(state, "Project saved");
}

bool writeAutosave(AppState *state) {
  if (!state->modified) {
    return false;
  }
  std::error_code error;
  const auto path = autosavePath();
  std::filesystem::create_directories(path.parent_path(), error);
  if (error) {
    return false;
  }
  try {
    state->session.saveProject(path);
    return true;
  } catch (const std::exception &) {
    return false;
  }
}

gboolean onAutosaveTick(gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  writeAutosave(state);
  return G_SOURCE_CONTINUE;
}

void onCreateProjectSnapshot(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  std::error_code error;
  const auto directory = snapshotsDirectory();
  std::filesystem::create_directories(directory, error);
  if (error) {
    setStatus(state, "Cannot create snapshot directory");
    return;
  }

  char stamp[32] = {};
  const auto now = std::time(nullptr);
  std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&now));
  const auto name = (state->currentProjectPath.empty() ? std::string("untitled") : state->currentProjectPath.stem().string()) +
                    "-" + stamp + ".fcpxml";
  const auto path = directory / name;
  try {
    state->session.saveProject(path);
    setStatus(state, "Project snapshot saved: " + path.string());
  } catch (const std::exception &ex) {
    setStatus(state, std::string("Snapshot failed: ") + ex.what());
  }
}

void onOpenCrashRecovery(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto path = autosavePath();
  if (!std::filesystem::exists(path)) {
    setStatus(state, "No crash recovery file found");
    return;
  }
  try {
    state->session.loadProject(path);
      stopTimelinePlayback(state, true);
      state->currentProjectPath.clear();
      state->modified = true;
      state->selectedClip.clear();
      state->selectedTrackId.clear();
      resetTimelineView(state);
    collectMediaFromTimeline(state);
    resetEditHistory(state, "Crash recovery opened");
    refreshAll(state);
    setStatus(state, "Crash recovery opened. Save project to keep it.");
  } catch (const std::exception &ex) {
    setStatus(state, std::string("Crash recovery failed: ") + ex.what());
  }
}

void showError(AppState *state, const std::string &title, const std::string &message) {
  auto *dialog = gtk_message_dialog_new(GTK_WINDOW(state->window),
                                        GTK_DIALOG_MODAL,
                                        GTK_MESSAGE_ERROR,
                                        GTK_BUTTONS_CLOSE,
                                        "%s",
                                        title.c_str());
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", message.c_str());
  gtk_dialog_run(GTK_DIALOG(dialog));
  gtk_widget_destroy(dialog);
}

void onSaveProject(GtkWidget *, gpointer userData);

struct NewProjectDialogWidgets {
  GtkWidget *projectName = nullptr;
  GtkWidget *eventName = nullptr;
  GtkWidget *startingTimecode = nullptr;
  GtkWidget *videoFormat = nullptr;
  GtkWidget *resolution = nullptr;
  GtkWidget *rate = nullptr;
  GtkWidget *renderCodec = nullptr;
  GtkWidget *colorSpace = nullptr;
  GtkWidget *audioChannels = nullptr;
  GtkWidget *audioSampleRate = nullptr;
  GtkWidget *folder = nullptr;
};

GtkWidget *projectPropertiesLabel(const char *text) {
  auto *label = gtk_label_new(text);
  gtk_label_set_xalign(GTK_LABEL(label), 1.0F);
  gtk_widget_set_margin_end(label, 8);
  return label;
}

GtkWidget *projectPropertiesHint(const char *text) {
  auto *label = gtk_label_new(text);
  gtk_label_set_xalign(GTK_LABEL(label), 0.0F);
  gtk_style_context_add_class(gtk_widget_get_style_context(label), "dim-label");
  return label;
}

GtkWidget *comboBoxFromItems(const std::vector<std::string> &items, int active) {
  auto *combo = gtk_combo_box_text_new();
  for (const auto &item : items) {
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), item.c_str());
  }
  gtk_combo_box_set_active(GTK_COMBO_BOX(combo), active);
  return combo;
}

std::string comboBoxText(GtkWidget *combo) {
  gchar *raw = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(combo));
  if (raw == nullptr) {
    return {};
  }
  std::string text(raw);
  g_free(raw);
  return text;
}

std::string entryText(GtkWidget *entry) {
  const auto *text = gtk_entry_get_text(GTK_ENTRY(entry));
  return text == nullptr ? std::string{} : std::string(text);
}

std::string trimmed(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0) {
    value.erase(value.begin());
  }
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0) {
    value.pop_back();
  }
  return value;
}

std::string projectFileStem(std::string projectName) {
  projectName = trimmed(projectName);
  if (projectName.empty()) {
    projectName = "Untitled";
  }
  const std::filesystem::path maybePath(projectName);
  if (maybePath.extension() == ".fcpxml") {
    projectName = maybePath.stem().string();
  }
  for (char &ch : projectName) {
    if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') {
      ch = '-';
    }
  }
  return projectName.empty() ? std::string("Untitled") : projectName;
}

bool parseResolution(std::string text, std::int32_t &width, std::int32_t &height) {
  text = trimmed(std::move(text));
  const auto separator = text.find('x');
  if (separator == std::string::npos) {
    return false;
  }
  try {
    width = std::stoi(text.substr(0, separator));
    height = std::stoi(text.substr(separator + 1));
    return width > 0 && height > 0;
  } catch (const std::exception &) {
    return false;
  }
}

tune::core::FrameRate frameRateFromUiText(const std::string &text) {
  if (text == "23.98p") {
    return tune::core::FrameRate(24000, 1001);
  }
  if (text == "24p") {
    return tune::core::FrameRate(24, 1);
  }
  if (text == "25p") {
    return tune::core::FrameRate(25, 1);
  }
  if (text == "50p") {
    return tune::core::FrameRate(50, 1);
  }
  if (text == "60p") {
    return tune::core::FrameRate(60, 1);
  }
  return tune::core::FrameRate(30, 1);
}

std::int32_t sampleRateFromUiText(const std::string &text) {
  if (text == "44.1kHz") {
    return 44100;
  }
  if (text == "96kHz") {
    return 96000;
  }
  return 48000;
}

void setAutomaticProjectProperties(NewProjectDialogWidgets *widgets) {
  gtk_entry_set_text(GTK_ENTRY(widgets->projectName), "My New Project");
  gtk_entry_set_text(GTK_ENTRY(widgets->eventName), "Media");
  gtk_entry_set_text(GTK_ENTRY(widgets->startingTimecode), "00:00:00:00");
  gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->videoFormat), 1);
  gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->resolution), 1);
  gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->rate), 3);
  gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->renderCodec), 0);
  gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->colorSpace), 0);
  gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->audioChannels), 1);
  gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->audioSampleRate), 1);
}

void onProjectVideoFormatChanged(GtkComboBox *combo, gpointer userData) {
  auto *widgets = static_cast<NewProjectDialogWidgets *>(userData);
  const auto active = gtk_combo_box_get_active(combo);
  if (active == 0) {
    gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->resolution), 0);
  } else if (active == 1) {
    gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->resolution), 1);
  } else if (active == 2) {
    gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->resolution), 2);
  } else if (active == 3) {
    gtk_combo_box_set_active(GTK_COMBO_BOX(widgets->resolution), 3);
  }
}

void attachProjectProperty(GtkWidget *grid,
                           int row,
                           const char *label,
                           GtkWidget *field,
                           const char *hint = nullptr,
                           int width = 2) {
  gtk_grid_attach(GTK_GRID(grid), projectPropertiesLabel(label), 0, row, 1, 1);
  gtk_grid_attach(GTK_GRID(grid), field, 1, row, width, 1);
  if (hint != nullptr) {
    gtk_grid_attach(GTK_GRID(grid), projectPropertiesHint(hint), 1, row + 1, width, 1);
  }
}

bool confirmOverwriteProject(AppState *state, const std::filesystem::path &path) {
  if (!std::filesystem::exists(path)) {
    return true;
  }

  auto *dialog = gtk_message_dialog_new(GTK_WINDOW(state->window),
                                        GTK_DIALOG_MODAL,
                                        GTK_MESSAGE_QUESTION,
                                        GTK_BUTTONS_NONE,
                                        "Project file already exists");
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", path.string().c_str());
  gtk_dialog_add_button(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL);
  gtk_dialog_add_button(GTK_DIALOG(dialog), "_Overwrite", GTK_RESPONSE_ACCEPT);
  const auto response = gtk_dialog_run(GTK_DIALOG(dialog));
  gtk_widget_destroy(dialog);
  return response == GTK_RESPONSE_ACCEPT;
}

void onNewProject(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  constexpr int kAutomaticResponse = 1001;
  auto *dialog = gtk_dialog_new_with_buttons("New Project Properties",
                                            GTK_WINDOW(state->window),
                                            GTK_DIALOG_MODAL,
                                            "_Use Automatic Settings",
                                            kAutomaticResponse,
                                            "_Cancel",
                                            GTK_RESPONSE_CANCEL,
                                            "_OK",
                                            GTK_RESPONSE_ACCEPT,
                                            nullptr);
  gtk_window_set_default_size(GTK_WINDOW(dialog), 720, 520);
  gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);

  auto *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
  auto *grid = gtk_grid_new();
  gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
  gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
  gtk_container_set_border_width(GTK_CONTAINER(grid), 18);
  gtk_box_pack_start(GTK_BOX(content), grid, TRUE, TRUE, 0);

  NewProjectDialogWidgets widgets;
  widgets.projectName = gtk_entry_new();
  gtk_entry_set_text(GTK_ENTRY(widgets.projectName), "My New Project");
  widgets.eventName = gtk_entry_new();
  gtk_entry_set_text(GTK_ENTRY(widgets.eventName), "Media");
  widgets.startingTimecode = gtk_entry_new();
  gtk_entry_set_text(GTK_ENTRY(widgets.startingTimecode), "00:00:00:00");
  widgets.videoFormat = comboBoxFromItems({"720p HD", "1080p HD", "4K UHD", "8K UHD"}, 1);
  widgets.resolution = comboBoxFromItems({"1280x720", "1920x1080", "3840x2160", "7680x4320"}, 1);
  widgets.rate = comboBoxFromItems({"23.98p", "24p", "25p", "30p", "50p", "60p"}, 3);
  widgets.renderCodec = comboBoxFromItems({"Apple ProRes 422", "H.264", "H.265", "AV1", "DNxHR HQ"}, 0);
  widgets.colorSpace = comboBoxFromItems({"Standard - Rec. 709", "Wide Gamut - Rec. 2020"}, 0);
  widgets.audioChannels = comboBoxFromItems({"Mono", "Stereo", "5.1 Surround"}, 1);
  widgets.audioSampleRate = comboBoxFromItems({"44.1kHz", "48kHz", "96kHz"}, 1);
  widgets.folder = gtk_file_chooser_button_new("Choose Project Folder", GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
  if (const char *home = g_get_home_dir(); home != nullptr) {
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(widgets.folder), home);
  }

  int row = 0;
  attachProjectProperty(grid, row++, "Project Name:", widgets.projectName);
  attachProjectProperty(grid, row++, "In Event:", widgets.eventName);
  attachProjectProperty(grid, row++, "Starting Timecode:", widgets.startingTimecode);
  attachProjectProperty(grid, row, "Video:", widgets.videoFormat, "Format", 1);
  gtk_grid_attach(GTK_GRID(grid), widgets.rate, 2, row, 1, 1);
  gtk_grid_attach(GTK_GRID(grid), projectPropertiesHint("Rate"), 2, row + 1, 1, 1);
  row += 2;
  attachProjectProperty(grid, row++, "Resolution:", widgets.resolution);
  attachProjectProperty(grid, row, "Rendering:", widgets.renderCodec, "Codec");
  row += 2;
  attachProjectProperty(grid, row++, "Color Space:", widgets.colorSpace);
  attachProjectProperty(grid, row, "Audio:", widgets.audioChannels, "Channels", 1);
  gtk_grid_attach(GTK_GRID(grid), widgets.audioSampleRate, 2, row, 1, 1);
  gtk_grid_attach(GTK_GRID(grid), projectPropertiesHint("Sample Rate"), 2, row + 1, 1, 1);
  row += 2;
  attachProjectProperty(grid, row++, "Save In:", widgets.folder);

  g_signal_connect(widgets.videoFormat, "changed", G_CALLBACK(onProjectVideoFormatChanged), &widgets);
  gtk_widget_show_all(dialog);

  bool created = false;
  while (!created) {
    const auto response = gtk_dialog_run(GTK_DIALOG(dialog));
    if (response == kAutomaticResponse) {
      setAutomaticProjectProperties(&widgets);
      continue;
    }
    if (response != GTK_RESPONSE_ACCEPT) {
      break;
    }

    const auto projectName = projectFileStem(entryText(widgets.projectName));
    gchar *folderRaw = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(widgets.folder));
    if (folderRaw == nullptr) {
      showError(state, "New project failed", "Choose a destination folder first.");
      continue;
    }

    const std::filesystem::path folder(folderRaw);
    g_free(folderRaw);
    std::error_code fsError;
    std::filesystem::create_directories(folder, fsError);
    if (fsError) {
      showError(state, "New project failed", "Cannot create or access the destination folder.");
      continue;
    }

    const auto path = folder / (projectName + ".fcpxml");
    if (!confirmOverwriteProject(state, path)) {
      continue;
    }

    std::int32_t width = 1920;
    std::int32_t height = 1080;
    if (!parseResolution(comboBoxText(widgets.resolution), width, height)) {
      showError(state, "New project failed", "Invalid project resolution.");
      continue;
    }

    tune::core::ProjectSettings settings;
    settings.name = projectName;
    settings.eventName = trimmed(entryText(widgets.eventName)).empty() ? "Media" : trimmed(entryText(widgets.eventName));
    settings.startingTimecode = trimmed(entryText(widgets.startingTimecode)).empty() ? "00:00:00:00"
                                                                                    : trimmed(entryText(widgets.startingTimecode));
    settings.videoFormat = comboBoxText(widgets.videoFormat);
    settings.width = width;
    settings.height = height;
    settings.frameRate = frameRateFromUiText(comboBoxText(widgets.rate));
    settings.renderCodec = comboBoxText(widgets.renderCodec);
    settings.colorSpace = comboBoxText(widgets.colorSpace);
    settings.audioChannels = comboBoxText(widgets.audioChannels);
    settings.audioSampleRate = sampleRateFromUiText(comboBoxText(widgets.audioSampleRate));

    try {
      state->session.newProject(settings);
      stopTimelinePlayback(state, true);
      state->selectedClip.clear();
      state->selectedTrackId.clear();
      state->media.clear();
      state->selectedMedia = -1;
      resetTimelineView(state);
      rebuildMediaList(state);
      saveProjectToPath(state, path);
      resetEditHistory(state, "New project");
      setStatus(state, "New project created: " + path.string());
      created = true;
    } catch (const std::exception &error) {
      showError(state, "New project failed", error.what());
    }
  }

  gtk_widget_destroy(dialog);
}

void onOpenProject(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *dialog = gtk_file_chooser_dialog_new("Open Project",
                                             GTK_WINDOW(state->window),
                                             GTK_FILE_CHOOSER_ACTION_OPEN,
                                             "_Cancel",
                                             GTK_RESPONSE_CANCEL,
                                             "_Open",
                                             GTK_RESPONSE_ACCEPT,
                                             nullptr);
  auto *filter = gtk_file_filter_new();
  gtk_file_filter_set_name(filter, "Final Cut Pro XML (*.fcpxml)");
  gtk_file_filter_add_pattern(filter, "*.fcpxml");
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);

  if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
    char *filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
    try {
      state->session.loadProject(filename);
      stopTimelinePlayback(state, true);
      state->currentProjectPath = filename;
      state->modified = false;
      state->selectedClip.clear();
      state->selectedTrackId.clear();
      resetTimelineView(state);
      collectMediaFromTimeline(state);
      resetEditHistory(state, "Project opened");
      refreshAll(state);
      setStatus(state, "Project opened");
    } catch (const std::exception &error) {
      showError(state, "Open failed", error.what());
    }
    g_free(filename);
  }

  gtk_widget_destroy(dialog);
}

void onSaveProject(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!state->currentProjectPath.empty()) {
    try {
      saveProjectToPath(state, state->currentProjectPath);
    } catch (const std::exception &error) {
      showError(state, "Save failed", error.what());
    }
    return;
  }

  auto *dialog = gtk_file_chooser_dialog_new("Save Project",
                                             GTK_WINDOW(state->window),
                                             GTK_FILE_CHOOSER_ACTION_SAVE,
                                             "_Cancel",
                                             GTK_RESPONSE_CANCEL,
                                             "_Save",
                                             GTK_RESPONSE_ACCEPT,
                                             nullptr);
  gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), "untitled.fcpxml");
  auto *filter = gtk_file_filter_new();
  gtk_file_filter_set_name(filter, "Final Cut Pro XML (*.fcpxml)");
  gtk_file_filter_add_pattern(filter, "*.fcpxml");
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);
  if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
    char *filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
    try {
      saveProjectToPath(state, filename);
    } catch (const std::exception &error) {
      showError(state, "Save failed", error.what());
    }
    g_free(filename);
  }
  gtk_widget_destroy(dialog);
}

void applyProjectSnapshot(AppState *state, const tune::core::Project &project, const std::string &status) {
  stopTimelinePlayback(state, true);
  state->session.project() = project;
  state->selectedClip.clear();
  state->selectedTrackId.clear();
  collectMediaFromTimeline(state);
  setStatus(state, status);
  refreshAll(state);
}

void onUndo(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->undoHistory.size() <= 1) {
    setStatus(state, "Nothing to undo");
    return;
  }

  state->redoHistory.push_back(state->undoHistory.back());
  state->undoHistory.pop_back();
  const auto snapshot = state->undoHistory.back();
  state->modified = true;
  applyProjectSnapshot(state, snapshot.project, "Undo: " + snapshot.label);
}

void onRedo(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->redoHistory.empty()) {
    setStatus(state, "Nothing to redo");
    return;
  }

  const auto snapshot = state->redoHistory.back();
  state->redoHistory.pop_back();
  state->undoHistory.push_back(snapshot);
  state->modified = true;
  applyProjectSnapshot(state, snapshot.project, "Redo: " + snapshot.label);
}

void onImportMedia(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *dialog = gtk_file_chooser_dialog_new("Import Media",
                                             GTK_WINDOW(state->window),
                                             GTK_FILE_CHOOSER_ACTION_OPEN,
                                             "_Cancel",
                                             GTK_RESPONSE_CANCEL,
                                             "_Import",
                                             GTK_RESPONSE_ACCEPT,
                                             nullptr);
  gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dialog), TRUE);
  auto *filter = gtk_file_filter_new();
  gtk_file_filter_set_name(filter, "Video, audio, image, and subtitle media");
  const char *patterns[] = {
      "*.mp4", "*.mov", "*.mkv", "*.avi", "*.mxf", "*.webm", "*.m4v", "*.ts", "*.mts", "*.m2ts", "*.mpeg", "*.mpg", "*.ogv",
      "*.wav", "*.aiff", "*.aif", "*.mp3", "*.flac", "*.aac", "*.opus", "*.ogg",
      "*.png", "*.jpg", "*.jpeg", "*.tif", "*.tiff", "*.exr", "*.dpx", "*.webp", "*.bmp", "*.tga",
      "*.srt", "*.vtt", "*.ass", "*.ssa", "*.sub", "*.ttml", "*.dfxp"};
  for (const char *pattern : patterns) {
    gtk_file_filter_add_pattern(filter, pattern);
  }
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);

  if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
    GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dialog));
    std::size_t importedCount = 0;
    std::size_t skippedCount = 0;
    for (GSList *item = files; item != nullptr; item = item->next) {
      char *filename = static_cast<char *>(item->data);
      std::filesystem::path path(filename);
      const auto kind = detectMediaKind(path);
      if (isSupportedTimelineMedia(kind)) {
        state->media.push_back({path, kind});
        ++importedCount;
      } else {
        ++skippedCount;
      }
      g_free(filename);
    }
    g_slist_free(files);
    state->selectedMedia = state->media.empty() ? -1 : static_cast<int>(state->media.size()) - 1;
    rebuildMediaList(state);
    refreshAll(state);
    if (skippedCount > 0) {
      markModified(state, std::to_string(importedCount) + " media imported, " + std::to_string(skippedCount) + " unsupported skipped");
    } else {
      markModified(state, importedCount == 1 ? "Media imported" : std::to_string(importedCount) + " media imported");
    }
  }

  gtk_widget_destroy(dialog);
}

bool appendMediaIndexToTimeline(AppState *state, std::size_t mediaIndex) {
  if (mediaIndex >= state->media.size()) {
    setStatus(state, "Select media first");
    return false;
  }

  const auto &item = state->media.at(mediaIndex);
  if (!isSupportedTimelineMedia(item.kind)) {
    setStatus(state, cannotUseMediaMessage(item.path));
    return false;
  }
  auto &clip = state->session.appendMediaToFirstCompatibleTrack(item.path, tune::core::FrameDuration(kDefaultClipFrames));
  const auto clipId = clip.id;
  const auto clipStart = clip.start;
  state->selectedClip.clipId = clipId;
  for (const auto &track : state->session.project().timeline().tracks()) {
    if (state->session.project().timeline().findClip(track.id, clipId) != nullptr) {
      state->selectedClip.trackId = track.id;
      state->selectedTrackId = track.id;
      break;
    }
  }
  const auto audioResult = ensureAudioCompanionForVideo(state, state->selectedClip, false);
  state->selectedMedia = static_cast<int>(mediaIndex);
  state->playheadFrame = clipStart.frame();
  if (item.kind == tune::media::MediaKind::Subtitle) {
    setStatus(state, "Subtitle added to timeline");
  } else {
    loadPreviewMedia(state, previewPlaybackPath(state, item.path));
  }
  if (audioResult.changed) {
    setStatus(state, "Media added to timeline with audio waveform");
  }
  return true;
}

void onAddMedia(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *dialog = gtk_file_chooser_dialog_new("Add Media",
                                             GTK_WINDOW(state->window),
                                             GTK_FILE_CHOOSER_ACTION_OPEN,
                                             "_Cancel",
                                             GTK_RESPONSE_CANCEL,
                                             "_Add",
                                             GTK_RESPONSE_ACCEPT,
                                             nullptr);
  gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dialog), TRUE);

  auto *filter = gtk_file_filter_new();
  gtk_file_filter_set_name(filter, "Video, audio, image, and subtitle media");
  const char *patterns[] = {
      "*.mp4", "*.mov", "*.mkv", "*.avi", "*.mxf", "*.webm", "*.m4v", "*.ts", "*.mts", "*.m2ts", "*.mpeg", "*.mpg", "*.ogv",
      "*.wav", "*.aiff", "*.aif", "*.mp3", "*.flac", "*.aac", "*.opus", "*.ogg",
      "*.png", "*.jpg", "*.jpeg", "*.tif", "*.tiff", "*.exr", "*.dpx", "*.webp", "*.bmp", "*.tga",
      "*.srt", "*.vtt", "*.ass", "*.ssa", "*.sub", "*.ttml", "*.dfxp"};
  for (const char *pattern : patterns) {
    gtk_file_filter_add_pattern(filter, pattern);
  }
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);

  if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
    GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dialog));
    std::size_t addedCount = 0;
    for (GSList *item = files; item != nullptr; item = item->next) {
      char *filename = static_cast<char *>(item->data);
      std::filesystem::path path(filename);
      const auto kind = detectMediaKind(path);
      if (isSupportedTimelineMedia(kind)) {
        state->media.push_back({path, kind});
        const auto mediaIndex = state->media.size() - 1;
        if (appendMediaIndexToTimeline(state, mediaIndex)) {
          ++addedCount;
        }
      }
      g_free(filename);
    }
    g_slist_free(files);
    rebuildMediaList(state);
    markModified(state, addedCount == 1 ? "Media added to timeline" : std::to_string(addedCount) + " media files added to timeline");
    refreshAll(state);
  }

  gtk_widget_destroy(dialog);
}

void onMediaSelected(GtkListBox *, GtkListBoxRow *row, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (row == nullptr) {
    state->selectedMedia = -1;
    refreshInspector(state);
    return;
  }
  state->selectedMedia = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "media-index"));
  if (state->selectedMedia >= 0 && state->selectedMedia < static_cast<int>(state->media.size())) {
    const auto &item = state->media.at(static_cast<std::size_t>(state->selectedMedia));
    if (item.kind == tune::media::MediaKind::Subtitle) {
      setStatus(state, "Subtitle selected. Add it to timeline to use as caption metadata.");
    } else {
      loadPreviewMedia(state, previewPlaybackPath(state, item.path));
    }
  }
  refreshInspector(state);
}

void onMediaDragDataGet(GtkWidget *widget,
                        GdkDragContext *,
                        GtkSelectionData *selectionData,
                        guint,
                        guint,
                        gpointer) {
  const int mediaIndex = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), "media-index"));
  const auto payload = std::to_string(mediaIndex);
  gtk_selection_data_set(selectionData,
                         gtk_selection_data_get_target(selectionData),
                         8,
                         reinterpret_cast<const guchar *>(payload.c_str()),
                         static_cast<gint>(payload.size()));
}

void onAddMediaToTimeline(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->selectedMedia < 0 || state->selectedMedia >= static_cast<int>(state->media.size())) {
    setStatus(state, "Select media first");
    return;
  }

  if (appendMediaIndexToTimeline(state, static_cast<std::size_t>(state->selectedMedia))) {
    markModified(state, "Media added to timeline");
    refreshAll(state);
  }
}

void onPreviewSelectedMedia(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->selectedMedia < 0 || state->selectedMedia >= static_cast<int>(state->media.size())) {
    setStatus(state, "Select media first");
    return;
  }

  const auto &item = state->media.at(static_cast<std::size_t>(state->selectedMedia));
  if (item.kind == tune::media::MediaKind::Subtitle) {
    setStatus(state, "Subtitle media cannot preview by itself; add it to timeline above video.");
    refreshInspector(state);
    return;
  }
  if (loadPreviewMedia(state, previewPlaybackPath(state, item.path))) {
    setStatus(state, "Preview loaded from library: " + item.path.filename().string());
  }
  refreshInspector(state);
}

void onRemoveSelectedMedia(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->selectedMedia < 0 || state->selectedMedia >= static_cast<int>(state->media.size())) {
    setStatus(state, "Select media first");
    return;
  }

  const auto removedName = state->media.at(static_cast<std::size_t>(state->selectedMedia)).path.filename().string();
  state->media.erase(state->media.begin() + state->selectedMedia);
  if (state->media.empty()) {
    state->selectedMedia = -1;
  } else if (state->selectedMedia >= static_cast<int>(state->media.size())) {
    state->selectedMedia = static_cast<int>(state->media.size()) - 1;
  }

  rebuildMediaList(state);
  markModified(state, "Media removed from library: " + removedName);
  refreshAll(state);
}

void onRevealSelectedMedia(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->selectedMedia < 0 || state->selectedMedia >= static_cast<int>(state->media.size())) {
    setStatus(state, "Select media first");
    return;
  }

  const auto folder = state->media.at(static_cast<std::size_t>(state->selectedMedia)).path.parent_path();
  GError *error = nullptr;
  gchar *uri = g_filename_to_uri(folder.string().c_str(), nullptr, &error);
  if (uri == nullptr) {
    std::string message = "Cannot open media folder";
    if (error != nullptr) {
      message += ": ";
      message += error->message;
      g_error_free(error);
    }
    setStatus(state, message);
    return;
  }

  if (!gtk_show_uri_on_window(GTK_WINDOW(state->window), uri, GDK_CURRENT_TIME, &error)) {
    std::string message = "Cannot open media folder";
    if (error != nullptr) {
      message += ": ";
      message += error->message;
      g_error_free(error);
    }
    setStatus(state, message);
  } else {
    setStatus(state, "Media folder opened");
  }
  g_free(uri);
}

void onCopySelectedMediaPath(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->selectedMedia < 0 || state->selectedMedia >= static_cast<int>(state->media.size())) {
    setStatus(state, "Select media first");
    return;
  }

  const auto path = state->media.at(static_cast<std::size_t>(state->selectedMedia)).path.string();
  gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), path.c_str(), -1);
  setStatus(state, "Media path copied");
}

void onClearSelectedMediaCache(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->selectedMedia < 0 || state->selectedMedia >= static_cast<int>(state->media.size())) {
    setStatus(state, "Select media first");
    return;
  }

  const auto &item = state->media.at(static_cast<std::size_t>(state->selectedMedia));
  const auto proxy = previewProxyPath(item.path);
  const auto tempProxy = proxy.string() + ".tmp.mp4";
  std::error_code error;
  const bool removedProxy = std::filesystem::remove(proxy, error);
  std::filesystem::remove(tempProxy, error);
  const int removedThumbnails = clearTimelineThumbnailCacheForSource(state, item.path);
  const int removedWaveforms = clearTimelineWaveformCacheForSource(state, item.path);
  state->proxyFailures.erase(item.path.string());
  refreshTimeline(state);
  setStatus(state, (removedProxy || removedThumbnails > 0 || removedWaveforms > 0) ? "Preview cache cleared"
                                                                                   : "No preview cache for selected media");
}

void addContextMenuItem(GtkWidget *menu, const char *label, GCallback callback, AppState *state) {
  auto *item = gtk_menu_item_new_with_label(label);
  g_signal_connect(item, "activate", callback, state);
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
}

void addContextMenuSeparator(GtkWidget *menu) {
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
}

void showTimelineContextMenu(AppState *state, const TimelineHit &hit, GdkEventButton *event) {
  auto *menu = gtk_menu_new();

  if (hit.onClip) {
    addContextMenuItem(menu, "Open in Viewer", G_CALLBACK(onPreviewSelectedClip), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Move Clip to Timeline Above", G_CALLBACK(onMoveSelectedClipToTimelineUp), state);
    addContextMenuItem(menu, "Move Clip to Timeline Below", G_CALLBACK(onMoveSelectedClipToTimelineDown), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Blade", G_CALLBACK(onBladeSelected), state);
    addContextMenuItem(menu, "Blade All", G_CALLBACK(onBladeAllAtPlayhead), state);
    addContextMenuItem(menu, "Trim Start", G_CALLBACK(onTrimStartToPlayhead), state);
    addContextMenuItem(menu, "Trim End", G_CALLBACK(onTrimEndToPlayhead), state);
    addContextMenuItem(menu, "Join Clips", G_CALLBACK(onJoinThroughEdit), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Copy Attributes", G_CALLBACK(onCopyAttributes), state);
    addContextMenuItem(menu, "Paste Attributes", G_CALLBACK(onPasteAttributes), state);
    addContextMenuItem(menu, "Paste Effects", G_CALLBACK(onPasteEffects), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Duplicate", G_CALLBACK(onDuplicateSelected), state);
    addContextMenuItem(menu, "Replace with Gap", G_CALLBACK(onReplaceWithGap), state);
    addContextMenuItem(menu, "Delete", G_CALLBACK(onDeleteSelected), state);
    addContextMenuItem(menu, "Ripple Delete", G_CALLBACK(onRippleDeleteSelected), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Detach Audio", G_CALLBACK(onDetachAudio), state);
    addContextMenuItem(menu, "Expand Audio Components", G_CALLBACK(onExpandAudioComponents), state);
    addContextMenuItem(menu, "Collapse Audio Components", G_CALLBACK(onCollapseAudioComponents), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Add Marker", G_CALLBACK(onAddMarker), state);
    addContextMenuItem(menu, "Add Chapter Marker", G_CALLBACK(onAddChapter), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Add Transform Keyframe", G_CALLBACK(onAddTransformKeyframe), state);
    addContextMenuItem(menu, "Retime: Half Speed", G_CALLBACK(onHalfSpeed), state);
    addContextMenuItem(menu, "Retime: Double Speed", G_CALLBACK(onDoubleSpeed), state);
    addContextMenuItem(menu, "Retime: Reverse Clip", G_CALLBACK(onToggleReverse), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Add Video Timeline", G_CALLBACK(onAddVideoTimeline), state);
    addContextMenuItem(menu, "Add Audio Timeline", G_CALLBACK(onAddAudioTimeline), state);
    addContextMenuItem(menu, "Move Timeline Up", G_CALLBACK(onMoveSelectedTimelineUp), state);
    addContextMenuItem(menu, "Move Timeline Down", G_CALLBACK(onMoveSelectedTimelineDown), state);
  } else {
    addContextMenuItem(menu, "Import Media...", G_CALLBACK(onImportMedia), state);
    addContextMenuItem(menu, "Append to Timeline", G_CALLBACK(onAddMediaToTimeline), state);
    addContextMenuItem(menu, "Add Title", G_CALLBACK(onAddTextTitle), state);
    addContextMenuItem(menu, "Add Subtitle Draft", G_CALLBACK(onAutoSubtitleDraft), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Add Video Timeline", G_CALLBACK(onAddVideoTimeline), state);
    addContextMenuItem(menu, "Add Audio Timeline", G_CALLBACK(onAddAudioTimeline), state);
    addContextMenuItem(menu, "Remove Timeline", G_CALLBACK(onRemoveSelectedTimeline), state);
    addContextMenuItem(menu, "Move Timeline Up", G_CALLBACK(onMoveSelectedTimelineUp), state);
    addContextMenuItem(menu, "Move Timeline Down", G_CALLBACK(onMoveSelectedTimelineDown), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Add Marker", G_CALLBACK(onAddMarker), state);
    addContextMenuItem(menu, "Add Chapter Marker", G_CALLBACK(onAddChapter), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Blade All", G_CALLBACK(onBladeAllAtPlayhead), state);
    addContextMenuItem(menu, "Zoom to Fit", G_CALLBACK(onZoomToFit), state);
    addContextMenuItem(menu, "Toggle Snapping", G_CALLBACK(onToggleSnapping), state);
    addContextMenuItem(menu, "Toggle Skimming", G_CALLBACK(onToggleSkimming), state);
  }

  g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), nullptr);
  gtk_widget_show_all(menu);
  gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
}

gboolean onMediaListButtonPress(GtkWidget *widget, GdkEventButton *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event->type != GDK_BUTTON_PRESS || event->button != 3) {
    return FALSE;
  }

  auto *row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(widget), static_cast<gint>(event->y));
  if (row != nullptr) {
    gtk_list_box_select_row(GTK_LIST_BOX(widget), row);
    state->selectedMedia = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "media-index"));
  }

  auto *menu = gtk_menu_new();
  if (row != nullptr) {
    addContextMenuItem(menu, "Add To Timeline", G_CALLBACK(onAddMediaToTimeline), state);
    addContextMenuItem(menu, "Preview", G_CALLBACK(onPreviewSelectedMedia), state);
    addContextMenuItem(menu, "Remove From Library", G_CALLBACK(onRemoveSelectedMedia), state);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    addContextMenuItem(menu, "Reveal In Folder", G_CALLBACK(onRevealSelectedMedia), state);
    addContextMenuItem(menu, "Copy Path", G_CALLBACK(onCopySelectedMediaPath), state);
    addContextMenuItem(menu, "Clear Preview Cache", G_CALLBACK(onClearSelectedMediaCache), state);
  } else {
    addContextMenuItem(menu, "Import Media", G_CALLBACK(onImportMedia), state);
    addContextMenuItem(menu, "Add Media To Timeline", G_CALLBACK(onAddMedia), state);
  }

  g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), nullptr);
  gtk_widget_show_all(menu);
  gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
  return TRUE;
}

void onTimelineDragDataReceived(GtkWidget *,
                                GdkDragContext *context,
                                gint x,
                                gint y,
                                GtkSelectionData *selectionData,
                                guint info,
                                guint time,
                                gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  bool success = false;

  if (info == 0) {
    const auto *raw = gtk_selection_data_get_data(selectionData);
    const auto length = gtk_selection_data_get_length(selectionData);
    if (raw != nullptr && length > 0) {
      const std::string payload(reinterpret_cast<const char *>(raw), static_cast<std::size_t>(length));
      try {
        success = addMediaToTimelineAt(state, static_cast<std::size_t>(std::stoul(payload)), x, y);
      } catch (const std::exception &) {
        setStatus(state, "Drop failed: invalid media payload");
      }
    }
  } else if (info == 1) {
    char **uris = gtk_selection_data_get_uris(selectionData);
    if (uris != nullptr) {
      for (int index = 0; uris[index] != nullptr; ++index) {
        importExternalUriToTimeline(state, uris[index], x, y);
        success = true;
      }
      g_strfreev(uris);
    }
  }

  gtk_drag_finish(context, success, FALSE, time);
}

void onLibraryDragDataReceived(GtkWidget *,
                               GdkDragContext *context,
                               gint,
                               gint,
                               GtkSelectionData *selectionData,
                               guint info,
                               guint time,
                               gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  bool success = false;

  if (info == 1) {
    char **uris = gtk_selection_data_get_uris(selectionData);
    if (uris != nullptr) {
      for (int index = 0; uris[index] != nullptr; ++index) {
        GError *error = nullptr;
        char *filename = g_filename_from_uri(uris[index], nullptr, &error);
        if (filename != nullptr) {
          std::filesystem::path path(filename);
          const auto kind = detectMediaKind(path);
          if (isSupportedTimelineMedia(kind)) {
            state->media.push_back({path, kind});
            success = true;
          } else {
            setStatus(state, cannotUseMediaMessage(path));
          }
          g_free(filename);
        } else if (error != nullptr) {
          setStatus(state, std::string("Library drop failed: ") + error->message);
          g_error_free(error);
        }
      }
      g_strfreev(uris);
    }
  }

  if (success) {
    state->selectedMedia = static_cast<int>(state->media.size()) - 1;
    rebuildMediaList(state);
    markModified(state, "Media imported by drag and drop");
    refreshAll(state);
  }

  gtk_drag_finish(context, success, FALSE, time);
}

void onAddTextTitle(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto &timeline = state->session.project().timeline();
  auto *targetTrack = timeline.tracks().empty() ? nullptr : &timeline.tracks().front();
  if (targetTrack == nullptr || targetTrack->type != tune::core::TrackType::Video) {
    targetTrack = &timeline.addTrack(tune::core::TrackType::Video, "Video Title");
  }

  tune::core::Clip title;
  title.name = "Basic Title";
  title.kind = tune::core::ClipKind::Text;
  title.start = tune::core::FrameTime(timeline.duration().frames());
  title.duration = tune::core::FrameDuration(120);
  title.role = "titles";
  title.subrole = "text";
  title.effectIds = {"title.basic", "video.transform"};
  auto &clip = timeline.addClip(targetTrack->id, std::move(title));
  state->selectedClip = {targetTrack->id, clip.id};
  state->selectedTrackId = targetTrack->id;
  markModified(state, "Text title added");
  refreshAll(state);
}

void addTimelineMarker(AppState *state, bool chapter) {
  auto &markers = state->session.project().markers();
  tune::core::TimelineMarker marker;
  marker.frame = state->playheadFrame;
  marker.chapter = chapter;
  marker.name = (chapter ? "Chapter " : "Marker ") + std::to_string(markers.size() + 1);
  markers.push_back(std::move(marker));
  markModified(state, chapter ? "Chapter marker added" : "Marker added");
  refreshAll(state);
}

void onAddMarker(GtkWidget *, gpointer userData) {
  addTimelineMarker(static_cast<AppState *>(userData), false);
}

void onAddChapter(GtkWidget *, gpointer userData) {
  addTimelineMarker(static_cast<AppState *>(userData), true);
}

void onBladeSelected(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to blade");
    return;
  }

  auto splitFrame = state->playheadFrame;
  const auto start = clip->start.frame();
  const auto end = start + clip->duration.frames();
  if (splitFrame <= start || splitFrame >= end) {
    splitFrame = start + clip->duration.frames() / 2;
  }
  const auto splitAt = tune::core::FrameTime(splitFrame);
  if (state->session.bladeClip(state->selectedClip.trackId, state->selectedClip.clipId, splitAt)) {
    markModified(state, "Clip split with Blade");
    refreshAll(state);
  } else {
    setStatus(state, "Blade failed at selected position");
  }
}

void onBladeAllAtPlayhead(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  std::vector<ClipSelection> targets;
  for (const auto &track : state->session.project().timeline().tracks()) {
    for (const auto &clip : track.clips) {
      if (clipContainsFrame(clip, state->playheadFrame) &&
          state->playheadFrame > clip.start.frame() &&
          state->playheadFrame < clip.start.frame() + clip.duration.frames()) {
        targets.push_back({track.id, clip.id});
      }
    }
  }

  bool changed = false;
  for (const auto &target : targets) {
    changed = state->session.bladeClip(target.trackId, target.clipId, tune::core::FrameTime(state->playheadFrame)) || changed;
  }
  if (changed) {
    markModified(state, "Blade All at playhead");
    refreshAll(state);
  } else {
    setStatus(state, "No clips under playhead to blade");
  }
}

void onTrimStartToPlayhead(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to trim start");
    return;
  }
  const auto start = clip->start.frame();
  const auto end = start + clip->duration.frames();
  if (state->playheadFrame <= start || state->playheadFrame >= end) {
    setStatus(state, "Move playhead inside the clip");
    return;
  }
  if (state->session.trimClipStart(state->selectedClip.trackId, state->selectedClip.clipId, state->playheadFrame - start)) {
    markModified(state, "Trim Start to playhead");
    refreshAll(state);
  }
}

void onTrimEndToPlayhead(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to trim end");
    return;
  }
  const auto start = clip->start.frame();
  const auto end = start + clip->duration.frames();
  if (state->playheadFrame <= start || state->playheadFrame >= end) {
    setStatus(state, "Move playhead inside the clip");
    return;
  }
  if (state->session.trimClipEnd(state->selectedClip.trackId, state->selectedClip.clipId, state->playheadFrame - end)) {
    markModified(state, "Trim End to playhead");
    refreshAll(state);
  }
}

void onReplaceWithGap(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to replace with gap")) {
    return;
  }

  auto &timeline = state->session.project().timeline();
  auto *track = timeline.findTrack(state->selectedClip.trackId);
  const auto *clip = selectedClip(state);
  if (track == nullptr || clip == nullptr || clip->locked) {
    setStatus(state, "Cannot replace locked clip");
    return;
  }

  tune::core::Clip gap;
  gap.name = "Gap";
  gap.kind = tune::core::ClipKind::Gap;
  gap.start = clip->start;
  gap.duration = clip->duration;
  const auto trackId = state->selectedClip.trackId;
  const auto clipId = state->selectedClip.clipId;
  if (!timeline.removeClip(trackId, clipId)) {
    setStatus(state, "Cannot replace clip with gap");
    return;
  }
  auto &created = timeline.addClip(trackId, std::move(gap));
  state->selectedClip = {trackId, created.id};
  markModified(state, "Replaced with Gap");
  refreshAll(state);
}

void onExpandAudioComponents(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a video clip to expand audio")) {
    return;
  }
  const auto originalSelection = state->selectedClip;
  const auto result = ensureAudioCompanionForVideo(state, state->selectedClip, false);
  state->selectedClip = originalSelection;
  if (!result.ok) {
    setStatus(state, result.message);
    return;
  }
  if (result.changed) {
    markModified(state, "Audio components expanded");
  } else {
    setStatus(state, "Audio components already expanded");
  }
  refreshAll(state);
}

void onCollapseAudioComponents(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a video clip to collapse audio")) {
    return;
  }
  auto &timeline = state->session.project().timeline();
  const auto *clip = selectedClip(state);
  if (clip == nullptr || clip->kind != tune::core::ClipKind::Video || !clip->mediaPath.has_value()) {
    setStatus(state, "Select a video clip with audio components");
    return;
  }
  auto companion = findAudioCompanion(state, *clip->mediaPath, clip->start, clip->duration);
  if (!companion.valid()) {
    setStatus(state, "No expanded audio component found");
    return;
  }
  if (timeline.removeClip(companion.trackId, companion.clipId)) {
    markModified(state, "Audio components collapsed");
    refreshAll(state);
  } else {
    setStatus(state, "Cannot collapse locked audio component");
  }
}

void onPreviewSelectedClip(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr || !clipHasStandalonePreviewMedia(*clip)) {
    setStatus(state, "Select a playable clip first");
    return;
  }
  state->playheadFrame = clip->start.frame();
  if (loadTimelineClipPreview(state, {state->selectedClip, clip}, false)) {
    setStatus(state, "Clip loaded in viewer");
  }
  refreshAll(state);
}

void onJoinThroughEdit(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to join")) {
    return;
  }
  auto *track = state->session.project().timeline().findTrack(state->selectedClip.trackId);
  auto *clip = selectedClip(state);
  if (track == nullptr || clip == nullptr) {
    return;
  }

  const auto clipEnd = clip->start.frame() + clip->duration.frames();
  auto next = std::find_if(track->clips.begin(), track->clips.end(), [&](const tune::core::Clip &candidate) {
    return candidate.id != clip->id &&
           candidate.start.frame() == clipEnd &&
           candidate.kind == clip->kind &&
           candidate.mediaPath == clip->mediaPath;
  });
  if (next == track->clips.end()) {
    setStatus(state, "No through edit to join");
    return;
  }

  const auto nextId = next->id;
  clip = selectedClip(state);
  if (clip == nullptr) {
    return;
  }
  clip->duration = tune::core::FrameDuration(clip->duration.frames() + next->duration.frames());
  state->session.removeClip(state->selectedClip.trackId, nextId);
  markModified(state, "Through edit joined");
  refreshAll(state);
}

void onDeleteSelected(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!state->selectedClip.valid()) {
    setStatus(state, "Select a clip to delete");
    return;
  }

  if (state->session.removeClip(state->selectedClip.trackId, state->selectedClip.clipId)) {
    state->selectedClip.clear();
    markModified(state, "Clip deleted");
    refreshAll(state);
  }
}

bool requireSelectedClip(AppState *state, const char *message) {
  if (!state->selectedClip.valid() || selectedClip(state) == nullptr) {
    setStatus(state, message);
    return false;
  }
  return true;
}

void onRippleDeleteSelected(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to ripple delete")) {
    return;
  }
  if (state->session.rippleDeleteClip(state->selectedClip.trackId, state->selectedClip.clipId)) {
    state->selectedClip.clear();
    markModified(state, "Clip ripple deleted");
    refreshAll(state);
  }
}

void onDuplicateSelected(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to duplicate")) {
    return;
  }
  const auto copyId = state->session.duplicateClip(state->selectedClip.trackId, state->selectedClip.clipId);
  if (!copyId.empty()) {
    state->selectedClip.clipId = copyId;
    markModified(state, "Clip duplicated");
    refreshAll(state);
  }
}

void onCopyAttributes(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to copy attributes");
    return;
  }
  state->clipClipboard.valid = true;
  state->clipClipboard.scalePercent = clip->scalePercent;
  state->clipClipboard.positionX = clip->positionX;
  state->clipClipboard.positionY = clip->positionY;
  state->clipClipboard.rotationDegrees = clip->rotationDegrees;
  state->clipClipboard.cropLeftPercent = clip->cropLeftPercent;
  state->clipClipboard.cropRightPercent = clip->cropRightPercent;
  state->clipClipboard.cropTopPercent = clip->cropTopPercent;
  state->clipClipboard.cropBottomPercent = clip->cropBottomPercent;
  state->clipClipboard.opacityPercent = clip->opacityPercent;
  state->clipClipboard.playbackRate = clip->playbackRate;
  state->clipClipboard.audioGainDb = clip->audioGainDb;
  state->clipClipboard.audioFadeInFrames = clip->audioFadeInFrames;
  state->clipClipboard.audioFadeOutFrames = clip->audioFadeOutFrames;
  state->clipClipboard.reverse = clip->reverse;
  state->clipClipboard.role = clip->role;
  state->clipClipboard.subrole = clip->subrole;
  state->clipClipboard.effectIds = clip->effectIds;
  state->clipClipboard.keyframes = clip->keyframes;
  setStatus(state, "Clip attributes copied");
}

void onPasteAttributes(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *clip = selectedClip(state);
  if (clip == nullptr || !state->clipClipboard.valid) {
    setStatus(state, "Copy attributes, then select a clip");
    return;
  }
  clip->scalePercent = state->clipClipboard.scalePercent;
  clip->positionX = state->clipClipboard.positionX;
  clip->positionY = state->clipClipboard.positionY;
  clip->rotationDegrees = state->clipClipboard.rotationDegrees;
  clip->cropLeftPercent = state->clipClipboard.cropLeftPercent;
  clip->cropRightPercent = state->clipClipboard.cropRightPercent;
  clip->cropTopPercent = state->clipClipboard.cropTopPercent;
  clip->cropBottomPercent = state->clipClipboard.cropBottomPercent;
  clip->opacityPercent = state->clipClipboard.opacityPercent;
  clip->playbackRate = state->clipClipboard.playbackRate;
  clip->audioGainDb = state->clipClipboard.audioGainDb;
  clip->audioFadeInFrames = state->clipClipboard.audioFadeInFrames;
  clip->audioFadeOutFrames = state->clipClipboard.audioFadeOutFrames;
  clip->reverse = state->clipClipboard.reverse;
  clip->role = state->clipClipboard.role;
  clip->subrole = state->clipClipboard.subrole;
  clip->effectIds = state->clipClipboard.effectIds;
  clip->keyframes = state->clipClipboard.keyframes;
  markModified(state, "Clip attributes pasted");
  refreshAll(state);
}

void onPasteEffects(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *clip = selectedClip(state);
  if (clip == nullptr || !state->clipClipboard.valid) {
    setStatus(state, "Copy attributes, then select a clip");
    return;
  }
  clip->effectIds = state->clipClipboard.effectIds;
  markModified(state, "Clip effects pasted");
  refreshAll(state);
}

void onDetachAudio(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a video clip to detach audio")) {
    return;
  }
  const auto result = ensureAudioCompanionForVideo(state, state->selectedClip, true);
  if (!result.ok) {
    setStatus(state, result.message);
    return;
  }
  if (result.changed) {
    markModified(state, result.message);
  } else {
    setStatus(state, result.message);
  }
  refreshAll(state);
}

void onMoveClipLeft(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to move")) {
    return;
  }
  if (state->session.moveClip(state->selectedClip.trackId, state->selectedClip.clipId, -15)) {
    markModified(state, "Clip moved left");
    refreshAll(state);
  }
}

void onMoveClipRight(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to move")) {
    return;
  }
  if (state->session.moveClip(state->selectedClip.trackId, state->selectedClip.clipId, 15)) {
    markModified(state, "Clip moved right");
    refreshAll(state);
  }
}

void onTrimStartEarlier(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to trim")) {
    return;
  }
  if (state->session.trimClipStart(state->selectedClip.trackId, state->selectedClip.clipId, -15)) {
    markModified(state, "Clip start extended earlier");
    refreshAll(state);
  }
}

void onTrimStartLater(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to trim")) {
    return;
  }
  if (state->session.trimClipStart(state->selectedClip.trackId, state->selectedClip.clipId, 15)) {
    markModified(state, "Clip start trimmed later");
    refreshAll(state);
  }
}

void onTrimEndShorter(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to trim")) {
    return;
  }
  if (state->session.trimClipEnd(state->selectedClip.trackId, state->selectedClip.clipId, -15)) {
    markModified(state, "Clip end trimmed shorter");
    refreshAll(state);
  }
}

void onTrimEndLonger(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to trim")) {
    return;
  }
  if (state->session.trimClipEnd(state->selectedClip.trackId, state->selectedClip.clipId, 15)) {
    markModified(state, "Clip end extended longer");
    refreshAll(state);
  }
}

void onScaleClipDown(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to scale");
    return;
  }
  if (state->session.scaleClip(state->selectedClip.trackId, state->selectedClip.clipId, clip->scalePercent - 10.0)) {
    markModified(state, "Clip scaled down");
    refreshAll(state);
  }
}

void onScaleClipUp(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to scale");
    return;
  }
  if (state->session.scaleClip(state->selectedClip.trackId, state->selectedClip.clipId, clip->scalePercent + 10.0)) {
    markModified(state, "Clip scaled up");
    refreshAll(state);
  }
}

bool ensureEffectOnSelected(AppState *state, const std::string &effectId, const std::string &label) {
  auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip first");
    return false;
  }
  if (std::find(clip->effectIds.begin(), clip->effectIds.end(), effectId) != clip->effectIds.end()) {
    setStatus(state, label + " already applied");
    return true;
  }
  if (!state->session.applyEffect(state->selectedClip.trackId, state->selectedClip.clipId, effectId)) {
    setStatus(state, "Cannot apply " + label);
    return false;
  }
  return true;
}

void onNudgePositionLeft(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to transform");
    return;
  }
  if (state->session.setClipPosition(state->selectedClip.trackId, state->selectedClip.clipId, clip->positionX - 10.0, clip->positionY)) {
    markModified(state, "Clip position nudged left");
    refreshAll(state);
  }
}

void onNudgePositionRight(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to transform");
    return;
  }
  if (state->session.setClipPosition(state->selectedClip.trackId, state->selectedClip.clipId, clip->positionX + 10.0, clip->positionY)) {
    markModified(state, "Clip position nudged right");
    refreshAll(state);
  }
}

void onNudgePositionUp(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to transform");
    return;
  }
  if (state->session.setClipPosition(state->selectedClip.trackId, state->selectedClip.clipId, clip->positionX, clip->positionY - 10.0)) {
    markModified(state, "Clip position nudged up");
    refreshAll(state);
  }
}

void onNudgePositionDown(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to transform");
    return;
  }
  if (state->session.setClipPosition(state->selectedClip.trackId, state->selectedClip.clipId, clip->positionX, clip->positionY + 10.0)) {
    markModified(state, "Clip position nudged down");
    refreshAll(state);
  }
}

void onRotateClipLeft(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to rotate");
    return;
  }
  if (state->session.setClipRotation(state->selectedClip.trackId, state->selectedClip.clipId, clip->rotationDegrees - 5.0)) {
    markModified(state, "Clip rotated left");
    refreshAll(state);
  }
}

void onRotateClipRight(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to rotate");
    return;
  }
  if (state->session.setClipRotation(state->selectedClip.trackId, state->selectedClip.clipId, clip->rotationDegrees + 5.0)) {
    markModified(state, "Clip rotated right");
    refreshAll(state);
  }
}

void onOpacityDown(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to change opacity");
    return;
  }
  if (state->session.setClipOpacity(state->selectedClip.trackId, state->selectedClip.clipId, clip->opacityPercent - 10.0)) {
    markModified(state, "Clip opacity lowered");
    refreshAll(state);
  }
}

void onOpacityUp(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to change opacity");
    return;
  }
  if (state->session.setClipOpacity(state->selectedClip.trackId, state->selectedClip.clipId, clip->opacityPercent + 10.0)) {
    markModified(state, "Clip opacity raised");
    refreshAll(state);
  }
}

void onCropIn(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to crop");
    return;
  }
  if (state->session.setClipCrop(state->selectedClip.trackId,
                                 state->selectedClip.clipId,
                                 clip->cropLeftPercent + 2.0,
                                 clip->cropRightPercent + 2.0,
                                 clip->cropTopPercent + 2.0,
                                 clip->cropBottomPercent + 2.0)) {
    markModified(state, "Clip crop increased");
    refreshAll(state);
  }
}

void onCropOut(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to crop");
    return;
  }
  if (state->session.setClipCrop(state->selectedClip.trackId,
                                 state->selectedClip.clipId,
                                 clip->cropLeftPercent - 2.0,
                                 clip->cropRightPercent - 2.0,
                                 clip->cropTopPercent - 2.0,
                                 clip->cropBottomPercent - 2.0)) {
    markModified(state, "Clip crop reduced");
    refreshAll(state);
  }
}

void onResetTransform(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a clip to reset transform")) {
    return;
  }
  auto *clip = selectedClip(state);
  if (clip == nullptr) {
    return;
  }
  clip->scalePercent = 100.0;
  clip->positionX = 0.0;
  clip->positionY = 0.0;
  clip->rotationDegrees = 0.0;
  clip->cropLeftPercent = 0.0;
  clip->cropRightPercent = 0.0;
  clip->cropTopPercent = 0.0;
  clip->cropBottomPercent = 0.0;
  clip->opacityPercent = 100.0;
  markModified(state, "Clip transform reset");
  refreshAll(state);
}

void onHalfSpeed(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to retime");
    return;
  }
  if (state->session.setClipPlaybackRate(state->selectedClip.trackId, state->selectedClip.clipId, clip->playbackRate * 0.5)) {
    ensureEffectOnSelected(state, "video.speed", "Speed / Reverse");
    markModified(state, "Clip speed slowed");
    refreshAll(state);
  }
}

void onDoubleSpeed(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to retime");
    return;
  }
  if (state->session.setClipPlaybackRate(state->selectedClip.trackId, state->selectedClip.clipId, clip->playbackRate * 2.0)) {
    ensureEffectOnSelected(state, "video.speed", "Speed / Reverse");
    markModified(state, "Clip speed increased");
    refreshAll(state);
  }
}

void onToggleReverse(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to reverse");
    return;
  }
  if (state->session.setClipReverse(state->selectedClip.trackId, state->selectedClip.clipId, !clip->reverse)) {
    ensureEffectOnSelected(state, "video.speed", "Speed / Reverse");
    markModified(state, "Clip reverse toggled");
    refreshAll(state);
  }
}

void onAudioFadeInMore(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip for audio fade");
    return;
  }
  if (state->session.setClipAudioFade(state->selectedClip.trackId,
                                      state->selectedClip.clipId,
                                      clip->audioFadeInFrames + 15,
                                      clip->audioFadeOutFrames)) {
    ensureEffectOnSelected(state, "audio.fade", "Audio Fade");
    markModified(state, "Audio fade in increased");
    refreshAll(state);
  }
}

void onAudioFadeOutMore(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip for audio fade");
    return;
  }
  if (state->session.setClipAudioFade(state->selectedClip.trackId,
                                      state->selectedClip.clipId,
                                      clip->audioFadeInFrames,
                                      clip->audioFadeOutFrames + 15)) {
    ensureEffectOnSelected(state, "audio.fade", "Audio Fade");
    markModified(state, "Audio fade out increased");
    refreshAll(state);
  }
}

void onAddTransformKeyframe(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip to add keyframe");
    return;
  }
  const auto localFrame = std::clamp<std::int64_t>(
      state->playheadFrame - clip->start.frame(), 0, std::max<std::int64_t>(0, clip->duration.frames() - 1));
  const tune::core::ClipKeyframe keyframes[] = {
      {localFrame, "position_x", clip->positionX, "linear"},
      {localFrame, "position_y", clip->positionY, "linear"},
      {localFrame, "scale", clip->scalePercent, "linear"},
      {localFrame, "rotation", clip->rotationDegrees, "linear"},
      {localFrame, "opacity", clip->opacityPercent, "linear"},
  };
  bool changed = false;
  for (const auto &keyframe : keyframes) {
    changed = state->session.addClipKeyframe(state->selectedClip.trackId, state->selectedClip.clipId, keyframe) || changed;
  }
  if (changed) {
    ensureEffectOnSelected(state, "video.transform", "Transform");
    markModified(state, "Transform keyframe added");
    refreshAll(state);
  }
}

void onApplyColorCorrection(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (ensureEffectOnSelected(state, "video.color_board", "Color Board")) {
    markModified(state, "Color correction applied");
    refreshAll(state);
  }
}

void onApplyLut(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (ensureEffectOnSelected(state, "video.lut", "LUT")) {
    markModified(state, "LUT effect applied");
    refreshAll(state);
  }
}

void onApplyChromaKey(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (ensureEffectOnSelected(state, "video.chroma_key", "Chroma Key")) {
    markModified(state, "Chroma key applied");
    refreshAll(state);
  }
}

void onApplyMask(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (ensureEffectOnSelected(state, "video.mask", "Mask")) {
    markModified(state, "Mask effect applied");
    refreshAll(state);
  }
}

void onApplyNoiseReduction(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (ensureEffectOnSelected(state, "audio.noise_reduction", "Noise Reduction")) {
    markModified(state, "Noise reduction applied");
    refreshAll(state);
  }
}

void onApplyMulticam(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select a clip for multicam metadata");
    return;
  }
  clip->role = "video";
  clip->subrole = "angle1";
  if (ensureEffectOnSelected(state, "video.multicam", "Multicam Angle")) {
    markModified(state, "Multicam angle metadata applied");
    refreshAll(state);
  }
}

void onAutoSubtitleDraft(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto &timeline = state->session.project().timeline();
  const auto *source = selectedClip(state);
  auto start = tune::core::FrameTime(state->playheadFrame);
  auto duration = tune::core::FrameDuration(120);
  if (source != nullptr) {
    start = source->start;
    duration = source->duration;
  }

  tune::core::Track *targetTrack = nullptr;
  for (auto &track : timeline.tracks()) {
    if (track.type == tune::core::TrackType::Video && track.name == "Subtitles") {
      targetTrack = &track;
      break;
    }
  }
  if (targetTrack == nullptr) {
    targetTrack = &timeline.addTrack(tune::core::TrackType::Video, "Subtitles");
  }

  tune::core::Clip subtitle;
  subtitle.name = "Auto Subtitle Draft";
  subtitle.kind = tune::core::ClipKind::Subtitle;
  subtitle.start = start;
  subtitle.duration = duration;
  subtitle.positionY = 360.0;
  subtitle.role = "titles";
  subtitle.subrole = "captions";
  subtitle.effectIds = {"title.subtitle"};
  auto &clip = timeline.addClip(targetTrack->id, std::move(subtitle));
  state->selectedClip = {targetTrack->id, clip.id};
  state->selectedTrackId = targetTrack->id;
  markModified(state, "Auto subtitle draft added");
  setStatus(state, "Auto subtitle placeholder added; AI transcription backend is not wired yet");
  refreshAll(state);
}

void onEffectActivated(GtkListBox *, GtkListBoxRow *row, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (row == nullptr) {
    return;
  }
  const auto *effectId = static_cast<const char *>(g_object_get_data(G_OBJECT(row), "effect-id"));
  if (effectId == nullptr) {
    return;
  }
  state->selectedEffectId = effectId;
  if (!state->selectedClip.valid()) {
    setStatus(state, "Effect selected. Select a clip and double click again to apply.");
    refreshInspector(state);
    return;
  }
  if (state->session.applyEffect(state->selectedClip.trackId, state->selectedClip.clipId, effectId)) {
    markModified(state, "Effect applied");
    refreshAll(state);
  }
}

void onEffectSelected(GtkListBox *, GtkListBoxRow *row, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (row == nullptr) {
    return;
  }
  const auto *effectId = static_cast<const char *>(g_object_get_data(G_OBJECT(row), "effect-id"));
  if (effectId != nullptr) {
    state->selectedEffectId = effectId;
    refreshInspector(state);
  }
}

void onExport(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *dialog = gtk_dialog_new_with_buttons("Export Project",
                                            GTK_WINDOW(state->window),
                                            GTK_DIALOG_MODAL,
                                            "_Close",
                                            GTK_RESPONSE_CLOSE,
                                            nullptr);
  auto *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
  gtk_container_set_border_width(GTK_CONTAINER(box), 16);

  auto *heading = gtk_label_new("Production Export Presets");
  gtk_label_set_xalign(GTK_LABEL(heading), 0.0F);
  gtk_style_context_add_class(gtk_widget_get_style_context(heading), "section-title");
  gtk_box_pack_start(GTK_BOX(box), heading, FALSE, FALSE, 0);

  for (const auto &preset : tune::exporting::defaultExportPresets()) {
    std::ostringstream row;
    row << preset.name << "    " << preset.container << "    " << preset.videoCodec
        << " + " << preset.audioCodec;
    auto *label = gtk_label_new(row.str().c_str());
    gtk_label_set_xalign(GTK_LABEL(label), 0.0F);
    gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
  }

  auto *note = gtk_label_new("Exporter is queued for the FFmpeg/MLT backend milestone.");
  gtk_label_set_xalign(GTK_LABEL(note), 0.0F);
  gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 10);

  gtk_container_add(GTK_CONTAINER(content), box);
  gtk_widget_show_all(dialog);
  gtk_dialog_run(GTK_DIALOG(dialog));
  gtk_widget_destroy(dialog);
}

void onLicense(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *dialog = gtk_message_dialog_new(GTK_WINDOW(state->window),
                                        GTK_DIALOG_MODAL,
                                        GTK_MESSAGE_INFO,
                                        GTK_BUTTONS_CLOSE,
                                        "Tune Video Editor is GPL software");
  gtk_message_dialog_format_secondary_text(
      GTK_MESSAGE_DIALOG(dialog),
      "License: GPL-3.0-or-later.\n\n"
      "Developed by Tunnelbiz Studio Sdn Bhd.\n\n"
      "This application is being built as GPL-compatible software and may integrate GPL media technology such as MLT. "
      "Kdenlive and Shotcut were studied as architectural references for timeline commands, effect stacks, media bins, "
      "jobs, and shortcut management. Their source code remains under its original GPL notices.\n\n"
      "Current build uses GTK and GStreamer for the GUI and preview path.\n\n"
      "Toolbar icons: Font Awesome Free SVG icons, CC BY 4.0. See NOTICE.md.");
  gtk_dialog_run(GTK_DIALOG(dialog));
  gtk_widget_destroy(dialog);
}

void onQuit(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  gtk_window_close(GTK_WINDOW(state->window));
}

void selectTool(AppState *state, ToolMode tool) {
  state->tool = tool;
  setStatus(state, "Tool: " + toolName(tool));
  refreshInspector(state);
}

void onToolSelect(GtkWidget *, gpointer userData) {
  selectTool(static_cast<AppState *>(userData), ToolMode::Select);
}

void onToolBlade(GtkWidget *, gpointer userData) {
  selectTool(static_cast<AppState *>(userData), ToolMode::Blade);
}

void onToolTrim(GtkWidget *, gpointer userData) {
  selectTool(static_cast<AppState *>(userData), ToolMode::Trim);
}

void onToolText(GtkWidget *, gpointer userData) {
  selectTool(static_cast<AppState *>(userData), ToolMode::Text);
}

void onToolKeyer(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->selectedEffectId = "video.chroma_key";
  selectTool(state, ToolMode::Keyer);
}

void pauseTimelinePlayback(AppState *state) {
  if (state->timelineTimerId != 0) {
    g_source_remove(state->timelineTimerId);
    state->timelineTimerId = 0;
  }
  state->timelinePlaying = false;
  if (state->playbin != nullptr) {
    gst_element_set_state(state->playbin, GST_STATE_PAUSED);
  }
  setStatus(state, "Timeline paused");
  refreshTimeline(state);
}

void stopTimelinePlayback(AppState *state, bool resetPlayhead) {
  if (state->timelineTimerId != 0) {
    g_source_remove(state->timelineTimerId);
    state->timelineTimerId = 0;
  }
  state->timelinePlaying = false;
  state->loadedTimelineClip.clear();
  state->pendingPreviewSeek = false;
  state->pendingPreviewSeekNs = 0;
  clearTimelineDrag(state);
  if (state->playbin != nullptr) {
    gst_element_set_state(state->playbin, GST_STATE_READY);
  }
  if (resetPlayhead) {
    state->playheadFrame = 0;
  }
  refreshTimeline(state);
}

gboolean onTimelinePlaybackTick(gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!state->timelinePlaying) {
    state->timelineTimerId = 0;
    return G_SOURCE_REMOVE;
  }

  state->playheadFrame += playbackStepFrames(state);
  const auto timelineEnd = state->session.project().timeline().duration().frames();
  if (timelineEnd > 0 && state->playheadFrame >= timelineEnd) {
    if (state->loopPlayback) {
      state->playheadFrame = 0;
      if (loadTimelineClipAtPlayhead(state, true, true)) {
        setStatus(state, "Timeline looping");
        refreshAll(state);
        return G_SOURCE_CONTINUE;
      }
    }
    state->playheadFrame = timelineEnd;
    state->timelinePlaying = false;
    state->timelineTimerId = 0;
    state->loadedTimelineClip.clear();
    if (state->playbin != nullptr) {
      gst_element_set_state(state->playbin, GST_STATE_READY);
    }
    setStatus(state, "Timeline finished");
    refreshAll(state);
    return G_SOURCE_REMOVE;
  }

  const auto *loadedClip = state->loadedTimelineClip.valid()
                               ? state->session.project().timeline().findClip(state->loadedTimelineClip.trackId,
                                                                              state->loadedTimelineClip.clipId)
                               : nullptr;
  if (loadedClip == nullptr || !clipContainsFrame(*loadedClip, state->playheadFrame)) {
    if (!loadTimelineClipAtPlayhead(state, true, true)) {
      state->timelinePlaying = false;
      state->timelineTimerId = 0;
      state->loadedTimelineClip.clear();
      if (state->playbin != nullptr) {
        gst_element_set_state(state->playbin, GST_STATE_READY);
      }
      setStatus(state, "Timeline finished");
      refreshAll(state);
      return G_SOURCE_REMOVE;
    }
    setStatus(state, "Timeline playing");
    refreshInspector(state);
  }

  refreshTimeline(state);
  return G_SOURCE_CONTINUE;
}

void onPlay(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->playbin == nullptr) {
    setStatus(state, "Preview engine unavailable");
    return;
  }

  const auto timelineEnd = state->session.project().timeline().duration().frames();
  if (timelineEnd <= 0) {
    if (state->selectedMedia >= 0 && state->selectedMedia < static_cast<int>(state->media.size())) {
      const auto &item = state->media.at(static_cast<std::size_t>(state->selectedMedia));
      if (item.kind == tune::media::MediaKind::Subtitle) {
        setStatus(state, "Subtitle media cannot play by itself; add it to timeline above video.");
        return;
      }
      if (loadPreviewMedia(state, previewPlaybackPath(state, item.path))) {
        gst_element_set_state(state->playbin, GST_STATE_PLAYING);
        setStatus(state, "Preview playing selected media. Add it to timeline for timeline playback.");
      }
      return;
    }
    setStatus(state, "Timeline is empty. Add or drag MP4 into the timeline first.");
    return;
  }

  if (state->timelinePlaying) {
    return;
  }

  if (state->playheadFrame >= timelineEnd) {
    state->playheadFrame = 0;
  }

  if (!loadTimelineClipAtPlayhead(state, true, true)) {
    if (!state->lastPreviewError.empty()) {
      setStatus(state, state->lastPreviewError);
    } else {
      setStatus(state, "Timeline has no playable media clip. Add or drag MP4 into the timeline first.");
    }
    refreshTimeline(state);
    return;
  }

  state->timelinePlaying = true;
  if (state->timelineTimerId == 0) {
    state->timelineTimerId = g_timeout_add(kTimelinePlaybackTickMs, onTimelinePlaybackTick, state);
  }
  setStatus(state, "Timeline playing");
  refreshAll(state);
}

void onPause(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  pauseTimelinePlayback(state);
}

void onStop(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  stopTimelinePlayback(state, true);
  setStatus(state, "Timeline stopped");
  refreshAll(state);
}

void stepPlayhead(AppState *state, std::int64_t delta) {
  const auto end = std::max<std::int64_t>(0, state->session.project().timeline().duration().frames());
  state->playheadFrame = std::clamp<std::int64_t>(state->playheadFrame + delta, 0, end);
  syncViewerToPlayhead(state, false, false, true);
  setStatus(state, "Playhead frame " + std::to_string(state->playheadFrame));
  refreshAll(state);
}

void onFrameForward(GtkWidget *, gpointer userData) {
  stepPlayhead(static_cast<AppState *>(userData), 1);
}

void onFrameBackward(GtkWidget *, gpointer userData) {
  stepPlayhead(static_cast<AppState *>(userData), -1);
}

std::vector<std::int64_t> timelineEditFrames(const AppState *state) {
  std::vector<std::int64_t> frames{0};
  for (const auto &marker : state->session.project().markers()) {
    frames.push_back(marker.frame);
  }
  for (const auto &track : state->session.project().timeline().tracks()) {
    for (const auto &clip : track.clips) {
      frames.push_back(clip.start.frame());
      frames.push_back(clip.start.frame() + clip.duration.frames());
    }
  }
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  return frames;
}

void jumpToEdit(AppState *state, bool next) {
  const auto frames = timelineEditFrames(state);
  if (frames.empty()) {
    return;
  }
  if (next) {
    const auto it = std::upper_bound(frames.begin(), frames.end(), state->playheadFrame);
    state->playheadFrame = it == frames.end() ? frames.back() : *it;
  } else {
    const auto it = std::lower_bound(frames.begin(), frames.end(), state->playheadFrame);
    state->playheadFrame = it == frames.begin() ? frames.front() : *(it - 1);
  }
  syncViewerToPlayhead(state, true, false, true);
  setStatus(state, next ? "Jumped to next edit" : "Jumped to previous edit");
  refreshAll(state);
}

void onNextEdit(GtkWidget *, gpointer userData) {
  jumpToEdit(static_cast<AppState *>(userData), true);
}

void onPreviousEdit(GtkWidget *, gpointer userData) {
  jumpToEdit(static_cast<AppState *>(userData), false);
}

void onZoomToFit(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->timelineZoom = 1.0;
  state->timelineViewStartFrame = 0;
  clampTimelineView(state, gtk_widget_get_allocated_width(state->timelineArea));
  setStatus(state, "Timeline Zoom to Fit");
  refreshTimeline(state);
}

void onToggleLoopPlayback(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->loopPlayback = !state->loopPlayback;
  setStatus(state, state->loopPlayback ? "Loop playback on" : "Loop playback off");
}

void onToggleSnapping(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->snapping = !state->snapping;
  setStatus(state, state->snapping ? "Snapping on" : "Snapping off");
}

void onToggleSkimming(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->skimming = !state->skimming;
  setStatus(state, state->skimming ? "Skimming on" : "Skimming off");
}

void onToggleAudioSkimming(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->audioSkimming = !state->audioSkimming;
  setStatus(state, state->audioSkimming ? "Audio skimming on" : "Audio skimming off");
}

void onToggleMagneticTimeline(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->magneticTimeline = !state->magneticTimeline;
  setStatus(state, state->magneticTimeline ? "Magnetic timeline on" : "Magnetic timeline off");
  refreshInspector(state);
}

void onToggleTrackLanes(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->trackLanes = !state->trackLanes;
  setStatus(state, state->trackLanes ? "Track lanes on" : "Clip lanes on");
  refreshInspector(state);
}

void onToggleSafeArea(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->safeArea = !state->safeArea;
  setStatus(state, state->safeArea ? "Safe area on" : "Safe area off");
}

void onToggleCenterGuides(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->centerGuides = !state->centerGuides;
  setStatus(state, state->centerGuides ? "Center guides on" : "Center guides off");
}

void onToggleGridGuides(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->gridGuides = !state->gridGuides;
  setStatus(state, state->gridGuides ? "Grid guides on" : "Grid guides off");
}

void onPlaybackQualityProxy(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->playbackQuality = PlaybackQuality::Proxy;
  setStatus(state, "Playback quality: Proxy");
}

void onPlaybackQualityFull(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->playbackQuality = PlaybackQuality::Full;
  setStatus(state, "Playback quality: Full");
}

void setScope(AppState *state, ViewerScope scope, const std::string &name) {
  state->viewerScope = scope;
  setStatus(state, "Scope: " + name);
  refreshInspector(state);
}

void onScopeWaveform(GtkWidget *, gpointer userData) {
  setScope(static_cast<AppState *>(userData), ViewerScope::Waveform, "Waveform");
}

void onScopeRgbParade(GtkWidget *, gpointer userData) {
  setScope(static_cast<AppState *>(userData), ViewerScope::RgbParade, "RGB Parade");
}

void onScopeVectorscope(GtkWidget *, gpointer userData) {
  setScope(static_cast<AppState *>(userData), ViewerScope::Vectorscope, "Vectorscope");
}

void onScopeHistogram(GtkWidget *, gpointer userData) {
  setScope(static_cast<AppState *>(userData), ViewerScope::Histogram, "Histogram");
}

void onScopeLuma(GtkWidget *, gpointer userData) {
  setScope(static_cast<AppState *>(userData), ViewerScope::Luma, "Luma");
}

void onToggleFullscreen(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->fullscreen) {
    gtk_window_unfullscreen(GTK_WINDOW(state->window));
    state->fullscreen = false;
    setStatus(state, "Fullscreen off");
  } else {
    gtk_window_fullscreen(GTK_WINDOW(state->window));
    state->fullscreen = true;
    setStatus(state, "Fullscreen on");
  }
}

double timelinePixelsPerFrame(const AppState *state, int width) {
  const auto duration = timelineViewTotalFrames(state);
  const auto availableWidth = std::max(1, width - kTimelineLabelWidth - 32);
  const double fitPixels = static_cast<double>(availableWidth) / static_cast<double>(duration);
  return std::clamp(fitPixels * state->timelineZoom, 0.05, 80.0);
}

GdkRGBA styleColor(GtkWidget *widget, GtkStateFlags state) {
  GdkRGBA color{};
  auto *context = gtk_widget_get_style_context(widget);
  gtk_style_context_get_color(context, state, &color);
  return color;
}

void setSource(cairo_t *cr, const GdkRGBA &color, double alphaScale = 1.0) {
  cairo_set_source_rgba(cr, color.red, color.green, color.blue, color.alpha * alphaScale);
}

GdkRGBA mixColor(GdkRGBA color, double amount) {
  color.red = std::clamp(color.red + amount, 0.0, 1.0);
  color.green = std::clamp(color.green + amount, 0.0, 1.0);
  color.blue = std::clamp(color.blue + amount, 0.0, 1.0);
  return color;
}

void drawPixbufCover(cairo_t *cr, GdkPixbuf *pixbuf, double x, double y, double width, double height) {
  if (pixbuf == nullptr || width <= 1.0 || height <= 1.0) {
    return;
  }

  const int pixbufWidth = std::max(1, gdk_pixbuf_get_width(pixbuf));
  const int pixbufHeight = std::max(1, gdk_pixbuf_get_height(pixbuf));
  const double scale = std::max(width / static_cast<double>(pixbufWidth), height / static_cast<double>(pixbufHeight));
  const double scaledWidth = static_cast<double>(pixbufWidth) * scale;
  const double scaledHeight = static_cast<double>(pixbufHeight) * scale;
  const double imageX = x + (width - scaledWidth) * 0.5;
  const double imageY = y + (height - scaledHeight) * 0.5;

  cairo_save(cr);
  cairo_rectangle(cr, x, y, width, height);
  cairo_clip(cr);
  cairo_translate(cr, imageX, imageY);
  cairo_scale(cr, scale, scale);
  gdk_cairo_set_source_pixbuf(cr, pixbuf, 0, 0);
  cairo_paint(cr);
  cairo_restore(cr);
}

void drawPixbufStretch(cairo_t *cr, GdkPixbuf *pixbuf, double x, double y, double width, double height, double alpha) {
  if (pixbuf == nullptr || width <= 1.0 || height <= 1.0) {
    return;
  }

  const int pixbufWidth = std::max(1, gdk_pixbuf_get_width(pixbuf));
  const int pixbufHeight = std::max(1, gdk_pixbuf_get_height(pixbuf));
  cairo_save(cr);
  cairo_rectangle(cr, x, y, width, height);
  cairo_clip(cr);
  cairo_translate(cr, x, y);
  cairo_scale(cr, width / static_cast<double>(pixbufWidth), height / static_cast<double>(pixbufHeight));
  gdk_cairo_set_source_pixbuf(cr, pixbuf, 0, 0);
  cairo_paint_with_alpha(cr, alpha);
  cairo_restore(cr);
}

void drawTimelineAudioWaveform(AppState *state,
                               cairo_t *cr,
                               const tune::core::Clip &clip,
                               double x,
                               double y,
                               double width,
                               double height,
                               const GdkRGBA &fg,
                               const GdkRGBA &selectedColor,
                               bool selected) {
  if (clip.kind != tune::core::ClipKind::Audio || !clip.mediaPath.has_value()) {
    return;
  }

  auto *pixbuf = timelineWaveformPixbuf(state, std::filesystem::path(*clip.mediaPath));
  if (pixbuf != nullptr) {
    drawPixbufStretch(cr, pixbuf, x, y + 2.0, width, height - 4.0, 0.72);
  } else {
    setSource(cr, fg, 0.18);
    const int bars = std::max(4, std::min(96, static_cast<int>(width / 5.0)));
    for (int bar = 0; bar < bars; ++bar) {
      const double phase = static_cast<double>(bar % 13) / 12.0;
      const double barH = (height - 12.0) * (0.20 + 0.70 * std::abs(std::sin(phase * 3.14159)));
      const double barX = x + 4.0 + bar * ((width - 8.0) / bars);
      cairo_rectangle(cr, barX, y + (height - barH) * 0.5, 2.0, barH);
    }
    cairo_fill(cr);
  }

  const double lineY = audioGainToLineY(clip, y, height);
  setSource(cr, selected ? selectedColor : fg, selected ? 0.95 : 0.72);
  cairo_set_line_width(cr, selected ? 2.0 : 1.35);
  cairo_move_to(cr, x + 5.0, lineY);
  cairo_line_to(cr, x + width - 5.0, lineY);
  cairo_stroke(cr);

  if (selected) {
    setSource(cr, selectedColor);
    cairo_arc(cr, x + std::min(width - 12.0, std::max(12.0, width * 0.5)), lineY, 4.0, 0, 2.0 * 3.14159);
    cairo_fill(cr);
  }
}

void drawTimelineThumbnailStrip(AppState *state,
                                cairo_t *cr,
                                const tune::core::Clip &clip,
                                double x,
                                double y,
                                double width,
                                double height,
                                double pxPerFrame) {
  if (!clip.mediaPath.has_value() ||
      (clip.kind != tune::core::ClipKind::Video && clip.kind != tune::core::ClipKind::Image) ||
      width < 20.0 ||
      height < 16.0) {
    return;
  }

  cairo_save(cr);
  cairo_rectangle(cr, x, y, width, height);
  cairo_clip(cr);

  const double fps = std::max(1.0, state->session.project().settings().frameRate.asDouble());
  const double gap = 1.0;
  const int tileCount = std::max(1, std::min(12, static_cast<int>(std::ceil(width / kTimelineThumbnailWidth))));
  const double tileWidth = std::max(18.0, width / static_cast<double>(tileCount));
  const double playheadX = timelineFrameToX(state, state->playheadFrame, pxPerFrame);
  const bool activeClip = clipContainsFrame(clip, state->playheadFrame);

  for (int tile = 0; tile < tileCount; ++tile) {
    const double tileX = x + tile * tileWidth;
    const double visibleWidth = std::min(tileWidth - gap, x + width - tileX);
    if (visibleWidth <= 1.0) {
      continue;
    }

    std::int64_t localFrame = static_cast<std::int64_t>(std::llround(((tileX + visibleWidth * 0.5) - x) / std::max(0.01, pxPerFrame)));
    if (activeClip && playheadX >= tileX && playheadX <= tileX + visibleWidth) {
      localFrame = state->playheadFrame - clip.start.frame();
    }
    localFrame = std::clamp<std::int64_t>(localFrame, 0, std::max<std::int64_t>(0, clip.duration.frames() - 1));

    auto *pixbuf = timelineThumbnailPixbuf(state, std::filesystem::path(*clip.mediaPath), clip.kind, localFrame, fps);
    if (pixbuf != nullptr) {
      drawPixbufCover(cr, pixbuf, tileX, y, visibleWidth, height);
    } else {
      cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.16);
      cairo_rectangle(cr, tileX, y, visibleWidth, height);
      cairo_fill(cr);
    }
  }

  if (activeClip && playheadX >= x && playheadX <= x + width) {
    const double markerWidth = std::min(48.0, std::max(18.0, width));
    const double markerX = std::clamp(playheadX - markerWidth * 0.5, x, std::max(x, x + width - markerWidth));
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.82);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, markerX + 0.5, y + 0.5, markerWidth - 1.0, height - 1.0);
    cairo_stroke(cr);
  }

  cairo_restore(cr);
}

int timelineRulerStepFrames(double pxPerFrame) {
  const int steps[] = {1, 5, 10, 15, 30, 60, 120, 300, 600, 1800};
  for (const int step : steps) {
    if (step * pxPerFrame >= 68.0) {
      return step;
    }
  }
  return steps[(sizeof(steps) / sizeof(steps[0])) - 1];
}

gboolean drawTimeline(GtkWidget *widget, cairo_t *cr, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const int width = gtk_widget_get_allocated_width(widget);
  const int height = gtk_widget_get_allocated_height(widget);
  clampTimelineView(state, width);
  const auto &tracks = state->session.project().timeline().tracks();
  const double pxPerFrame = timelinePixelsPerFrame(state, width);
  auto *context = gtk_widget_get_style_context(widget);
  const auto fg = styleColor(widget, GTK_STATE_FLAG_NORMAL);
  const auto selectedColor = styleColor(widget, GTK_STATE_FLAG_SELECTED);
  const auto lightTheme = fg.red < 0.5 && fg.green < 0.5 && fg.blue < 0.5;
  const GdkRGBA transparentFg{fg.red, fg.green, fg.blue, 1.0};
  const auto clipBase = lightTheme ? mixColor(selectedColor, -0.12) : mixColor(selectedColor, 0.12);

  gtk_render_background(context, cr, 0, 0, width, height);

  setSource(cr, transparentFg, lightTheme ? 0.08 : 0.14);
  cairo_rectangle(cr, 0, 0, width, kTimelineRulerHeight);
  cairo_fill(cr);

  cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 11);

  const double bodyX = static_cast<double>(kTimelineLabelWidth);
  const double bodyW = std::max(0.0, static_cast<double>(width - kTimelineLabelWidth));

  cairo_save(cr);
  cairo_rectangle(cr, bodyX, 0, bodyW, height);
  cairo_clip(cr);

  setSource(cr, fg, 0.78);
  const int stepFrames = timelineRulerStepFrames(pxPerFrame);
  const auto firstRulerFrame = (state->timelineViewStartFrame / stepFrames) * stepFrames;
  const auto visibleEndFrame =
      state->timelineViewStartFrame +
      static_cast<std::int64_t>(std::ceil(std::max(1, width - kTimelineLabelWidth) / std::max(0.01, pxPerFrame))) +
      stepFrames;
  for (std::int64_t frame = firstRulerFrame; frame <= visibleEndFrame; frame += stepFrames) {
    const double x = timelineFrameToX(state, frame, pxPerFrame);
    cairo_move_to(cr, x, 18);
    std::ostringstream label;
    label << std::setw(2) << std::setfill('0') << (frame / 30 / 60) << ":"
          << std::setw(2) << ((frame / 30) % 60);
    cairo_show_text(cr, label.str().c_str());
    cairo_move_to(cr, x, kTimelineRulerHeight);
    cairo_line_to(cr, x, height);
  }
  setSource(cr, fg, 0.14);
  cairo_set_line_width(cr, 1.0);
  cairo_stroke(cr);

  for (const auto &marker : state->session.project().markers()) {
    const double markerX = timelineFrameToX(state, marker.frame, pxPerFrame);
    if (markerX < kTimelineLabelWidth || markerX > width) {
      continue;
    }
    if (marker.chapter) {
      cairo_set_source_rgba(cr, 0.15, 0.65, 1.0, 0.95);
    } else {
      cairo_set_source_rgba(cr, 1.0, 0.72, 0.15, 0.95);
    }
    cairo_move_to(cr, markerX, 2);
    cairo_line_to(cr, markerX - 5, 12);
    cairo_line_to(cr, markerX + 5, 12);
    cairo_close_path(cr);
    cairo_fill(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, markerX, kTimelineRulerHeight);
    cairo_line_to(cr, markerX, height);
    cairo_stroke(cr);
  }

  if (state->rangeActive) {
    const auto start = std::min(state->rangeStartFrame, state->rangeEndFrame);
    const auto end = std::max(state->rangeStartFrame, state->rangeEndFrame);
    const double rangeX = timelineFrameToX(state, start, pxPerFrame);
    const double rangeW = std::max(2.0, (end - start) * pxPerFrame);
    cairo_set_source_rgba(cr, 0.20, 0.55, 1.0, 0.18);
    cairo_rectangle(cr, rangeX, kTimelineRulerHeight, rangeW, height - kTimelineRulerHeight);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, 0.20, 0.55, 1.0, 0.75);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, rangeX + 0.5, kTimelineRulerHeight + 0.5, rangeW, height - kTimelineRulerHeight - 1.0);
    cairo_stroke(cr);
  }

  cairo_restore(cr);

  for (std::size_t index = 0; index < tracks.size(); ++index) {
    const auto trackIndex = index + static_cast<std::size_t>(state->timelineTrackOffset);
    if (trackIndex >= tracks.size()) {
      break;
    }
    const auto &track = tracks.at(trackIndex);
    const int y = kTimelineRulerHeight + static_cast<int>(index) * kTimelineTrackHeight;
    const bool selectedTrack = state->selectedTrackId == track.id ||
                               (state->selectedClip.valid() && state->selectedClip.trackId == track.id);

    setSource(cr, fg, selectedTrack ? 0.12 : ((index % 2 == 0) ? 0.045 : 0.075));
    cairo_rectangle(cr, 0, y, width, kTimelineTrackHeight - 1);
    cairo_fill(cr);

    cairo_save(cr);
    cairo_rectangle(cr, bodyX, y, bodyW, kTimelineTrackHeight - 1);
    cairo_clip(cr);
    for (const auto &clip : track.clips) {
      const double x = timelineFrameToX(state, clip.start.frame(), pxPerFrame);
      const double w = std::max(18.0, clip.duration.frames() * pxPerFrame);
      if (x + w < kTimelineLabelWidth || x > width) {
        continue;
      }
      const double clipY = y + 6;
      const double clipH = kTimelineTrackHeight - 12;
      const bool selected = state->selectedClip.trackId == track.id && state->selectedClip.clipId == clip.id;
      const bool visualClip = clip.kind == tune::core::ClipKind::Video || clip.kind == tune::core::ClipKind::Image;

      if (clip.kind == tune::core::ClipKind::Audio) {
        setSource(cr, selected ? selectedColor : mixColor(clipBase, lightTheme ? 0.10 : -0.10));
      } else if (clip.kind == tune::core::ClipKind::Text || clip.kind == tune::core::ClipKind::Subtitle) {
        setSource(cr, selected ? selectedColor : mixColor(clipBase, lightTheme ? 0.18 : -0.18));
      } else if (clip.kind == tune::core::ClipKind::Gap) {
        setSource(cr, selected ? selectedColor : mixColor(fg, lightTheme ? 0.55 : -0.55));
      } else {
        setSource(cr, selected ? selectedColor : clipBase);
      }
      cairo_rectangle(cr, x, clipY, w, clipH);
      cairo_fill(cr);

      if (visualClip) {
        drawTimelineThumbnailStrip(state, cr, clip, x, clipY, w, clipH, pxPerFrame);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.48);
        cairo_rectangle(cr, x, clipY + clipH - 17, w, 17);
        cairo_fill(cr);
      } else if (clip.kind == tune::core::ClipKind::Audio) {
        drawTimelineAudioWaveform(state, cr, clip, x, clipY, w, clipH, fg, selectedColor, selected);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.28);
        cairo_rectangle(cr, x, clipY + clipH - 17, w, 17);
        cairo_fill(cr);
      }

      if (selected) {
        setSource(cr, fg);
        cairo_set_line_width(cr, 2.0);
        cairo_rectangle(cr, x + 1, clipY + 1, w - 2, clipH - 2);
        cairo_stroke(cr);

        setSource(cr, fg, 0.75);
        cairo_rectangle(cr, x + 3, clipY + 5, 3, clipH - 10);
        cairo_rectangle(cr, x + w - 6, clipY + 5, 3, clipH - 10);
        cairo_fill(cr);
      }

      if (!clip.keyframes.empty()) {
        setSource(cr, fg, 0.68);
        for (const auto &keyframe : clip.keyframes) {
          const double keyX = x + std::clamp<double>(
                                      static_cast<double>(keyframe.frame) / std::max<std::int64_t>(1, clip.duration.frames()),
                                      0.0,
                                      1.0) *
                                      w;
          cairo_move_to(cr, keyX, clipY + 6.0);
          cairo_line_to(cr, keyX + 4.0, clipY + 10.0);
          cairo_line_to(cr, keyX, clipY + 14.0);
          cairo_line_to(cr, keyX - 4.0, clipY + 10.0);
          cairo_close_path(cr);
          cairo_fill(cr);
        }
      }

      if (clip.audioFadeInFrames > 0 || clip.audioFadeOutFrames > 0) {
        setSource(cr, fg, 0.55);
        cairo_set_line_width(cr, 1.2);
        if (clip.audioFadeInFrames > 0) {
          const double fadeW = std::min(w * 0.5, clip.audioFadeInFrames * pxPerFrame);
          cairo_move_to(cr, x, clipY + clipH - 4.0);
          cairo_line_to(cr, x + fadeW, clipY + 4.0);
          cairo_stroke(cr);
        }
        if (clip.audioFadeOutFrames > 0) {
          const double fadeW = std::min(w * 0.5, clip.audioFadeOutFrames * pxPerFrame);
          cairo_move_to(cr, x + w - fadeW, clipY + 4.0);
          cairo_line_to(cr, x + w, clipY + clipH - 4.0);
          cairo_stroke(cr);
        }
      }

      if (visualClip || clip.kind == tune::core::ClipKind::Audio || clip.kind == tune::core::ClipKind::Text ||
          clip.kind == tune::core::ClipKind::Subtitle) {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.94);
      } else {
        setSource(cr, fg);
      }
      std::string clipLabel = clip.name.substr(0, 32);
      if (clip.kind == tune::core::ClipKind::Audio) {
        std::ostringstream gainLabel;
        gainLabel << "  " << std::showpos << std::fixed << std::setprecision(1) << clip.audioGainDb << " dB";
        clipLabel += gainLabel.str();
      } else if (clip.kind == tune::core::ClipKind::Subtitle) {
        clipLabel = "CC  " + clipLabel;
      }
      if (std::abs(clip.playbackRate - 1.0) > 0.001 || clip.reverse) {
        std::ostringstream speedLabel;
        speedLabel << "  " << std::fixed << std::setprecision(2) << clip.playbackRate << "x";
        if (clip.reverse) {
          speedLabel << " R";
        }
        clipLabel += speedLabel.str();
      }
      cairo_save(cr);
      cairo_rectangle(cr, x + 6, clipY, std::max(0.0, w - 12), clipH);
      cairo_clip(cr);
      cairo_move_to(cr, x + 7, clipY + clipH - 5);
      cairo_show_text(cr, clipLabel.c_str());
      cairo_restore(cr);
    }
    cairo_restore(cr);

    setSource(cr, selectedTrack ? selectedColor : fg, selectedTrack ? 0.20 : 0.12);
    cairo_rectangle(cr, 0, y, kTimelineLabelWidth, kTimelineTrackHeight - 1);
    cairo_fill(cr);

    setSource(cr, fg, 0.22);
    cairo_move_to(cr, kTimelineLabelWidth + 0.5, y);
    cairo_line_to(cr, kTimelineLabelWidth + 0.5, y + kTimelineTrackHeight - 1);
    cairo_stroke(cr);

    setSource(cr, fg);
    cairo_save(cr);
    cairo_rectangle(cr, 8, y, kTimelineLabelWidth - 14, kTimelineTrackHeight - 1);
    cairo_clip(cr);
    cairo_move_to(cr, 10, y + 30);
    cairo_show_text(cr, track.name.c_str());
    cairo_restore(cr);
  }

  const double playheadX = timelineFrameToX(state, state->playheadFrame, pxPerFrame);
  if (playheadX >= kTimelineLabelWidth && playheadX <= width) {
    cairo_save(cr);
    cairo_rectangle(cr, bodyX, 0, bodyW, height);
    cairo_clip(cr);
    setSource(cr, selectedColor);
    cairo_set_line_width(cr, 2.0);
    cairo_move_to(cr, playheadX, 0);
    cairo_line_to(cr, playheadX, height);
    cairo_stroke(cr);

    cairo_move_to(cr, playheadX - 5, 0);
    cairo_line_to(cr, playheadX + 5, 0);
    cairo_line_to(cr, playheadX, 8);
    cairo_close_path(cr);
    cairo_fill(cr);
    cairo_restore(cr);
  }

  return FALSE;
}

gboolean onTimelineButtonPress(GtkWidget *widget, GdkEventButton *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event->button == 3) {
    if (state->timelinePlaying) {
      pauseTimelinePlayback(state);
    }
    const auto hit = hitTestTimeline(widget, state, event->x, event->y);
    state->playheadFrame = hit.frame;
    if (hit.onClip) {
      state->selectedClip = hit.selection;
      state->selectedTrackId = hit.selection.trackId;
    } else if (!hit.onRuler) {
      state->selectedClip.clear();
      const auto &tracks = state->session.project().timeline().tracks();
      if (hit.trackIndex >= 0 && hit.trackIndex < static_cast<int>(tracks.size())) {
        state->selectedTrackId = tracks.at(static_cast<std::size_t>(hit.trackIndex)).id;
      }
    }
    syncViewerToPlayhead(state, false, false, true);
    refreshAll(state);
    showTimelineContextMenu(state, hit, event);
    return TRUE;
  }

  if (event->button != 1) {
    return FALSE;
  }

  if (state->timelinePlaying) {
    pauseTimelinePlayback(state);
  }

  clearTimelineDrag(state);
  const auto hit = hitTestTimeline(widget, state, event->x, event->y);
  state->playheadFrame = hit.frame;

  if (!hit.onRuler && event->x < kTimelineLabelWidth) {
    auto &tracks = state->session.project().timeline().tracks();
    if (hit.trackIndex >= 0 && hit.trackIndex < static_cast<int>(tracks.size())) {
      auto &track = tracks.at(static_cast<std::size_t>(hit.trackIndex));
      state->selectedClip.clear();
      state->selectedTrackId = track.id;
      if (track.locked) {
        setStatus(state, "Cannot reorder locked timeline");
        refreshAll(state);
        return TRUE;
      }
      state->dragMode = TimelineDragMode::TrackReorder;
      state->dragTrackId = track.id;
      state->dragTrackStartIndex = hit.trackIndex;
      state->dragTrackTargetIndex = hit.trackIndex;
      setStatus(state, "Drag timeline up or down to reorder layers");
      refreshAll(state);
      return TRUE;
    }
  }

  if ((event->state & GDK_SHIFT_MASK) != 0) {
    state->dragMode = TimelineDragMode::Range;
    state->dragStartFrame = hit.frame;
    state->rangeActive = true;
    state->rangeStartFrame = hit.frame;
    state->rangeEndFrame = hit.frame;
    syncViewerToPlayhead(state, false, false, true);
    setStatus(state, "Range selection started");
    refreshAll(state);
    return TRUE;
  }

  if (hit.onPlayhead) {
    state->dragMode = TimelineDragMode::Playhead;
    state->dragStartFrame = hit.frame;
    syncViewerToPlayhead(state, false, false, true);
    setStatus(state, "Scrub playhead to frame " + std::to_string(state->playheadFrame));
    refreshAll(state);
    return TRUE;
  }

  if (!hit.onClip) {
    state->selectedClip.clear();
    const auto &tracks = state->session.project().timeline().tracks();
    if (hit.trackIndex >= 0 && hit.trackIndex < static_cast<int>(tracks.size())) {
      state->selectedTrackId = tracks.at(static_cast<std::size_t>(hit.trackIndex)).id;
    }
    state->dragMode = TimelineDragMode::Playhead;
    state->dragStartFrame = hit.frame;
    syncViewerToPlayhead(state, false, false, true);
    setStatus(state, "Playhead set to frame " + std::to_string(state->playheadFrame));
    refreshAll(state);
    return TRUE;
  }

  state->selectedClip = hit.selection;
  state->selectedTrackId = hit.selection.trackId;
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    refreshAll(state);
    return TRUE;
  }

  if (event->type == GDK_2BUTTON_PRESS) {
    if (clip->kind == tune::core::ClipKind::Video) {
      const auto result = ensureAudioCompanionForVideo(state, hit.selection, true);
      if (result.changed) {
        markModified(state, result.message);
      } else {
        setStatus(state, result.message);
      }
      refreshAll(state);
      return TRUE;
    }

    if (clip->kind == tune::core::ClipKind::Audio) {
      if (clip->mediaPath.has_value()) {
        loadTimelineClipPreview(state, {hit.selection, clip}, false);
      }
      setStatus(state, "Audio clip selected");
      refreshAll(state);
      return TRUE;
    }
  }

  const auto start = clip->start.frame();
  const auto end = start + clip->duration.frames();
  if (state->tool == ToolMode::Blade && hit.frame > start && hit.frame < end) {
    if (state->session.bladeClip(hit.selection.trackId, hit.selection.clipId, tune::core::FrameTime(hit.frame))) {
      markModified(state, "Clip split at playhead");
    }
    refreshAll(state);
    return TRUE;
  }

  if (state->tool == ToolMode::Keyer) {
    if (state->session.applyEffect(hit.selection.trackId, hit.selection.clipId, "video.chroma_key")) {
      markModified(state, "Chroma key applied");
    }
    refreshAll(state);
    return TRUE;
  }

  syncViewerToPlayhead(state, false, false, true);

  state->dragClip = hit.selection;
  state->dragStartFrame = hit.frame;
  if (hit.onAudioGainLine && state->tool == ToolMode::Select) {
    state->dragMode = TimelineDragMode::AudioGain;
    setStatus(state, "Drag audio gain line");
    refreshAll(state);
    return TRUE;
  }

  const auto midpoint = start + clip->duration.frames() / 2;
  if (hit.onLeftEdge || (state->tool == ToolMode::Trim && hit.frame < midpoint)) {
    state->dragMode = TimelineDragMode::TrimStart;
    setStatus(state, "Drag to trim clip start");
  } else if (hit.onRightEdge || state->tool == ToolMode::Trim) {
    state->dragMode = TimelineDragMode::TrimEnd;
    setStatus(state, "Drag to trim clip end");
  } else {
    state->dragMode = TimelineDragMode::Move;
    setStatus(state, "Drag to move clip");
  }

  refreshAll(state);
  return TRUE;
}

gboolean onTimelineMotion(GtkWidget *widget, GdkEventMotion *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->dragMode == TimelineDragMode::None || (event->state & GDK_BUTTON1_MASK) == 0) {
    if (state->skimming && state->dragMode == TimelineDragMode::None) {
      state->playheadFrame = frameFromTimelineX(state, widget, event->x);
      syncViewerToPlayhead(state, false, false, true);
      refreshTimeline(state);
      if (state->audioSkimming) {
        setStatus(state, "Skimming with audio");
      }
      return TRUE;
    }
    return FALSE;
  }

  const auto frame = frameFromTimelineX(state, widget, event->x);
  if (state->dragMode == TimelineDragMode::Playhead) {
    state->playheadFrame = frame;
    syncViewerToPlayhead(state, false, false, true);
    refreshAll(state);
    return TRUE;
  }

  if (state->dragMode == TimelineDragMode::Range) {
    state->rangeEndFrame = frame;
    state->playheadFrame = frame;
    state->dragChanged = true;
    syncViewerToPlayhead(state, false, false, true);
    setStatus(state, "Range " + std::to_string(std::min(state->rangeStartFrame, state->rangeEndFrame)) + "-" +
                         std::to_string(std::max(state->rangeStartFrame, state->rangeEndFrame)));
    refreshAll(state);
    return TRUE;
  }

  if (state->dragMode == TimelineDragMode::TrackReorder) {
    if (state->dragTrackId.empty()) {
      return TRUE;
    }

    auto &timeline = state->session.project().timeline();
    auto &tracks = timeline.tracks();
    if (tracks.empty()) {
      return TRUE;
    }

    const int height = gtk_widget_get_allocated_height(widget);
    const int visibleTracks = std::max(1, (height - kTimelineRulerHeight) / kTimelineTrackHeight);
    const int maxOffset = std::max(0, static_cast<int>(tracks.size()) - visibleTracks);
    if (event->y < kTimelineRulerHeight + 4 && state->timelineTrackOffset > 0) {
      --state->timelineTrackOffset;
    } else if (event->y > height - 8 && state->timelineTrackOffset < maxOffset) {
      ++state->timelineTrackOffset;
    }

    const int targetIndex = timelineTrackIndexFromY(state, widget, event->y);
    const int currentIndex = trackIndexById(state, state->dragTrackId);
    if (targetIndex >= 0 && currentIndex >= 0 && targetIndex != currentIndex) {
      if (timeline.moveTrack(state->dragTrackId, targetIndex - currentIndex)) {
        state->dragChanged = true;
        state->modified = true;
        state->selectedTrackId = state->dragTrackId;
        state->selectedClip.clear();
        state->dragTrackTargetIndex = trackIndexById(state, state->dragTrackId);
        setStatus(state, "Timeline reordered to row " + std::to_string(state->dragTrackTargetIndex + 1));
        refreshProjectLabel(state);
        refreshInspector(state);
        refreshTimeline(state);
      }
    }
    return TRUE;
  }

  if (!state->dragClip.valid()) {
    return TRUE;
  }

  if (state->dragMode == TimelineDragMode::AudioGain) {
    const auto &tracks = state->session.project().timeline().tracks();
    int trackIndex = -1;
    for (std::size_t index = 0; index < tracks.size(); ++index) {
      if (tracks.at(index).id == state->dragClip.trackId) {
        trackIndex = static_cast<int>(index);
        break;
      }
    }
    if (trackIndex < 0) {
      return TRUE;
    }

    const double clipY = kTimelineRulerHeight + trackIndex * kTimelineTrackHeight + 6.0;
    const double clipH = kTimelineTrackHeight - 12.0;
    const double gainDb = audioGainFromLineY(event->y, clipY, clipH);
    if (state->session.setClipAudioGain(state->dragClip.trackId, state->dragClip.clipId, gainDb)) {
      state->dragChanged = true;
      state->modified = true;
      const auto *clip = selectedClip(state);
      if (clip != nullptr &&
          state->loadedTimelineClip.trackId == state->dragClip.trackId &&
          state->loadedTimelineClip.clipId == state->dragClip.clipId) {
        setPreviewAudioGain(state, clip->audioGainDb);
      }
      std::ostringstream status;
      status << "Audio gain " << std::showpos << std::fixed << std::setprecision(1) << gainDb << " dB";
      setStatus(state, status.str());
      refreshProjectLabel(state);
      refreshInspector(state);
      refreshTimeline(state);
    }
    return TRUE;
  }

  const auto requestedDelta = frame - state->dragStartFrame;
  const auto delta = requestedDelta - state->dragAppliedDelta;

  bool changed = false;
  if (state->dragMode == TimelineDragMode::Move) {
    auto &tracks = state->session.project().timeline().tracks();
    if (!tracks.empty()) {
      const int height = gtk_widget_get_allocated_height(widget);
      const int visibleTracks = std::max(1, (height - kTimelineRulerHeight) / kTimelineTrackHeight);
      const int maxOffset = std::max(0, static_cast<int>(tracks.size()) - visibleTracks);
      if (event->y < kTimelineRulerHeight + 4 && state->timelineTrackOffset > 0) {
        --state->timelineTrackOffset;
      } else if (event->y > height - 8 && state->timelineTrackOffset < maxOffset) {
        ++state->timelineTrackOffset;
      }

      const int targetTrackIndex = timelineTrackIndexFromY(state, widget, event->y);
      if (targetTrackIndex >= 0 && targetTrackIndex < static_cast<int>(tracks.size())) {
        const auto targetTrackId = tracks.at(static_cast<std::size_t>(targetTrackIndex)).id;
        if (moveClipToTrack(state, state->dragClip, targetTrackId)) {
          changed = true;
          state->dragChanged = true;
          state->modified = true;
          setStatus(state, "Clip moved to " + tracks.at(static_cast<std::size_t>(targetTrackIndex)).name);
        }
      }
    }
  }

  if (delta == 0 && !changed) {
    return TRUE;
  }

  switch (state->dragMode) {
  case TimelineDragMode::Move:
    if (delta != 0) {
      changed = state->session.moveClip(state->dragClip.trackId, state->dragClip.clipId, delta) || changed;
    }
    break;
  case TimelineDragMode::TrimStart:
    if (delta != 0) {
      changed = state->session.trimClipStart(state->dragClip.trackId, state->dragClip.clipId, delta);
    }
    break;
  case TimelineDragMode::TrimEnd:
    if (delta != 0) {
      changed = state->session.trimClipEnd(state->dragClip.trackId, state->dragClip.clipId, delta);
    }
    break;
  case TimelineDragMode::AudioGain:
    break;
  case TimelineDragMode::Range:
    break;
  case TimelineDragMode::TrackReorder:
    break;
  case TimelineDragMode::None:
  case TimelineDragMode::Playhead:
    break;
  }

  if (changed) {
    state->dragAppliedDelta += delta;
    state->dragChanged = true;
    state->modified = true;
    state->playheadFrame = frame;
    syncViewerToPlayhead(state, false, false, true);
    refreshProjectLabel(state);
    refreshInspector(state);
    refreshTimeline(state);
  }

  return TRUE;
}

gboolean onTimelineButtonRelease(GtkWidget *, GdkEventButton *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event->button != 1 || state->dragMode == TimelineDragMode::None) {
    return FALSE;
  }

  const auto mode = state->dragMode;
  const bool changed = state->dragChanged;
  const auto dragTrackId = state->dragTrackId;
  clearTimelineDrag(state);

  if (!changed) {
    if (mode == TimelineDragMode::TrackReorder && !dragTrackId.empty()) {
      setStatus(state, "Timeline selected");
    } else {
      setStatus(state, "Playhead at frame " + std::to_string(state->playheadFrame));
    }
    refreshAll(state);
    return TRUE;
  }

  switch (mode) {
  case TimelineDragMode::Move:
    markModified(state, "Clip moved on timeline");
    break;
  case TimelineDragMode::TrimStart:
    markModified(state, "Clip start trimmed on timeline");
    break;
  case TimelineDragMode::TrimEnd:
    markModified(state, "Clip end trimmed on timeline");
    break;
  case TimelineDragMode::AudioGain:
    markModified(state, "Clip audio gain adjusted");
    break;
  case TimelineDragMode::Range:
    setStatus(state, "Range selected");
    refreshAll(state);
    break;
  case TimelineDragMode::TrackReorder:
    markModified(state, "Timeline reordered by drag");
    break;
  case TimelineDragMode::Playhead:
  case TimelineDragMode::None:
    refreshAll(state);
    break;
  }
  refreshAll(state);
  return TRUE;
}

gboolean onTimelineScroll(GtkWidget *widget, GdkEventScroll *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  double scrollDelta = 0.0;
  if (event->direction == GDK_SCROLL_UP) {
    scrollDelta = -1.0;
  } else if (event->direction == GDK_SCROLL_DOWN) {
    scrollDelta = 1.0;
  } else if (event->direction == GDK_SCROLL_SMOOTH) {
    scrollDelta = event->delta_y;
  } else {
    return FALSE;
  }

  if (std::abs(scrollDelta) < 0.01) {
    return TRUE;
  }

  const int width = gtk_widget_get_allocated_width(widget);
  if ((event->state & GDK_SHIFT_MASK) != 0) {
    const double pxPerFrame = timelinePixelsPerFrame(state, width);
    const auto deltaFrames = static_cast<std::int64_t>(std::llround(scrollDelta * 60.0 / std::max(0.05, pxPerFrame)));
    state->timelineViewStartFrame = std::max<std::int64_t>(0, state->timelineViewStartFrame + deltaFrames);
    clampTimelineView(state, width);
    setStatus(state, "Timeline horizontal scroll");
    refreshTimeline(state);
    return TRUE;
  }

  if ((event->state & GDK_CONTROL_MASK) != 0) {
    const auto trackCount = static_cast<int>(state->session.project().timeline().tracks().size());
    const auto visibleTracks = std::max(1, (gtk_widget_get_allocated_height(widget) - kTimelineRulerHeight) / kTimelineTrackHeight);
    const auto maxOffset = std::max(0, trackCount - visibleTracks);
    state->timelineTrackOffset = std::clamp(state->timelineTrackOffset + static_cast<int>(std::round(scrollDelta)), 0, maxOffset);
    setStatus(state, "Timeline vertical scroll");
    refreshTimeline(state);
    return TRUE;
  }

  clampTimelineView(state, width);
  const auto anchorFrame = frameFromTimelineX(state, widget, event->x);
  const double anchorPixel = std::max(0.0, event->x - kTimelineLabelWidth);
  state->timelineZoom = std::clamp(state->timelineZoom * std::pow(1.22, -scrollDelta), 0.35, 64.0);

  const double pxPerFrame = timelinePixelsPerFrame(state, width);
  const double nextStart = static_cast<double>(anchorFrame) - (anchorPixel / std::max(0.01, pxPerFrame));
  state->timelineViewStartFrame = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::floor(nextStart)));
  clampTimelineView(state, width);

  std::ostringstream status;
  status << "Timeline zoom " << static_cast<int>(std::round(state->timelineZoom * 100.0)) << "%";
  setStatus(state, status.str());
  refreshTimeline(state);
  return TRUE;
}

GtkWidget *makeButton(const char *label, GCallback callback, AppState *state) {
  auto *button = gtk_button_new_with_label(label);
  g_signal_connect(button, "clicked", callback, state);
  return button;
}

GtkWidget *makeIconButton(const std::string &iconName,
                          const char *fallbackLabel,
                          const char *tooltip,
                          GCallback callback,
                          AppState *state,
                          int iconSize = kToolbarIconSize) {
  auto *button = gtk_button_new();
  const auto path = iconPath(iconName);
  if (std::filesystem::exists(path)) {
    GError *error = nullptr;
    auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(path.string().c_str(), iconSize, iconSize, TRUE, &error);
    if (pixbuf != nullptr) {
      auto *image = gtk_image_new_from_pixbuf(pixbuf);
      g_object_unref(pixbuf);
      gtk_container_add(GTK_CONTAINER(button), image);
    } else {
      if (error != nullptr) {
        g_error_free(error);
      }
      auto *label = gtk_label_new(fallbackLabel);
      gtk_container_add(GTK_CONTAINER(button), label);
    }
  } else {
    auto *label = gtk_label_new(fallbackLabel);
    gtk_container_add(GTK_CONTAINER(button), label);
  }
  gtk_widget_set_tooltip_text(button, tooltip);
  gtk_widget_set_size_request(button, 26, 24);
  g_signal_connect(button, "clicked", callback, state);
  return button;
}

GtkWidget *makeSectionTitle(const char *text) {
  auto *label = gtk_label_new(text);
  gtk_label_set_xalign(GTK_LABEL(label), 0.0F);
  gtk_style_context_add_class(gtk_widget_get_style_context(label), "section-title");
  return label;
}

void addMenuItem(GtkWidget *menu, const char *label, GCallback callback, AppState *state) {
  auto *item = gtk_menu_item_new_with_label(label);
  g_signal_connect(item, "activate", callback, state);
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
}

GtkWidget *makeMenu(GtkWidget *menuBar, const char *title) {
  auto *root = gtk_menu_item_new_with_label(title);
  auto *menu = gtk_menu_new();
  gtk_menu_item_set_submenu(GTK_MENU_ITEM(root), menu);
  gtk_menu_shell_append(GTK_MENU_SHELL(menuBar), root);
  return menu;
}

GtkWidget *buildMenuBar(AppState *state) {
  auto *menuBar = gtk_menu_bar_new();

  auto *fileMenu = makeMenu(menuBar, "File");
  addMenuItem(fileMenu, "New Project", G_CALLBACK(onNewProject), state);
  addMenuItem(fileMenu, "Open Project", G_CALLBACK(onOpenProject), state);
  addMenuItem(fileMenu, "Open Crash Recovery", G_CALLBACK(onOpenCrashRecovery), state);
  addContextMenuSeparator(fileMenu);
  addMenuItem(fileMenu, "Save Project", G_CALLBACK(onSaveProject), state);
  addMenuItem(fileMenu, "Create Project Snapshot", G_CALLBACK(onCreateProjectSnapshot), state);
  addContextMenuSeparator(fileMenu);
  addMenuItem(fileMenu, "Import Media...", G_CALLBACK(onImportMedia), state);
  addMenuItem(fileMenu, "Add Media to Timeline...", G_CALLBACK(onAddMedia), state);
  addContextMenuSeparator(fileMenu);
  addMenuItem(fileMenu, "Share...", G_CALLBACK(onExport), state);
  addContextMenuSeparator(fileMenu);
  addMenuItem(fileMenu, "Quit", G_CALLBACK(onQuit), state);

  auto *editMenu = makeMenu(menuBar, "Edit");
  addMenuItem(editMenu, "Undo", G_CALLBACK(onUndo), state);
  addMenuItem(editMenu, "Redo", G_CALLBACK(onRedo), state);
  addContextMenuSeparator(editMenu);
  addMenuItem(editMenu, "Copy Attributes", G_CALLBACK(onCopyAttributes), state);
  addMenuItem(editMenu, "Paste Attributes", G_CALLBACK(onPasteAttributes), state);
  addMenuItem(editMenu, "Paste Effects", G_CALLBACK(onPasteEffects), state);
  addContextMenuSeparator(editMenu);
  addMenuItem(editMenu, "Duplicate", G_CALLBACK(onDuplicateSelected), state);
  addMenuItem(editMenu, "Replace with Gap", G_CALLBACK(onReplaceWithGap), state);
  addMenuItem(editMenu, "Delete", G_CALLBACK(onDeleteSelected), state);
  addMenuItem(editMenu, "Ripple Delete", G_CALLBACK(onRippleDeleteSelected), state);

  auto *trimMenu = makeMenu(menuBar, "Trim");
  addMenuItem(trimMenu, "Blade", G_CALLBACK(onBladeSelected), state);
  addMenuItem(trimMenu, "Blade All", G_CALLBACK(onBladeAllAtPlayhead), state);
  addMenuItem(trimMenu, "Join Clips", G_CALLBACK(onJoinThroughEdit), state);
  addContextMenuSeparator(trimMenu);
  addMenuItem(trimMenu, "Trim Start", G_CALLBACK(onTrimStartToPlayhead), state);
  addMenuItem(trimMenu, "Trim End", G_CALLBACK(onTrimEndToPlayhead), state);
  addMenuItem(trimMenu, "Trim Start Earlier", G_CALLBACK(onTrimStartEarlier), state);
  addMenuItem(trimMenu, "Trim Start Later", G_CALLBACK(onTrimStartLater), state);
  addMenuItem(trimMenu, "Trim End Shorter", G_CALLBACK(onTrimEndShorter), state);
  addMenuItem(trimMenu, "Trim End Longer", G_CALLBACK(onTrimEndLonger), state);

  auto *markMenu = makeMenu(menuBar, "Mark");
  addMenuItem(markMenu, "Add Marker", G_CALLBACK(onAddMarker), state);
  addMenuItem(markMenu, "Add Chapter Marker", G_CALLBACK(onAddChapter), state);
  addContextMenuSeparator(markMenu);
  addMenuItem(markMenu, "Previous Edit", G_CALLBACK(onPreviousEdit), state);
  addMenuItem(markMenu, "Next Edit", G_CALLBACK(onNextEdit), state);

  auto *clipMenu = makeMenu(menuBar, "Clip");
  addMenuItem(clipMenu, "Append to Timeline", G_CALLBACK(onAddMediaToTimeline), state);
  addMenuItem(clipMenu, "Add Title", G_CALLBACK(onAddTextTitle), state);
  addMenuItem(clipMenu, "Add Subtitle Draft", G_CALLBACK(onAutoSubtitleDraft), state);
  addContextMenuSeparator(clipMenu);
  addMenuItem(clipMenu, "Add Video Timeline", G_CALLBACK(onAddVideoTimeline), state);
  addMenuItem(clipMenu, "Add Audio Timeline", G_CALLBACK(onAddAudioTimeline), state);
  addMenuItem(clipMenu, "Remove Timeline", G_CALLBACK(onRemoveSelectedTimeline), state);
  addContextMenuSeparator(clipMenu);
  addMenuItem(clipMenu, "Detach Audio", G_CALLBACK(onDetachAudio), state);
  addMenuItem(clipMenu, "Expand Audio Components", G_CALLBACK(onExpandAudioComponents), state);
  addMenuItem(clipMenu, "Collapse Audio Components", G_CALLBACK(onCollapseAudioComponents), state);

  auto *modifyMenu = makeMenu(menuBar, "Modify");
  addMenuItem(modifyMenu, "Move Clip Left", G_CALLBACK(onMoveClipLeft), state);
  addMenuItem(modifyMenu, "Move Clip Right", G_CALLBACK(onMoveClipRight), state);
  addMenuItem(modifyMenu, "Move Clip to Timeline Above", G_CALLBACK(onMoveSelectedClipToTimelineUp), state);
  addMenuItem(modifyMenu, "Move Clip to Timeline Below", G_CALLBACK(onMoveSelectedClipToTimelineDown), state);
  addContextMenuSeparator(modifyMenu);
  addMenuItem(modifyMenu, "Move Timeline Up", G_CALLBACK(onMoveSelectedTimelineUp), state);
  addMenuItem(modifyMenu, "Move Timeline Down", G_CALLBACK(onMoveSelectedTimelineDown), state);
  addContextMenuSeparator(modifyMenu);
  addMenuItem(modifyMenu, "Scale Clip Smaller", G_CALLBACK(onScaleClipDown), state);
  addMenuItem(modifyMenu, "Scale Clip Larger", G_CALLBACK(onScaleClipUp), state);
  addMenuItem(modifyMenu, "Nudge Position Left", G_CALLBACK(onNudgePositionLeft), state);
  addMenuItem(modifyMenu, "Nudge Position Right", G_CALLBACK(onNudgePositionRight), state);
  addMenuItem(modifyMenu, "Nudge Position Up", G_CALLBACK(onNudgePositionUp), state);
  addMenuItem(modifyMenu, "Nudge Position Down", G_CALLBACK(onNudgePositionDown), state);
  addMenuItem(modifyMenu, "Rotate Clip Left", G_CALLBACK(onRotateClipLeft), state);
  addMenuItem(modifyMenu, "Rotate Clip Right", G_CALLBACK(onRotateClipRight), state);
  addMenuItem(modifyMenu, "Opacity Down", G_CALLBACK(onOpacityDown), state);
  addMenuItem(modifyMenu, "Opacity Up", G_CALLBACK(onOpacityUp), state);
  addMenuItem(modifyMenu, "Crop In", G_CALLBACK(onCropIn), state);
  addMenuItem(modifyMenu, "Crop Out", G_CALLBACK(onCropOut), state);
  addMenuItem(modifyMenu, "Reset Transform", G_CALLBACK(onResetTransform), state);
  addMenuItem(modifyMenu, "Add Transform Keyframe", G_CALLBACK(onAddTransformKeyframe), state);
  addContextMenuSeparator(modifyMenu);
  addMenuItem(modifyMenu, "Retime: Half Speed", G_CALLBACK(onHalfSpeed), state);
  addMenuItem(modifyMenu, "Retime: Double Speed", G_CALLBACK(onDoubleSpeed), state);
  addMenuItem(modifyMenu, "Retime: Reverse Clip", G_CALLBACK(onToggleReverse), state);
  addMenuItem(modifyMenu, "Audio Fade In Longer", G_CALLBACK(onAudioFadeInMore), state);
  addMenuItem(modifyMenu, "Audio Fade Out Longer", G_CALLBACK(onAudioFadeOutMore), state);
  addContextMenuSeparator(modifyMenu);
  addMenuItem(modifyMenu, "Apply Color Correction", G_CALLBACK(onApplyColorCorrection), state);
  addMenuItem(modifyMenu, "Apply LUT", G_CALLBACK(onApplyLut), state);
  addMenuItem(modifyMenu, "Apply Chroma Key", G_CALLBACK(onApplyChromaKey), state);
  addMenuItem(modifyMenu, "Apply Mask", G_CALLBACK(onApplyMask), state);
  addMenuItem(modifyMenu, "Apply Noise Reduction", G_CALLBACK(onApplyNoiseReduction), state);
  addMenuItem(modifyMenu, "Apply Multicam Metadata", G_CALLBACK(onApplyMulticam), state);

  auto *viewMenu = makeMenu(menuBar, "View");
  addMenuItem(viewMenu, "Select Tool", G_CALLBACK(onToolSelect), state);
  addMenuItem(viewMenu, "Blade Tool", G_CALLBACK(onToolBlade), state);
  addMenuItem(viewMenu, "Trim Tool", G_CALLBACK(onToolTrim), state);
  addMenuItem(viewMenu, "Text Tool", G_CALLBACK(onToolText), state);
  addMenuItem(viewMenu, "Keyer Tool", G_CALLBACK(onToolKeyer), state);
  addContextMenuSeparator(viewMenu);
  addMenuItem(viewMenu, "Zoom to Fit", G_CALLBACK(onZoomToFit), state);
  addMenuItem(viewMenu, "Frame Backward", G_CALLBACK(onFrameBackward), state);
  addMenuItem(viewMenu, "Frame Forward", G_CALLBACK(onFrameForward), state);
  addMenuItem(viewMenu, "Toggle Loop Playback", G_CALLBACK(onToggleLoopPlayback), state);
  addContextMenuSeparator(viewMenu);
  addMenuItem(viewMenu, "Playback Full Quality", G_CALLBACK(onPlaybackQualityFull), state);
  addMenuItem(viewMenu, "Playback Proxy", G_CALLBACK(onPlaybackQualityProxy), state);
  addContextMenuSeparator(viewMenu);
  addMenuItem(viewMenu, "Toggle Snapping", G_CALLBACK(onToggleSnapping), state);
  addMenuItem(viewMenu, "Toggle Skimming", G_CALLBACK(onToggleSkimming), state);
  addMenuItem(viewMenu, "Toggle Audio Skimming", G_CALLBACK(onToggleAudioSkimming), state);
  addMenuItem(viewMenu, "Toggle Magnetic Timeline", G_CALLBACK(onToggleMagneticTimeline), state);
  addMenuItem(viewMenu, "Toggle Track Lanes", G_CALLBACK(onToggleTrackLanes), state);
  addContextMenuSeparator(viewMenu);
  addMenuItem(viewMenu, "Toggle Safe Area", G_CALLBACK(onToggleSafeArea), state);
  addMenuItem(viewMenu, "Toggle Center Guides", G_CALLBACK(onToggleCenterGuides), state);
  addMenuItem(viewMenu, "Toggle Grid Guides", G_CALLBACK(onToggleGridGuides), state);
  addContextMenuSeparator(viewMenu);
  addMenuItem(viewMenu, "Scope Waveform", G_CALLBACK(onScopeWaveform), state);
  addMenuItem(viewMenu, "Scope RGB Parade", G_CALLBACK(onScopeRgbParade), state);
  addMenuItem(viewMenu, "Scope Vectorscope", G_CALLBACK(onScopeVectorscope), state);
  addMenuItem(viewMenu, "Scope Histogram", G_CALLBACK(onScopeHistogram), state);
  addMenuItem(viewMenu, "Scope Luma", G_CALLBACK(onScopeLuma), state);

  auto *windowMenu = makeMenu(menuBar, "Window");
  addMenuItem(windowMenu, "Toggle Fullscreen", G_CALLBACK(onToggleFullscreen), state);

  auto *helpMenu = makeMenu(menuBar, "Help");
  addMenuItem(helpMenu, "GPL License", G_CALLBACK(onLicense), state);

  return menuBar;
}

GtkWidget *buildToolbar(AppState *state) {
  auto *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_set_margin_start(bar, 6);
  gtk_widget_set_margin_end(bar, 6);
  gtk_widget_set_margin_top(bar, 4);
  gtk_widget_set_margin_bottom(bar, 4);

  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("plus", "New", "New Project", G_CALLBACK(onNewProject), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("folder-open", "Open", "Open Project", G_CALLBACK(onOpenProject), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("floppy-disk", "Save", "Save Project", G_CALLBACK(onSaveProject), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("file-import", "Import", "Import Media...", G_CALLBACK(onImportMedia), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("plus", "Append", "Add Media to Timeline...", G_CALLBACK(onAddMedia), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("film", "Share", "Share...", G_CALLBACK(onExport), state), FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 8);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("film", "Select", "Select Tool", G_CALLBACK(onToolSelect), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("scissors", "Blade", "Blade Tool", G_CALLBACK(onToolBlade), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("compress", "Trim", "Trim Tool", G_CALLBACK(onToolTrim), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("font", "Text", "Add Text Title", G_CALLBACK(onAddTextTitle), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("key", "Keyer", "Chroma Key Tool", G_CALLBACK(onToolKeyer), state), FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 8);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("plus", "Append", "Append to Timeline", G_CALLBACK(onAddMediaToTimeline), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("plus", "V+", "Add Video Timeline", G_CALLBACK(onAddVideoTimeline), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("plus", "A+", "Add Audio Timeline", G_CALLBACK(onAddAudioTimeline), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("trash", "Track-", "Remove Timeline", G_CALLBACK(onRemoveSelectedTimeline), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("compress", "Up", "Move Timeline Up", G_CALLBACK(onMoveSelectedTimelineUp), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("expand", "Down", "Move Timeline Down", G_CALLBACK(onMoveSelectedTimelineDown), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("scissors", "Blade", "Blade", G_CALLBACK(onBladeSelected), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("film", "Duplicate", "Duplicate", G_CALLBACK(onDuplicateSelected), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("compress", "Gap", "Replace with Gap", G_CALLBACK(onReplaceWithGap), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("trash", "Delete", "Delete", G_CALLBACK(onDeleteSelected), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("compress", "Ripple", "Ripple Delete", G_CALLBACK(onRippleDeleteSelected), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("compress", "Left", "Move Clip Left", G_CALLBACK(onMoveClipLeft), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("expand", "Right", "Move Clip Right", G_CALLBACK(onMoveClipRight), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("compress", "ClipUp", "Move Clip to Timeline Above", G_CALLBACK(onMoveSelectedClipToTimelineUp), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("expand", "ClipDn", "Move Clip to Timeline Below", G_CALLBACK(onMoveSelectedClipToTimelineDown), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("compress", "Small", "Scale Clip Smaller", G_CALLBACK(onScaleClipDown), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("expand", "Big", "Scale Clip Larger", G_CALLBACK(onScaleClipUp), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("key", "KeyF", "Add Transform Keyframe", G_CALLBACK(onAddTransformKeyframe), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("film", "Color", "Apply Color Correction", G_CALLBACK(onApplyColorCorrection), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("key", "Chroma", "Apply Chroma Key", G_CALLBACK(onApplyChromaKey), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("compress", "Slow", "Retime: Half Speed", G_CALLBACK(onHalfSpeed), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("expand", "Fast", "Retime: Double Speed", G_CALLBACK(onDoubleSpeed), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("font", "CC", "Auto Subtitle Draft", G_CALLBACK(onAutoSubtitleDraft), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("expand", "Full", "Toggle Fullscreen", G_CALLBACK(onToggleFullscreen), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("expand", "Fit", "Zoom to Fit", G_CALLBACK(onZoomToFit), state), FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 8);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("backward-step", "PrevF", "Frame Backward", G_CALLBACK(onFrameBackward), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("forward-step", "NextF", "Frame Forward", G_CALLBACK(onFrameForward), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("backward", "Prev", "Previous Edit", G_CALLBACK(onPreviousEdit), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("forward", "Next", "Next Edit", G_CALLBACK(onNextEdit), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("bookmark", "Mark", "Add Marker", G_CALLBACK(onAddMarker), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("bookmark", "Chap", "Add Chapter", G_CALLBACK(onAddChapter), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("magnet", "Snap", "Toggle Snapping", G_CALLBACK(onToggleSnapping), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("eye", "Skim", "Toggle Skimming", G_CALLBACK(onToggleSkimming), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("repeat", "Loop", "Toggle Loop Playback", G_CALLBACK(onToggleLoopPlayback), state), FALSE, FALSE, 0);

  gtk_box_pack_end(GTK_BOX(bar), state->projectLabel, FALSE, FALSE, 0);
  return bar;
}

GtkWidget *buildLibrary(AppState *state) {
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_size_request(box, 260, -1);
  gtk_container_set_border_width(GTK_CONTAINER(box), 6);

  auto *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_pack_start(GTK_BOX(header), makeSectionTitle("Library"), TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(header),
                   makeIconButton("plus", "Add", "Add Media Directly To Timeline", G_CALLBACK(onAddMedia), state),
                   FALSE,
                   FALSE,
                   0);
  gtk_box_pack_end(GTK_BOX(header),
                   makeIconButton("file-import", "Import", "Import Media", G_CALLBACK(onImportMedia), state),
                   FALSE,
                   FALSE,
                   0);
  gtk_box_pack_start(GTK_BOX(box), header, FALSE, FALSE, 0);

  auto *notebook = gtk_notebook_new();

  state->mediaList = gtk_list_box_new();
  gtk_widget_add_events(state->mediaList, GDK_BUTTON_PRESS_MASK);
  g_signal_connect(state->mediaList, "row-selected", G_CALLBACK(onMediaSelected), state);
  g_signal_connect(state->mediaList, "button-press-event", G_CALLBACK(onMediaListButtonPress), state);
  gtk_drag_dest_set(state->mediaList, GTK_DEST_DEFAULT_ALL, kMediaDragTargets, 2, GDK_ACTION_COPY);
  g_signal_connect(state->mediaList, "drag-data-received", G_CALLBACK(onLibraryDragDataReceived), state);
  auto *mediaScroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_container_add(GTK_CONTAINER(mediaScroll), state->mediaList);
  gtk_notebook_append_page(GTK_NOTEBOOK(notebook), mediaScroll, gtk_label_new("Media"));

  state->effectsList = gtk_list_box_new();
  g_signal_connect(state->effectsList, "row-selected", G_CALLBACK(onEffectSelected), state);
  g_signal_connect(state->effectsList, "row-activated", G_CALLBACK(onEffectActivated), state);
  auto *effectsScroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_container_add(GTK_CONTAINER(effectsScroll), state->effectsList);
  gtk_notebook_append_page(GTK_NOTEBOOK(notebook), effectsScroll, gtk_label_new("Effects"));

  state->timelineIndexList = gtk_list_box_new();
  g_signal_connect(state->timelineIndexList, "row-activated", G_CALLBACK(onTimelineIndexActivated), state);
  auto *indexScroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_container_add(GTK_CONTAINER(indexScroll), state->timelineIndexList);
  gtk_notebook_append_page(GTK_NOTEBOOK(notebook), indexScroll, gtk_label_new("Index"));

  gtk_box_pack_start(GTK_BOX(box), notebook, TRUE, TRUE, 0);
  return box;
}

GtkWidget *buildViewer(AppState *state) {
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
  gtk_container_set_border_width(GTK_CONTAINER(box), 6);
  gtk_box_pack_start(GTK_BOX(box), makeSectionTitle("Viewer"), FALSE, FALSE, 0);

  state->videoHost = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_set_size_request(state->videoHost, 560, 300);
  gtk_style_context_add_class(gtk_widget_get_style_context(state->videoHost), "viewer");
  gtk_box_pack_start(GTK_BOX(box), state->videoHost, TRUE, TRUE, 0);

  auto *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_set_halign(controls, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(controls), makeIconButton("backward", "Prev", "Previous Edit", G_CALLBACK(onPreviousEdit), state, kTransportIconSize), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(controls), makeIconButton("backward-step", "-1", "Frame Backward", G_CALLBACK(onFrameBackward), state, kTransportIconSize), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(controls), makeIconButton("stop", "Stop", "Stop Preview", G_CALLBACK(onStop), state, kTransportIconSize), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(controls), makeIconButton("pause", "Pause", "Pause Preview", G_CALLBACK(onPause), state, kTransportIconSize), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(controls), makeIconButton("play", "Play", "Play Preview", G_CALLBACK(onPlay), state, kTransportIconSize), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(controls), makeIconButton("forward-step", "+1", "Frame Forward", G_CALLBACK(onFrameForward), state, kTransportIconSize), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(controls), makeIconButton("forward", "Next", "Next Edit", G_CALLBACK(onNextEdit), state, kTransportIconSize), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(controls), makeIconButton("repeat", "Loop", "Toggle Loop Playback", G_CALLBACK(onToggleLoopPlayback), state, kTransportIconSize), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(controls), makeIconButton("expand", "Full", "Toggle Fullscreen", G_CALLBACK(onToggleFullscreen), state, kTransportIconSize), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(box), controls, FALSE, FALSE, 0);
  return box;
}

GtkWidget *buildInspector(AppState *state) {
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_size_request(box, 285, -1);
  gtk_container_set_border_width(GTK_CONTAINER(box), 6);
  gtk_box_pack_start(GTK_BOX(box), makeSectionTitle("Inspector"), FALSE, FALSE, 0);

  state->inspectorText = gtk_label_new("");
  gtk_label_set_xalign(GTK_LABEL(state->inspectorText), 0.0F);
  gtk_label_set_yalign(GTK_LABEL(state->inspectorText), 0.0F);
  gtk_label_set_line_wrap(GTK_LABEL(state->inspectorText), TRUE);
  gtk_label_set_line_wrap_mode(GTK_LABEL(state->inspectorText), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_max_width_chars(GTK_LABEL(state->inspectorText), 36);
  gtk_label_set_selectable(GTK_LABEL(state->inspectorText), TRUE);
  auto *scroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_container_add(GTK_CONTAINER(scroll), state->inspectorText);
  gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);

  return box;
}

GtkWidget *buildTimeline(AppState *state) {
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_container_set_border_width(GTK_CONTAINER(box), 6);
  gtk_box_pack_start(GTK_BOX(box), makeSectionTitle("Timeline"), FALSE, FALSE, 0);

  state->timelineArea = gtk_drawing_area_new();
  gtk_widget_set_name(state->timelineArea, "timeline-canvas");
  gtk_widget_set_size_request(state->timelineArea, -1, 330);
  gtk_widget_add_events(state->timelineArea,
                        GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
                            GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK);
  g_signal_connect(state->timelineArea, "draw", G_CALLBACK(drawTimeline), state);
  g_signal_connect(state->timelineArea, "button-press-event", G_CALLBACK(onTimelineButtonPress), state);
  g_signal_connect(state->timelineArea, "motion-notify-event", G_CALLBACK(onTimelineMotion), state);
  g_signal_connect(state->timelineArea, "button-release-event", G_CALLBACK(onTimelineButtonRelease), state);
  g_signal_connect(state->timelineArea, "scroll-event", G_CALLBACK(onTimelineScroll), state);
  gtk_drag_dest_set(state->timelineArea, GTK_DEST_DEFAULT_ALL, kMediaDragTargets, 2, GDK_ACTION_COPY);
  g_signal_connect(state->timelineArea, "drag-data-received", G_CALLBACK(onTimelineDragDataReceived), state);
  gtk_box_pack_start(GTK_BOX(box), state->timelineArea, TRUE, TRUE, 0);
  return box;
}

gboolean onKeyPress(GtkWidget *, GdkEventKey *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const bool ctrl = (event->state & GDK_CONTROL_MASK) != 0;
  const bool shift = (event->state & GDK_SHIFT_MASK) != 0;
  const bool alt = (event->state & GDK_MOD1_MASK) != 0;

  if (ctrl && event->keyval == GDK_KEY_s) {
    onSaveProject(nullptr, state);
    return TRUE;
  }
  if (ctrl && event->keyval == GDK_KEY_i) {
    onImportMedia(nullptr, state);
    return TRUE;
  }
  if (ctrl && event->keyval == GDK_KEY_e) {
    onExport(nullptr, state);
    return TRUE;
  }
  if (ctrl && event->keyval == GDK_KEY_z) {
    onUndo(nullptr, state);
    return TRUE;
  }
  if (ctrl && (event->keyval == GDK_KEY_y || event->keyval == GDK_KEY_Z)) {
    onRedo(nullptr, state);
    return TRUE;
  }
  if (ctrl && event->keyval == GDK_KEY_b) {
    onBladeSelected(nullptr, state);
    return TRUE;
  }
  if (ctrl && (event->keyval == GDK_KEY_d || event->keyval == GDK_KEY_D)) {
    onDuplicateSelected(nullptr, state);
    return TRUE;
  }
  if (ctrl && (event->keyval == GDK_KEY_k || event->keyval == GDK_KEY_K)) {
    onAddTransformKeyframe(nullptr, state);
    return TRUE;
  }
  if (ctrl && (event->keyval == GDK_KEY_r || event->keyval == GDK_KEY_R)) {
    onToggleReverse(nullptr, state);
    return TRUE;
  }
  if (ctrl && event->keyval == GDK_KEY_comma) {
    onHalfSpeed(nullptr, state);
    return TRUE;
  }
  if (ctrl && event->keyval == GDK_KEY_period) {
    onDoubleSpeed(nullptr, state);
    return TRUE;
  }
  if (alt && event->keyval == GDK_KEY_Left) {
    onMoveClipLeft(nullptr, state);
    return TRUE;
  }
  if (alt && event->keyval == GDK_KEY_Right) {
    onMoveClipRight(nullptr, state);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_space) {
    if (state->timelinePlaying) {
      onPause(nullptr, state);
    } else {
      onPlay(nullptr, state);
    }
    return TRUE;
  }
  if (event->keyval == GDK_KEY_F11) {
    onToggleFullscreen(nullptr, state);
    return TRUE;
  }
  if (shift && (event->keyval == GDK_KEY_Z || event->keyval == GDK_KEY_z)) {
    onZoomToFit(nullptr, state);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_A || event->keyval == GDK_KEY_a) {
    selectTool(state, ToolMode::Select);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_B || event->keyval == GDK_KEY_b) {
    selectTool(state, ToolMode::Blade);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_T || event->keyval == GDK_KEY_t) {
    if (shift) {
      onAddTextTitle(nullptr, state);
    } else {
      selectTool(state, ToolMode::Trim);
    }
    return TRUE;
  }
  if (event->keyval == GDK_KEY_bracketleft) {
    onTrimStartLater(nullptr, state);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_braceleft) {
    onTrimStartEarlier(nullptr, state);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_bracketright) {
    onTrimEndShorter(nullptr, state);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_braceright) {
    onTrimEndLonger(nullptr, state);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_minus || event->keyval == GDK_KEY_KP_Subtract) {
    onScaleClipDown(nullptr, state);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_plus || event->keyval == GDK_KEY_equal || event->keyval == GDK_KEY_KP_Add) {
    onScaleClipUp(nullptr, state);
    return TRUE;
  }
  if (shift && event->keyval == GDK_KEY_Delete) {
    onRippleDeleteSelected(nullptr, state);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_Delete || event->keyval == GDK_KEY_BackSpace) {
    onDeleteSelected(nullptr, state);
    return TRUE;
  }
  return FALSE;
}

gboolean onBusMessage(GstBus *, GstMessage *message, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  switch (GST_MESSAGE_TYPE(message)) {
  case GST_MESSAGE_ERROR: {
    GError *error = nullptr;
    gchar *debug = nullptr;
    gst_message_parse_error(message, &error, &debug);
    std::string text = "Preview error";
    if (error != nullptr) {
      text += ": ";
      text += error->message;
      g_error_free(error);
    }
    if (debug != nullptr && std::string(debug).find("not-linked") != std::string::npos) {
      text += " (stream link failed)";
    }
    if (!state->loadedPreviewPath.empty()) {
      text += " [";
      text += state->loadedPreviewPath.filename().string();
      text += "]";
    }
    g_free(debug);
    if (state->timelineTimerId != 0) {
      g_source_remove(state->timelineTimerId);
      state->timelineTimerId = 0;
    }
    state->timelinePlaying = false;
    state->loadedTimelineClip.clear();
    state->pendingPreviewSeek = false;
    state->pendingPreviewSeekNs = 0;
    if (state->playbin != nullptr) {
      gst_element_set_state(state->playbin, GST_STATE_READY);
    }
    setPreviewError(state, text);
    refreshTimeline(state);
    break;
  }
  case GST_MESSAGE_ASYNC_DONE:
    applyPendingPreviewSeek(state);
    break;
  case GST_MESSAGE_EOS:
    if (state->timelinePlaying) {
      const auto *loadedClip = state->loadedTimelineClip.valid()
                                   ? state->session.project().timeline().findClip(state->loadedTimelineClip.trackId,
                                                                                  state->loadedTimelineClip.clipId)
                                   : nullptr;
      if (loadedClip != nullptr) {
        state->playheadFrame = loadedClip->start.frame() + loadedClip->duration.frames();
      }
      if (loadTimelineClipAtPlayhead(state, true, true)) {
        setStatus(state, "Timeline playing");
        refreshAll(state);
        break;
      }
      state->timelinePlaying = false;
      if (state->timelineTimerId != 0) {
        g_source_remove(state->timelineTimerId);
        state->timelineTimerId = 0;
      }
      state->loadedTimelineClip.clear();
    }
    gst_element_set_state(state->playbin, GST_STATE_READY);
    setStatus(state, "Preview finished");
    refreshTimeline(state);
    break;
  default:
    break;
  }
  return TRUE;
}

GstElement *makeFirstAvailableElement(const std::vector<const char *> &factoryNames) {
  for (const char *factoryName : factoryNames) {
    auto *element = gst_element_factory_make(factoryName, nullptr);
    if (element != nullptr) {
      return element;
    }
  }
  return nullptr;
}

GstElement *makePreviewVideoSink(AppState *state) {
  for (const char *factoryName : {"gtksink", "gtkglsink"}) {
    auto *sink = gst_element_factory_make(factoryName, nullptr);
    if (sink == nullptr) {
      continue;
    }

    GtkWidget *widget = nullptr;
    g_object_get(sink, "widget", &widget, nullptr);
    if (widget != nullptr) {
      state->videoWidget = widget;

      auto *bin = gst_bin_new("preview-video-sink-bin");
      auto *queue = gst_element_factory_make("queue", nullptr);
      auto *convert = gst_element_factory_make("videoconvert", nullptr);
      auto *scale = gst_element_factory_make("videoscale", nullptr);
      if (bin != nullptr && queue != nullptr && convert != nullptr && scale != nullptr) {
        gst_bin_add_many(GST_BIN(bin), queue, convert, scale, sink, nullptr);
        if (gst_element_link_many(queue, convert, scale, sink, nullptr)) {
          GstPad *queueSinkPad = gst_element_get_static_pad(queue, "sink");
          GstPad *ghostPad = gst_ghost_pad_new("sink", queueSinkPad);
          gst_object_unref(queueSinkPad);
          gst_element_add_pad(bin, ghostPad);
          return bin;
        }
      }

      if (bin != nullptr) {
        gst_object_unref(bin);
      } else {
        gst_object_unref(sink);
      }
      state->videoWidget = nullptr;
      continue;
    }

    gst_object_unref(sink);
  }

  state->videoWidget = gtk_label_new("GTK video sink is unavailable");
  auto *fallback = gst_element_factory_make("fakesink", nullptr);
  if (fallback != nullptr) {
    g_object_set(fallback, "sync", FALSE, "async", FALSE, nullptr);
  }
  return fallback;
}

GstElement *makePreviewAudioSink() {
  auto *sink = makeFirstAvailableElement({"autoaudiosink", "pipewiresink", "pulsesink", "alsasink"});
  auto *bin = gst_bin_new("preview-audio-sink-bin");
  auto *queue = gst_element_factory_make("queue", nullptr);
  auto *convert = gst_element_factory_make("audioconvert", nullptr);
  auto *resample = gst_element_factory_make("audioresample", nullptr);
  bool addedToBin = false;
  if (bin != nullptr && queue != nullptr && convert != nullptr && resample != nullptr && sink != nullptr) {
    gst_bin_add_many(GST_BIN(bin), queue, convert, resample, sink, nullptr);
    addedToBin = true;
    if (gst_element_link_many(queue, convert, resample, sink, nullptr)) {
      GstPad *queueSinkPad = gst_element_get_static_pad(queue, "sink");
      GstPad *ghostPad = gst_ghost_pad_new("sink", queueSinkPad);
      gst_object_unref(queueSinkPad);
      gst_element_add_pad(bin, ghostPad);
      return bin;
    }
  }

  if (bin != nullptr) {
    gst_object_unref(bin);
  }
  if (!addedToBin) {
    if (queue != nullptr) {
      gst_object_unref(queue);
    }
    if (convert != nullptr) {
      gst_object_unref(convert);
    }
    if (resample != nullptr) {
      gst_object_unref(resample);
    }
    if (sink != nullptr) {
      gst_object_unref(sink);
    }
  }

  auto *fallback = gst_element_factory_make("fakesink", nullptr);
  if (fallback != nullptr) {
    g_object_set(fallback, "sync", FALSE, "async", FALSE, nullptr);
  }
  return fallback;
}

void setBooleanPropertyIfAvailable(GstElement *element, const char *name, gboolean value) {
  if (element == nullptr || g_object_class_find_property(G_OBJECT_GET_CLASS(element), name) == nullptr) {
    return;
  }
  g_object_set(element, name, value, nullptr);
}

void setUintPropertyIfAvailable(GstElement *element, const char *name, guint value) {
  if (element == nullptr || g_object_class_find_property(G_OBJECT_GET_CLASS(element), name) == nullptr) {
    return;
  }
  g_object_set(element, name, value, nullptr);
}

void setupPlayback(AppState *state) {
  state->playbin = makeFirstAvailableElement({"playbin", "playbin3"});
  auto *videoSink = makePreviewVideoSink(state);
  auto *audioSink = makePreviewAudioSink();

  if (state->playbin != nullptr) {
    setUintPropertyIfAvailable(state->playbin, "flags", kPreviewPlayFlags);
    setBooleanPropertyIfAvailable(state->playbin, "instant-uri", TRUE);
    setBooleanPropertyIfAvailable(state->playbin, "force-aspect-ratio", TRUE);
    setBooleanPropertyIfAvailable(state->playbin, "message-forward", TRUE);
    setBooleanPropertyIfAvailable(state->playbin, "mute", FALSE);
    if (videoSink != nullptr) {
      g_object_set(state->playbin, "video-sink", videoSink, nullptr);
    }
    if (audioSink != nullptr) {
      g_object_set(state->playbin, "audio-sink", audioSink, nullptr);
    }
  }

  if (state->videoWidget == nullptr) {
    state->videoWidget = gtk_label_new("GStreamer playback is unavailable");
  }
  gtk_container_add(GTK_CONTAINER(state->videoHost), state->videoWidget);
  state->imagePreviewWidget = gtk_image_new();
  gtk_widget_set_halign(state->imagePreviewWidget, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(state->imagePreviewWidget, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand(state->imagePreviewWidget, TRUE);
  gtk_widget_set_vexpand(state->imagePreviewWidget, TRUE);
  gtk_container_add(GTK_CONTAINER(state->videoHost), state->imagePreviewWidget);
  gtk_widget_hide(state->imagePreviewWidget);

  state->textPreviewWidget = gtk_label_new("");
  gtk_label_set_xalign(GTK_LABEL(state->textPreviewWidget), 0.5F);
  gtk_label_set_yalign(GTK_LABEL(state->textPreviewWidget), 0.5F);
  gtk_label_set_line_wrap(GTK_LABEL(state->textPreviewWidget), TRUE);
  gtk_label_set_justify(GTK_LABEL(state->textPreviewWidget), GTK_JUSTIFY_CENTER);
  gtk_widget_set_halign(state->textPreviewWidget, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(state->textPreviewWidget, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand(state->textPreviewWidget, TRUE);
  gtk_widget_set_vexpand(state->textPreviewWidget, TRUE);
  gtk_container_add(GTK_CONTAINER(state->videoHost), state->textPreviewWidget);
  gtk_widget_hide(state->textPreviewWidget);

  if (state->playbin != nullptr) {
    GstBus *bus = gst_element_get_bus(state->playbin);
    gst_bus_add_watch(bus, onBusMessage, state);
    gst_object_unref(bus);
  }
}

void releasePlayback(AppState *state) {
  if (state->playbin != nullptr) {
    gst_element_set_state(state->playbin, GST_STATE_NULL);
    gst_object_unref(state->playbin);
    state->playbin = nullptr;
  }
}

void releaseTimelineThumbnails(AppState *state) {
  for (auto &[key, pixbuf] : state->timelineThumbnails) {
    (void)key;
    if (pixbuf != nullptr) {
      g_object_unref(pixbuf);
    }
  }
  state->timelineThumbnails.clear();
  state->timelineThumbnailFailures.clear();

  for (auto &[key, pixbuf] : state->timelineWaveforms) {
    (void)key;
    if (pixbuf != nullptr) {
      g_object_unref(pixbuf);
    }
  }
  state->timelineWaveforms.clear();
  state->timelineWaveformFailures.clear();
}

void onDestroy(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  stopTimelinePlayback(state, false);
  if (state->autosaveTimerId != 0) {
    g_source_remove(state->autosaveTimerId);
    state->autosaveTimerId = 0;
  }
  releasePlayback(state);
  releaseTimelineThumbnails(state);
  gtk_main_quit();
}

gboolean onWindowState(GtkWidget *, GdkEventWindowState *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if ((event->changed_mask & GDK_WINDOW_STATE_FULLSCREEN) != 0) {
    state->fullscreen = (event->new_window_state & GDK_WINDOW_STATE_FULLSCREEN) != 0;
  }
  return FALSE;
}

void applyCss() {
  const char *css = R"CSS(
    * {
      font-size: 11px;
    }
    button {
      border-radius: 3px;
      padding: 2px 4px;
      min-height: 18px;
      min-width: 18px;
    }
    notebook tab {
      padding: 4px 7px;
    }
    .section-title {
      font-weight: 700;
      font-size: 11px;
    }
  )CSS";

  auto *provider = gtk_css_provider_new();
  gtk_css_provider_load_from_data(provider, css, -1, nullptr);
  gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                            GTK_STYLE_PROVIDER(provider),
                                            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref(provider);
}

GtkWidget *buildWindow(AppState *state) {
  state->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(state->window), "Tune Video Editor");
  gtk_window_set_default_size(GTK_WINDOW(state->window), 1280, 760);
  g_signal_connect(state->window, "destroy", G_CALLBACK(onDestroy), state);
  g_signal_connect(state->window, "window-state-event", G_CALLBACK(onWindowState), state);
  g_signal_connect(state->window, "key-press-event", G_CALLBACK(onKeyPress), state);

  auto *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_container_add(GTK_CONTAINER(state->window), root);

  state->projectLabel = gtk_label_new("Project: Unsaved Project");
  gtk_label_set_xalign(GTK_LABEL(state->projectLabel), 1.0F);
  gtk_label_set_ellipsize(GTK_LABEL(state->projectLabel), PANGO_ELLIPSIZE_MIDDLE);
  gtk_label_set_single_line_mode(GTK_LABEL(state->projectLabel), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(state->projectLabel), 42);
  gtk_widget_set_tooltip_text(state->projectLabel, "Project: Unsaved Project");

  gtk_box_pack_start(GTK_BOX(root), buildMenuBar(state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(root), buildToolbar(state), FALSE, FALSE, 0);

  auto *mainPaned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
  auto *topPaned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
  auto *rightPaned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);

  gtk_paned_pack1(GTK_PANED(topPaned), buildLibrary(state), FALSE, TRUE);
  gtk_paned_pack2(GTK_PANED(topPaned), rightPaned, TRUE, TRUE);
  gtk_paned_pack1(GTK_PANED(rightPaned), buildViewer(state), TRUE, TRUE);
  gtk_paned_pack2(GTK_PANED(rightPaned), buildInspector(state), FALSE, TRUE);
  gtk_paned_pack1(GTK_PANED(mainPaned), topPaned, TRUE, TRUE);
  gtk_paned_pack2(GTK_PANED(mainPaned), buildTimeline(state), FALSE, TRUE);

  gtk_paned_set_position(GTK_PANED(topPaned), 300);
  gtk_paned_set_position(GTK_PANED(rightPaned), 720);
  gtk_paned_set_position(GTK_PANED(mainPaned), 395);
  gtk_box_pack_start(GTK_BOX(root), mainPaned, TRUE, TRUE, 0);

  auto *statusBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_set_margin_start(statusBar, 6);
  gtk_widget_set_margin_end(statusBar, 6);
  gtk_widget_set_margin_top(statusBar, 3);
  gtk_widget_set_margin_bottom(statusBar, 3);
  state->statusLabel = gtk_label_new("Ready. GPL-3.0-or-later. Developed by Tunnelbiz Studio Sdn Bhd.");
  gtk_label_set_xalign(GTK_LABEL(state->statusLabel), 0.0F);
  gtk_label_set_ellipsize(GTK_LABEL(state->statusLabel), PANGO_ELLIPSIZE_END);
  gtk_label_set_single_line_mode(GTK_LABEL(state->statusLabel), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(state->statusLabel), 80);
  gtk_widget_set_hexpand(state->statusLabel, TRUE);
  gtk_box_pack_start(GTK_BOX(statusBar), state->statusLabel, TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(statusBar),
                   gtk_label_new("Shortcuts: A Select, B Blade, Ctrl+D Duplicate, Alt+Left/Right Move, [ ] Trim, -/+ Scale"),
                   FALSE,
                   FALSE,
                   0);
  gtk_box_pack_start(GTK_BOX(root), statusBar, FALSE, FALSE, 0);

  return state->window;
}

gboolean quitSmokeTest(gpointer) {
  gtk_main_quit();
  return G_SOURCE_REMOVE;
}

} // namespace

int main(int argc, char **argv) {
  bool smokeExit = false;
  for (int index = 1; index < argc; ++index) {
    if (std::string(argv[index]) == "--smoke-exit") {
      smokeExit = true;
    }
  }

  gst_init(&argc, &argv);
  gtk_init(&argc, &argv);
  applyCss();

  AppState state;
  state.session.newProject({.name = "Untitled"});
  auto *window = buildWindow(&state);
  setupPlayback(&state);
  rebuildEffectsList(&state);
  rebuildMediaList(&state);
  resetEditHistory(&state, "Initial project");
  state.autosaveTimerId = g_timeout_add_seconds(10, onAutosaveTick, &state);
  refreshAll(&state);
  gtk_widget_show_all(window);
  if (std::filesystem::exists(autosavePath())) {
    setStatus(&state, "Crash recovery file available from File > Open Crash Recovery");
  }

  if (smokeExit) {
    g_timeout_add(250, quitSmokeTest, nullptr);
  }

  gtk_main();
  if (state.autosaveTimerId != 0) {
    g_source_remove(state.autosaveTimerId);
    state.autosaveTimerId = 0;
  }
  releasePlayback(&state);
  releaseTimelineThumbnails(&state);
  return 0;
}
