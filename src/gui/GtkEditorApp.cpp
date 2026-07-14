#include "editor/EditingSession.hpp"
#include "effects/EffectCatalog.hpp"
#include "export/ExportEngine.hpp"
#include "export/ExportPreset.hpp"
#include "media/MediaTypes.hpp"

#include <gio/gio.h>
#include <gst/gst.h>
#include <gst/pbutils/pbutils.h>
#include <gtk/gtk.h>

#include <algorithm>
#include <array>
#include <ctime>
#include <cmath>
#include <cstdlib>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <initializer_list>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

constexpr int kDefaultClipFrames = 180;
constexpr int kTimelineRulerHeight = 22;
constexpr int kTimelineLabelWidth = 102;
constexpr int kTimelineTrackHeight = 72;
constexpr int kTimelineTrackHeightMin = 48;
constexpr int kTimelineTrackHeightMax = 180;
constexpr int kTimelineTrackHeightStep = 10;
constexpr int kTimelineThumbnailWidth = 82;
constexpr int kLibraryMinWidth = 190;
constexpr int kViewerMinWidth = 160;
constexpr int kViewerMinHeight = 90;
constexpr int kInspectorMinWidth = 240;
constexpr int kTopPaneMinHeight = 132;
constexpr int kTimelineMinHeight = 150;
constexpr int kEditorScrollbarSize = 12;
constexpr double kViewerZoomMinPercent = 10.0;
constexpr double kViewerZoomMaxPercent = 100.0;
constexpr double kAudioGainMinDb = -60.0;
constexpr double kAudioGainMaxDb = 12.0;
constexpr const char *kAudioVolumeKeyframeProperty = "audio.volume";
constexpr guint32 kAudioKeyframeDoubleClickWindowMs = 2000;
constexpr int kToolbarIconSize = 13;
constexpr int kTransportIconSize = 12;
constexpr int kTimelineEdgeHitPx = 7;
constexpr guint kTimelinePlaybackTickMs = 33;
constexpr guint kPreviewPlayFlags = 0x00000001U | 0x00000002U | 0x00000010U | 0x00000200U |
                                    0x00000400U | 0x00001000U;

#ifndef TUNE_SOURCE_DIR
#define TUNE_SOURCE_DIR "."
#endif
#ifndef TUNE_DATA_DIR
#define TUNE_DATA_DIR "."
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
  VolumeKeyframe,
  VolumeCurveHandle,
  Range,
  Playhead,
  TrackReorder,
  TrackResize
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
  std::string blendMode = "normal";
  tune::core::ClipColorCorrection colorCorrection;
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
  GtkWidget *mainPaned = nullptr;
  GtkWidget *topPaned = nullptr;
  GtkWidget *rightPaned = nullptr;
  GtkWidget *statusLabel = nullptr;
  GtkWidget *projectLabel = nullptr;
  GtkWidget *exportProgressButton = nullptr;
  GtkWidget *exportProgressArea = nullptr;
  GtkWidget *exportProgressPopover = nullptr;
  GtkWidget *exportProgressBar = nullptr;
  GtkWidget *exportProgressLabel = nullptr;
  GtkWidget *mediaList = nullptr;
  GtkWidget *effectsList = nullptr;
  GtkWidget *timelineIndexList = nullptr;
  GtkWidget *textStyleList = nullptr;
  GtkWidget *timelineArea = nullptr;
  GtkWidget *timelinePositionLabel = nullptr;
  GtkWidget *timelineHScrollbar = nullptr;
  GtkWidget *timelineVScrollbar = nullptr;
  GtkAdjustment *timelineHAdjustment = nullptr;
  GtkAdjustment *timelineVAdjustment = nullptr;
  GtkWidget *inspectorNotebook = nullptr;
  GtkWidget *videoInspectorPage = nullptr;
  GtkWidget *audioInspectorPage = nullptr;
  GtkWidget *textInspectorPage = nullptr;
  GtkWidget *infoInspectorPage = nullptr;
  GtkWidget *inspectorText = nullptr;
  GtkWidget *inspectorTextEditor = nullptr;
  GtkWidget *inspectorScaleSpin = nullptr;
  GtkWidget *inspectorPositionXSpin = nullptr;
  GtkWidget *inspectorPositionYSpin = nullptr;
  GtkWidget *inspectorRotationSpin = nullptr;
  GtkWidget *inspectorOpacitySpin = nullptr;
  GtkWidget *inspectorBlendModeCombo = nullptr;
  GtkWidget *inspectorCropLeftSpin = nullptr;
  GtkWidget *inspectorCropRightSpin = nullptr;
  GtkWidget *inspectorCropTopSpin = nullptr;
  GtkWidget *inspectorCropBottomSpin = nullptr;
  GtkWidget *colorInspectorPage = nullptr;
  GtkWidget *inspectorColorExposureSpin = nullptr;
  GtkWidget *inspectorColorContrastSpin = nullptr;
  GtkWidget *inspectorColorSaturationSpin = nullptr;
  GtkWidget *inspectorColorTemperatureSpin = nullptr;
  GtkWidget *inspectorColorTintSpin = nullptr;
  GtkWidget *inspectorColorHighlightsSpin = nullptr;
  GtkWidget *inspectorColorMidtonesSpin = nullptr;
  GtkWidget *inspectorColorShadowsSpin = nullptr;
  GtkWidget *inspectorSpeedSpin = nullptr;
  GtkWidget *inspectorReverseCheck = nullptr;
  GtkWidget *inspectorAudioGainSpin = nullptr;
  GtkWidget *inspectorAudioFadeInSpin = nullptr;
  GtkWidget *inspectorAudioFadeOutSpin = nullptr;
  GtkWidget *inspectorTextScaleSpin = nullptr;
  GtkWidget *inspectorTextPositionXSpin = nullptr;
  GtkWidget *inspectorTextPositionYSpin = nullptr;
  GtkWidget *inspectorTextOpacitySpin = nullptr;
  GtkWidget *inspectorTextFontCombo = nullptr;
  GtkWidget *inspectorTextColorButton = nullptr;
  GtkWidget *inspectorTextBorderCheck = nullptr;
  GtkWidget *inspectorTextBorderColorButton = nullptr;
  GtkWidget *inspectorTextBorderWidthSpin = nullptr;
  GtkWidget *inspectorTextAlphaSpin = nullptr;
  GtkWidget *inspectorTextLayoutCombo = nullptr;
  GtkWidget *videoHost = nullptr;
  GtkWidget *videoCanvas = nullptr;
  GtkWidget *videoWidget = nullptr;
  GtkWidget *imagePreviewWidget = nullptr;
  GtkWidget *textPreviewBox = nullptr;
  GtkWidget *textPreviewWidget = nullptr;
  GtkCssProvider *textPreviewCssProvider = nullptr;
  GtkWidget *viewerZoomSpin = nullptr;
  int imagePreviewScaledWidth = 0;
  int imagePreviewScaledHeight = 0;

  GstElement *playbin = nullptr;
  GstElement *previewVideoBox = nullptr;
  GstElement *previewRotate = nullptr;
  GstElement *previewBalance = nullptr;

  tune::editor::EditingSession session;
  std::filesystem::path currentProjectPath;
  std::vector<MediaItem> media;
  int selectedMedia = -1;
  bool mediaDragCandidate = false;
  int mediaDragIndex = -1;
  double mediaDragStartRootX = 0.0;
  double mediaDragStartRootY = 0.0;
  ClipSelection selectedClip;
  std::string selectedTrackId;
  std::string selectedEffectId = "video.transform";
  ToolMode tool = ToolMode::Select;
  bool modified = false;
  bool fullscreen = false;
  std::int64_t playheadFrame = 0;
  double timelineZoom = 1.0;
  double viewerZoomPercent = 100.0;
  int timelineTrackHeight = kTimelineTrackHeight;
  std::map<std::string, int> timelineTrackHeights;
  std::int64_t timelineViewStartFrame = 0;
  int timelineTrackOffset = 0;
  bool updatingTimelineScrollbars = false;
  bool timelinePlaying = false;
  guint timelineTimerId = 0;
  guint autosaveTimerId = 0;
  ClipSelection loadedTimelineClip;
  ClipSelection loadedTextClip;
  std::filesystem::path loadedPreviewPath;
  std::string lastPreviewError;
  std::set<std::string> proxyFailures;
  std::map<std::string, bool> mediaAudioPresence;
  std::map<std::string, GdkPixbuf *> timelineThumbnails;
  std::set<std::string> timelineThumbnailFailures;
  std::map<std::string, GdkPixbuf *> timelineWaveforms;
  std::set<std::string> timelineWaveformFailures;
  bool pendingPreviewSeek = false;
  gint64 pendingPreviewSeekNs = 0;
  bool updatingTextPreview = false;
  bool textPreviewDirty = false;
  bool textPreviewEditing = false;
  bool updatingInspector = false;
  bool inspectorTextDirty = false;
  guint textEditRefreshSourceId = 0;
  gint64 lastTextEditStatusUs = 0;
  bool updatingViewerZoom = false;
  bool updatingPanePositions = false;
  bool textPreviewDragCandidate = false;
  bool textPreviewDragging = false;
  bool textPreviewMoved = false;
  double textPreviewDragStartX = 0.0;
  double textPreviewDragStartY = 0.0;
  double textPreviewDragStartPositionX = 0.0;
  double textPreviewDragStartPositionY = 0.0;
  ClipSelection textPreviewDragClip;
  TimelineDragMode dragMode = TimelineDragMode::None;
  TimelineDragMode hoverTimelineMode = TimelineDragMode::None;
  ClipSelection dragClip;
  int dragKeyframeIndex = -1;
  int dragCurveHandleSide = 0;
  ClipSelection pendingAudioKeyframeClick;
  guint32 pendingAudioKeyframeClickTime = 0;
  std::int64_t pendingAudioKeyframeClickFrame = -1;
  ClipSelection hoverTimelineClip;
  std::string hoverTimelineTrackId;
  std::int64_t hoverTimelineFrame = -1;
  std::string dragTrackId;
  int dragTrackStartIndex = -1;
  int dragTrackTargetIndex = -1;
  int dragTrackStartHeight = kTimelineTrackHeight;
  double dragTrackStartY = 0.0;
  std::int64_t dragStartFrame = 0;
  std::int64_t dragAppliedDelta = 0;
  bool dragChanged = false;
  gint64 lastDragViewerSyncUs = 0;
  gint64 lastDragStatusUs = 0;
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
  GSubprocess *exportProcess = nullptr;
  GDataInputStream *exportProgressStream = nullptr;
  bool exportActive = false;
  double exportProgress = 0.0;
  double exportDurationSeconds = 0.0;
  std::filesystem::path exportOutputPath;
  std::string exportStatusText = "No background export";
};

double timelinePixelsPerFrame(const AppState *state, int width);
bool loadPreviewMedia(AppState *state, const std::filesystem::path &path);
void pauseTimelinePlayback(AppState *state);
void stopTimelinePlayback(AppState *state, bool resetPlayhead);
gboolean onTimelinePlaybackTick(gpointer userData);
void rebuildTimelineIndex(AppState *state);
void refreshProjectLabel(AppState *state);
void refreshInspector(AppState *state);
void syncViewerTextFromClip(AppState *state,
                            const ClipSelection &selection,
                            const tune::core::Clip &clip,
                            bool updateLayout);
void scheduleTextEditRefresh(AppState *state);
void setTextEditStatus(AppState *state, const std::string &message);
bool setSelectedTextStyle(AppState *state,
                          const std::string &fontFamily,
                          const std::string &color,
                          const std::string &borderColor,
                          double borderWidth,
                          double opacityPercent,
                          const std::string &layout,
                          const std::string &message);
void refreshTimeline(AppState *state);
void refreshTimelineDuringDrag(AppState *state);
void updateTimelinePositionLabel(AppState *state);
void refreshAll(AppState *state);
void updateTimelineScrollbars(AppState *state);
bool isTextTimelineClip(const tune::core::Clip &clip);
void setPreviewAudioGain(AppState *state, double gainDb);
double viewerZoomScale(const AppState *state);
void viewerPreviewSize(const AppState *state, int &width, int &height);
void refreshViewerVisualTransform(AppState *state);
void resizeLoadedImagePreview(AppState *state);
void onViewerZoomChanged(GtkSpinButton *spin, gpointer userData);
bool mediaHasAudioStream(const std::filesystem::path &path);
ClipSelection findAudioCompanion(const AppState *state,
                                 const std::string &mediaPath,
                                 tune::core::FrameTime start,
                                 tune::core::FrameDuration duration);
std::string activeTrackId(const AppState *state);
std::string trackTypeName(tune::core::TrackType type);
bool requireSelectedClip(AppState *state, const char *message);
bool ensureEffectOnSelected(AppState *state, const std::string &effectId, const std::string &label);
void onImportMedia(GtkWidget *, gpointer userData);
void onAddMediaToTimeline(GtkWidget *, gpointer userData);
void onTextPreviewBufferChanged(GtkTextBuffer *buffer, gpointer userData);
gboolean onTextPreviewFocusOut(GtkWidget *widget, GdkEventFocus *event, gpointer userData);
gboolean onTextPreviewButtonPress(GtkWidget *widget, GdkEventButton *event, gpointer userData);
gboolean onTextPreviewMotion(GtkWidget *widget, GdkEventMotion *event, gpointer userData);
gboolean onTextPreviewButtonRelease(GtkWidget *widget, GdkEventButton *event, gpointer userData);
gboolean onTextPreviewEnterNotify(GtkWidget *widget, GdkEventCrossing *event, gpointer userData);
void onTextPreviewRealize(GtkWidget *widget, gpointer userData);
void clearTextPreviewDrag(AppState *state);
void updateTextPreviewCursor(AppState *state);
void onViewerSizeAllocate(GtkWidget *widget, GdkRectangle *allocation, gpointer userData);
void onMainPanedSizeAllocate(GtkWidget *widget, GdkRectangle *allocation, gpointer userData);
void onTopPanedSizeAllocate(GtkWidget *widget, GdkRectangle *allocation, gpointer userData);
void onRightPanedSizeAllocate(GtkWidget *widget, GdkRectangle *allocation, gpointer userData);
void onInspectorSpinChanged(GtkSpinButton *spin, gpointer userData);
void onInspectorCheckToggled(GtkToggleButton *button, gpointer userData);
void onInspectorComboChanged(GtkComboBoxText *combo, gpointer userData);
void onInspectorTextStyleComboChanged(GtkComboBoxText *combo, gpointer userData);
void onInspectorTextColorSet(GtkColorButton *button, gpointer userData);
void onInspectorTextChanged(GtkTextBuffer *buffer, gpointer userData);
gboolean onInspectorTextFocusOut(GtkWidget *widget, GdkEventFocus *event, gpointer userData);
void onApplyDistort(GtkWidget *, gpointer userData);
void onResetColorGrade(GtkWidget *, gpointer userData);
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
void onMergeAudioBack(GtkWidget *, gpointer userData);
void onAddMarker(GtkWidget *, gpointer userData);
void onAddChapter(GtkWidget *, gpointer userData);
void onAddTransformKeyframe(GtkWidget *, gpointer userData);
void onAddVolumeKeyframe(GtkWidget *, gpointer userData);
void onSetVolumeKeyframesCurve(GtkWidget *, gpointer userData);
void onSetVolumeKeyframesLinear(GtkWidget *, gpointer userData);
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
gboolean onMediaListButtonPress(GtkWidget *widget, GdkEventButton *event, gpointer userData);
gboolean onMediaListButtonRelease(GtkWidget *widget, GdkEventButton *event, gpointer userData);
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
gboolean onTimelineLeave(GtkWidget *widget, GdkEventCrossing *event, gpointer userData);
void onTimelineSizeAllocate(GtkWidget *widget, GdkRectangle *allocation, gpointer userData);
void onTimelineHAdjustmentChanged(GtkAdjustment *adjustment, gpointer userData);
void onTimelineVAdjustmentChanged(GtkAdjustment *adjustment, gpointer userData);
void onTimelineScrollLeft(GtkWidget *, gpointer userData);
void onTimelineScrollRight(GtkWidget *, gpointer userData);
void onIncreaseTimelineHeight(GtkWidget *, gpointer userData);
void onDecreaseTimelineHeight(GtkWidget *, gpointer userData);
void onResetTimelineHeight(GtkWidget *, gpointer userData);
gboolean onExportProgressDraw(GtkWidget *widget, cairo_t *cr, gpointer userData);
void onExportProgressClicked(GtkWidget *widget, gpointer userData);
void onExportProgressLine(GObject *source, GAsyncResult *result, gpointer userData);
void onExportProcessDone(GObject *source, GAsyncResult *result, gpointer userData);
void setDragStatus(AppState *state, const std::string &message);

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

std::filesystem::path logoPath() {
  const std::array<std::filesystem::path, 6> candidates = {
      std::filesystem::path(TUNE_SOURCE_DIR) / "logo.png",
      std::filesystem::path(TUNE_SOURCE_DIR) / "assets" / "logo.png",
      std::filesystem::path(TUNE_DATA_DIR) / "logo.png",
      std::filesystem::path(TUNE_DATA_DIR) / "assets" / "logo.png",
      std::filesystem::path("logo.png"),
      std::filesystem::path("assets") / "logo.png",
  };

  for (const auto &candidate : candidates) {
    std::error_code error;
    if (std::filesystem::exists(candidate, error)) {
      return candidate;
    }
  }
  return {};
}

void applyAppLogo(GtkWindow *window) {
  const auto path = logoPath();
  if (path.empty()) {
    return;
  }

  GError *error = nullptr;
  gtk_window_set_default_icon_from_file(path.string().c_str(), &error);
  if (error != nullptr) {
    g_error_free(error);
    error = nullptr;
  }

  gtk_window_set_icon_from_file(window, path.string().c_str(), &error);
  if (error != nullptr) {
    g_error_free(error);
  }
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
  if (state->textPreviewBox != nullptr) {
    gtk_widget_hide(state->textPreviewBox);
  }
  state->loadedTextClip.clear();
  if (state->videoCanvas != nullptr) {
    gtk_widget_show(state->videoCanvas);
  }
  if (state->videoWidget != nullptr) {
    gtk_widget_show(state->videoWidget);
  }
  refreshViewerVisualTransform(state);
}

void showImagePreviewWidget(AppState *state) {
  if (state->videoCanvas != nullptr) {
    gtk_widget_hide(state->videoCanvas);
  }
  if (state->textPreviewWidget != nullptr) {
    gtk_widget_hide(state->textPreviewWidget);
  }
  if (state->textPreviewBox != nullptr) {
    gtk_widget_hide(state->textPreviewBox);
  }
  state->loadedTextClip.clear();
  if (state->imagePreviewWidget != nullptr) {
    gtk_widget_show(state->imagePreviewWidget);
  }
}

void showTextPreviewWidget(AppState *state) {
  if (state->textPreviewBox != nullptr) {
    gtk_widget_show(state->textPreviewBox);
  }
  if (state->textPreviewWidget != nullptr) {
    gtk_widget_show(state->textPreviewWidget);
    updateTextPreviewCursor(state);
    gtk_widget_queue_draw(state->textPreviewWidget);
  }
  refreshViewerVisualTransform(state);
}

void hideTextPreviewWidget(AppState *state) {
  if (state->textPreviewWidget != nullptr) {
    gtk_widget_hide(state->textPreviewWidget);
  }
  if (state->textPreviewBox != nullptr) {
    gtk_widget_hide(state->textPreviewBox);
  }
  state->textPreviewEditing = false;
  state->loadedTextClip.clear();
  state->textPreviewDirty = false;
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

ClipSelection activeTextPreviewSelection(const AppState *state) {
  if (state->loadedTextClip.valid()) {
    const auto *clip = state->session.project().timeline().findClip(state->loadedTextClip.trackId,
                                                                    state->loadedTextClip.clipId);
    if (clip != nullptr &&
        (clip->kind == tune::core::ClipKind::Text || clip->kind == tune::core::ClipKind::Subtitle)) {
      return state->loadedTextClip;
    }
  }
  if (state->loadedTimelineClip.valid()) {
    const auto *clip = state->session.project().timeline().findClip(state->loadedTimelineClip.trackId,
                                                                    state->loadedTimelineClip.clipId);
    if (clip != nullptr &&
        (clip->kind == tune::core::ClipKind::Text || clip->kind == tune::core::ClipKind::Subtitle)) {
      return state->loadedTimelineClip;
    }
  }
  return state->selectedClip;
}

GdkRGBA rgbaFromTextColor(const std::string &color, double opacityPercent = 100.0) {
  GdkRGBA rgba{};
  if (color.empty() || !gdk_rgba_parse(&rgba, color.c_str())) {
    gdk_rgba_parse(&rgba, "#ffffff");
  }
  rgba.alpha = std::clamp(opacityPercent / 100.0, 0.0, 1.0);
  return rgba;
}

std::string rgbaCss(const GdkRGBA &rgba) {
  std::ostringstream out;
  out << "rgba(" << static_cast<int>(std::lround(std::clamp(rgba.red, 0.0, 1.0) * 255.0)) << ","
      << static_cast<int>(std::lround(std::clamp(rgba.green, 0.0, 1.0) * 255.0)) << ","
      << static_cast<int>(std::lround(std::clamp(rgba.blue, 0.0, 1.0) * 255.0)) << ","
      << std::fixed << std::setprecision(3) << std::clamp(rgba.alpha, 0.0, 1.0) << ")";
  return out.str();
}

std::string rgbaHex(const GdkRGBA &rgba) {
  std::ostringstream out;
  out << '#'
      << std::hex << std::setfill('0') << std::setw(2)
      << static_cast<int>(std::lround(std::clamp(rgba.red, 0.0, 1.0) * 255.0))
      << std::setw(2)
      << static_cast<int>(std::lround(std::clamp(rgba.green, 0.0, 1.0) * 255.0))
      << std::setw(2)
      << static_cast<int>(std::lround(std::clamp(rgba.blue, 0.0, 1.0) * 255.0));
  return out.str();
}

std::string cssQuotedFamily(std::string family) {
  family.erase(std::remove(family.begin(), family.end(), '"'), family.end());
  family.erase(std::remove(family.begin(), family.end(), '\\'), family.end());
  return family.empty() ? "Sans" : family;
}

GdkRGBA rainbowColorForIndex(std::size_t index, std::size_t count, double opacityPercent) {
  const double t = count <= 1 ? 0.0 : static_cast<double>(index) / static_cast<double>(count - 1);
  const double hue = t * 6.0;
  const int sector = static_cast<int>(std::floor(hue)) % 6;
  const double frac = hue - std::floor(hue);
  const double q = 1.0 - frac;
  GdkRGBA rgba{};
  switch (sector) {
  case 0:
    rgba = {1.0, frac, 0.0, 1.0};
    break;
  case 1:
    rgba = {q, 1.0, 0.0, 1.0};
    break;
  case 2:
    rgba = {0.0, 1.0, frac, 1.0};
    break;
  case 3:
    rgba = {0.0, q, 1.0, 1.0};
    break;
  case 4:
    rgba = {frac, 0.0, 1.0, 1.0};
    break;
  default:
    rgba = {1.0, 0.0, q, 1.0};
    break;
  }
  rgba.alpha = std::clamp(opacityPercent / 100.0, 0.0, 1.0);
  return rgba;
}

void applyTextPreviewStyle(AppState *state, const tune::core::Clip &clip) {
  if (state->textPreviewWidget == nullptr) {
    return;
  }

  const double combinedOpacity = clip.opacityPercent * clip.textOpacityPercent / 100.0;
  const auto fill = rgbaFromTextColor(clip.textColor, combinedOpacity);
  const auto border = rgbaFromTextColor(clip.textBorderColor, combinedOpacity);
  const int fontSize = std::clamp(static_cast<int>(std::lround(22.0 * viewerZoomScale(state) *
                                                               std::max(0.1, clip.scalePercent / 100.0))),
                                  8,
                                  160);
  const int borderWidth = std::clamp(static_cast<int>(std::lround(clip.textBorderWidth * viewerZoomScale(state))),
                                     0,
                                     16);
  std::string shadow = "none";
  if (borderWidth > 0) {
    std::ostringstream shadows;
    bool first = true;
    for (int radius = 1; radius <= borderWidth; ++radius) {
      const std::array<std::pair<int, int>, 8> offsets = {{{radius, 0},
                                                           {-radius, 0},
                                                           {0, radius},
                                                           {0, -radius},
                                                           {radius, radius},
                                                           {-radius, radius},
                                                           {radius, -radius},
                                                           {-radius, -radius}}};
      for (const auto &[x, y] : offsets) {
        if (!first) {
          shadows << ", ";
        }
        shadows << x << "px " << y << "px 0 " << rgbaCss(border);
        first = false;
      }
    }
    shadow = shadows.str();
  }

  if (state->textPreviewCssProvider == nullptr) {
    state->textPreviewCssProvider = gtk_css_provider_new();
    gtk_style_context_add_provider(gtk_widget_get_style_context(state->textPreviewWidget),
                                   GTK_STYLE_PROVIDER(state->textPreviewCssProvider),
                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 2);
  }

  std::ostringstream css;
  css << "#viewer-text-preview, #viewer-text-preview.view {\n"
      << "  background-color: transparent;\n"
      << "  background-image: none;\n"
      << "  border: none;\n"
      << "  font-family: \"" << cssQuotedFamily(clip.textFontFamily) << "\";\n"
      << "  font-size: " << fontSize << "px;\n"
      << "  font-weight: 600;\n"
      << "  color: " << rgbaCss(fill) << ";\n"
      << "  text-shadow: " << shadow << ";\n"
      << "}\n"
      << "#viewer-text-preview text, #viewer-text-preview text.view {\n"
      << "  background-color: transparent;\n"
      << "  background-image: none;\n"
      << "  color: " << rgbaCss(fill) << ";\n"
      << "  text-shadow: " << shadow << ";\n"
      << "}\n";
  gtk_css_provider_load_from_data(state->textPreviewCssProvider, css.str().c_str(), -1, nullptr);

  auto *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->textPreviewWidget));
  GtkTextIter start;
  GtkTextIter end;
  gtk_text_buffer_get_bounds(buffer, &start, &end);
  gtk_text_buffer_remove_all_tags(buffer, &start, &end);

  auto *baseTag = gtk_text_buffer_create_tag(buffer,
                                            nullptr,
                                            "foreground-rgba",
                                            &fill,
                                            "family",
                                            cssQuotedFamily(clip.textFontFamily).c_str(),
                                            nullptr);
  gtk_text_buffer_apply_tag(buffer, baseTag, &start, &end);

  const int charCount = gtk_text_iter_get_offset(&end);
  const bool arcLayout = clip.textLayout == "arc" || clip.textLayout == "circle" || clip.textLayout == "rainbow";
  const bool rainbowLayout = clip.textLayout == "rainbow";
  if (charCount <= 0 || (!arcLayout && !rainbowLayout)) {
    return;
  }

  const double amplitude = (clip.textLayout == "circle" ? 13.0 : 8.0) * viewerZoomScale(state);
  for (int index = 0; index < charCount; ++index) {
    GtkTextIter charStart;
    GtkTextIter charEnd;
    gtk_text_buffer_get_iter_at_offset(buffer, &charStart, index);
    gtk_text_buffer_get_iter_at_offset(buffer, &charEnd, index + 1);

    const double t = charCount <= 1 ? 0.0 : static_cast<double>(index) / static_cast<double>(charCount - 1);
    const int rise = arcLayout
                         ? static_cast<int>(std::lround(std::sin((t - 0.5) * G_PI) * amplitude * PANGO_SCALE))
                         : 0;
    GdkRGBA charColor = rainbowLayout ? rainbowColorForIndex(static_cast<std::size_t>(index),
                                                             static_cast<std::size_t>(charCount),
                                                             combinedOpacity)
                                      : fill;
    auto *tag = gtk_text_buffer_create_tag(buffer,
                                          nullptr,
                                          "rise",
                                          rise,
                                          "foreground-rgba",
                                          &charColor,
                                          nullptr);
    gtk_text_buffer_apply_tag(buffer, tag, &charStart, &charEnd);
  }
}

void applyTextPreviewTransform(AppState *state, const tune::core::Clip &clip) {
  if (state->textPreviewWidget == nullptr || state->textPreviewBox == nullptr ||
      state->videoHost == nullptr || state->videoCanvas == nullptr) {
    return;
  }

  const int hostWidth = std::max(1, gtk_widget_get_allocated_width(state->videoHost));
  const int hostHeight = std::max(1, gtk_widget_get_allocated_height(state->videoHost));
  int previewWidth = 1;
  int previewHeight = 1;
  viewerPreviewSize(state, previewWidth, previewHeight);
  const auto &settings = state->session.project().settings();
  const double projectWidth = std::max(1, settings.width);
  const double projectHeight = std::max(1, settings.height);

  const double previewX = (static_cast<double>(hostWidth) - static_cast<double>(previewWidth)) * 0.5;
  const double previewY = (static_cast<double>(hostHeight) - static_cast<double>(previewHeight)) * 0.5;
  const double dx = clip.positionX * static_cast<double>(previewWidth) / projectWidth;
  const double dy = clip.positionY * static_cast<double>(previewHeight) / projectHeight;
  const int sideBase = std::clamp(static_cast<int>(std::lround(static_cast<double>(previewWidth) * 0.075)), 8, 28);
  const auto longestLine = [&]() {
    std::size_t longest = 0;
    std::size_t current = 0;
    for (const char ch : clip.name) {
      if (ch == '\n' || ch == '\r') {
        longest = std::max(longest, current);
        current = 0;
      } else {
        ++current;
      }
    }
    return std::max(longest, current);
  }();
  const int estimatedTextWidth = static_cast<int>(std::lround(64.0 + std::min<std::size_t>(42, longestLine) * 14.0));
  const int defaultTextWidth = static_cast<int>(std::lround(static_cast<double>(previewWidth) * 0.52));
  const int maxTextWidth = std::max(96, previewWidth - sideBase * 2);
  const int textWidth = std::clamp(std::max(estimatedTextWidth, defaultTextWidth), 96, std::min(hostWidth, maxTextWidth));
  const int textHeight = std::clamp(static_cast<int>(std::lround((64.0 + clip.scalePercent * 0.55) * viewerZoomScale(state))),
                                    44,
                                    hostHeight);
  const double centerX = previewX + static_cast<double>(previewWidth) * 0.5 + dx;
  const double topY = previewY + static_cast<double>(previewHeight) * 0.5 -
                      32.0 * viewerZoomScale(state) + dy;
  const int textX = std::clamp(static_cast<int>(std::lround(centerX - static_cast<double>(textWidth) * 0.5)),
                               0,
                               std::max(0, hostWidth - textWidth));
  const int textY = std::clamp(static_cast<int>(std::lround(topY)),
                               0,
                               std::max(0, hostHeight - textHeight));

  gtk_widget_set_size_request(state->textPreviewBox, textWidth, textHeight);
  gtk_widget_set_size_request(state->textPreviewWidget, textWidth, textHeight);
  gtk_fixed_move(GTK_FIXED(state->videoCanvas), state->textPreviewBox, textX, textY);
  gtk_widget_set_margin_start(state->textPreviewWidget, 0);
  gtk_widget_set_margin_top(state->textPreviewWidget, 0);
  gtk_widget_set_margin_end(state->textPreviewWidget, 0);
  gtk_widget_set_margin_bottom(state->textPreviewWidget, 0);
  gtk_text_view_set_left_margin(GTK_TEXT_VIEW(state->textPreviewWidget), 6);
  gtk_text_view_set_right_margin(GTK_TEXT_VIEW(state->textPreviewWidget), 6);
  gtk_text_view_set_top_margin(GTK_TEXT_VIEW(state->textPreviewWidget), 4);
  gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(state->textPreviewWidget), 4);
  applyTextPreviewStyle(state, clip);
  gtk_widget_queue_draw(state->textPreviewWidget);
}

void refreshLoadedTextPreviewTransform(AppState *state) {
  const auto selection = activeTextPreviewSelection(state);
  const auto *clip = selection.valid()
                         ? state->session.project().timeline().findClip(selection.trackId, selection.clipId)
                         : nullptr;
  if (clip == nullptr || !isTextTimelineClip(*clip)) {
    return;
  }
  applyTextPreviewTransform(state, *clip);
}

void updateTextPreviewCursor(AppState *state) {
  if (state->textPreviewWidget == nullptr || !gtk_widget_get_realized(state->textPreviewWidget)) {
    return;
  }

  auto *display = gtk_widget_get_display(state->textPreviewWidget);
  if (display == nullptr) {
    return;
  }
  auto *cursor = gdk_cursor_new_for_display(display, state->textPreviewEditing ? GDK_XTERM : GDK_FLEUR);
  if (cursor == nullptr) {
    return;
  }

  if (auto *window = gtk_widget_get_window(state->textPreviewWidget); window != nullptr) {
    gdk_window_set_cursor(window, cursor);
  }
  if (auto *textWindow = gtk_text_view_get_window(GTK_TEXT_VIEW(state->textPreviewWidget), GTK_TEXT_WINDOW_TEXT);
      textWindow != nullptr) {
    gdk_window_set_cursor(textWindow, cursor);
  }
  g_object_unref(cursor);
}

void setTextPreviewEditing(AppState *state, bool editing) {
  if (state->textPreviewWidget == nullptr) {
    return;
  }

  state->textPreviewEditing = editing;
  gtk_text_view_set_editable(GTK_TEXT_VIEW(state->textPreviewWidget), editing);
  gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(state->textPreviewWidget), editing);
  if (!editing) {
    clearTextPreviewDrag(state);
  }
  updateTextPreviewCursor(state);
}

bool isViewerTransformClip(const tune::core::Clip &clip) {
  return clip.kind == tune::core::ClipKind::Video || clip.kind == tune::core::ClipKind::Image;
}

const tune::core::Clip *viewerTransformClip(const AppState *state) {
  const auto *clip = selectedClip(state);
  if (clip != nullptr && isViewerTransformClip(*clip)) {
    return clip;
  }

  if (state->loadedTimelineClip.valid()) {
    clip = state->session.project().timeline().findClip(state->loadedTimelineClip.trackId,
                                                        state->loadedTimelineClip.clipId);
    if (clip != nullptr && isViewerTransformClip(*clip)) {
      return clip;
    }
  }
  return nullptr;
}

double viewerZoomScale(const AppState *state) {
  const double percent = state == nullptr ? 100.0 : state->viewerZoomPercent;
  return std::clamp(percent, kViewerZoomMinPercent, kViewerZoomMaxPercent) / 100.0;
}

void viewerPreviewSize(const AppState *state, int &width, int &height) {
  if (state == nullptr || state->videoHost == nullptr) {
    width = 1;
    height = 1;
    return;
  }

  const int hostWidth = std::max(1, gtk_widget_get_allocated_width(state->videoHost));
  const int hostHeight = std::max(1, gtk_widget_get_allocated_height(state->videoHost));
  const double scale = viewerZoomScale(state);
  width = std::clamp(static_cast<int>(std::lround(static_cast<double>(hostWidth) * scale)), 1, hostWidth);
  height = std::clamp(static_cast<int>(std::lround(static_cast<double>(hostHeight) * scale)), 1, hostHeight);
}

void resetViewerVideoTransform(AppState *state) {
  if (state->videoWidget == nullptr || state->videoCanvas == nullptr || state->videoHost == nullptr) {
    return;
  }

  const int hostWidth = std::max(1, gtk_widget_get_allocated_width(state->videoHost));
  const int hostHeight = std::max(1, gtk_widget_get_allocated_height(state->videoHost));
  int previewWidth = 1;
  int previewHeight = 1;
  viewerPreviewSize(state, previewWidth, previewHeight);
  gtk_widget_set_size_request(state->videoWidget, previewWidth, previewHeight);
  gtk_fixed_move(GTK_FIXED(state->videoCanvas),
                 state->videoWidget,
                 (hostWidth - previewWidth) / 2,
                 (hostHeight - previewHeight) / 2);
  gtk_widget_set_opacity(state->videoWidget, 1.0);
  if (state->previewVideoBox != nullptr) {
    g_object_set(state->previewVideoBox,
                 "left",
                 0,
                 "right",
                 0,
                 "top",
                 0,
                 "bottom",
                 0,
                 "alpha",
                 1.0,
                 nullptr);
  }
  if (state->previewRotate != nullptr) {
    g_object_set(state->previewRotate, "angle", 0.0, nullptr);
  }
  if (state->previewBalance != nullptr) {
    g_object_set(state->previewBalance,
                 "brightness",
                 0.0,
                 "contrast",
                 1.0,
                 "saturation",
                 1.0,
                 "hue",
                 0.0,
                 nullptr);
  }
  gtk_widget_queue_draw(state->videoCanvas);
}

void setPreviewColorCorrection(AppState *state, const tune::core::ClipColorCorrection &correction) {
  if (state->previewBalance == nullptr) {
    return;
  }

  const double brightness = std::clamp(correction.exposure * 0.08 +
                                           correction.highlights * 0.0015 -
                                           correction.shadows * 0.0015,
                                       -1.0,
                                       1.0);
  const double contrast = std::clamp(1.0 + correction.contrast / 100.0, 0.0, 2.0);
  const double saturation = std::clamp(correction.saturation, 0.0, 2.0);
  const double hue = std::clamp(correction.tint / 250.0 + correction.temperature / 600.0, -1.0, 1.0);
  g_object_set(state->previewBalance,
               "brightness",
               brightness,
               "contrast",
               contrast,
               "saturation",
               saturation,
               "hue",
               hue,
               nullptr);
}

void applyViewerVideoTransform(AppState *state, const tune::core::Clip &clip) {
  if (state->videoWidget == nullptr || state->videoCanvas == nullptr || state->videoHost == nullptr) {
    return;
  }

  const int hostWidth = std::max(1, gtk_widget_get_allocated_width(state->videoHost));
  const int hostHeight = std::max(1, gtk_widget_get_allocated_height(state->videoHost));
  const auto &settings = state->session.project().settings();
  const double projectWidth = std::max(1, settings.width);
  const double projectHeight = std::max(1, settings.height);

  const double viewerScale = viewerZoomScale(state);
  const double scale = viewerScale * std::clamp(clip.scalePercent / 100.0, 0.10, 8.0);
  const double dx = clip.positionX * static_cast<double>(hostWidth) * viewerScale / projectWidth;
  const double dy = clip.positionY * static_cast<double>(hostHeight) * viewerScale / projectHeight;
  const double cropLeft = std::clamp(clip.cropLeftPercent, 0.0, 95.0) / 100.0;
  const double cropRight = std::clamp(clip.cropRightPercent, 0.0, 95.0) / 100.0;
  const double cropTop = std::clamp(clip.cropTopPercent, 0.0, 95.0) / 100.0;
  const double cropBottom = std::clamp(clip.cropBottomPercent, 0.0, 95.0) / 100.0;
  const double visibleXRatio = std::max(0.02, 1.0 - cropLeft - cropRight);
  const double visibleYRatio = std::max(0.02, 1.0 - cropTop - cropBottom);

  const double fullWidth = static_cast<double>(hostWidth) * scale;
  const double fullHeight = static_cast<double>(hostHeight) * scale;
  const double visibleWidth = std::max(1.0, fullWidth * visibleXRatio);
  const double visibleHeight = std::max(1.0, fullHeight * visibleYRatio);
  const double x = (static_cast<double>(hostWidth) - fullWidth) * 0.5 + dx + fullWidth * cropLeft;
  const double y = (static_cast<double>(hostHeight) - fullHeight) * 0.5 + dy + fullHeight * cropTop;

  const int requestWidth = std::clamp(static_cast<int>(std::lround(visibleWidth)), 1, hostWidth);
  const int requestHeight = std::clamp(static_cast<int>(std::lround(visibleHeight)), 1, hostHeight);
  const int requestX = std::clamp(static_cast<int>(std::lround(x)), 1 - requestWidth, hostWidth - 1);
  const int requestY = std::clamp(static_cast<int>(std::lround(y)), 1 - requestHeight, hostHeight - 1);

  gtk_widget_set_size_request(state->videoWidget, requestWidth, requestHeight);
  gtk_fixed_move(GTK_FIXED(state->videoCanvas),
                 state->videoWidget,
                 requestX,
                 requestY);
  const double opacity = std::clamp(clip.opacityPercent / 100.0, 0.0, 1.0);
  gtk_widget_set_opacity(state->videoWidget, opacity);
  if (state->previewVideoBox != nullptr) {
    g_object_set(state->previewVideoBox,
                 "left",
                 0,
                 "right",
                 0,
                 "top",
                 0,
                 "bottom",
                 0,
                 "alpha",
                 opacity,
                 nullptr);
  }
  if (state->previewRotate != nullptr) {
    g_object_set(state->previewRotate, "angle", clip.rotationDegrees * 3.14159265358979323846 / 180.0, nullptr);
  }
  setPreviewColorCorrection(state, clip.colorCorrection);
  gtk_widget_queue_draw(state->videoCanvas);
  gtk_widget_queue_draw(state->videoWidget);
}

void refreshViewerVisualTransform(AppState *state) {
  const auto *clip = viewerTransformClip(state);
  if (clip == nullptr || clip->kind != tune::core::ClipKind::Video) {
    resetViewerVideoTransform(state);
  } else {
    applyViewerVideoTransform(state, *clip);
  }
  refreshLoadedTextPreviewTransform(state);
}

void resizeLoadedImagePreview(AppState *state) {
  if (state->imagePreviewWidget == nullptr ||
      state->videoHost == nullptr ||
      state->loadedPreviewPath.empty() ||
      tune::media::guessMediaKind(state->loadedPreviewPath) != tune::media::MediaKind::Image ||
      !gtk_widget_get_visible(state->imagePreviewWidget)) {
    return;
  }

  int targetWidth = 1;
  int targetHeight = 1;
  viewerPreviewSize(state, targetWidth, targetHeight);
  if (targetWidth == state->imagePreviewScaledWidth && targetHeight == state->imagePreviewScaledHeight) {
    return;
  }

  GError *error = nullptr;
  auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(state->loadedPreviewPath.string().c_str(),
                                                   targetWidth,
                                                   targetHeight,
                                                   TRUE,
                                                   &error);
  if (pixbuf == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    return;
  }

  gtk_image_set_from_pixbuf(GTK_IMAGE(state->imagePreviewWidget), pixbuf);
  g_object_unref(pixbuf);
  gtk_widget_set_size_request(state->imagePreviewWidget, targetWidth, targetHeight);
  state->imagePreviewScaledWidth = targetWidth;
  state->imagePreviewScaledHeight = targetHeight;
}

gboolean onTextEditRefreshTimeout(gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->textEditRefreshSourceId = 0;

  const auto selection = activeTextPreviewSelection(state);
  const auto *clip = selection.valid()
                         ? state->session.project().timeline().findClip(selection.trackId, selection.clipId)
                         : nullptr;
  if (clip != nullptr && isTextTimelineClip(*clip)) {
    applyTextPreviewTransform(state, *clip);
  }

  refreshProjectLabel(state);
  refreshTimeline(state);
  rebuildTimelineIndex(state);
  if (state->textPreviewDirty && !state->inspectorTextDirty) {
    refreshInspector(state);
  }
  return G_SOURCE_REMOVE;
}

void scheduleTextEditRefresh(AppState *state) {
  if (state->textEditRefreshSourceId != 0) {
    g_source_remove(state->textEditRefreshSourceId);
  }
  state->textEditRefreshSourceId = g_timeout_add(120, onTextEditRefreshTimeout, state);
}

void setTextEditStatus(AppState *state, const std::string &message) {
  const gint64 now = g_get_monotonic_time();
  if (state->lastTextEditStatusUs == 0 || now - state->lastTextEditStatusUs > 350000) {
    state->lastTextEditStatusUs = now;
    setStatus(state, message);
  }
}

void onTextPreviewBufferChanged(GtkTextBuffer *buffer, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->updatingTextPreview) {
    return;
  }

  const auto selection = activeTextPreviewSelection(state);
  auto *clip = selection.valid()
                   ? state->session.project().timeline().findClip(selection.trackId, selection.clipId)
                   : nullptr;
  if (clip == nullptr ||
      (clip->kind != tune::core::ClipKind::Text && clip->kind != tune::core::ClipKind::Subtitle)) {
    return;
  }

  GtkTextIter start;
  GtkTextIter end;
  gtk_text_buffer_get_bounds(buffer, &start, &end);
  char *rawText = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
  clip->name = rawText == nullptr ? std::string{} : std::string(rawText);
  g_free(rawText);

  state->selectedClip = selection;
  state->selectedTrackId = selection.trackId;
  state->loadedTextClip = selection;
  state->textPreviewDirty = true;
  state->modified = true;
  setTextEditStatus(state, "Text edited in viewer");
  scheduleTextEditRefresh(state);
}

gboolean onTextPreviewFocusOut(GtkWidget *, GdkEventFocus *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const bool dirty = state->textPreviewDirty;
  setTextPreviewEditing(state, false);
  if (!dirty) {
    return FALSE;
  }

  state->textPreviewDirty = false;
  if (state->textEditRefreshSourceId != 0) {
    g_source_remove(state->textEditRefreshSourceId);
    state->textEditRefreshSourceId = 0;
  }
  markModified(state, "Text edited in viewer");
  refreshAll(state);
  return FALSE;
}

void clearTextPreviewDrag(AppState *state) {
  state->textPreviewDragCandidate = false;
  state->textPreviewDragging = false;
  state->textPreviewMoved = false;
  state->textPreviewDragStartX = 0.0;
  state->textPreviewDragStartY = 0.0;
  state->textPreviewDragStartPositionX = 0.0;
  state->textPreviewDragStartPositionY = 0.0;
  state->textPreviewDragClip.clear();
  state->lastDragViewerSyncUs = 0;
  state->lastDragStatusUs = 0;
}

gboolean onTextPreviewButtonPress(GtkWidget *, GdkEventButton *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event == nullptr || event->button != 1) {
    return FALSE;
  }

  const auto selection = activeTextPreviewSelection(state);
  const auto *clip = selection.valid()
                         ? state->session.project().timeline().findClip(selection.trackId, selection.clipId)
                         : nullptr;
  if (clip == nullptr || !isTextTimelineClip(*clip)) {
    clearTextPreviewDrag(state);
    return FALSE;
  }
  if (clip->locked) {
    setStatus(state, "Text clip is locked");
    clearTextPreviewDrag(state);
    return FALSE;
  }

  state->selectedClip = selection;
  state->selectedTrackId = selection.trackId;
  state->loadedTextClip = selection;

  if (event->type == GDK_2BUTTON_PRESS) {
    clearTextPreviewDrag(state);
    setTextPreviewEditing(state, true);
    gtk_widget_grab_focus(state->textPreviewWidget);
    setStatus(state, "Text edit mode");
    refreshInspector(state);
    return FALSE;
  }

  if (state->textPreviewEditing) {
    return FALSE;
  }

  state->textPreviewDragCandidate = true;
  state->textPreviewDragging = false;
  state->textPreviewMoved = false;
  state->textPreviewDragStartX = event->x_root;
  state->textPreviewDragStartY = event->y_root;
  state->textPreviewDragStartPositionX = clip->positionX;
  state->textPreviewDragStartPositionY = clip->positionY;
  state->textPreviewDragClip = selection;
  updateTextPreviewCursor(state);
  return TRUE;
}

gboolean onTextPreviewMotion(GtkWidget *, GdkEventMotion *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event != nullptr) {
    gdk_event_request_motions(event);
  }
  if (!state->textPreviewEditing) {
    updateTextPreviewCursor(state);
  }
  if (state->textPreviewEditing) {
    return FALSE;
  }
  if (event == nullptr || !state->textPreviewDragCandidate || (event->state & GDK_BUTTON1_MASK) == 0) {
    return TRUE;
  }

  const double dx = event->x_root - state->textPreviewDragStartX;
  const double dy = event->y_root - state->textPreviewDragStartY;
  if (!state->textPreviewDragging && std::hypot(dx, dy) < 4.0) {
    return TRUE;
  }

  const auto selection = state->textPreviewDragClip;
  auto *clip = selection.valid()
                   ? state->session.project().timeline().findClip(selection.trackId, selection.clipId)
                   : nullptr;
  if (clip == nullptr || !isTextTimelineClip(*clip) || clip->locked) {
    clearTextPreviewDrag(state);
    return FALSE;
  }

  int previewWidth = 1;
  int previewHeight = 1;
  viewerPreviewSize(state, previewWidth, previewHeight);
  const auto &settings = state->session.project().settings();
  const double projectWidth = std::max(1, settings.width);
  const double projectHeight = std::max(1, settings.height);
  const double nextX = state->textPreviewDragStartPositionX + (dx * projectWidth / previewWidth);
  const double nextY = state->textPreviewDragStartPositionY + (dy * projectHeight / previewHeight);

  if (state->session.setClipPosition(selection.trackId, selection.clipId, nextX, nextY)) {
    state->textPreviewDragging = true;
    state->textPreviewMoved = true;
    state->selectedClip = selection;
    state->selectedTrackId = selection.trackId;
    state->loadedTextClip = selection;
    applyTextPreviewTransform(state, *clip);
    state->modified = true;
    refreshTimelineDuringDrag(state);
    setDragStatus(state, "Text position moved in viewer");
  }
  return TRUE;
}

gboolean onTextPreviewButtonRelease(GtkWidget *, GdkEventButton *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event == nullptr || event->button != 1) {
    return FALSE;
  }
  if (state->textPreviewEditing) {
    return FALSE;
  }

  const bool moved = state->textPreviewMoved;
  clearTextPreviewDrag(state);
  if (moved) {
    markModified(state, "Text position moved in viewer");
    refreshAll(state);
    return TRUE;
  }
  return FALSE;
}

gboolean onTextPreviewEnterNotify(GtkWidget *, GdkEventCrossing *, gpointer userData) {
  updateTextPreviewCursor(static_cast<AppState *>(userData));
  return FALSE;
}

void onTextPreviewRealize(GtkWidget *, gpointer userData) {
  updateTextPreviewCursor(static_cast<AppState *>(userData));
}

int clampedPanePosition(int current, int extent, int firstMin, int secondMin) {
  if (extent <= 2) {
    return current;
  }

  const int softFirstMin = std::min(firstMin, std::max(1, extent / 3));
  const int softSecondMin = std::min(secondMin, std::max(1, extent / 3));
  const int lower = std::clamp(softFirstMin, 1, std::max(1, extent - 1));
  const int upper = std::max(lower, extent - softSecondMin);
  return std::clamp(current, lower, upper);
}

void clampPanedPosition(AppState *state, GtkWidget *widget, int extent, int firstMin, int secondMin) {
  if (state == nullptr || widget == nullptr || state->updatingPanePositions) {
    return;
  }

  auto *paned = GTK_PANED(widget);
  const int current = gtk_paned_get_position(paned);
  const int next = clampedPanePosition(current, extent, firstMin, secondMin);
  if (next == current) {
    return;
  }

  state->updatingPanePositions = true;
  gtk_paned_set_position(paned, next);
  state->updatingPanePositions = false;
}

void onViewerSizeAllocate(GtkWidget *, GdkRectangle *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  refreshViewerVisualTransform(state);
  resizeLoadedImagePreview(state);
}

void onViewerZoomChanged(GtkSpinButton *spin, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state == nullptr || state->updatingViewerZoom) {
    return;
  }

  const double requested = std::clamp(gtk_spin_button_get_value(spin),
                                      kViewerZoomMinPercent,
                                      kViewerZoomMaxPercent);
  if (std::abs(requested - state->viewerZoomPercent) < 0.01) {
    return;
  }

  state->viewerZoomPercent = requested;
  state->updatingViewerZoom = true;
  gtk_spin_button_set_value(spin, requested);
  state->updatingViewerZoom = false;
  refreshViewerVisualTransform(state);
  resizeLoadedImagePreview(state);

  if (state->statusLabel != nullptr) {
    std::ostringstream status;
    status << "Viewer " << static_cast<int>(std::lround(state->viewerZoomPercent)) << "%";
    setStatus(state, status.str());
  }
}

void onMainPanedSizeAllocate(GtkWidget *widget, GdkRectangle *allocation, gpointer userData) {
  clampPanedPosition(static_cast<AppState *>(userData),
                     widget,
                     allocation != nullptr ? allocation->height : gtk_widget_get_allocated_height(widget),
                     kTopPaneMinHeight,
                     kTimelineMinHeight);
}

void onTopPanedSizeAllocate(GtkWidget *widget, GdkRectangle *allocation, gpointer userData) {
  clampPanedPosition(static_cast<AppState *>(userData),
                     widget,
                     allocation != nullptr ? allocation->width : gtk_widget_get_allocated_width(widget),
                     kLibraryMinWidth,
                     kViewerMinWidth + kInspectorMinWidth);
}

void onRightPanedSizeAllocate(GtkWidget *widget, GdkRectangle *allocation, gpointer userData) {
  clampPanedPosition(static_cast<AppState *>(userData),
                     widget,
                     allocation != nullptr ? allocation->width : gtk_widget_get_allocated_width(widget),
                     kViewerMinWidth,
                     kInspectorMinWidth);
}

const char *inspectorProperty(GtkWidget *widget) {
  return static_cast<const char *>(g_object_get_data(G_OBJECT(widget), "inspector-property"));
}

void commitInspectorChange(AppState *state, const std::string &message) {
  markModified(state, message);
  refreshAll(state);
}

void onInspectorSpinChanged(GtkSpinButton *spin, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->updatingInspector) {
    return;
  }

  auto *clip = selectedClip(state);
  const char *property = inspectorProperty(GTK_WIDGET(spin));
  if (clip == nullptr || property == nullptr) {
    return;
  }

  const double value = gtk_spin_button_get_value(spin);
  bool changed = false;
  std::string label = "Inspector value changed";
  const std::string prop(property);
  if (prop == "scale") {
    changed = state->session.scaleClip(state->selectedClip.trackId, state->selectedClip.clipId, value);
    label = "Scale changed in inspector";
  } else if (prop == "position_x") {
    changed = state->session.setClipPosition(state->selectedClip.trackId, state->selectedClip.clipId, value, clip->positionY);
    label = "Position changed in inspector";
  } else if (prop == "position_y") {
    changed = state->session.setClipPosition(state->selectedClip.trackId, state->selectedClip.clipId, clip->positionX, value);
    label = "Position changed in inspector";
  } else if (prop == "rotation") {
    changed = state->session.setClipRotation(state->selectedClip.trackId, state->selectedClip.clipId, value);
    label = "Rotation changed in inspector";
	  } else if (prop == "opacity") {
	    changed = state->session.setClipOpacity(state->selectedClip.trackId, state->selectedClip.clipId, value);
	    label = "Opacity changed in inspector";
	  } else if (prop.starts_with("color_")) {
	    auto correction = clip->colorCorrection;
	    if (prop == "color_exposure") {
	      correction.exposure = value;
	    } else if (prop == "color_contrast") {
	      correction.contrast = value;
	    } else if (prop == "color_saturation") {
	      correction.saturation = value;
	    } else if (prop == "color_temperature") {
	      correction.temperature = value;
	    } else if (prop == "color_tint") {
	      correction.tint = value;
	    } else if (prop == "color_highlights") {
	      correction.highlights = value;
	    } else if (prop == "color_midtones") {
	      correction.midtones = value;
	    } else if (prop == "color_shadows") {
	      correction.shadows = value;
	    }
	    if (state->session.setClipColorCorrection(state->selectedClip.trackId,
	                                             state->selectedClip.clipId,
	                                             correction)) {
	      ensureEffectOnSelected(state, "video.color_board", "Color Board");
	      commitInspectorChange(state, "Color grading changed in inspector");
	    }
	    return;
	  } else if (prop == "text_border_width") {
	    if (isTextTimelineClip(*clip)) {
      changed = setSelectedTextStyle(state,
                                     clip->textFontFamily,
                                     clip->textColor,
                                     clip->textBorderColor,
                                     value,
                                     clip->textOpacityPercent,
                                     clip->textLayout,
                                     "Text border width changed");
    }
    return;
  } else if (prop == "text_alpha") {
    if (isTextTimelineClip(*clip)) {
      changed = setSelectedTextStyle(state,
                                     clip->textFontFamily,
                                     clip->textColor,
                                     clip->textBorderColor,
                                     clip->textBorderWidth,
                                     value,
                                     clip->textLayout,
                                     "Text transparency changed");
    }
    return;
  } else if (prop == "crop_left") {
    changed = state->session.setClipCrop(state->selectedClip.trackId,
                                         state->selectedClip.clipId,
                                         value,
                                         clip->cropRightPercent,
                                         clip->cropTopPercent,
                                         clip->cropBottomPercent);
    label = "Crop changed in inspector";
  } else if (prop == "crop_right") {
    changed = state->session.setClipCrop(state->selectedClip.trackId,
                                         state->selectedClip.clipId,
                                         clip->cropLeftPercent,
                                         value,
                                         clip->cropTopPercent,
                                         clip->cropBottomPercent);
    label = "Crop changed in inspector";
  } else if (prop == "crop_top") {
    changed = state->session.setClipCrop(state->selectedClip.trackId,
                                         state->selectedClip.clipId,
                                         clip->cropLeftPercent,
                                         clip->cropRightPercent,
                                         value,
                                         clip->cropBottomPercent);
    label = "Crop changed in inspector";
  } else if (prop == "crop_bottom") {
    changed = state->session.setClipCrop(state->selectedClip.trackId,
                                         state->selectedClip.clipId,
                                         clip->cropLeftPercent,
                                         clip->cropRightPercent,
                                         clip->cropTopPercent,
                                         value);
    label = "Crop changed in inspector";
  } else if (prop == "speed") {
    changed = state->session.setClipPlaybackRate(state->selectedClip.trackId, state->selectedClip.clipId, value);
    label = "Speed changed in inspector";
  } else if (prop == "audio_gain") {
    changed = state->session.setClipAudioGain(state->selectedClip.trackId, state->selectedClip.clipId, value);
    if (changed) {
      setPreviewAudioGain(state, value);
    }
    label = "Audio gain changed in inspector";
  } else if (prop == "fade_in") {
    changed = state->session.setClipAudioFade(state->selectedClip.trackId,
                                              state->selectedClip.clipId,
                                              static_cast<std::int64_t>(std::llround(value)),
                                              clip->audioFadeOutFrames);
    label = "Audio fade changed in inspector";
  } else if (prop == "fade_out") {
    changed = state->session.setClipAudioFade(state->selectedClip.trackId,
                                              state->selectedClip.clipId,
                                              clip->audioFadeInFrames,
                                              static_cast<std::int64_t>(std::llround(value)));
    label = "Audio fade changed in inspector";
  }

  if (changed) {
    commitInspectorChange(state, label);
  }
}

void onInspectorCheckToggled(GtkToggleButton *button, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->updatingInspector) {
    return;
  }

  const auto *clip = selectedClip(state);
  const char *property = inspectorProperty(GTK_WIDGET(button));
  if (clip == nullptr || property == nullptr) {
    return;
  }
  const std::string prop(property);
  bool changed = false;
  if (prop == "reverse") {
    changed = state->session.setClipReverse(state->selectedClip.trackId,
                                            state->selectedClip.clipId,
                                            gtk_toggle_button_get_active(button));
  } else if (prop == "text_border") {
    auto *mutableClip = selectedClip(state);
    if (mutableClip != nullptr && isTextTimelineClip(*mutableClip)) {
      const double nextWidth = gtk_toggle_button_get_active(button)
                                   ? std::max(1.0, mutableClip->textBorderWidth > 0.0 ? mutableClip->textBorderWidth : 3.0)
                                   : 0.0;
      setSelectedTextStyle(state,
                           mutableClip->textFontFamily,
                           mutableClip->textColor,
                           mutableClip->textBorderColor,
                           nextWidth,
                           mutableClip->textOpacityPercent,
                           mutableClip->textLayout,
                           gtk_toggle_button_get_active(button) ? "Text border enabled" : "Text border disabled");
      return;
    }
  }
  if (changed) {
    commitInspectorChange(state, "Reverse changed in inspector");
  }
}

void onInspectorComboChanged(GtkComboBoxText *combo, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->updatingInspector || combo == nullptr) {
    return;
  }

  const auto *clip = selectedClip(state);
  const char *property = inspectorProperty(GTK_WIDGET(combo));
  if (clip == nullptr || property == nullptr) {
    return;
  }

  const gchar *activeId = gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo));
  const std::string value = activeId == nullptr ? std::string{} : std::string(activeId);
  if (value.empty()) {
    return;
  }

  const std::string prop(property);
  bool changed = false;
  std::string label = "Inspector option changed";
  if (prop == "blend_mode") {
    changed = state->session.setClipBlendMode(state->selectedClip.trackId, state->selectedClip.clipId, value);
    label = "Blend mode changed in inspector";
  }

  if (changed) {
    ensureEffectOnSelected(state, "video.transform", "Transform");
    commitInspectorChange(state, label);
  }
}

bool setSelectedTextStyle(AppState *state,
                          const std::string &fontFamily,
                          const std::string &color,
                          const std::string &borderColor,
                          double borderWidth,
                          double opacityPercent,
                          const std::string &layout,
                          const std::string &message) {
  auto *clip = selectedClip(state);
  if (clip == nullptr || !isTextTimelineClip(*clip)) {
    setStatus(state, "Select a text clip");
    return false;
  }

  if (!state->session.setClipTextStyle(state->selectedClip.trackId,
                                       state->selectedClip.clipId,
                                       fontFamily,
                                       color,
                                       borderColor,
                                       borderWidth,
                                       opacityPercent,
                                       layout)) {
    return false;
  }

  state->loadedTextClip = state->selectedClip;
  auto *updatedClip = selectedClip(state);
  if (updatedClip != nullptr) {
    syncViewerTextFromClip(state, state->selectedClip, *updatedClip, true);
  }
  commitInspectorChange(state, message);
  return true;
}

void onInspectorTextStyleComboChanged(GtkComboBoxText *combo, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->updatingInspector || combo == nullptr) {
    return;
  }
  auto *clip = selectedClip(state);
  if (clip == nullptr || !isTextTimelineClip(*clip)) {
    return;
  }

  char *active = gtk_combo_box_text_get_active_text(combo);
  const std::string value = active == nullptr ? std::string{} : std::string(active);
  g_free(active);
  if (value.empty()) {
    return;
  }

  if (GTK_WIDGET(combo) == state->inspectorTextFontCombo) {
    setSelectedTextStyle(state,
                         value,
                         clip->textColor,
                         clip->textBorderColor,
                         clip->textBorderWidth,
                         clip->textOpacityPercent,
                         clip->textLayout,
                         "Text font changed");
  } else if (GTK_WIDGET(combo) == state->inspectorTextLayoutCombo) {
    std::string layout = "straight";
    if (value == "Arc") {
      layout = "arc";
    } else if (value == "Circle") {
      layout = "circle";
    } else if (value == "Rainbow") {
      layout = "rainbow";
    }
    setSelectedTextStyle(state,
                         clip->textFontFamily,
                         clip->textColor,
                         clip->textBorderColor,
                         clip->textBorderWidth,
                         clip->textOpacityPercent,
                         layout,
                         "Text layout changed");
  }
}

void onInspectorTextColorSet(GtkColorButton *button, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->updatingInspector || button == nullptr) {
    return;
  }
  auto *clip = selectedClip(state);
  if (clip == nullptr || !isTextTimelineClip(*clip)) {
    return;
  }

  GdkRGBA rgba{};
  gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(button), &rgba);
  const std::string color = rgbaHex(rgba);
  if (GTK_WIDGET(button) == state->inspectorTextColorButton) {
    setSelectedTextStyle(state,
                         clip->textFontFamily,
                         color,
                         clip->textBorderColor,
                         clip->textBorderWidth,
                         clip->textOpacityPercent,
                         clip->textLayout,
                         "Text color changed");
  } else if (GTK_WIDGET(button) == state->inspectorTextBorderColorButton) {
    setSelectedTextStyle(state,
                         clip->textFontFamily,
                         clip->textColor,
                         color,
                         clip->textBorderWidth,
                         clip->textOpacityPercent,
                         clip->textLayout,
                         "Text border color changed");
  }
}

void syncViewerTextFromClip(AppState *state,
                            const ClipSelection &selection,
                            const tune::core::Clip &clip,
                            bool updateLayout) {
  if (state->textPreviewWidget == nullptr ||
      state->loadedTextClip.trackId != selection.trackId ||
      state->loadedTextClip.clipId != selection.clipId) {
    return;
  }

  auto *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->textPreviewWidget));
  state->updatingTextPreview = true;
  gtk_text_buffer_set_text(buffer, clip.name.c_str(), -1);
  state->updatingTextPreview = false;
  if (updateLayout) {
    applyTextPreviewTransform(state, clip);
  } else {
    gtk_widget_queue_draw(state->textPreviewWidget);
  }
}

void onInspectorTextChanged(GtkTextBuffer *buffer, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->updatingInspector) {
    return;
  }

  auto *clip = selectedClip(state);
  if (clip == nullptr || !isTextTimelineClip(*clip)) {
    return;
  }

  GtkTextIter start;
  GtkTextIter end;
  gtk_text_buffer_get_bounds(buffer, &start, &end);
  char *rawText = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
  clip->name = rawText == nullptr ? std::string{} : std::string(rawText);
  g_free(rawText);

  state->loadedTextClip = state->selectedClip;
  state->inspectorTextDirty = true;
  state->modified = true;
  syncViewerTextFromClip(state, state->selectedClip, *clip, false);
  setTextEditStatus(state, "Text edited in inspector");
  scheduleTextEditRefresh(state);
}

gboolean onInspectorTextFocusOut(GtkWidget *, GdkEventFocus *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!state->inspectorTextDirty) {
    return FALSE;
  }
  state->inspectorTextDirty = false;
  if (state->textEditRefreshSourceId != 0) {
    g_source_remove(state->textEditRefreshSourceId);
    state->textEditRefreshSourceId = 0;
  }
  markModified(state, "Text edited in inspector");
  refreshAll(state);
  return FALSE;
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
  bool onAudioArea = false;
  bool onAudioGainLine = false;
  bool onVolumeKeyframe = false;
  bool onVolumeCurveHandle = false;
  int keyframeIndex = -1;
  int curveHandleSide = 0;
  bool onTrackResize = false;
};

std::int64_t timelineViewTotalFrames(const AppState *state) {
  return std::max<std::int64_t>(state->session.project().timeline().duration().frames() + 90, 360);
}

int timelineTrackHeight(const AppState *state) {
  if (state == nullptr) {
    return kTimelineTrackHeight;
  }
  return std::clamp(state->timelineTrackHeight,
                    kTimelineTrackHeightMin,
                    kTimelineTrackHeightMax);
}

int timelineTrackHeightForTrack(const AppState *state, const tune::core::Track &track) {
  if (state == nullptr) {
    return kTimelineTrackHeight;
  }
  if (const auto found = state->timelineTrackHeights.find(track.id); found != state->timelineTrackHeights.end()) {
    return std::clamp(found->second, kTimelineTrackHeightMin, kTimelineTrackHeightMax);
  }
  return timelineTrackHeight(state);
}

int timelineTrackHeightForIndex(const AppState *state, int trackIndex) {
  const auto &tracks = state->session.project().timeline().tracks();
  if (trackIndex < 0 || trackIndex >= static_cast<int>(tracks.size())) {
    return timelineTrackHeight(state);
  }
  return timelineTrackHeightForTrack(state, tracks.at(static_cast<std::size_t>(trackIndex)));
}

int timelineTrackYForIndex(const AppState *state, int trackIndex) {
  int y = kTimelineRulerHeight;
  const int first = std::max(0, state->timelineTrackOffset);
  for (int index = first; index < trackIndex; ++index) {
    y += timelineTrackHeightForIndex(state, index);
  }
  return y;
}

int timelineTrackIndexAtY(const AppState *state, double y) {
  if (state == nullptr || y < kTimelineRulerHeight) {
    return -1;
  }

  const auto &tracks = state->session.project().timeline().tracks();
  int top = kTimelineRulerHeight;
  for (int index = std::max(0, state->timelineTrackOffset); index < static_cast<int>(tracks.size()); ++index) {
    const int trackH = timelineTrackHeightForIndex(state, index);
    if (y >= top && y < top + trackH) {
      return index;
    }
    top += trackH;
  }
  return -1;
}

void clampTimelineView(AppState *state, int width) {
  const auto totalFrames = timelineViewTotalFrames(state);
  const int availableWidth = std::max(1, width - kTimelineLabelWidth - 32);
  const double pxPerFrame = timelinePixelsPerFrame(state, width);
  const auto visibleFrames = static_cast<std::int64_t>(std::ceil(availableWidth / std::max(0.01, pxPerFrame)));
  const auto maxStart = std::max<std::int64_t>(0, totalFrames);
  state->timelineViewStartFrame = std::clamp<std::int64_t>(state->timelineViewStartFrame, 0, maxStart);
}

int timelineVisibleTrackCount(const AppState *state, int height) {
  const auto &tracks = state->session.project().timeline().tracks();
  const int availableHeight = std::max(1, height - kTimelineRulerHeight);
  int usedHeight = 0;
  int count = 0;
  for (int index = std::max(0, state->timelineTrackOffset); index < static_cast<int>(tracks.size()); ++index) {
    usedHeight += timelineTrackHeightForIndex(state, index);
    ++count;
    if (usedHeight >= availableHeight) {
      break;
    }
  }
  return std::max(1, count);
}

int timelineScrollableTrackPage(const AppState *state, int height) {
  return std::max(1, std::min(3, timelineVisibleTrackCount(state, height)));
}

void clampTimelineTrackOffset(AppState *state, int height) {
  const auto trackCount = static_cast<int>(state->session.project().timeline().tracks().size());
  const auto visibleTracks = timelineScrollableTrackPage(state, height);
  const auto maxOffset = std::max(0, trackCount - visibleTracks);
  state->timelineTrackOffset = std::clamp(state->timelineTrackOffset, 0, maxOffset);
}

void updateTimelineScrollbars(AppState *state) {
  if (state->timelineArea == nullptr ||
      state->timelineHAdjustment == nullptr ||
      state->timelineVAdjustment == nullptr ||
      state->updatingTimelineScrollbars) {
    return;
  }

  const int width = std::max(1, gtk_widget_get_allocated_width(state->timelineArea));
  const int height = std::max(1, gtk_widget_get_allocated_height(state->timelineArea));
  clampTimelineView(state, width);
  clampTimelineTrackOffset(state, height);

  const auto totalFrames = timelineViewTotalFrames(state);
  const int availableWidth = std::max(1, width - kTimelineLabelWidth - 32);
  const double pxPerFrame = timelinePixelsPerFrame(state, width);
  const auto visibleFrames = std::max<std::int64_t>(
      1, static_cast<std::int64_t>(std::ceil(availableWidth / std::max(0.01, pxPerFrame))));
  const double hUpper = static_cast<double>(std::max<std::int64_t>(totalFrames + visibleFrames, visibleFrames + 1));
  const double hPage = static_cast<double>(visibleFrames);
  const double hValue = static_cast<double>(state->timelineViewStartFrame);
  const double hStep = std::max(1.0, std::floor(10.0 / std::max(0.05, pxPerFrame)));
  const double hPageStep = std::max(hStep, hPage * 0.8);

  const auto trackCount = static_cast<int>(state->session.project().timeline().tracks().size());
  const auto visibleTracks = timelineScrollableTrackPage(state, height);
  const double vUpper = static_cast<double>(std::max(trackCount, visibleTracks));
  const double vPage = static_cast<double>(std::max(1, std::min(trackCount, visibleTracks)));
  const double vValue = static_cast<double>(state->timelineTrackOffset);
  const double vPageStep = static_cast<double>(std::max(1, visibleTracks - 1));

  state->updatingTimelineScrollbars = true;
  gtk_adjustment_configure(state->timelineHAdjustment,
                           hValue,
                           0.0,
                           hUpper,
                           hStep,
                           hPageStep,
                           hPage);
  gtk_adjustment_configure(state->timelineVAdjustment,
                           vValue,
                           0.0,
                           vUpper,
                           1.0,
                           vPageStep,
                           vPage);
  state->updatingTimelineScrollbars = false;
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

bool isTextTimelineClip(const tune::core::Clip &clip) {
  return clip.kind == tune::core::ClipKind::Text || clip.kind == tune::core::ClipKind::Subtitle;
}

bool isBaseVisualTimelineClip(const tune::core::Clip &clip) {
  return (clip.kind == tune::core::ClipKind::Video || clip.kind == tune::core::ClipKind::Image) &&
         clip.mediaPath.has_value();
}

bool isPlayableTimelineClip(const tune::core::Clip &clip) {
  return clip.kind == tune::core::ClipKind::Video ||
         clip.kind == tune::core::ClipKind::Audio ||
         clip.kind == tune::core::ClipKind::Image ||
         clip.kind == tune::core::ClipKind::Text ||
         clip.kind == tune::core::ClipKind::Subtitle;
}

bool clipHasStandalonePreviewMedia(const tune::core::Clip &clip) {
  if (isTextTimelineClip(clip)) {
    return true;
  }
  return clip.mediaPath.has_value();
}

bool clipContainsFrame(const tune::core::Clip &clip, std::int64_t frame) {
  const auto start = clip.start.frame();
  const auto end = start + clip.duration.frames();
  return frame >= start && frame < end;
}

double audioGainValueToLineY(double gainDb, double clipY, double clipH) {
  const double drawableTop = clipY + 7.0;
  const double drawableBottom = clipY + clipH - 7.0;
  const double gain = std::clamp(gainDb, kAudioGainMinDb, kAudioGainMaxDb);
  const double ratio = (kAudioGainMaxDb - gain) / (kAudioGainMaxDb - kAudioGainMinDb);
  return drawableTop + ratio * (drawableBottom - drawableTop);
}

double audioGainToLineY(const tune::core::Clip &clip, double clipY, double clipH) {
  return audioGainValueToLineY(clip.audioGainDb, clipY, clipH);
}

double audioGainFromLineY(double y, double clipY, double clipH) {
  const double drawableTop = clipY + 7.0;
  const double drawableBottom = clipY + clipH - 7.0;
  const double ratio = std::clamp((y - drawableTop) / std::max(1.0, drawableBottom - drawableTop), 0.0, 1.0);
  const double gain = kAudioGainMaxDb - ratio * (kAudioGainMaxDb - kAudioGainMinDb);
  return std::clamp(std::round(gain * 2.0) / 2.0, -60.0, 12.0);
}

bool isAudioVolumeKeyframe(const tune::core::ClipKeyframe &keyframe) {
  return keyframe.property == kAudioVolumeKeyframeProperty ||
         keyframe.property == "audio_gain" ||
         keyframe.property == "volume";
}

bool isHoldInterpolation(const std::string &interpolation) {
  return interpolation == "hold";
}

bool isCurveInterpolation(const std::string &interpolation) {
  return interpolation == "curve" ||
         interpolation.rfind("curve:", 0) == 0 ||
         interpolation == "smooth" ||
         interpolation == "bezier" ||
         interpolation == "ease" ||
         interpolation == "ease_in_out";
}

double curveHandleStrength(const std::string &interpolation) {
  if (interpolation.rfind("curve:", 0) == 0) {
    try {
      return std::clamp(std::stod(interpolation.substr(6)), 0.12, 0.85);
    } catch (const std::exception &) {
      return 0.42;
    }
  }
  return isCurveInterpolation(interpolation) ? 0.42 : 0.0;
}

std::string curveInterpolationValue(double strength) {
  std::ostringstream value;
  value << "curve:" << std::fixed << std::setprecision(2) << std::clamp(strength, 0.12, 0.85);
  return value.str();
}

double smoothCurveRatio(double t) {
  t = std::clamp(t, 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);
}

double cubicCurveRatio(double t, double strength) {
  t = std::clamp(t, 0.0, 1.0);
  strength = std::clamp(strength, 0.12, 0.85);
  double low = 0.0;
  double high = 1.0;
  auto bezierX = [&](double s) {
    const double inv = 1.0 - s;
    return 3.0 * inv * inv * s * strength +
           3.0 * inv * s * s * (1.0 - strength) +
           s * s * s;
  };
  for (int iteration = 0; iteration < 16; ++iteration) {
    const double mid = (low + high) * 0.5;
    if (bezierX(mid) < t) {
      low = mid;
    } else {
      high = mid;
    }
  }
  const double s = (low + high) * 0.5;
  return smoothCurveRatio(s);
}

double interpolationRatio(double t, const std::string &interpolation) {
  return isCurveInterpolation(interpolation) ? cubicCurveRatio(t, curveHandleStrength(interpolation))
                                             : std::clamp(t, 0.0, 1.0);
}

std::vector<int> audioVolumeKeyframeIndexes(const tune::core::Clip &clip) {
  std::vector<int> indexes;
  for (std::size_t index = 0; index < clip.keyframes.size(); ++index) {
    if (isAudioVolumeKeyframe(clip.keyframes.at(index))) {
      indexes.push_back(static_cast<int>(index));
    }
  }
  std::sort(indexes.begin(), indexes.end(), [&](int left, int right) {
    const auto &leftKey = clip.keyframes.at(static_cast<std::size_t>(left));
    const auto &rightKey = clip.keyframes.at(static_cast<std::size_t>(right));
    if (leftKey.frame == rightKey.frame) {
      return left < right;
    }
    return leftKey.frame < rightKey.frame;
  });
  return indexes;
}

double volumeKeyframeX(const tune::core::Clip &clip,
                       const tune::core::ClipKeyframe &keyframe,
                       double clipX,
                       double clipW) {
  const double duration = static_cast<double>(std::max<std::int64_t>(1, clip.duration.frames()));
  return clipX + std::clamp<double>(static_cast<double>(keyframe.frame) / duration, 0.0, 1.0) * clipW;
}

bool volumeCurveHandlePoint(const tune::core::Clip &clip,
                            const std::vector<int> &indexes,
                            int sortedIndex,
                            int side,
                            double clipX,
                            double clipW,
                            double audioY,
                            double audioH,
                            double &handleX,
                            double &handleY) {
  if (sortedIndex < 0 || sortedIndex >= static_cast<int>(indexes.size()) || (side != -1 && side != 1)) {
    return false;
  }

  const auto &keyframe = clip.keyframes.at(static_cast<std::size_t>(indexes.at(sortedIndex)));
  const double keyX = volumeKeyframeX(clip, keyframe, clipX, clipW);
  const double keyY = audioGainValueToLineY(keyframe.value, audioY, audioH);
  std::int64_t segmentFrames = 0;
  double strength = 0.42;

  if (side < 0) {
    if (sortedIndex == 0) {
      segmentFrames = std::max<std::int64_t>(1, keyframe.frame);
      strength = curveHandleStrength(keyframe.interpolation);
    } else {
      const auto &previous = clip.keyframes.at(static_cast<std::size_t>(indexes.at(sortedIndex - 1)));
      segmentFrames = std::max<std::int64_t>(1, keyframe.frame - previous.frame);
      strength = curveHandleStrength(previous.interpolation);
    }
    if (segmentFrames <= 1) {
      return false;
    }
    const double segmentW = static_cast<double>(segmentFrames) /
                            static_cast<double>(std::max<std::int64_t>(1, clip.duration.frames())) * clipW;
    handleX = keyX - std::clamp(segmentW * std::max(0.12, strength), 12.0, std::max(12.0, segmentW * 0.85));
    handleY = keyY;
    return true;
  }

  if (sortedIndex + 1 >= static_cast<int>(indexes.size())) {
    return false;
  }

  const auto &next = clip.keyframes.at(static_cast<std::size_t>(indexes.at(sortedIndex + 1)));
  segmentFrames = std::max<std::int64_t>(1, next.frame - keyframe.frame);
  strength = curveHandleStrength(keyframe.interpolation);
  const double segmentW = static_cast<double>(segmentFrames) /
                          static_cast<double>(std::max<std::int64_t>(1, clip.duration.frames())) * clipW;
  handleX = keyX + std::clamp(segmentW * std::max(0.12, strength), 12.0, std::max(12.0, segmentW * 0.85));
  handleY = keyY;
  return true;
}

int audioVolumeCurveHandleAtPoint(const tune::core::Clip &clip,
                                  double clipX,
                                  double clipW,
                                  double audioY,
                                  double audioH,
                                  double x,
                                  double y,
                                  int &side) {
  const auto indexes = audioVolumeKeyframeIndexes(clip);
  for (int sortedIndex = static_cast<int>(indexes.size()) - 1; sortedIndex >= 0; --sortedIndex) {
    for (int handleSide : {-1, 1}) {
      double handleX = 0.0;
      double handleY = 0.0;
      if (!volumeCurveHandlePoint(clip, indexes, sortedIndex, handleSide, clipX, clipW, audioY, audioH, handleX, handleY)) {
        continue;
      }
      if (std::abs(x - handleX) <= 9.0 && std::abs(y - handleY) <= 9.0) {
        side = handleSide;
        return indexes.at(sortedIndex);
      }
    }
  }
  side = 0;
  return -1;
}

double clipAudioGainAtLocalFrame(const tune::core::Clip &clip, std::int64_t localFrame) {
  const auto indexes = audioVolumeKeyframeIndexes(clip);
  if (indexes.empty()) {
    return clip.audioGainDb;
  }

  localFrame = std::clamp<std::int64_t>(localFrame, 0, std::max<std::int64_t>(0, clip.duration.frames() - 1));
  const auto &first = clip.keyframes.at(static_cast<std::size_t>(indexes.front()));
  if (localFrame < first.frame) {
    if (first.frame > 0 && isCurveInterpolation(first.interpolation)) {
      const double t = interpolationRatio(static_cast<double>(localFrame) / static_cast<double>(first.frame),
                                          first.interpolation);
      return std::clamp(clip.audioGainDb + (first.value - clip.audioGainDb) * t,
                        kAudioGainMinDb,
                        kAudioGainMaxDb);
    }
    return clip.audioGainDb;
  }
  if (localFrame == first.frame || indexes.size() == 1) {
    return std::clamp(first.value, kAudioGainMinDb, kAudioGainMaxDb);
  }

  for (std::size_t sortedIndex = 1; sortedIndex < indexes.size(); ++sortedIndex) {
    const auto &previous = clip.keyframes.at(static_cast<std::size_t>(indexes.at(sortedIndex - 1)));
    const auto &next = clip.keyframes.at(static_cast<std::size_t>(indexes.at(sortedIndex)));
    if (localFrame <= next.frame) {
      if (next.frame <= previous.frame || isHoldInterpolation(previous.interpolation)) {
        return std::clamp(previous.value, kAudioGainMinDb, kAudioGainMaxDb);
      }
      const double t = interpolationRatio(static_cast<double>(localFrame - previous.frame) /
                                              static_cast<double>(next.frame - previous.frame),
                                          previous.interpolation);
      return std::clamp(previous.value + (next.value - previous.value) * t,
                        kAudioGainMinDb,
                        kAudioGainMaxDb);
    }
  }

  const auto &last = clip.keyframes.at(static_cast<std::size_t>(indexes.back()));
  return std::clamp(last.value, kAudioGainMinDb, kAudioGainMaxDb);
}

double clipAudioGainAtTimelineFrame(const tune::core::Clip &clip, std::int64_t frame) {
  return clipAudioGainAtLocalFrame(clip, frame - clip.start.frame());
}

int audioVolumeKeyframeAtPoint(const tune::core::Clip &clip,
                               double clipX,
                               double clipW,
                               double audioY,
                               double audioH,
                               double x,
                               double y) {
  const auto indexes = audioVolumeKeyframeIndexes(clip);
  const double duration = static_cast<double>(std::max<std::int64_t>(1, clip.duration.frames()));
  for (auto reverseIt = indexes.rbegin(); reverseIt != indexes.rend(); ++reverseIt) {
    const auto &keyframe = clip.keyframes.at(static_cast<std::size_t>(*reverseIt));
    const double keyX = clipX + std::clamp<double>(static_cast<double>(keyframe.frame) / duration, 0.0, 1.0) * clipW;
    const double keyY = audioGainValueToLineY(keyframe.value, audioY, audioH);
    if (std::abs(x - keyX) <= 7.0 && std::abs(y - keyY) <= 7.0) {
      return *reverseIt;
    }
  }
  return -1;
}

bool mediaHasAudioStreamCached(AppState *state, const std::filesystem::path &path) {
  const auto key = path.string();
  if (const auto found = state->mediaAudioPresence.find(key); found != state->mediaAudioPresence.end()) {
    return found->second;
  }
  const bool hasAudio = mediaHasAudioStream(path);
  state->mediaAudioPresence[key] = hasAudio;
  return hasAudio;
}

bool clipAudioDetached(const AppState *state, const tune::core::Clip &clip) {
  if (clip.kind != tune::core::ClipKind::Video || !clip.mediaPath.has_value()) {
    return false;
  }
  return findAudioCompanion(state, *clip.mediaPath, clip.start, clip.duration).valid();
}

bool clipShowsInlineAudio(AppState *state, const tune::core::Clip &clip) {
  if (!clip.mediaPath.has_value() || !clip.audioEnabled) {
    return false;
  }
  if (clip.kind == tune::core::ClipKind::Audio) {
    return true;
  }
  if (clip.kind != tune::core::ClipKind::Video || clipAudioDetached(state, clip)) {
    return false;
  }
  return mediaHasAudioStreamCached(state, *clip.mediaPath);
}

void timelineAudioAreaForClip(const tune::core::Clip &clip,
                              double clipY,
                              double clipH,
                              double &audioY,
                              double &audioH) {
  if (clip.kind == tune::core::ClipKind::Video) {
    const double maxAudioH = std::min(84.0, std::max(18.0, clipH - 28.0));
    audioH = std::clamp(clipH * 0.44, 18.0, maxAudioH);
    audioY = clipY + clipH - audioH;
    return;
  }
  audioY = clipY;
  audioH = clipH;
}

void timelineVideoAreaForInlineAudio(double clipY,
                                     double clipH,
                                     double &videoY,
                                     double &videoH) {
  const double maxAudioH = std::min(84.0, std::max(18.0, clipH - 28.0));
  const double audioH = std::clamp(clipH * 0.44, 18.0, maxAudioH);
  videoY = clipY;
  videoH = std::max(20.0, clipH - audioH);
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

TimelineClipRef findTextOverlayAtFrame(const AppState *state, std::int64_t frame) {
  const auto &tracks = state->session.project().timeline().tracks();
  for (const auto &track : tracks) {
    if (track.muted) {
      continue;
    }
    for (const auto &clip : track.clips) {
      if (isTextTimelineClip(clip) && !clip.muted && clipContainsFrame(clip, frame)) {
        return {{track.id, clip.id}, &clip};
      }
    }
  }
  return {};
}

TimelineClipRef findVisualBaseBelowClipAtFrame(const AppState *state,
                                               const ClipSelection &overlaySelection,
                                               std::int64_t frame) {
  const auto &tracks = state->session.project().timeline().tracks();
  auto overlayTrack = std::find_if(tracks.begin(), tracks.end(), [&](const tune::core::Track &track) {
    return track.id == overlaySelection.trackId;
  });
  if (overlayTrack == tracks.end()) {
    return {};
  }

  for (auto trackIt = std::next(overlayTrack); trackIt != tracks.end(); ++trackIt) {
    if (trackIt->muted) {
      continue;
    }
    for (const auto &clip : trackIt->clips) {
      if (isBaseVisualTimelineClip(clip) && !clip.muted && clipContainsFrame(clip, frame)) {
        return {{trackIt->id, clip.id}, &clip};
      }
    }
  }
  return {};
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
  hit.trackIndex = timelineTrackIndexAtY(state, y);
  if (hit.onRuler || hit.trackIndex < 0 || hit.trackIndex >= static_cast<int>(tracks.size())) {
    return hit;
  }

  const auto &track = tracks.at(static_cast<std::size_t>(hit.trackIndex));
  const int trackY = timelineTrackYForIndex(state, hit.trackIndex);
  const int trackHeight = timelineTrackHeightForIndex(state, hit.trackIndex);
  hit.onTrackResize = std::abs(y - (trackY + trackHeight)) <= 5.0;
  if (hit.onTrackResize) {
    return hit;
  }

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
    if (clipShowsInlineAudio(state, clip)) {
      const double clipY = trackY + 6.0;
      const double clipH = trackHeight - 12.0;
      double audioY = clipY;
      double audioH = clipH;
      timelineAudioAreaForClip(clip, clipY, clipH, audioY, audioH);
      hit.onAudioArea = y >= audioY && y <= audioY + audioH;
      hit.keyframeIndex = audioVolumeCurveHandleAtPoint(clip, clipX, clipW, audioY, audioH, x, y, hit.curveHandleSide);
      hit.onVolumeCurveHandle = hit.keyframeIndex >= 0;
      if (hit.onVolumeCurveHandle) {
        return hit;
      }
      hit.keyframeIndex = audioVolumeKeyframeAtPoint(clip, clipX, clipW, audioY, audioH, x, y);
      hit.onVolumeKeyframe = hit.keyframeIndex >= 0;
      if (hit.onVolumeKeyframe) {
        return hit;
      }
      const auto localFrame = std::clamp<std::int64_t>(
          hit.frame - clip.start.frame(), 0, std::max<std::int64_t>(0, clip.duration.frames() - 1));
      const double automationY = audioGainValueToLineY(clipAudioGainAtLocalFrame(clip, localFrame), audioY, audioH);
      hit.onAudioGainLine = hit.onAudioArea && std::abs(y - automationY) <= 8.0;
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

bool loadTextTimelinePreview(AppState *state,
                             const ClipSelection &selection,
                             const tune::core::Clip &clip,
                             bool grabFocus) {
  if (state->textPreviewWidget == nullptr) {
    setPreviewError(state, "Text preview widget unavailable");
    return false;
  }

  auto *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->textPreviewWidget));
  const std::string text = clip.name;
  state->updatingTextPreview = true;
  gtk_text_buffer_set_text(buffer, text.c_str(), -1);
  state->updatingTextPreview = false;
  state->textPreviewDirty = false;
  state->loadedTextClip = selection;
  applyTextPreviewTransform(state, clip);
  setTextPreviewEditing(state, false);
  showTextPreviewWidget(state);
  if (grabFocus) {
    updateTextPreviewCursor(state);
  }
  state->lastPreviewError.clear();
  setStatus(state, clipKindName(clip.kind) + " text ready in viewer");
  return true;
}

bool syncTextOverlayAtPlayhead(AppState *state) {
  auto overlay = findTextOverlayAtFrame(state, state->playheadFrame);
  if (!overlay.valid()) {
    hideTextPreviewWidget(state);
    return false;
  }

  if (state->loadedTextClip.trackId == overlay.selection.trackId &&
      state->loadedTextClip.clipId == overlay.selection.clipId) {
    applyTextPreviewTransform(state, *overlay.clip);
    showTextPreviewWidget(state);
    return true;
  }

  return loadTextTimelinePreview(state, overlay.selection, *overlay.clip, false);
}

TimelineClipRef findVideoCompanionForAudioClip(const AppState *state,
                                               const ClipSelection &audioSelection,
                                               const tune::core::Clip &audioClip) {
  if (audioClip.kind != tune::core::ClipKind::Audio ||
      !audioClip.mediaPath.has_value() ||
      tune::media::guessMediaKind(*audioClip.mediaPath) != tune::media::MediaKind::Video) {
    return {};
  }

  for (const auto &track : state->session.project().timeline().tracks()) {
    for (const auto &clip : track.clips) {
      if (track.id == audioSelection.trackId && clip.id == audioSelection.clipId) {
        continue;
      }
      if (clip.kind == tune::core::ClipKind::Video &&
          clip.mediaPath.has_value() &&
          *clip.mediaPath == *audioClip.mediaPath &&
          clip.start.frame() == audioClip.start.frame() &&
          clip.duration.frames() == audioClip.duration.frames()) {
        return {{track.id, clip.id}, &clip};
      }
    }
  }
  return {};
}

bool loadTimelineClipPreview(AppState *state, const TimelineClipRef &ref, bool autoplay) {
  state->lastPreviewError.clear();
  if (!ref.valid()) {
    return false;
  }

  if (ref.clip->kind == tune::core::ClipKind::Audio) {
    auto videoCompanion = findVideoCompanionForAudioClip(state, ref.selection, *ref.clip);
    if (videoCompanion.valid()) {
      return loadTimelineClipPreview(state, videoCompanion, autoplay);
    }
  }

  if (isTextTimelineClip(*ref.clip)) {
    const auto overlaySelection = ref.selection;
    auto base = findVisualBaseBelowClipAtFrame(state, overlaySelection, state->playheadFrame);
    if (base.valid()) {
      loadTimelineClipPreview(state, base, autoplay);
    } else {
      if (state->playbin != nullptr) {
        gst_element_set_state(state->playbin, GST_STATE_READY);
      }
      if (state->imagePreviewWidget != nullptr) {
        gtk_widget_hide(state->imagePreviewWidget);
      }
      if (state->videoCanvas != nullptr) {
        gtk_widget_show(state->videoCanvas);
      }
      if (state->videoWidget != nullptr) {
        gtk_widget_show(state->videoWidget);
      }
      resetViewerVideoTransform(state);
      state->loadedTimelineClip.clear();
      state->loadedPreviewPath.clear();
      state->pendingPreviewSeek = false;
      state->pendingPreviewSeekNs = 0;
    }
    state->selectedClip = ref.selection;
    state->selectedTrackId = ref.selection.trackId;
    return loadTextTimelinePreview(state, overlaySelection, *ref.clip, true);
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
  refreshViewerVisualTransform(state);
  if (ref.clip->kind == tune::core::ClipKind::Image) {
    return true;
  }
  setPreviewAudioGain(state, clipAudioGainAtTimelineFrame(*ref.clip, state->playheadFrame));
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
  const bool loaded = loadTimelineClipPreview(state, ref, autoplay);
  if (loaded) {
    const auto *clip = state->loadedTimelineClip.valid()
                           ? state->session.project().timeline().findClip(state->loadedTimelineClip.trackId,
                                                                          state->loadedTimelineClip.clipId)
                           : nullptr;
    if (clip != nullptr) {
      setPreviewAudioGain(state, clipAudioGainAtTimelineFrame(*clip, state->playheadFrame));
    }
    syncTextOverlayAtPlayhead(state);
  }
  return loaded;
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
  state->dragKeyframeIndex = -1;
  state->dragCurveHandleSide = 0;
  state->dragTrackId.clear();
  state->dragTrackStartIndex = -1;
  state->dragTrackTargetIndex = -1;
  state->dragTrackStartHeight = kTimelineTrackHeight;
  state->dragTrackStartY = 0.0;
  state->dragStartFrame = 0;
  state->dragAppliedDelta = 0;
  state->dragChanged = false;
  state->lastDragViewerSyncUs = 0;
  state->lastDragStatusUs = 0;
}

bool sameSelection(const ClipSelection &left, const ClipSelection &right) {
  return left.trackId == right.trackId && left.clipId == right.clipId;
}

void resetTimelineCursor(GtkWidget *widget) {
  if (widget == nullptr || !gtk_widget_get_realized(widget)) {
    return;
  }
  if (auto *window = gtk_widget_get_window(widget); window != nullptr) {
    gdk_window_set_cursor(window, nullptr);
  }
}

void setTimelineCursor(GtkWidget *widget, GdkCursorType fallbackCursor, const char *namedCursor = nullptr) {
  if (widget == nullptr || !gtk_widget_get_realized(widget)) {
    return;
  }

  auto *display = gtk_widget_get_display(widget);
  auto *cursor = namedCursor == nullptr ? nullptr : gdk_cursor_new_from_name(display, namedCursor);
  if (cursor == nullptr) {
    cursor = gdk_cursor_new_for_display(display, fallbackCursor);
  }
  if (cursor == nullptr) {
    return;
  }

  if (auto *window = gtk_widget_get_window(widget); window != nullptr) {
    gdk_window_set_cursor(window, cursor);
  }
  g_object_unref(cursor);
}

GdkCursor *timelineBladeCursor(GtkWidget *widget) {
  if (widget == nullptr) {
    return nullptr;
  }

  static GdkDisplay *cachedDisplay = nullptr;
  static GdkCursor *cachedCursor = nullptr;
  auto *display = gtk_widget_get_display(widget);
  if (display == nullptr) {
    return nullptr;
  }
  if (cachedCursor != nullptr && cachedDisplay == display) {
    return cachedCursor;
  }
  if (cachedCursor != nullptr) {
    g_object_unref(cachedCursor);
    cachedCursor = nullptr;
  }

  const auto path = iconPath("scissors");
  if (std::filesystem::exists(path)) {
    GError *error = nullptr;
    auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(path.string().c_str(), 24, 24, TRUE, &error);
    if (pixbuf != nullptr) {
      cachedCursor = gdk_cursor_new_from_pixbuf(display, pixbuf, 6, 6);
      g_object_unref(pixbuf);
    } else if (error != nullptr) {
      g_error_free(error);
    }
  }

  if (cachedCursor == nullptr) {
    cachedCursor = gdk_cursor_new_for_display(display, GDK_CROSSHAIR);
  }
  cachedDisplay = display;
  return cachedCursor;
}

void setTimelineBladeCursor(GtkWidget *widget) {
  if (widget == nullptr || !gtk_widget_get_realized(widget)) {
    return;
  }
  auto *cursor = timelineBladeCursor(widget);
  if (cursor == nullptr) {
    setTimelineCursor(widget, GDK_CROSSHAIR, "crosshair");
    return;
  }
  if (auto *window = gtk_widget_get_window(widget); window != nullptr) {
    gdk_window_set_cursor(window, cursor);
  }
}

bool isBladeCursorClipKind(tune::core::ClipKind kind) {
  return kind == tune::core::ClipKind::Video ||
         kind == tune::core::ClipKind::Audio ||
         kind == tune::core::ClipKind::Image;
}

void clearTimelineHover(AppState *state, GtkWidget *widget) {
  const bool changed = state->hoverTimelineMode != TimelineDragMode::None ||
                       state->hoverTimelineClip.valid() ||
                       !state->hoverTimelineTrackId.empty() ||
                       state->hoverTimelineFrame >= 0;
  state->hoverTimelineMode = TimelineDragMode::None;
  state->hoverTimelineClip.clear();
  state->hoverTimelineTrackId.clear();
  state->hoverTimelineFrame = -1;
  resetTimelineCursor(widget);
  if (changed && state->timelineArea != nullptr) {
    gtk_widget_queue_draw(state->timelineArea);
  }
}

bool updateTimelineHover(AppState *state, GtkWidget *widget, double x, double y) {
  const auto previousMode = state->hoverTimelineMode;
  const auto previousClip = state->hoverTimelineClip;
  const auto previousTrackId = state->hoverTimelineTrackId;
  const auto previousFrame = state->hoverTimelineFrame;

  state->hoverTimelineMode = TimelineDragMode::None;
  state->hoverTimelineClip.clear();
  state->hoverTimelineTrackId.clear();
  state->hoverTimelineFrame = -1;

  const auto hit = hitTestTimeline(widget, state, x, y);
  const auto *clip = hit.onClip ? state->session.project().timeline().findClip(hit.selection.trackId,
                                                                               hit.selection.clipId)
                                : nullptr;
  if (hit.onTrackResize) {
    const auto &tracks = state->session.project().timeline().tracks();
    if (hit.trackIndex >= 0 && hit.trackIndex < static_cast<int>(tracks.size())) {
      state->hoverTimelineMode = TimelineDragMode::TrackResize;
      state->hoverTimelineTrackId = tracks.at(static_cast<std::size_t>(hit.trackIndex)).id;
      state->hoverTimelineFrame = hit.frame;
      setTimelineCursor(widget, GDK_SB_V_DOUBLE_ARROW, "ns-resize");
    }
  } else if (hit.onVolumeCurveHandle) {
    state->hoverTimelineMode = TimelineDragMode::VolumeCurveHandle;
    state->hoverTimelineClip = hit.selection;
    state->hoverTimelineFrame = hit.frame;
    setTimelineCursor(widget, GDK_SB_H_DOUBLE_ARROW, "ew-resize");
  } else if (hit.onVolumeKeyframe) {
    state->hoverTimelineMode = TimelineDragMode::VolumeKeyframe;
    state->hoverTimelineClip = hit.selection;
    state->hoverTimelineFrame = hit.frame;
    setTimelineCursor(widget, GDK_FLEUR, "move");
  } else if (state->tool == ToolMode::Blade && clip != nullptr && isBladeCursorClipKind(clip->kind)) {
    state->hoverTimelineMode = TimelineDragMode::None;
    state->hoverTimelineClip = hit.selection;
    state->hoverTimelineFrame = hit.frame;
    setTimelineBladeCursor(widget);
  } else if (hit.onClip && hit.onLeftEdge) {
    state->hoverTimelineMode = TimelineDragMode::TrimStart;
    state->hoverTimelineClip = hit.selection;
    state->hoverTimelineFrame = hit.frame;
    setTimelineCursor(widget, GDK_SB_H_DOUBLE_ARROW, "ew-resize");
  } else if (hit.onClip && hit.onRightEdge) {
    state->hoverTimelineMode = TimelineDragMode::TrimEnd;
    state->hoverTimelineClip = hit.selection;
    state->hoverTimelineFrame = hit.frame;
    setTimelineCursor(widget, GDK_SB_H_DOUBLE_ARROW, "ew-resize");
  } else {
    resetTimelineCursor(widget);
  }

  const bool changed = previousMode != state->hoverTimelineMode ||
                       !sameSelection(previousClip, state->hoverTimelineClip) ||
                       previousTrackId != state->hoverTimelineTrackId ||
                       previousFrame != state->hoverTimelineFrame;
  if (changed) {
    gtk_widget_queue_draw(widget);
  }
  return changed;
}

void resetTimelineView(AppState *state) {
  state->timelineZoom = 1.0;
  state->timelineTrackHeight = kTimelineTrackHeight;
  state->timelineTrackHeights.clear();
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

void setInspectorPageVisible(AppState *state, GtkWidget *page, bool visible) {
  if (state->inspectorNotebook == nullptr || page == nullptr) {
    return;
  }
  if (visible) {
    gtk_widget_show(page);
  } else {
    gtk_widget_hide(page);
  }
  if (auto *label = gtk_notebook_get_tab_label(GTK_NOTEBOOK(state->inspectorNotebook), page); label != nullptr) {
    gtk_widget_set_visible(label, visible);
  }
}

int inspectorPageIndex(AppState *state, GtkWidget *page) {
  if (state->inspectorNotebook == nullptr || page == nullptr) {
    return -1;
  }
  return gtk_notebook_page_num(GTK_NOTEBOOK(state->inspectorNotebook), page);
}

void setInspectorCurrentVisiblePage(AppState *state,
                                    GtkWidget *firstVisiblePage,
                                    const std::vector<GtkWidget *> &visiblePages) {
  if (state->inspectorNotebook == nullptr || firstVisiblePage == nullptr) {
    return;
  }

  const int currentIndex = gtk_notebook_get_current_page(GTK_NOTEBOOK(state->inspectorNotebook));
  auto *currentPage = currentIndex >= 0 ? gtk_notebook_get_nth_page(GTK_NOTEBOOK(state->inspectorNotebook), currentIndex) : nullptr;
  const bool currentStillVisible =
      std::find(visiblePages.begin(), visiblePages.end(), currentPage) != visiblePages.end();
  if (!currentStillVisible) {
    gtk_notebook_set_current_page(GTK_NOTEBOOK(state->inspectorNotebook), inspectorPageIndex(state, firstVisiblePage));
  }
}

void configureInspectorTabs(AppState *state, const tune::core::Clip *clip) {
  if (state->inspectorNotebook == nullptr) {
    return;
  }

  bool showVideo = false;
  bool showAudio = false;
  bool showText = false;
  bool showColor = false;
  bool showInfo = true;
  GtkWidget *firstVisible = state->infoInspectorPage;
  std::vector<GtkWidget *> visiblePages;

  if (clip != nullptr) {
    switch (clip->kind) {
    case tune::core::ClipKind::Video:
      showVideo = true;
      showAudio = true;
      showColor = true;
      showInfo = true;
      firstVisible = state->videoInspectorPage;
      visiblePages = {state->videoInspectorPage, state->colorInspectorPage, state->audioInspectorPage, state->infoInspectorPage};
      break;
    case tune::core::ClipKind::Image:
      showVideo = true;
      showInfo = true;
      firstVisible = state->videoInspectorPage;
      visiblePages = {state->videoInspectorPage, state->infoInspectorPage};
      break;
    case tune::core::ClipKind::Text:
    case tune::core::ClipKind::Subtitle:
      showText = true;
      showInfo = false;
      firstVisible = state->textInspectorPage;
      visiblePages = {state->textInspectorPage};
      break;
    case tune::core::ClipKind::Audio:
      showAudio = true;
      showInfo = true;
      firstVisible = state->audioInspectorPage;
      visiblePages = {state->audioInspectorPage, state->infoInspectorPage};
      break;
    case tune::core::ClipKind::Gap:
    case tune::core::ClipKind::Adjustment:
      visiblePages = {state->infoInspectorPage};
      break;
    }
  } else {
    visiblePages = {state->infoInspectorPage};
  }

  setInspectorPageVisible(state, state->videoInspectorPage, showVideo);
  setInspectorPageVisible(state, state->colorInspectorPage, showColor);
  setInspectorPageVisible(state, state->audioInspectorPage, showAudio);
  setInspectorPageVisible(state, state->textInspectorPage, showText);
  setInspectorPageVisible(state, state->infoInspectorPage, showInfo);
  setInspectorCurrentVisiblePage(state, firstVisible, visiblePages);
}

void setSpinValue(GtkWidget *spin, double value) {
  if (spin != nullptr) {
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), value);
  }
}

void setComboActiveId(GtkWidget *combo, const std::string &id, const char *fallback) {
  if (combo == nullptr) {
    return;
  }
  if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), id.c_str()) && fallback != nullptr) {
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), fallback);
  }
}

void setColorButtonValue(GtkWidget *button, const std::string &color) {
  if (button == nullptr) {
    return;
  }
  GdkRGBA rgba = rgbaFromTextColor(color);
  gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(button), &rgba);
}

void updateInspectorControls(AppState *state, const tune::core::Clip *clip) {
  state->updatingInspector = true;
  configureInspectorTabs(state, clip);

  if (clip != nullptr) {
    setSpinValue(state->inspectorScaleSpin, clip->scalePercent);
    setSpinValue(state->inspectorPositionXSpin, clip->positionX);
    setSpinValue(state->inspectorPositionYSpin, clip->positionY);
	    setSpinValue(state->inspectorRotationSpin, clip->rotationDegrees);
	    setSpinValue(state->inspectorOpacitySpin, clip->opacityPercent);
	    setComboActiveId(state->inspectorBlendModeCombo, clip->blendMode, "normal");
	    setSpinValue(state->inspectorCropLeftSpin, clip->cropLeftPercent);
	    setSpinValue(state->inspectorCropRightSpin, clip->cropRightPercent);
	    setSpinValue(state->inspectorCropTopSpin, clip->cropTopPercent);
	    setSpinValue(state->inspectorCropBottomSpin, clip->cropBottomPercent);
	    setSpinValue(state->inspectorColorExposureSpin, clip->colorCorrection.exposure);
	    setSpinValue(state->inspectorColorContrastSpin, clip->colorCorrection.contrast);
	    setSpinValue(state->inspectorColorSaturationSpin, clip->colorCorrection.saturation);
	    setSpinValue(state->inspectorColorTemperatureSpin, clip->colorCorrection.temperature);
	    setSpinValue(state->inspectorColorTintSpin, clip->colorCorrection.tint);
	    setSpinValue(state->inspectorColorHighlightsSpin, clip->colorCorrection.highlights);
	    setSpinValue(state->inspectorColorMidtonesSpin, clip->colorCorrection.midtones);
	    setSpinValue(state->inspectorColorShadowsSpin, clip->colorCorrection.shadows);
	    setSpinValue(state->inspectorSpeedSpin, clip->playbackRate);
    setSpinValue(state->inspectorAudioGainSpin, clip->audioGainDb);
    setSpinValue(state->inspectorAudioFadeInSpin, static_cast<double>(clip->audioFadeInFrames));
    setSpinValue(state->inspectorAudioFadeOutSpin, static_cast<double>(clip->audioFadeOutFrames));
    setSpinValue(state->inspectorTextScaleSpin, clip->scalePercent);
    setSpinValue(state->inspectorTextPositionXSpin, clip->positionX);
    setSpinValue(state->inspectorTextPositionYSpin, clip->positionY);
    setSpinValue(state->inspectorTextOpacitySpin, clip->opacityPercent);
    setSpinValue(state->inspectorTextBorderWidthSpin, clip->textBorderWidth);
    setSpinValue(state->inspectorTextAlphaSpin, clip->textOpacityPercent);
    setComboActiveId(state->inspectorTextFontCombo, clip->textFontFamily, "Sans");
    setComboActiveId(state->inspectorTextLayoutCombo, clip->textLayout, "straight");
    setColorButtonValue(state->inspectorTextColorButton, clip->textColor);
    setColorButtonValue(state->inspectorTextBorderColorButton, clip->textBorderColor);

    if (state->inspectorReverseCheck != nullptr) {
      gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state->inspectorReverseCheck), clip->reverse);
    }
    if (state->inspectorTextBorderCheck != nullptr) {
      gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state->inspectorTextBorderCheck), clip->textBorderWidth > 0.0);
    }
    if (state->inspectorTextEditor != nullptr && isTextTimelineClip(*clip)) {
      auto *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->inspectorTextEditor));
      gtk_text_buffer_set_text(buffer, clip->name.c_str(), -1);
    }
  } else if (state->inspectorTextEditor != nullptr) {
    auto *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->inspectorTextEditor));
    gtk_text_buffer_set_text(buffer, "", -1);
  }

  state->updatingInspector = false;
}

void refreshInspector(AppState *state) {
  std::ostringstream out;
  const auto &settings = state->session.project().settings();
  const auto &timeline = state->session.project().timeline();
  const auto *clip = selectedClip(state);
  updateInspectorControls(state, clip);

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
	    out << "Blend: " << clip->blendMode << "\n";
	    out << "Crop L/R/T/B: " << clip->cropLeftPercent << "/"
	        << clip->cropRightPercent << "/" << clip->cropTopPercent << "/"
	        << clip->cropBottomPercent << "%\n";
	    out << "Color Grade: exposure " << clip->colorCorrection.exposure
	        << ", contrast " << clip->colorCorrection.contrast
	        << ", saturation " << clip->colorCorrection.saturation << "\n";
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
  updateTimelinePositionLabel(state);
  updateTimelineScrollbars(state);
  if (state->timelineArea != nullptr) {
    gtk_widget_queue_draw(state->timelineArea);
  }
}

void refreshTimelineDuringDrag(AppState *state) {
  updateTimelinePositionLabel(state);
  if (state->timelineArea != nullptr) {
    gtk_widget_queue_draw(state->timelineArea);
  }
}

bool timelineFastInteractionActive(const AppState *state) {
  return state != nullptr &&
         (state->dragMode != TimelineDragMode::None ||
          state->textPreviewDragging ||
          state->textPreviewDragCandidate);
}

bool shouldRunDragViewerSync(AppState *state) {
  const gint64 now = g_get_monotonic_time();
  if (state->lastDragViewerSyncUs == 0 || now - state->lastDragViewerSyncUs >= 80000) {
    state->lastDragViewerSyncUs = now;
    return true;
  }
  return false;
}

void setDragStatus(AppState *state, const std::string &message) {
  const gint64 now = g_get_monotonic_time();
  if (state->lastDragStatusUs != 0 && now - state->lastDragStatusUs < 90000) {
    return;
  }
  state->lastDragStatusUs = now;
  setStatus(state, message);
}

void updateTimelinePositionLabel(AppState *state) {
  if (state->timelinePositionLabel == nullptr) {
    return;
  }

  std::string activeTrackId = state->selectedClip.valid() ? state->selectedClip.trackId : state->selectedTrackId;
  int lineNumber = 0;
  const auto &tracks = state->session.project().timeline().tracks();
  for (std::size_t index = 0; index < tracks.size(); ++index) {
    if (tracks.at(index).id == activeTrackId) {
      lineNumber = static_cast<int>(index) + 1;
      break;
    }
  }

  std::ostringstream label;
  label << "<span size=\"smaller\">FRAME</span> "
        << "<span font_family=\"monospace\" weight=\"bold\">"
        << std::setw(6) << std::setfill('0') << std::max<std::int64_t>(0, state->playheadFrame)
        << "</span>"
        << "    "
        << "<span size=\"smaller\">LINE</span> "
        << "<span font_family=\"monospace\" weight=\"bold\">"
        << std::setfill('0') << std::setw(2) << std::max(0, lineNumber)
        << "</span>";
  gtk_label_set_markup(GTK_LABEL(state->timelinePositionLabel), label.str().c_str());
  std::ostringstream tooltip;
  tooltip << "Frame " << std::setw(6) << std::setfill('0') << std::max<std::int64_t>(0, state->playheadFrame)
          << " | Line " << std::setfill('0') << std::setw(2) << std::max(0, lineNumber);
  gtk_widget_set_tooltip_text(state->timelinePositionLabel, tooltip.str().c_str());
}

void refreshAll(AppState *state) {
  refreshProjectLabel(state);
  refreshInspector(state);
  refreshTimeline(state);
  rebuildTimelineIndex(state);
  refreshViewerVisualTransform(state);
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

GdkPixbuf *scalePixbufToFit(GdkPixbuf *pixbuf, int maxWidth, int maxHeight) {
  if (pixbuf == nullptr || maxWidth <= 0 || maxHeight <= 0) {
    return nullptr;
  }

  const int width = gdk_pixbuf_get_width(pixbuf);
  const int height = gdk_pixbuf_get_height(pixbuf);
  if (width <= 0 || height <= 0) {
    return nullptr;
  }

  const double scale = std::min(static_cast<double>(maxWidth) / static_cast<double>(width),
                                static_cast<double>(maxHeight) / static_cast<double>(height));
  const int scaledWidth = std::max(1, static_cast<int>(std::lround(width * scale)));
  const int scaledHeight = std::max(1, static_cast<int>(std::lround(height * scale)));
  return gdk_pixbuf_scale_simple(pixbuf, scaledWidth, scaledHeight, GDK_INTERP_BILINEAR);
}

GtkWidget *makeMediaPreviewPlaceholder(const char *labelText) {
  auto *label = gtk_label_new(labelText);
  gtk_style_context_add_class(gtk_widget_get_style_context(label), "media-preview-placeholder");
  gtk_widget_set_halign(label, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
  return label;
}

GtkWidget *makeMediaPreviewWidget(AppState *state, const MediaItem &item) {
  auto *frame = gtk_frame_new(nullptr);
  gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_NONE);
  gtk_widget_set_size_request(frame, 100, 58);
  gtk_style_context_add_class(gtk_widget_get_style_context(frame), "media-preview-thumb");

  GtkWidget *child = nullptr;
  GdkPixbuf *pixbuf = nullptr;
  const double fps = std::max(1.0, state->session.project().settings().frameRate.asDouble());
  if (item.kind == tune::media::MediaKind::Video) {
    pixbuf = timelineThumbnailPixbuf(state, item.path, tune::core::ClipKind::Video, 0, fps);
  } else if (item.kind == tune::media::MediaKind::Image) {
    pixbuf = timelineThumbnailPixbuf(state, item.path, tune::core::ClipKind::Image, 0, fps);
  }

  if (pixbuf != nullptr) {
    auto *scaled = scalePixbufToFit(pixbuf, 96, 54);
    child = gtk_image_new_from_pixbuf(scaled != nullptr ? scaled : pixbuf);
    if (scaled != nullptr) {
      g_object_unref(scaled);
    }
    gtk_widget_set_halign(child, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(child, GTK_ALIGN_CENTER);
  } else {
    switch (item.kind) {
    case tune::media::MediaKind::Video:
      child = makeMediaPreviewPlaceholder("VIDEO");
      break;
    case tune::media::MediaKind::Audio:
      child = makeMediaPreviewPlaceholder("AUDIO");
      break;
    case tune::media::MediaKind::Image:
      child = makeMediaPreviewPlaceholder("IMAGE");
      break;
    case tune::media::MediaKind::Subtitle:
      child = makeMediaPreviewPlaceholder("TEXT");
      break;
    case tune::media::MediaKind::Unknown:
      child = makeMediaPreviewPlaceholder("MEDIA");
      break;
    }
  }

  gtk_container_add(GTK_CONTAINER(frame), child);
  return frame;
}

GtkWidget *makeMediaListRow(AppState *state, const MediaItem &item) {
  auto *row = gtk_list_box_row_new();
  auto *container = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_style_context_add_class(gtk_widget_get_style_context(container), "media-row");
  gtk_container_add(GTK_CONTAINER(row), container);

  gtk_box_pack_start(GTK_BOX(container), makeMediaPreviewWidget(state, item), FALSE, FALSE, 0);

  auto *meta = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  gtk_widget_set_hexpand(meta, TRUE);
  gtk_widget_set_valign(meta, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(container), meta, TRUE, TRUE, 0);

  auto *title = gtk_label_new(item.path.filename().string().c_str());
  gtk_label_set_xalign(GTK_LABEL(title), 0.0F);
  gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_MIDDLE);
  gtk_label_set_single_line_mode(GTK_LABEL(title), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(title), 24);
  gtk_style_context_add_class(gtk_widget_get_style_context(title), "media-title");
  gtk_widget_set_hexpand(title, TRUE);
  gtk_box_pack_start(GTK_BOX(meta), title, FALSE, FALSE, 0);

  auto *kind = gtk_label_new(tune::media::mediaKindName(item.kind).c_str());
  gtk_label_set_xalign(GTK_LABEL(kind), 0.0F);
  gtk_style_context_add_class(gtk_widget_get_style_context(kind), "media-kind");
  gtk_box_pack_start(GTK_BOX(meta), kind, FALSE, FALSE, 0);

  gtk_widget_set_tooltip_text(row, item.path.string().c_str());
  return row;
}

void setMediaIndexData(GtkWidget *widget, int mediaIndex) {
  if (widget == nullptr) {
    return;
  }
  g_object_set_data(G_OBJECT(widget), "media-index", GINT_TO_POINTER(mediaIndex));
  g_object_set_data(G_OBJECT(widget), "media-index-valid", GINT_TO_POINTER(1));
}

int mediaIndexFromWidget(GtkWidget *widget) {
  for (auto *current = widget; current != nullptr; current = gtk_widget_get_parent(current)) {
    if (g_object_get_data(G_OBJECT(current), "media-index-valid") != nullptr) {
      return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(current), "media-index"));
    }
  }
  return -1;
}

GtkListBoxRow *mediaRowFromWidget(GtkWidget *widget) {
  for (auto *current = widget; current != nullptr; current = gtk_widget_get_parent(current)) {
    if (GTK_IS_LIST_BOX_ROW(current)) {
      return GTK_LIST_BOX_ROW(current);
    }
  }
  return nullptr;
}

void attachMediaDragSource(GtkWidget *widget, int mediaIndex, AppState *state) {
  if (widget == nullptr) {
    return;
  }

  setMediaIndexData(widget, mediaIndex);
  gtk_widget_add_events(widget, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK);
  gtk_drag_source_set(widget, GDK_BUTTON1_MASK, kMediaDragTargets, 1, GDK_ACTION_COPY);
  g_signal_connect(widget, "button-press-event", G_CALLBACK(onMediaListButtonPress), state);
  g_signal_connect(widget, "button-release-event", G_CALLBACK(onMediaListButtonRelease), state);
  g_signal_connect(widget, "drag-data-get", G_CALLBACK(onMediaDragDataGet), state);

  if (!GTK_IS_CONTAINER(widget)) {
    return;
  }

  GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
  for (GList *item = children; item != nullptr; item = item->next) {
    attachMediaDragSource(GTK_WIDGET(item->data), mediaIndex, state);
  }
  g_list_free(children);
}

void rebuildMediaList(AppState *state) {
  clearListBox(state->mediaList);
  for (std::size_t index = 0; index < state->media.size(); ++index) {
    const auto &item = state->media.at(index);
    auto *row = makeMediaListRow(state, item);
    attachMediaDragSource(row, static_cast<int>(index), state);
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

double effectParameterDefault(const tune::effects::EffectDefinition &effect,
                              const std::string &parameterId,
                              double fallback) {
  const auto it = std::find_if(effect.parameters.begin(), effect.parameters.end(), [&](const auto &parameter) {
    return parameter.id == parameterId;
  });
  return it == effect.parameters.end() ? fallback : it->defaultValue;
}

std::string roleToken(std::string value) {
  if (value.empty()) {
    return "text";
  }
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
    if (std::isalnum(ch) != 0) {
      return static_cast<char>(std::tolower(ch));
    }
    return '-';
  });
  return value;
}

tune::core::Track *titleTargetTrack(AppState *state) {
  auto &timeline = state->session.project().timeline();
  if (!timeline.tracks().empty() && timeline.tracks().front().type == tune::core::TrackType::Video) {
    return &timeline.tracks().front();
  }
  for (auto &track : timeline.tracks()) {
    if (track.type == tune::core::TrackType::Video && !track.locked) {
      return &track;
    }
  }
  return &timeline.addTrack(tune::core::TrackType::Video, "Titles");
}

void applyTitlePresetDefaults(tune::core::Clip &title, const tune::effects::EffectDefinition &preset) {
  title.scalePercent = effectParameterDefault(preset, "size", 72.0);
  title.opacityPercent = effectParameterDefault(preset, "opacity", 100.0);
  title.textFontFamily = "Sans";
  title.textColor = "#ffffff";
  title.textBorderColor = "#000000";
  title.textBorderWidth = 0.0;
  title.textOpacityPercent = 100.0;
  title.textLayout = "straight";
  title.positionX = 0.0;
  title.positionY = 0.0;

  if (preset.id == "title.lower_third" || preset.id == "title.news_lower_third") {
    title.positionX = -420.0;
    title.positionY = 300.0;
    title.scalePercent = effectParameterDefault(preset, "size", 48.0);
    title.textBorderWidth = 2.0;
  } else if (preset.id == "title.subtitle" || preset.id == "title.caption_box") {
    title.positionY = 360.0;
    title.scalePercent = effectParameterDefault(preset, "size", 42.0);
    title.textBorderWidth = 3.0;
  } else if (preset.id == "title.big_center" || preset.id == "title.impact") {
    title.scalePercent = effectParameterDefault(preset, "size", 110.0);
    title.textFontFamily = "Impact";
    title.textBorderWidth = 4.0;
  } else if (preset.id == "title.quote") {
    title.positionY = -60.0;
    title.scalePercent = effectParameterDefault(preset, "size", 64.0);
    title.textFontFamily = "Serif";
  } else if (preset.id == "title.badge" || preset.id == "title.social_handle") {
    title.positionY = 270.0;
    title.scalePercent = effectParameterDefault(preset, "size", 46.0);
    title.textLayout = "arc";
  } else if (preset.id == "title.callout") {
    title.positionX = 360.0;
    title.positionY = -120.0;
    title.scalePercent = effectParameterDefault(preset, "size", 42.0);
  } else if (preset.id == "title.credits" || preset.id == "title.credit_roll") {
    title.duration = tune::core::FrameDuration(240);
    title.scalePercent = effectParameterDefault(preset, "size", 44.0);
  } else if (preset.id == "title.neon") {
    title.textColor = "#6ffcff";
    title.textBorderColor = "#1d4ed8";
    title.textBorderWidth = 3.0;
  } else if (preset.id == "title.glitch") {
    title.textColor = "#ff4fd8";
    title.textBorderColor = "#00f5ff";
    title.textBorderWidth = 2.0;
  }
}

void addTextPresetToTimeline(AppState *state, const std::string &effectId) {
  const auto *preset = state->session.effects().find(effectId);
  if (preset == nullptr || preset->kind != tune::effects::AssetKind::Title) {
    setStatus(state, "Text style unavailable");
    return;
  }

  auto *targetTrack = titleTargetTrack(state);
  if (targetTrack == nullptr) {
    setStatus(state, "Cannot create text timeline");
    return;
  }

  auto &timeline = state->session.project().timeline();
  tune::core::Clip title;
  title.name = preset->name;
  title.kind = preset->id == "title.subtitle" || preset->id == "title.caption_box"
                   ? tune::core::ClipKind::Subtitle
                   : tune::core::ClipKind::Text;
  title.start = tune::core::FrameTime(std::max<std::int64_t>(state->playheadFrame, timeline.duration().frames()));
  title.duration = tune::core::FrameDuration(120);
  title.role = "titles";
  title.subrole = roleToken(preset->category);
  title.videoRole = "Titles";
  title.effectIds = {preset->id, "video.transform"};
  applyTitlePresetDefaults(title, *preset);

  auto &clip = timeline.addClip(targetTrack->id, std::move(title));
  state->selectedClip = {targetTrack->id, clip.id};
  state->selectedTrackId = targetTrack->id;
  state->selectedEffectId = preset->id;
  state->playheadFrame = clip.start.frame();
  loadTimelineClipPreview(state, {state->selectedClip, &clip}, false);
  markModified(state, "Text style added: " + preset->name);
  refreshAll(state);
}

GtkWidget *makeTextStyleRow(const tune::effects::EffectDefinition &preset) {
  auto *row = gtk_list_box_row_new();
  auto *container = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_style_context_add_class(gtk_widget_get_style_context(container), "text-style-row");
  gtk_container_add(GTK_CONTAINER(row), container);

  auto *preview = gtk_label_new("Aa");
  gtk_widget_set_size_request(preview, 54, 34);
  gtk_label_set_xalign(GTK_LABEL(preview), 0.5F);
  gtk_label_set_yalign(GTK_LABEL(preview), 0.5F);
  gtk_style_context_add_class(gtk_widget_get_style_context(preview), "text-style-preview");
  gtk_box_pack_start(GTK_BOX(container), preview, FALSE, FALSE, 0);

  auto *meta = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  gtk_widget_set_hexpand(meta, TRUE);
  gtk_widget_set_valign(meta, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(container), meta, TRUE, TRUE, 0);

  auto *title = gtk_label_new(preset.name.c_str());
  gtk_label_set_xalign(GTK_LABEL(title), 0.0F);
  gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
  gtk_style_context_add_class(gtk_widget_get_style_context(title), "media-title");
  gtk_box_pack_start(GTK_BOX(meta), title, FALSE, FALSE, 0);

  auto *category = gtk_label_new((preset.category + "  -  " + preset.description).c_str());
  gtk_label_set_xalign(GTK_LABEL(category), 0.0F);
  gtk_label_set_ellipsize(GTK_LABEL(category), PANGO_ELLIPSIZE_END);
  gtk_style_context_add_class(gtk_widget_get_style_context(category), "media-kind");
  gtk_box_pack_start(GTK_BOX(meta), category, FALSE, FALSE, 0);

  gtk_widget_set_tooltip_text(row, preset.description.c_str());
  return row;
}

void rebuildTextStyleList(AppState *state) {
  clearListBox(state->textStyleList);
  for (const auto &preset : state->session.effects().byKind(tune::effects::AssetKind::Title)) {
    auto *row = makeTextStyleRow(preset);
    g_object_set_data_full(G_OBJECT(row), "effect-id", g_strdup(preset.id.c_str()), g_free);
    gtk_list_box_insert(GTK_LIST_BOX(state->textStyleList), row, -1);
  }
  gtk_widget_show_all(state->textStyleList);
}

void onTextStyleSelected(GtkListBox *, GtkListBoxRow *row, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (row == nullptr) {
    return;
  }
  const auto *effectId = static_cast<const char *>(g_object_get_data(G_OBJECT(row), "effect-id"));
  if (effectId == nullptr) {
    return;
  }
  state->selectedEffectId = effectId;
  const auto *preset = state->session.effects().find(effectId);
  setStatus(state, std::string("Text style selected: ") + (preset == nullptr ? effectId : preset->name));
  refreshInspector(state);
}

void onTextStyleActivated(GtkListBox *, GtkListBoxRow *row, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (row == nullptr) {
    return;
  }
  const auto *effectId = static_cast<const char *>(g_object_get_data(G_OBJECT(row), "effect-id"));
  if (effectId == nullptr) {
    return;
  }
  addTextPresetToTimeline(state, effectId);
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
  const int trackIndex = timelineTrackIndexAtY(state, y);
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

void focusTimelineOnTrack(AppState *state, const std::string &trackId) {
  const auto trackIndex = trackIndexById(state, trackId);
  if (trackIndex < 0 || state->timelineArea == nullptr) {
    return;
  }

  const auto trackCount = static_cast<int>(state->session.project().timeline().tracks().size());
  const int height = gtk_widget_get_allocated_height(state->timelineArea);
  const int visibleTracks = timelineScrollableTrackPage(state, height);
  const int maxOffset = std::max(0, trackCount - visibleTracks);
  if (trackIndex < state->timelineTrackOffset) {
    state->timelineTrackOffset = trackIndex;
  } else if (trackIndex >= state->timelineTrackOffset + visibleTracks) {
    state->timelineTrackOffset = trackIndex - visibleTracks + 1;
  }
  state->timelineTrackOffset = std::clamp(state->timelineTrackOffset, 0, maxOffset);
}

void focusTimelineOnSelection(AppState *state) {
  if (state->selectedClip.valid()) {
    focusTimelineOnTrack(state, state->selectedClip.trackId);
  } else if (!state->selectedTrackId.empty()) {
    focusTimelineOnTrack(state, state->selectedTrackId);
  }
}

TimelineClipRef firstVideoTimelineClip(const AppState *state) {
  for (const auto &track : state->session.project().timeline().tracks()) {
    for (const auto &clip : track.clips) {
      if (clip.kind == tune::core::ClipKind::Video && clip.mediaPath.has_value()) {
        return {{track.id, clip.id}, &clip};
      }
    }
  }
  for (const auto &track : state->session.project().timeline().tracks()) {
    for (const auto &clip : track.clips) {
      if (clip.kind == tune::core::ClipKind::Image && clip.mediaPath.has_value()) {
        return {{track.id, clip.id}, &clip};
      }
    }
  }
  return {};
}

void selectAndPreviewFirstVideoClip(AppState *state) {
  auto ref = firstVideoTimelineClip(state);
  if (!ref.valid()) {
    return;
  }

  state->selectedClip = ref.selection;
  state->selectedTrackId = ref.selection.trackId;
  state->playheadFrame = ref.clip->start.frame();
  focusTimelineOnSelection(state);
  loadTimelineClipPreview(state, ref, false);
}

int timelineTrackIndexFromY(AppState *state, GtkWidget *widget, double y) {
  const auto &tracks = state->session.project().timeline().tracks();
  if (tracks.empty()) {
    return -1;
  }

  const int height = gtk_widget_get_allocated_height(widget);
  const int visibleTracks = timelineScrollableTrackPage(state, height);
  const int maxOffset = std::max(0, static_cast<int>(tracks.size()) - visibleTracks);
  state->timelineTrackOffset = std::clamp(state->timelineTrackOffset, 0, maxOffset);

  const int hoveredIndex = timelineTrackIndexAtY(state, y);
  if (hoveredIndex >= 0) {
    return hoveredIndex;
  }

  if (y < kTimelineRulerHeight) {
    return std::clamp(state->timelineTrackOffset, 0, static_cast<int>(tracks.size()) - 1);
  }

  return std::clamp(state->timelineTrackOffset + std::max(0, visibleTracks - 1),
                    0,
                    static_cast<int>(tracks.size()) - 1);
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
  state->timelineTrackHeights.erase(trackId);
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
  state->selectedClip = {trackId, clipId};
  state->selectedTrackId = trackId;
  state->selectedMedia = static_cast<int>(mediaIndex);
  state->playheadFrame = frame;
  focusTimelineOnSelection(state);
  if (item.kind == tune::media::MediaKind::Subtitle) {
    setStatus(state, "Subtitle added to timeline");
  } else {
    if (const auto *timelineClip = state->session.project().timeline().findClip(trackId, clipId)) {
      loadTimelineClipPreview(state, {state->selectedClip, timelineClip}, false);
    } else {
      loadPreviewMedia(state, previewPlaybackPath(state, item.path));
    }
  }
  markModified(state, "Media dropped on timeline");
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
    state->imagePreviewScaledWidth = 0;
    state->imagePreviewScaledHeight = 0;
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
    int targetWidth = 1;
    int targetHeight = 1;
    viewerPreviewSize(state, targetWidth, targetHeight);
    GError *error = nullptr;
    auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(path.string().c_str(), targetWidth, targetHeight, TRUE, &error);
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
    gtk_widget_set_size_request(state->imagePreviewWidget, targetWidth, targetHeight);
    showImagePreviewWidget(state);
    state->loadedTimelineClip.clear();
    state->loadedPreviewPath = path;
    state->imagePreviewScaledWidth = targetWidth;
    state->imagePreviewScaledHeight = targetHeight;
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
    state->imagePreviewScaledWidth = 0;
    state->imagePreviewScaledHeight = 0;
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
  state->imagePreviewScaledWidth = 0;
  state->imagePreviewScaledHeight = 0;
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
    selectAndPreviewFirstVideoClip(state);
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
      selectAndPreviewFirstVideoClip(state);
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
  state->selectedMedia = static_cast<int>(mediaIndex);
  state->playheadFrame = clipStart.frame();
  focusTimelineOnSelection(state);
  if (item.kind == tune::media::MediaKind::Subtitle) {
    setStatus(state, "Subtitle added to timeline");
  } else {
    if (const auto *timelineClip = state->session.project().timeline().findClip(state->selectedClip.trackId,
                                                                                state->selectedClip.clipId)) {
      loadTimelineClipPreview(state, {state->selectedClip, timelineClip}, false);
    } else {
      loadPreviewMedia(state, previewPlaybackPath(state, item.path));
    }
  }
  setStatus(state, item.kind == tune::media::MediaKind::Video ? "Video added with embedded audio" : "Media added to timeline");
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
  state->selectedMedia = mediaIndexFromWidget(GTK_WIDGET(row));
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

void onMediaRowActivated(GtkListBox *list, GtkListBoxRow *row, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (row == nullptr) {
    return;
  }

  gtk_list_box_select_row(list, row);
  state->selectedMedia = mediaIndexFromWidget(GTK_WIDGET(row));
  if (state->selectedMedia < 0 || state->selectedMedia >= static_cast<int>(state->media.size())) {
    return;
  }

  const auto &item = state->media.at(static_cast<std::size_t>(state->selectedMedia));
  if (item.kind == tune::media::MediaKind::Subtitle) {
    setStatus(state, "Subtitle media cannot preview by itself; add it to timeline above video.");
    refreshInspector(state);
    return;
  }

  if (!loadPreviewMedia(state, previewPlaybackPath(state, item.path))) {
    refreshInspector(state);
    return;
  }

  if (item.kind == tune::media::MediaKind::Image) {
    setStatus(state, "Image preview loaded: " + item.path.filename().string());
  } else if (state->playbin != nullptr) {
    gst_element_set_state(state->playbin, GST_STATE_PLAYING);
    setStatus(state, "Preview playing from media: " + item.path.filename().string());
  }
  refreshInspector(state);
}

void onMediaDragDataGet(GtkWidget *widget,
                        GdkDragContext *,
                        GtkSelectionData *selectionData,
                        guint,
                        guint,
                        gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  int mediaIndex = mediaIndexFromWidget(widget);
  if (mediaIndex < 0 && state != nullptr) {
    mediaIndex = state->selectedMedia;
  }
  if (mediaIndex < 0 || state == nullptr || mediaIndex >= static_cast<int>(state->media.size())) {
    gtk_selection_data_set(selectionData, gtk_selection_data_get_target(selectionData), 8, nullptr, 0);
    return;
  }
  state->selectedMedia = mediaIndex;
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
    addContextMenuItem(menu, "Cantum Semula Audio", G_CALLBACK(onMergeAudioBack), state);
    addContextMenuItem(menu, "Expand Audio Components", G_CALLBACK(onExpandAudioComponents), state);
    addContextMenuItem(menu, "Collapse Audio Components", G_CALLBACK(onCollapseAudioComponents), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Add Marker", G_CALLBACK(onAddMarker), state);
    addContextMenuItem(menu, "Add Chapter Marker", G_CALLBACK(onAddChapter), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Add Transform Keyframe", G_CALLBACK(onAddTransformKeyframe), state);
    addContextMenuItem(menu, "Add Volume Keyframe", G_CALLBACK(onAddVolumeKeyframe), state);
    addContextMenuItem(menu, "Set Volume Curve", G_CALLBACK(onSetVolumeKeyframesCurve), state);
    addContextMenuItem(menu, "Set Volume Linear", G_CALLBACK(onSetVolumeKeyframesLinear), state);
    addContextMenuItem(menu, "Retime: Half Speed", G_CALLBACK(onHalfSpeed), state);
    addContextMenuItem(menu, "Retime: Double Speed", G_CALLBACK(onDoubleSpeed), state);
    addContextMenuItem(menu, "Retime: Reverse Clip", G_CALLBACK(onToggleReverse), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Add Video Timeline", G_CALLBACK(onAddVideoTimeline), state);
    addContextMenuItem(menu, "Add Audio Timeline", G_CALLBACK(onAddAudioTimeline), state);
    addContextMenuItem(menu, "Move Timeline Up", G_CALLBACK(onMoveSelectedTimelineUp), state);
    addContextMenuItem(menu, "Move Timeline Down", G_CALLBACK(onMoveSelectedTimelineDown), state);
    addContextMenuSeparator(menu);
    addContextMenuItem(menu, "Increase Timeline Height", G_CALLBACK(onIncreaseTimelineHeight), state);
    addContextMenuItem(menu, "Decrease Timeline Height", G_CALLBACK(onDecreaseTimelineHeight), state);
    addContextMenuItem(menu, "Reset Timeline Height", G_CALLBACK(onResetTimelineHeight), state);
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
    addContextMenuItem(menu, "Increase Timeline Height", G_CALLBACK(onIncreaseTimelineHeight), state);
    addContextMenuItem(menu, "Decrease Timeline Height", G_CALLBACK(onDecreaseTimelineHeight), state);
    addContextMenuItem(menu, "Reset Timeline Height", G_CALLBACK(onResetTimelineHeight), state);
    addContextMenuItem(menu, "Toggle Snapping", G_CALLBACK(onToggleSnapping), state);
    addContextMenuItem(menu, "Toggle Skimming", G_CALLBACK(onToggleSkimming), state);
  }

  g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), nullptr);
  gtk_widget_show_all(menu);
  gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
}

gboolean onMediaListButtonPress(GtkWidget *widget, GdkEventButton *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event->type != GDK_BUTTON_PRESS) {
    return FALSE;
  }

  GtkListBoxRow *row = nullptr;
  if (GTK_IS_LIST_BOX(widget)) {
    row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(widget), static_cast<gint>(event->y));
  } else {
    row = mediaRowFromWidget(widget);
  }
  if (row != nullptr) {
    if (state->mediaList != nullptr) {
      gtk_list_box_select_row(GTK_LIST_BOX(state->mediaList), row);
    }
    state->selectedMedia = mediaIndexFromWidget(GTK_WIDGET(row));
  }

  if (event->button == 1) {
    state->mediaDragCandidate = row != nullptr && state->selectedMedia >= 0;
    state->mediaDragIndex = state->mediaDragCandidate ? state->selectedMedia : -1;
    state->mediaDragStartRootX = event->x_root;
    state->mediaDragStartRootY = event->y_root;
    return FALSE;
  }

  if (event->button != 3) {
    return FALSE;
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

gboolean onMediaListButtonRelease(GtkWidget *, GdkEventButton *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event->button != 1 || !state->mediaDragCandidate) {
    return FALSE;
  }

  const int mediaIndex = state->mediaDragIndex;
  const double dragDistance = std::hypot(event->x_root - state->mediaDragStartRootX,
                                         event->y_root - state->mediaDragStartRootY);
  state->mediaDragCandidate = false;
  state->mediaDragIndex = -1;
  if (dragDistance < 8.0 ||
      mediaIndex < 0 ||
      mediaIndex >= static_cast<int>(state->media.size()) ||
      state->timelineArea == nullptr ||
      !gtk_widget_get_realized(state->timelineArea)) {
    return FALSE;
  }

  auto *timelineWindow = gtk_widget_get_window(state->timelineArea);
  if (timelineWindow == nullptr) {
    return FALSE;
  }

  int timelineRootX = 0;
  int timelineRootY = 0;
  gdk_window_get_origin(timelineWindow, &timelineRootX, &timelineRootY);
  const int timelineX = static_cast<int>(std::lround(event->x_root - timelineRootX));
  const int timelineY = static_cast<int>(std::lround(event->y_root - timelineRootY));
  const int timelineWidth = gtk_widget_get_allocated_width(state->timelineArea);
  const int timelineHeight = gtk_widget_get_allocated_height(state->timelineArea);
  if (timelineX < 0 || timelineY < 0 || timelineX >= timelineWidth || timelineY >= timelineHeight) {
    return FALSE;
  }

  if (addMediaToTimelineAt(state, static_cast<std::size_t>(mediaIndex), timelineX, timelineY)) {
    setStatus(state, "Media dragged to timeline");
    return TRUE;
  }
  return FALSE;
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
  addTextPresetToTimeline(state, "title.basic");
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

void onMergeAudioBack(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select separated video or audio first")) {
    return;
  }

  auto &timeline = state->session.project().timeline();
  const auto originalSelection = state->selectedClip;
  const auto *clip = selectedClip(state);
  if (clip == nullptr) {
    setStatus(state, "Select separated video or audio first");
    return;
  }

  ClipSelection videoSelection;
  std::string mediaPath;
  tune::core::FrameTime start;
  tune::core::FrameDuration duration;

  if (clip->kind == tune::core::ClipKind::Video && clip->mediaPath.has_value()) {
    videoSelection = originalSelection;
    mediaPath = *clip->mediaPath;
    start = clip->start;
    duration = clip->duration;
  } else if (clip->kind == tune::core::ClipKind::Audio) {
    const auto videoRef = findVideoCompanionForAudioClip(state, originalSelection, *clip);
    if (!videoRef.valid()) {
      setStatus(state, "No matching video clip found for this audio");
      return;
    }
    videoSelection = videoRef.selection;
    mediaPath = *clip->mediaPath;
    start = clip->start;
    duration = clip->duration;
  } else {
    setStatus(state, "Select separated video or audio first");
    return;
  }

  const auto companion = findAudioCompanion(state, mediaPath, start, duration);
  if (!companion.valid()) {
    state->selectedClip = videoSelection;
    state->selectedTrackId = videoSelection.trackId;
    focusTimelineOnSelection(state);
    setStatus(state, "Audio is already combined with video");
    refreshAll(state);
    return;
  }

  if (!timeline.removeClip(companion.trackId, companion.clipId)) {
    setStatus(state, "Cannot merge locked audio component");
    return;
  }

  state->selectedClip = videoSelection;
  state->selectedTrackId = videoSelection.trackId;
  focusTimelineOnSelection(state);
  markModified(state, "Audio merged back into video");
  refreshAll(state);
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
  state->clipClipboard.blendMode = clip->blendMode;
  state->clipClipboard.colorCorrection = clip->colorCorrection;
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
  clip->blendMode = state->clipClipboard.blendMode;
  clip->colorCorrection = state->clipClipboard.colorCorrection;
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

bool setOrAddVolumeKeyframe(AppState *state,
                            const ClipSelection &selection,
                            std::int64_t timelineFrame,
                            double gainDb,
                            const std::string &message) {
  auto *clip = state->session.project().timeline().findClip(selection.trackId, selection.clipId);
  if (clip == nullptr || !clipShowsInlineAudio(state, *clip)) {
    setStatus(state, "Select a clip with audio to add volume keyframe");
    return false;
  }

  const auto localFrame = std::clamp<std::int64_t>(
      timelineFrame - clip->start.frame(), 0, std::max<std::int64_t>(0, clip->duration.frames() - 1));
  const double roundedGain = std::clamp(std::round(gainDb * 2.0) / 2.0, kAudioGainMinDb, kAudioGainMaxDb);

  bool changed = false;
  for (auto &keyframe : clip->keyframes) {
    if (isAudioVolumeKeyframe(keyframe) && keyframe.frame == localFrame) {
      keyframe.property = kAudioVolumeKeyframeProperty;
      keyframe.value = roundedGain;
      keyframe.interpolation = keyframe.interpolation.empty() ? "curve" : keyframe.interpolation;
      changed = true;
      break;
    }
  }

  if (!changed) {
    const tune::core::ClipKeyframe keyframe{localFrame, kAudioVolumeKeyframeProperty, roundedGain, "curve"};
    changed = state->session.addClipKeyframe(selection.trackId, selection.clipId, keyframe);
  }

  if (!changed) {
    setStatus(state, "Cannot add volume keyframe");
    return false;
  }

  state->selectedClip = selection;
  state->selectedTrackId = selection.trackId;
  ensureEffectOnSelected(state, "audio.gain", "Volume Keyframes");

  clip = state->session.project().timeline().findClip(selection.trackId, selection.clipId);
  if (clip != nullptr &&
      state->loadedTimelineClip.trackId == selection.trackId &&
      state->loadedTimelineClip.clipId == selection.clipId) {
    setPreviewAudioGain(state, clipAudioGainAtTimelineFrame(*clip, state->playheadFrame));
  }

  markModified(state, message);
  refreshAll(state);
  return true;
}

void onAddVolumeKeyframe(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *clip = selectedClip(state);
  if (clip == nullptr || !clipShowsInlineAudio(state, *clip)) {
    setStatus(state, "Select a clip with audio to add volume keyframe");
    return;
  }

  const auto localFrame = std::clamp<std::int64_t>(
      state->playheadFrame - clip->start.frame(), 0, std::max<std::int64_t>(0, clip->duration.frames() - 1));
  const double value = clipAudioGainAtLocalFrame(*clip, localFrame);
  setOrAddVolumeKeyframe(state, state->selectedClip, state->playheadFrame, value, "Volume keyframe added");
}

bool setSelectedVolumeKeyframeInterpolation(AppState *state,
                                            const std::string &interpolation,
                                            const std::string &label) {
  auto *clip = selectedClip(state);
  if (clip == nullptr || !clipShowsInlineAudio(state, *clip)) {
    setStatus(state, "Select a clip with audio volume keyframes");
    return false;
  }

  bool changed = false;
  for (auto &keyframe : clip->keyframes) {
    if (isAudioVolumeKeyframe(keyframe)) {
      keyframe.property = kAudioVolumeKeyframeProperty;
      keyframe.interpolation = interpolation;
      changed = true;
    }
  }

  if (!changed) {
    setStatus(state, "Add volume keyframes before setting curve mode");
    return false;
  }

  ensureEffectOnSelected(state, "audio.gain", "Volume Keyframes");
  markModified(state, label);
  refreshAll(state);
  return true;
}

void onSetVolumeKeyframesCurve(GtkWidget *, gpointer userData) {
  setSelectedVolumeKeyframeInterpolation(static_cast<AppState *>(userData),
                                         "curve",
                                         "Volume keyframes set to curve");
}

void onSetVolumeKeyframesLinear(GtkWidget *, gpointer userData) {
  setSelectedVolumeKeyframeInterpolation(static_cast<AppState *>(userData),
                                         "linear",
                                         "Volume keyframes set to linear");
}

bool addVolumeKeyframeFromTimelineClick(AppState *state,
                                        const TimelineHit &hit,
                                        const tune::core::Clip &clip,
                                        double mouseY,
                                        const std::string &message) {
  const int trackHeight = timelineTrackHeightForIndex(state, hit.trackIndex);
  const double clipY = timelineTrackYForIndex(state, hit.trackIndex) + 6.0;
  const double clipH = trackHeight - 12.0;
  double audioY = clipY;
  double audioH = clipH;
  timelineAudioAreaForClip(clip, clipY, clipH, audioY, audioH);
  const double gainDb = audioGainFromLineY(mouseY, audioY, audioH);
  return setOrAddVolumeKeyframe(state, hit.selection, hit.frame, gainDb, message);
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

void onResetColorGrade(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (!requireSelectedClip(state, "Select a video clip to reset color grade")) {
    return;
  }

  tune::core::ClipColorCorrection correction;
  if (state->session.setClipColorCorrection(state->selectedClip.trackId,
                                            state->selectedClip.clipId,
                                            correction)) {
    markModified(state, "Color grade reset");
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

void onApplyDistort(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (ensureEffectOnSelected(state, "video.distort", "Distort")) {
    markModified(state, "Distort effect applied");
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
  state->playheadFrame = clip.start.frame();
  loadTimelineClipPreview(state, {state->selectedClip, &clip}, false);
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

std::string exportCodecLabel(const tune::exporting::ExportPreset &preset) {
  if (preset.videoCodec == "h264") {
    return "H.264";
  }
  if (preset.videoCodec == "hevc") {
    return "H.265 / HEVC";
  }
  if (preset.videoCodec == "av1") {
    return "AV1";
  }
  if (preset.videoCodec == "prores_ks") {
    return "Apple ProRes 422";
  }
  if (preset.videoCodec == "dnxhr") {
    return "DNxHR HQ";
  }
  return preset.videoCodec;
}

const tune::exporting::ExportPreset *findExportPreset(const std::vector<tune::exporting::ExportPreset> &presets,
                                                      const std::string &presetId) {
  const auto it = std::find_if(presets.begin(), presets.end(), [&](const auto &preset) {
    return preset.id == presetId;
  });
  return it == presets.end() ? nullptr : &(*it);
}

void addExportPresetSummary(GtkWidget *box, const tune::exporting::ExportPreset &preset, bool selected) {
  std::ostringstream row;
  row << (selected ? "Selected: " : "")
      << preset.name << "    "
      << static_cast<char>(std::toupper(static_cast<unsigned char>(preset.container.front())))
      << preset.container.substr(1) << "    "
      << exportCodecLabel(preset) << " + " << preset.audioCodec;
  if (preset.videoBitrateKbps > 0) {
    row << "    " << preset.videoBitrateKbps / 1000 << " Mbps";
  } else {
    row << "    Production quality";
  }
  if (preset.hardwareEncodingPreferred) {
    row << "    HW";
  }

  auto *label = gtk_label_new(row.str().c_str());
  gtk_label_set_xalign(GTK_LABEL(label), 0.0F);
  if (selected) {
    gtk_style_context_add_class(gtk_widget_get_style_context(label), "section-title");
  }
  gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
}

bool isExportableTimelineClip(const tune::core::Clip &clip) {
  if (!clip.enabled || clip.offline || clip.duration.frames() <= 0) {
    return false;
  }

  return clip.kind == tune::core::ClipKind::Video ||
         clip.kind == tune::core::ClipKind::Audio ||
         clip.kind == tune::core::ClipKind::Image ||
         clip.kind == tune::core::ClipKind::Text ||
         clip.kind == tune::core::ClipKind::Subtitle;
}

tune::exporting::ExportSourceKind exportKindForClip(const tune::core::Clip &clip) {
  if (clip.kind == tune::core::ClipKind::Audio || !clip.videoEnabled) {
    return tune::exporting::ExportSourceKind::Audio;
  }
  if (clip.kind == tune::core::ClipKind::Image) {
    return tune::exporting::ExportSourceKind::Image;
  }
  return tune::exporting::ExportSourceKind::Video;
}

bool clipNeedsMediaFile(const tune::core::Clip &clip) {
  return clip.kind == tune::core::ClipKind::Video ||
         clip.kind == tune::core::ClipKind::Audio ||
         clip.kind == tune::core::ClipKind::Image;
}

tune::exporting::ExportTimelineClip exportTimelineClipFromModel(AppState *state,
                                                                const tune::core::Track &track,
                                                                const tune::core::Clip &clip,
                                                                int layer) {
  tune::exporting::ExportTimelineClip exported;
  exported.kind = exportKindForClip(clip);
  exported.text = clip.name;
  exported.textFontFamily = clip.textFontFamily;
  exported.textColor = clip.textColor;
  exported.textBorderColor = clip.textBorderColor;
  exported.textBorderWidth = clip.textBorderWidth;
  exported.textOpacityPercent = clip.textOpacityPercent;
  exported.textLayout = clip.textLayout;
  exported.timelineStartFrames = clip.start.frame();
  exported.durationFrames = std::max<std::int64_t>(1, clip.duration.frames());
  exported.sourceInFrames = clip.kind == tune::core::ClipKind::Image ? 0 : clip.sourceIn.frame();
  exported.frameRate = std::max(1.0, state->session.project().settings().frameRate.asDouble());
  exported.layer = layer;
  exported.scaleXPercent = clip.scaleXPercent;
  exported.scaleYPercent = clip.scaleYPercent;
  exported.positionX = clip.positionX;
  exported.positionY = clip.positionY;
  exported.rotationDegrees = clip.rotationDegrees;
  exported.cropLeftPercent = clip.cropLeftPercent;
  exported.cropRightPercent = clip.cropRightPercent;
  exported.cropTopPercent = clip.cropTopPercent;
  exported.cropBottomPercent = clip.cropBottomPercent;
  exported.opacityPercent = clip.opacityPercent;
  exported.blendMode = clip.blendMode;
  exported.colorExposure = clip.colorCorrection.exposure;
  exported.colorContrast = clip.colorCorrection.contrast;
  exported.colorSaturation = clip.colorCorrection.saturation;
  exported.colorTemperature = clip.colorCorrection.temperature;
  exported.colorTint = clip.colorCorrection.tint;
  exported.colorHighlights = clip.colorCorrection.highlights;
  exported.colorMidtones = clip.colorCorrection.midtones;
  exported.colorShadows = clip.colorCorrection.shadows;
  exported.audioGainDb = clip.audioGainDb;
  exported.audioFadeInFrames = clip.audioFadeInFrames;
  exported.audioFadeOutFrames = clip.audioFadeOutFrames;
  exported.muted = clip.muted || track.muted;

  if (clip.mediaPath.has_value()) {
    exported.path = *clip.mediaPath;
  }

  exported.hasVideo = clip.videoEnabled &&
                      (clip.kind == tune::core::ClipKind::Video ||
                       clip.kind == tune::core::ClipKind::Image ||
                       clip.kind == tune::core::ClipKind::Text ||
                       clip.kind == tune::core::ClipKind::Subtitle);
  exported.hasAudio = clip.audioEnabled && !exported.muted &&
                      (clip.kind == tune::core::ClipKind::Audio ||
                       (clip.kind == tune::core::ClipKind::Video &&
                        !exported.path.empty() &&
                        mediaHasAudioStreamCached(state, exported.path)));
  if (track.type == tune::core::TrackType::Audio) {
    exported.hasVideo = false;
    exported.hasAudio = clip.audioEnabled && !exported.muted && !exported.path.empty();
  }
  return exported;
}

bool buildProjectExportTimeline(AppState *state,
                                const tune::exporting::ExportPreset &preset,
                                tune::exporting::ExportTimeline &timeline,
                                std::string &errorMessage) {
  const auto &project = state->session.project();
  const auto &tracks = project.timeline().tracks();
  timeline = {};
  timeline.durationFrames = project.timeline().duration().frames();
  timeline.frameRate = std::max(1.0, project.settings().frameRate.asDouble());
  timeline.width = preset.width;
  timeline.height = preset.height;
  timeline.audioSampleRate = project.settings().audioSampleRate;

  if (timeline.durationFrames <= 0) {
    errorMessage = "Timeline is empty. Add media or text before export.";
    return false;
  }

  int layer = 0;
  for (auto trackIt = tracks.rbegin(); trackIt != tracks.rend(); ++trackIt) {
    const auto &track = *trackIt;
    for (const auto &clip : track.clips) {
      if (!isExportableTimelineClip(clip)) {
        continue;
      }

      if (clipNeedsMediaFile(clip)) {
        if (!clip.mediaPath.has_value() || clip.mediaPath->empty()) {
          errorMessage = "Export clip has no media path: " + clip.name;
          return false;
        }
        if (!std::filesystem::exists(*clip.mediaPath)) {
          errorMessage = "Export media missing: " + *clip.mediaPath;
          return false;
        }
      }

      auto exported = exportTimelineClipFromModel(state, track, clip, layer);
      if (exported.hasVideo || exported.hasAudio) {
        timeline.clips.push_back(std::move(exported));
      }
    }
    if (track.type == tune::core::TrackType::Video) {
      ++layer;
    }
  }

  if (timeline.clips.empty()) {
    errorMessage = "Timeline has no enabled clip to export";
    return false;
  }

  return true;
}

std::filesystem::path pathWithPresetExtension(std::filesystem::path path, const tune::exporting::ExportPreset &preset) {
  const auto wanted = "." + preset.container;
  if (lowerExtension(path) != wanted) {
    path.replace_extension(wanted);
  }
  return path;
}

bool chooseExportOutputPath(AppState *state,
                            const tune::exporting::ExportPreset &preset,
                            std::filesystem::path &outputPath) {
  auto *dialog = gtk_file_chooser_dialog_new(("Export " + preset.name).c_str(),
                                             GTK_WINDOW(state->window),
                                             GTK_FILE_CHOOSER_ACTION_SAVE,
                                             "_Cancel",
                                             GTK_RESPONSE_CANCEL,
                                             "_Export",
                                             GTK_RESPONSE_ACCEPT,
                                             nullptr);
  gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dialog), TRUE);

  const auto projectName = projectFileStem(state->session.project().settings().name);
  gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), (projectName + "." + preset.container).c_str());
  if (!state->currentProjectPath.empty() && state->currentProjectPath.has_parent_path()) {
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), state->currentProjectPath.parent_path().string().c_str());
  }

  auto *presetFilter = gtk_file_filter_new();
  const auto filterName = preset.name + " (*." + preset.container + ")";
  gtk_file_filter_set_name(presetFilter, filterName.c_str());
  gtk_file_filter_add_pattern(presetFilter, ("*." + preset.container).c_str());
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), presetFilter);

  auto *allFilter = gtk_file_filter_new();
  gtk_file_filter_set_name(allFilter, "All files");
  gtk_file_filter_add_pattern(allFilter, "*");
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), allFilter);

  const auto response = gtk_dialog_run(GTK_DIALOG(dialog));
  if (response != GTK_RESPONSE_ACCEPT) {
    gtk_widget_destroy(dialog);
    return false;
  }

  gchar *filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
  if (filename == nullptr) {
    gtk_widget_destroy(dialog);
    return false;
  }
  outputPath = pathWithPresetExtension(std::filesystem::path(filename), preset);
  g_free(filename);
  gtk_widget_destroy(dialog);
  return true;
}

std::string exportPercentText(const AppState *state) {
  const auto percent = static_cast<int>(std::llround(std::clamp(state->exportProgress, 0.0, 1.0) * 100.0));
  return std::to_string(percent) + "%";
}

void updateExportProgressUi(AppState *state) {
  if (state->exportProgressArea != nullptr) {
    gtk_widget_queue_draw(state->exportProgressArea);
  }

  const auto tooltip = state->exportStatusText.empty() ? std::string("No background export") : state->exportStatusText;
  if (state->exportProgressButton != nullptr) {
    gtk_widget_set_tooltip_text(state->exportProgressButton, tooltip.c_str());
  }

  if (state->exportProgressBar != nullptr) {
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(state->exportProgressBar), std::clamp(state->exportProgress, 0.0, 1.0));
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(state->exportProgressBar), exportPercentText(state).c_str());
  }
  if (state->exportProgressLabel != nullptr) {
    gtk_label_set_text(GTK_LABEL(state->exportProgressLabel), tooltip.c_str());
  }
}

void releaseExportProcess(AppState *state, bool forceExit) {
  if (state->exportProcess != nullptr) {
    if (forceExit && state->exportActive) {
      g_subprocess_force_exit(state->exportProcess);
    }
    g_object_unref(state->exportProcess);
    state->exportProcess = nullptr;
  }
  if (state->exportProgressStream != nullptr) {
    g_object_unref(state->exportProgressStream);
    state->exportProgressStream = nullptr;
  }
  state->exportActive = false;
}

bool parseExportProgressSeconds(const std::string &line, double &seconds) {
  const auto valueStart = line.find('=');
  if (valueStart == std::string::npos) {
    return false;
  }
  const auto value = line.substr(valueStart + 1);
  try {
    if (line.rfind("out_time_ms=", 0) == 0 || line.rfind("out_time_us=", 0) == 0) {
      seconds = static_cast<double>(std::stoll(value)) / 1000000.0;
      return true;
    }

    if (line.rfind("out_time=", 0) == 0) {
      int hours = 0;
      int minutes = 0;
      double sec = 0.0;
      char colon1 = '\0';
      char colon2 = '\0';
      std::istringstream input(value);
      if (input >> hours >> colon1 >> minutes >> colon2 >> sec && colon1 == ':' && colon2 == ':') {
        seconds = static_cast<double>(hours * 3600 + minutes * 60) + sec;
        return true;
      }
    }
  } catch (const std::exception &) {
    return false;
  }
  return false;
}

void readNextExportProgressLine(AppState *state) {
  if (state->exportProgressStream == nullptr) {
    return;
  }
  g_data_input_stream_read_line_async(state->exportProgressStream,
                                      G_PRIORITY_DEFAULT,
                                      nullptr,
                                      onExportProgressLine,
                                      state);
}

bool launchExportCommand(AppState *state, const tune::exporting::ExportCommand &command) {
  if (command.arguments.empty()) {
    setStatus(state, "Export engine did not produce a command");
    return false;
  }

  std::vector<gchar *> ownedArgs;
  std::vector<const gchar *> argv;
  ownedArgs.reserve(command.arguments.size());
  argv.reserve(command.arguments.size() + 1);
  for (const auto &arg : command.arguments) {
    ownedArgs.push_back(g_strdup(arg.c_str()));
    argv.push_back(ownedArgs.back());
  }
  argv.push_back(nullptr);

  GError *error = nullptr;
  auto *process = g_subprocess_newv(argv.data(),
                                    static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                                                  G_SUBPROCESS_FLAGS_STDERR_SILENCE),
                                    &error);
  for (auto *arg : ownedArgs) {
    g_free(arg);
  }

  if (process == nullptr) {
    const std::string message = error != nullptr ? error->message : "unknown error";
    if (error != nullptr) {
      g_error_free(error);
    }
    setStatus(state, "Export failed to start: " + message);
    return false;
  }

  state->exportProcess = process;
  state->exportProgressStream =
      g_data_input_stream_new(g_subprocess_get_stdout_pipe(state->exportProcess));
  g_subprocess_wait_check_async(state->exportProcess, nullptr, onExportProcessDone, state);
  readNextExportProgressLine(state);
  return true;
}

void startExportJob(AppState *state, const tune::exporting::ExportPreset &preset, const std::filesystem::path &outputPath) {
  if (state->exportActive) {
    setStatus(state, "An export is already running");
    return;
  }

  tune::exporting::ExportTimeline timeline;
  std::string errorMessage;
  if (!buildProjectExportTimeline(state, preset, timeline, errorMessage)) {
    setStatus(state, errorMessage);
    return;
  }

  tune::exporting::ExportJobSpec job;
  job.preset = preset;
  job.timeline = timeline;
  job.outputPath = outputPath;
  auto engines = tune::exporting::defaultExportEngines();
  const tune::exporting::ExportEngine *selectedEngine = nullptr;
  for (const auto &engine : engines) {
    if (engine->canExport(job)) {
      selectedEngine = engine.get();
      break;
    }
  }
  if (selectedEngine == nullptr) {
    setStatus(state, "No export engine can handle this preset");
    return;
  }

  releaseExportProcess(state, false);
  state->exportActive = true;
  state->exportProgress = 0.0;
  state->exportDurationSeconds = tune::exporting::exportDurationSeconds(timeline);
  state->exportOutputPath = outputPath;
  state->exportStatusText = "Exporting " + outputPath.filename().string() + " with " + selectedEngine->id();
  updateExportProgressUi(state);

  const auto command = selectedEngine->buildCommand(job);
  if (!launchExportCommand(state, command)) {
    state->exportActive = false;
    state->exportStatusText = "Export failed to start";
    updateExportProgressUi(state);
    return;
  }

  setStatus(state, "Export started in background: " + outputPath.filename().string());
}

void showExportDialog(AppState *state, const tune::exporting::ExportPreset *selectedPreset) {
  auto *dialog = gtk_dialog_new_with_buttons(selectedPreset == nullptr ? "Export Project" : "Export Destination",
                                             GTK_WINDOW(state->window),
                                             GTK_DIALOG_MODAL,
                                             "_Close",
                                             GTK_RESPONSE_CLOSE,
                                             nullptr);
  auto *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
  gtk_container_set_border_width(GTK_CONTAINER(box), 16);

  auto *heading = gtk_label_new(selectedPreset == nullptr ? "Share / Export Destinations" : "Share Selected Destination");
  gtk_label_set_xalign(GTK_LABEL(heading), 0.0F);
  gtk_style_context_add_class(gtk_widget_get_style_context(heading), "section-title");
  gtk_box_pack_start(GTK_BOX(box), heading, FALSE, FALSE, 0);

  if (selectedPreset != nullptr) {
    addExportPresetSummary(box, *selectedPreset, true);
    std::ostringstream detail;
    detail << selectedPreset->width << "x" << selectedPreset->height << "  |  "
           << "Container ." << selectedPreset->container << "  |  "
           << (selectedPreset->hardwareEncodingPreferred ? "Hardware encoder preferred" : "Mezzanine / CPU encoder");
    auto *detailLabel = gtk_label_new(detail.str().c_str());
    gtk_label_set_xalign(GTK_LABEL(detailLabel), 0.0F);
    gtk_box_pack_start(GTK_BOX(box), detailLabel, FALSE, FALSE, 0);
  } else {
    for (const auto &preset : tune::exporting::defaultExportPresets()) {
      addExportPresetSummary(box, preset, false);
    }
  }

  auto *note = gtk_label_new("Choose a preset from the Export button to pick a file name and start a background export.");
  gtk_label_set_xalign(GTK_LABEL(note), 0.0F);
  gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 10);

  gtk_container_add(GTK_CONTAINER(content), box);
  gtk_widget_show_all(dialog);
  gtk_dialog_run(GTK_DIALOG(dialog));
  gtk_widget_destroy(dialog);
}

void onExport(GtkWidget *, gpointer userData) {
  showExportDialog(static_cast<AppState *>(userData), nullptr);
}

void onExportPresetSelected(GtkWidget *widget, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto *presetId = static_cast<const char *>(g_object_get_data(G_OBJECT(widget), "export-preset-id"));
  if (presetId == nullptr) {
    onExport(widget, userData);
    return;
  }

  const auto presets = tune::exporting::defaultExportPresets();
  const auto *preset = findExportPreset(presets, presetId);
  if (preset == nullptr) {
    setStatus(state, "Export preset unavailable");
    return;
  }

  setStatus(state, "Export preset: " + preset->name);
  std::filesystem::path outputPath;
  if (!chooseExportOutputPath(state, *preset, outputPath)) {
    setStatus(state, "Export cancelled");
    return;
  }
  startExportJob(state, *preset, outputPath);
}

gboolean onExportProgressDraw(GtkWidget *widget, cairo_t *cr, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const auto width = gtk_widget_get_allocated_width(widget);
  const auto height = gtk_widget_get_allocated_height(widget);
  const auto size = std::max(8, std::min(width, height) - 2);
  const double radius = static_cast<double>(size) / 2.0;
  const double cx = static_cast<double>(width) / 2.0;
  const double cy = static_cast<double>(height) / 2.0;
  constexpr double pi = 3.14159265358979323846;
  const double progress = std::clamp(state->exportProgress, 0.0, 1.0);

  cairo_set_source_rgba(cr, 0.35, 0.38, 0.42, 0.75);
  cairo_arc(cr, cx, cy, radius, 0.0, 2.0 * pi);
  cairo_fill(cr);

  if (state->exportActive || progress > 0.0) {
    cairo_move_to(cr, cx, cy);
    cairo_set_source_rgba(cr, 0.25, 0.60, 0.92, 0.95);
    cairo_arc(cr, cx, cy, radius, -pi / 2.0, -pi / 2.0 + progress * 2.0 * pi);
    cairo_close_path(cr);
    cairo_fill(cr);
  }

  cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.80);
  cairo_set_line_width(cr, 1.0);
  cairo_arc(cr, cx, cy, radius - 0.5, 0.0, 2.0 * pi);
  cairo_stroke(cr);
  return FALSE;
}

void onExportProgressClicked(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->exportProgressPopover == nullptr) {
    state->exportProgressPopover = gtk_popover_new(state->exportProgressButton);
    gtk_popover_set_position(GTK_POPOVER(state->exportProgressPopover), GTK_POS_BOTTOM);

    auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    auto *heading = gtk_label_new("Background Tasks");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0F);
    gtk_style_context_add_class(gtk_widget_get_style_context(heading), "section-title");
    gtk_box_pack_start(GTK_BOX(box), heading, FALSE, FALSE, 0);

    state->exportProgressLabel = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(state->exportProgressLabel), 0.0F);
    gtk_label_set_line_wrap(GTK_LABEL(state->exportProgressLabel), TRUE);
    gtk_widget_set_size_request(state->exportProgressLabel, 260, -1);
    gtk_box_pack_start(GTK_BOX(box), state->exportProgressLabel, FALSE, FALSE, 0);

    state->exportProgressBar = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(state->exportProgressBar), TRUE);
    gtk_widget_set_size_request(state->exportProgressBar, 260, 18);
    gtk_box_pack_start(GTK_BOX(box), state->exportProgressBar, FALSE, FALSE, 0);

    gtk_container_add(GTK_CONTAINER(state->exportProgressPopover), box);
    gtk_widget_show_all(box);
  }

  updateExportProgressUi(state);
  gtk_widget_show(state->exportProgressPopover);
  gtk_popover_popup(GTK_POPOVER(state->exportProgressPopover));
}

void onExportProgressLine(GObject *source, GAsyncResult *result, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *stream = G_DATA_INPUT_STREAM(source);
  gsize length = 0;
  GError *error = nullptr;
  gchar *line = g_data_input_stream_read_line_finish(stream, result, &length, &error);
  if (error != nullptr) {
    g_error_free(error);
  }

  if (line == nullptr) {
    if (state->exportProgressStream == stream) {
      g_object_unref(state->exportProgressStream);
      state->exportProgressStream = nullptr;
    }
    return;
  }

  const std::string text(line, length);
  g_free(line);

  double seconds = 0.0;
  if (parseExportProgressSeconds(text, seconds) && state->exportDurationSeconds > 0.0) {
    state->exportProgress = std::clamp(seconds / state->exportDurationSeconds, 0.0, 0.995);
    state->exportStatusText = "Exporting " + state->exportOutputPath.filename().string() + " - " + exportPercentText(state);
    updateExportProgressUi(state);
  } else if (text == "progress=end") {
    state->exportProgress = 1.0;
    state->exportStatusText = "Finalizing " + state->exportOutputPath.filename().string();
    updateExportProgressUi(state);
  }

  readNextExportProgressLine(state);
}

void onExportProcessDone(GObject *source, GAsyncResult *result, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  GError *error = nullptr;
  const gboolean ok = g_subprocess_wait_check_finish(G_SUBPROCESS(source), result, &error);
  state->exportActive = false;

  if (ok) {
    state->exportProgress = 1.0;
    state->exportStatusText = "Export complete: " + state->exportOutputPath.string();
    setStatus(state, state->exportStatusText);
  } else {
    const std::string message = error != nullptr ? error->message : "unknown error";
    state->exportStatusText = "Export failed: " + message;
    setStatus(state, state->exportStatusText);
  }
  if (error != nullptr) {
    g_error_free(error);
  }

  if (state->exportProcess == G_SUBPROCESS(source)) {
    g_object_unref(state->exportProcess);
    state->exportProcess = nullptr;
  }
  updateExportProgressUi(state);
}

void onAbout(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  auto *dialog = gtk_about_dialog_new();
  gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(state->window));
  gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);

  gtk_about_dialog_set_program_name(GTK_ABOUT_DIALOG(dialog), "Tune Video Editor");
  gtk_about_dialog_set_version(GTK_ABOUT_DIALOG(dialog), "0.1.0");
  gtk_about_dialog_set_comments(GTK_ABOUT_DIALOG(dialog),
                                "Professional timeline video editor for Linux.");
  gtk_about_dialog_set_copyright(GTK_ABOUT_DIALOG(dialog),
                                 "Developed by Tunnelbiz Studio Sdn Bhd");
  gtk_about_dialog_set_license_type(GTK_ABOUT_DIALOG(dialog), GTK_LICENSE_GPL_3_0);
  gtk_about_dialog_set_wrap_license(GTK_ABOUT_DIALOG(dialog), TRUE);
  gtk_about_dialog_set_license(
      GTK_ABOUT_DIALOG(dialog),
      "License: GPL-3.0-or-later.\n\n"
      "Developed by Tunnelbiz Studio Sdn Bhd.\n\n"
      "This application is being built as GPL-compatible software and may integrate GPL media technology such as MLT. "
      "Kdenlive and Shotcut were studied as architectural references for timeline commands, effect stacks, media bins, "
      "jobs, and shortcut management. Their source code remains under its original GPL notices.\n\n"
      "Current build uses GTK and GStreamer for the GUI and preview path.\n\n"
      "Toolbar icons: Font Awesome Free SVG icons, CC BY 4.0. See NOTICE.md.");

  const char *authors[] = {"Tunnelbiz Studio Sdn Bhd", nullptr};
  gtk_about_dialog_set_authors(GTK_ABOUT_DIALOG(dialog), authors);

  const auto path = logoPath();
  if (!path.empty()) {
    GError *error = nullptr;
    auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(path.string().c_str(), 128, 128, TRUE, &error);
    if (pixbuf != nullptr) {
      gtk_about_dialog_set_logo(GTK_ABOUT_DIALOG(dialog), pixbuf);
      g_object_unref(pixbuf);
    } else if (error != nullptr) {
      g_error_free(error);
    }
  }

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
    loadedClip = state->loadedTimelineClip.valid()
                     ? state->session.project().timeline().findClip(state->loadedTimelineClip.trackId,
                                                                    state->loadedTimelineClip.clipId)
                     : nullptr;
  }

  if (loadedClip != nullptr) {
    setPreviewAudioGain(state, clipAudioGainAtTimelineFrame(*loadedClip, state->playheadFrame));
  }
  syncTextOverlayAtPlayhead(state);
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

void setTimelineTrackHeight(AppState *state, int height, const char *statusLabel) {
  const int nextHeight = std::clamp(height, kTimelineTrackHeightMin, kTimelineTrackHeightMax);
  if (state->timelineTrackHeight == nextHeight) {
    std::ostringstream status;
    status << statusLabel << " " << nextHeight << " px";
    setStatus(state, status.str());
    return;
  }

  state->timelineTrackHeight = nextHeight;
  if (state->timelineArea != nullptr) {
    clampTimelineTrackOffset(state, gtk_widget_get_allocated_height(state->timelineArea));
  }

  std::ostringstream status;
  status << statusLabel << " " << nextHeight << " px";
  setStatus(state, status.str());
  refreshTimeline(state);
}

void adjustTimelineTrackHeight(AppState *state, int steps) {
  setTimelineTrackHeight(state,
                         timelineTrackHeight(state) + steps * kTimelineTrackHeightStep,
                         "Timeline clip height");
}

void onIncreaseTimelineHeight(GtkWidget *, gpointer userData) {
  adjustTimelineTrackHeight(static_cast<AppState *>(userData), 1);
}

void onDecreaseTimelineHeight(GtkWidget *, gpointer userData) {
  adjustTimelineTrackHeight(static_cast<AppState *>(userData), -1);
}

void onResetTimelineHeight(GtkWidget *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  state->timelineTrackHeight = kTimelineTrackHeight;
  state->timelineTrackHeights.clear();
  if (state->timelineArea != nullptr) {
    clampTimelineTrackOffset(state, gtk_widget_get_allocated_height(state->timelineArea));
  }
  setStatus(state, "Timeline clip height reset");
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

void drawTimelineMediaPlaceholder(cairo_t *cr, double x, double y, double width, double height) {
  if (width <= 1.0 || height <= 1.0) {
    return;
  }

  cairo_save(cr);
  cairo_rectangle(cr, x, y, width, height);
  cairo_clip(cr);

  cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.22);
  cairo_rectangle(cr, x, y, width, height);
  cairo_fill(cr);

  cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.18);
  cairo_set_line_width(cr, 1.0);
  for (double lineX = x + 10.0; lineX < x + width; lineX += 18.0) {
    cairo_move_to(cr, lineX, y);
    cairo_line_to(cr, lineX + height * 0.45, y + height);
  }
  cairo_stroke(cr);

  const double holeW = std::min(5.0, std::max(2.0, width * 0.08));
  const double holeH = std::min(4.0, std::max(2.0, height * 0.12));
  cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.30);
  for (double holeY = y + 5.0; holeY + holeH < y + height - 4.0; holeY += holeH + 5.0) {
    cairo_rectangle(cr, x + 4.0, holeY, holeW, holeH);
    cairo_rectangle(cr, x + width - holeW - 4.0, holeY, holeW, holeH);
  }
  cairo_fill(cr);

  cairo_restore(cr);
}

void drawTimelineAudioGlassBackground(cairo_t *cr,
                                      double x,
                                      double y,
                                      double width,
                                      double height,
                                      bool selected) {
  if (width <= 1.0 || height <= 1.0) {
    return;
  }

  cairo_save(cr);
  cairo_rectangle(cr, x, y, width, height);
  cairo_clip(cr);

  auto *glass = cairo_pattern_create_linear(0.0, y, 0.0, y + height);
  cairo_pattern_add_color_stop_rgba(glass, 0.00, 0.44, 0.82, 1.00, selected ? 0.44 : 0.34);
  cairo_pattern_add_color_stop_rgba(glass, 0.42, 0.09, 0.35, 0.58, selected ? 0.36 : 0.28);
  cairo_pattern_add_color_stop_rgba(glass, 1.00, 0.02, 0.13, 0.26, selected ? 0.50 : 0.38);
  cairo_set_source(cr, glass);
  cairo_rectangle(cr, x, y, width, height);
  cairo_fill(cr);
  cairo_pattern_destroy(glass);

  auto *shine = cairo_pattern_create_linear(0.0, y, 0.0, y + height);
  cairo_pattern_add_color_stop_rgba(shine, 0.00, 1.00, 1.00, 1.00, selected ? 0.22 : 0.16);
  cairo_pattern_add_color_stop_rgba(shine, 0.28, 1.00, 1.00, 1.00, 0.04);
  cairo_pattern_add_color_stop_rgba(shine, 1.00, 1.00, 1.00, 1.00, 0.00);
  cairo_set_source(cr, shine);
  cairo_rectangle(cr, x, y, width, height);
  cairo_fill(cr);
  cairo_pattern_destroy(shine);

  cairo_set_line_width(cr, 1.0);
  cairo_set_source_rgba(cr, 0.78, 0.96, 1.00, selected ? 0.54 : 0.34);
  cairo_move_to(cr, x + 0.5, y + 0.5);
  cairo_line_to(cr, x + width - 0.5, y + 0.5);
  cairo_stroke(cr);

  cairo_set_source_rgba(cr, 0.06, 0.45, 0.78, selected ? 0.62 : 0.42);
  cairo_move_to(cr, x + 0.5, y + height - 0.5);
  cairo_line_to(cr, x + width - 0.5, y + height - 0.5);
  cairo_stroke(cr);

  cairo_set_source_rgba(cr, 1.00, 1.00, 1.00, selected ? 0.12 : 0.08);
  cairo_move_to(cr, x, y + height * 0.5);
  cairo_line_to(cr, x + width, y + height * 0.5);
  cairo_stroke(cr);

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
  if (!clipShowsInlineAudio(state, clip)) {
    return;
  }
  (void)fg;
  (void)selectedColor;

  drawTimelineAudioGlassBackground(cr, x, y, width, height, selected);

  cairo_save(cr);
  cairo_rectangle(cr, x, y, width, height);
  cairo_clip(cr);

  auto *pixbuf = timelineFastInteractionActive(state)
                     ? nullptr
                     : timelineWaveformPixbuf(state, std::filesystem::path(*clip.mediaPath));
  if (pixbuf != nullptr) {
    drawPixbufStretch(cr, pixbuf, x, y + 2.0, width, height - 4.0, selected ? 0.88 : 0.72);
  } else {
    cairo_set_source_rgba(cr, 0.74, 0.94, 1.0, selected ? 0.58 : 0.42);
    const int bars = std::max(4, std::min(96, static_cast<int>(width / 5.0)));
    for (int bar = 0; bar < bars; ++bar) {
      const double phase = static_cast<double>(bar % 13) / 12.0;
      const double barH = (height - 12.0) * (0.20 + 0.70 * std::abs(std::sin(phase * 3.14159)));
      const double barX = x + 4.0 + bar * ((width - 8.0) / bars);
      cairo_rectangle(cr, barX, y + (height - barH) * 0.5, 2.0, barH);
    }
    cairo_fill(cr);
  }

  const auto volumeKeyframes = audioVolumeKeyframeIndexes(clip);
  const double duration = static_cast<double>(std::max<std::int64_t>(1, clip.duration.frames()));
  auto buildVolumePath = [&]() {
    const int samples = std::max(2, std::min(180, static_cast<int>(std::ceil(width / 6.0))));
    const double drawableWidth = std::max(1.0, width - 10.0);
    const double startY = audioGainValueToLineY(clipAudioGainAtLocalFrame(clip, 0), y, height);
    cairo_move_to(cr, x + 5.0, startY);
    if (volumeKeyframes.empty()) {
      cairo_line_to(cr, x + width - 5.0, startY);
      return;
    }

    for (int sample = 1; sample <= samples; ++sample) {
      const double ratio = static_cast<double>(sample) / static_cast<double>(samples);
      const auto localFrame = static_cast<std::int64_t>(std::llround(ratio * std::max(0.0, duration - 1.0)));
      const double sampleX = x + 5.0 + ratio * drawableWidth;
      const double sampleY = audioGainValueToLineY(clipAudioGainAtLocalFrame(clip, localFrame), y, height);
      cairo_line_to(cr, sampleX, sampleY);
    }
  };

  cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);

  cairo_set_source_rgba(cr, 0.0, 0.02, 0.04, 0.72);
  cairo_set_line_width(cr, selected ? 3.1 : 2.5);
  buildVolumePath();
  cairo_stroke(cr);

  cairo_set_source_rgba(cr, 0.25, 0.86, 1.0, selected ? 0.78 : 0.54);
  cairo_set_line_width(cr, selected ? 2.0 : 1.55);
  buildVolumePath();
  cairo_stroke(cr);

  cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, selected ? 0.98 : 0.86);
  cairo_set_line_width(cr, selected ? 0.85 : 0.65);
  buildVolumePath();
  cairo_stroke(cr);

  if (!volumeKeyframes.empty()) {
    for (const auto keyframeIndex : volumeKeyframes) {
      const auto &keyframe = clip.keyframes.at(static_cast<std::size_t>(keyframeIndex));
      const double keyX = x + std::clamp<double>(static_cast<double>(keyframe.frame) / duration, 0.0, 1.0) * width;
      const double keyY = audioGainValueToLineY(keyframe.value, y, height);
      cairo_set_source_rgba(cr, 0.0, 0.02, 0.04, 0.70);
      cairo_arc(cr, keyX, keyY + 1.0, selected ? 4.9 : 4.3, 0, 2.0 * 3.14159);
      cairo_fill(cr);
      cairo_set_source_rgba(cr, 0.78, 0.97, 1.0, selected ? 0.98 : 0.88);
      cairo_arc(cr, keyX, keyY, selected ? 3.7 : 3.1, 0, 2.0 * 3.14159);
      cairo_fill(cr);
      cairo_set_source_rgba(cr, 0.05, 0.42, 0.68, 0.82);
      cairo_set_line_width(cr, 1.0);
      cairo_arc(cr, keyX, keyY, selected ? 3.7 : 3.1, 0, 2.0 * 3.14159);
      cairo_stroke(cr);

      const auto sortedIt = std::find(volumeKeyframes.begin(), volumeKeyframes.end(), keyframeIndex);
      if (sortedIt != volumeKeyframes.end()) {
        const int sortedIndex = static_cast<int>(std::distance(volumeKeyframes.begin(), sortedIt));
        for (int side : {-1, 1}) {
          double handleX = 0.0;
          double handleY = 0.0;
          if (!volumeCurveHandlePoint(clip,
                                      volumeKeyframes,
                                      sortedIndex,
                                      side,
                                      x,
                                      width,
                                      y,
                                      height,
                                      handleX,
                                      handleY)) {
            continue;
          }

          bool activeCurve = isCurveInterpolation(keyframe.interpolation);
          if (side < 0 && sortedIndex > 0) {
            const auto previousIndex = volumeKeyframes.at(static_cast<std::size_t>(sortedIndex - 1));
            activeCurve = isCurveInterpolation(clip.keyframes.at(static_cast<std::size_t>(previousIndex)).interpolation);
          }
          cairo_set_source_rgba(cr, 0.78, 0.97, 1.0, activeCurve ? 0.70 : 0.38);
          cairo_set_line_width(cr, activeCurve ? 1.2 : 0.9);
          cairo_move_to(cr, keyX, keyY);
          cairo_line_to(cr, handleX, handleY);
          cairo_stroke(cr);

          cairo_set_source_rgba(cr, 0.0, 0.02, 0.04, activeCurve ? 0.70 : 0.46);
          cairo_arc(cr, handleX, handleY + 0.8, activeCurve ? 3.8 : 3.2, 0, 2.0 * 3.14159);
          cairo_fill(cr);
          cairo_set_source_rgba(cr, 0.82, 1.0, 1.0, activeCurve ? 0.96 : 0.66);
          cairo_arc(cr, handleX, handleY, activeCurve ? 2.7 : 2.2, 0, 2.0 * 3.14159);
          cairo_fill(cr);
        }
      }
    }
  } else if (selected) {
    const double lineY = audioGainToLineY(clip, y, height);
    const double handleX = x + std::min(width - 12.0, std::max(12.0, width * 0.5));
    cairo_set_source_rgba(cr, 0.0, 0.02, 0.04, 0.62);
    cairo_arc(cr, handleX, lineY + 1.0, 4.6, 0, 2.0 * 3.14159);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, 0.85, 0.98, 1.0, 0.98);
    cairo_arc(cr, handleX, lineY, 3.4, 0, 2.0 * 3.14159);
    cairo_fill(cr);
  }

  cairo_restore(cr);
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

  if (timelineFastInteractionActive(state)) {
    drawTimelineMediaPlaceholder(cr, x, y, width, height);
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
      drawTimelineMediaPlaceholder(cr, tileX, y, visibleWidth, height);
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

  int y = kTimelineRulerHeight;
  std::size_t visibleIndex = 0;
  for (std::size_t trackIndex = static_cast<std::size_t>(std::max(0, state->timelineTrackOffset));
       trackIndex < tracks.size();
       ++trackIndex, ++visibleIndex) {
    const auto &track = tracks.at(trackIndex);
    const int trackHeight = timelineTrackHeightForTrack(state, track);
    if (y > height) {
      break;
    }
    const bool selectedTrack = state->selectedTrackId == track.id ||
                               (state->selectedClip.valid() && state->selectedClip.trackId == track.id);

    setSource(cr, fg, selectedTrack ? 0.12 : ((visibleIndex % 2 == 0) ? 0.045 : 0.075));
    cairo_rectangle(cr, 0, y, width, trackHeight - 1);
    cairo_fill(cr);

    cairo_save(cr);
    cairo_rectangle(cr, bodyX, y, bodyW, trackHeight - 1);
    cairo_clip(cr);
    for (const auto &clip : track.clips) {
      const double x = timelineFrameToX(state, clip.start.frame(), pxPerFrame);
      const double w = std::max(18.0, clip.duration.frames() * pxPerFrame);
      if (x + w < kTimelineLabelWidth || x > width) {
        continue;
      }
      const double clipY = y + 6;
      const double clipH = trackHeight - 12;
      const bool selected = state->selectedClip.trackId == track.id && state->selectedClip.clipId == clip.id;
      const bool hovered = state->hoverTimelineClip.trackId == track.id && state->hoverTimelineClip.clipId == clip.id;
      const bool hoverLeft = hovered && state->hoverTimelineMode == TimelineDragMode::TrimStart;
      const bool hoverRight = hovered && state->hoverTimelineMode == TimelineDragMode::TrimEnd;
      const bool showTrimHandles = selected || hoverLeft || hoverRight;
      const bool showBladeLine = hovered &&
                                 state->tool == ToolMode::Blade &&
                                 state->hoverTimelineFrame > clip.start.frame() &&
                                 state->hoverTimelineFrame < clip.start.frame() + clip.duration.frames() &&
                                 isBladeCursorClipKind(clip.kind);
      const bool visualClip = clip.kind == tune::core::ClipKind::Video || clip.kind == tune::core::ClipKind::Image;
      const bool inlineAudio = clipShowsInlineAudio(state, clip);
      const bool videoWithInlineAudio = clip.kind == tune::core::ClipKind::Video && inlineAudio;
      double audioY = clipY;
      double audioH = clipH;
      double videoY = clipY;
      double videoH = clipH;
      if (inlineAudio) {
        timelineAudioAreaForClip(clip, clipY, clipH, audioY, audioH);
      }
      if (videoWithInlineAudio) {
        timelineVideoAreaForInlineAudio(clipY, clipH, videoY, videoH);
      }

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
        drawTimelineThumbnailStrip(state, cr, clip, x, videoY, w, videoH, pxPerFrame);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.48);
        cairo_rectangle(cr, x, videoY + std::max(0.0, videoH - 15.0), w, std::min(15.0, videoH));
        cairo_fill(cr);
        if (videoWithInlineAudio) {
          drawTimelineAudioWaveform(state, cr, clip, x, audioY, w, audioH, fg, selectedColor, selected);
          cairo_set_source_rgba(cr, 0.72, 0.94, 1.0, 0.42);
          cairo_set_line_width(cr, 1.0);
          cairo_move_to(cr, x, audioY + 0.5);
          cairo_line_to(cr, x + w, audioY + 0.5);
          cairo_stroke(cr);
        }
      } else if (clip.kind == tune::core::ClipKind::Audio) {
        drawTimelineAudioWaveform(state, cr, clip, x, audioY, w, audioH, fg, selectedColor, selected);
      }

      if (selected) {
        setSource(cr, fg);
        cairo_set_line_width(cr, 2.0);
        cairo_rectangle(cr, x + 1, clipY + 1, w - 2, clipH - 2);
        cairo_stroke(cr);
      }

      if (showTrimHandles) {
        const double handleW = std::clamp(w * 0.18, 7.0, 13.0);
        auto drawHandle = [&](bool left, bool active) {
          const double hx = left ? x : x + w - handleW;
          setSource(cr, active ? selectedColor : fg, active ? 0.82 : 0.54);
          cairo_rectangle(cr, hx, clipY + 1.0, handleW, clipH - 2.0);
          cairo_fill(cr);

          cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, active ? 0.96 : 0.70);
          cairo_set_line_width(cr, 1.2);
          const double lineX = left ? hx + handleW * 0.56 : hx + handleW * 0.44;
          cairo_move_to(cr, lineX - 1.8, clipY + 8.0);
          cairo_line_to(cr, lineX - 1.8, clipY + clipH - 8.0);
          cairo_move_to(cr, lineX + 1.8, clipY + 8.0);
          cairo_line_to(cr, lineX + 1.8, clipY + clipH - 8.0);
          cairo_stroke(cr);
        };

        drawHandle(true, hoverLeft || state->dragMode == TimelineDragMode::TrimStart);
        drawHandle(false, hoverRight || state->dragMode == TimelineDragMode::TrimEnd);
      }

      if (showBladeLine) {
        const double cutX = timelineFrameToX(state, state->hoverTimelineFrame, pxPerFrame);
        cairo_save(cr);
        cairo_rectangle(cr, x, clipY, w, clipH);
        cairo_clip(cr);

        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.34);
        cairo_set_line_width(cr, 4.0);
        cairo_move_to(cr, cutX + 1.0, clipY + 2.0);
        cairo_line_to(cr, cutX + 1.0, clipY + clipH - 2.0);
        cairo_stroke(cr);

        cairo_set_source_rgba(cr, 1.0, 0.18, 0.12, 0.96);
        cairo_set_line_width(cr, 2.0);
        const double dash[] = {5.0, 3.0};
        cairo_set_dash(cr, dash, 2, 0.0);
        cairo_move_to(cr, cutX + 0.5, clipY + 2.0);
        cairo_line_to(cr, cutX + 0.5, clipY + clipH - 2.0);
        cairo_stroke(cr);
        cairo_set_dash(cr, nullptr, 0, 0.0);

        cairo_move_to(cr, cutX, clipY + 1.0);
        cairo_line_to(cr, cutX - 5.0, clipY + 8.0);
        cairo_line_to(cr, cutX + 5.0, clipY + 8.0);
        cairo_close_path(cr);
        cairo_fill(cr);
        cairo_move_to(cr, cutX, clipY + clipH - 1.0);
        cairo_line_to(cr, cutX - 5.0, clipY + clipH - 8.0);
        cairo_line_to(cr, cutX + 5.0, clipY + clipH - 8.0);
        cairo_close_path(cr);
        cairo_fill(cr);
        cairo_restore(cr);
      }

      if (!clip.keyframes.empty()) {
        setSource(cr, fg, 0.68);
        for (const auto &keyframe : clip.keyframes) {
          if (isAudioVolumeKeyframe(keyframe)) {
            continue;
          }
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
        const double fadeY = inlineAudio ? audioY : clipY;
        const double fadeH = inlineAudio ? audioH : clipH;
        setSource(cr, fg, 0.55);
        cairo_set_line_width(cr, 1.2);
        if (clip.audioFadeInFrames > 0) {
          const double fadeW = std::min(w * 0.5, clip.audioFadeInFrames * pxPerFrame);
          cairo_move_to(cr, x, fadeY + fadeH - 3.0);
          cairo_line_to(cr, x + fadeW, fadeY + 3.0);
          cairo_stroke(cr);
        }
        if (clip.audioFadeOutFrames > 0) {
          const double fadeW = std::min(w * 0.5, clip.audioFadeOutFrames * pxPerFrame);
          cairo_move_to(cr, x + w - fadeW, fadeY + 3.0);
          cairo_line_to(cr, x + w, fadeY + fadeH - 3.0);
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
      const double labelY = videoWithInlineAudio ? videoY : clipY;
      const double labelH = videoWithInlineAudio ? videoH : clipH;
      cairo_rectangle(cr, x + 6, labelY, std::max(0.0, w - 12), labelH);
      cairo_clip(cr);
      cairo_move_to(cr, x + 7, labelY + labelH - 5);
      cairo_show_text(cr, clipLabel.c_str());
      cairo_restore(cr);
    }
    cairo_restore(cr);

    setSource(cr, selectedTrack ? selectedColor : fg, selectedTrack ? 0.20 : 0.12);
    cairo_rectangle(cr, 0, y, kTimelineLabelWidth, trackHeight - 1);
    cairo_fill(cr);

    setSource(cr, fg, 0.22);
    cairo_move_to(cr, kTimelineLabelWidth + 0.5, y);
    cairo_line_to(cr, kTimelineLabelWidth + 0.5, y + trackHeight - 1);
    cairo_stroke(cr);

    setSource(cr, fg);
    cairo_save(cr);
    cairo_rectangle(cr, 8, y, kTimelineLabelWidth - 14, trackHeight - 1);
    cairo_clip(cr);
    cairo_move_to(cr, 10, y + 30);
    cairo_show_text(cr, track.name.c_str());
    cairo_restore(cr);

    const bool hoverResize = state->hoverTimelineMode == TimelineDragMode::TrackResize &&
                             state->hoverTimelineTrackId == track.id;
    setSource(cr, hoverResize ? selectedColor : fg, hoverResize ? 0.85 : 0.20);
    cairo_set_line_width(cr, hoverResize ? 2.0 : 1.0);
    cairo_move_to(cr, 0, y + trackHeight - 0.5);
    cairo_line_to(cr, width, y + trackHeight - 0.5);
    cairo_stroke(cr);

    setSource(cr, hoverResize ? selectedColor : fg, hoverResize ? 0.90 : 0.38);
    cairo_set_line_width(cr, 1.0);
    const double gripY = y + trackHeight - 8.0;
    for (int grip = 0; grip < 3; ++grip) {
      cairo_move_to(cr, kTimelineLabelWidth - 26.0, gripY + grip * 3.0);
      cairo_line_to(cr, kTimelineLabelWidth - 10.0, gripY + grip * 3.0);
    }
    cairo_stroke(cr);

    y += trackHeight;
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
  gtk_widget_grab_focus(widget);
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

  if (hit.onTrackResize) {
    auto &tracks = state->session.project().timeline().tracks();
    if (hit.trackIndex >= 0 && hit.trackIndex < static_cast<int>(tracks.size())) {
      auto &track = tracks.at(static_cast<std::size_t>(hit.trackIndex));
      state->selectedClip.clear();
      state->selectedTrackId = track.id;
      state->dragMode = TimelineDragMode::TrackResize;
      state->dragTrackId = track.id;
      state->dragTrackStartIndex = hit.trackIndex;
      state->dragTrackStartHeight = timelineTrackHeightForTrack(state, track);
      state->dragTrackStartY = event->y;
      setTimelineCursor(widget, GDK_SB_V_DOUBLE_ARROW, "ns-resize");
      setStatus(state, "Drag down or up to resize this timeline");
      refreshAll(state);
      return TRUE;
    }
  }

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

  const bool audioKeyframeClick = hit.onAudioArea && clipShowsInlineAudio(state, *clip);
  if (audioKeyframeClick) {
    const bool sameAudioClickTarget =
        state->pendingAudioKeyframeClick.trackId == hit.selection.trackId &&
        state->pendingAudioKeyframeClick.clipId == hit.selection.clipId;
    const guint32 elapsedMs = event->time >= state->pendingAudioKeyframeClickTime
                                  ? event->time - state->pendingAudioKeyframeClickTime
                                  : 0;
    if (sameAudioClickTarget &&
        state->pendingAudioKeyframeClickTime != 0 &&
        elapsedMs <= kAudioKeyframeDoubleClickWindowMs) {
      state->pendingAudioKeyframeClick.clear();
      state->pendingAudioKeyframeClickTime = 0;
      state->pendingAudioKeyframeClickFrame = -1;
      addVolumeKeyframeFromTimelineClick(state,
                                         hit,
                                         *clip,
                                         event->y,
                                         "Volume keyframe added by double-click");
      return TRUE;
    }

    state->pendingAudioKeyframeClick = hit.selection;
    state->pendingAudioKeyframeClickTime = event->time;
    state->pendingAudioKeyframeClickFrame = hit.frame;
  } else {
    state->pendingAudioKeyframeClick.clear();
    state->pendingAudioKeyframeClickTime = 0;
    state->pendingAudioKeyframeClickFrame = -1;
  }

  if (event->type == GDK_2BUTTON_PRESS) {
    if (audioKeyframeClick) {
      state->pendingAudioKeyframeClick.clear();
      state->pendingAudioKeyframeClickTime = 0;
      state->pendingAudioKeyframeClickFrame = -1;
      addVolumeKeyframeFromTimelineClick(state,
                                         hit,
                                         *clip,
                                         event->y,
                                         "Volume keyframe added by double-click");
      return TRUE;
    }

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
  if (state->tool == ToolMode::Blade) {
    setTimelineBladeCursor(widget);
    setStatus(state, "Click inside video, audio, or image clip to blade");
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
  if (hit.onVolumeCurveHandle && state->tool == ToolMode::Select) {
    state->dragMode = TimelineDragMode::VolumeCurveHandle;
    state->dragKeyframeIndex = hit.keyframeIndex;
    state->dragCurveHandleSide = hit.curveHandleSide;
    setTimelineCursor(widget, GDK_SB_H_DOUBLE_ARROW, "ew-resize");
    setStatus(state, "Drag keyframe tail to shape volume curve");
    refreshAll(state);
    return TRUE;
  }
  if (hit.onVolumeKeyframe && state->tool == ToolMode::Select) {
    state->dragMode = TimelineDragMode::VolumeKeyframe;
    state->dragKeyframeIndex = hit.keyframeIndex;
    setTimelineCursor(widget, GDK_FLEUR, "move");
    setStatus(state, "Drag volume keyframe");
    refreshAll(state);
    return TRUE;
  }
  if (hit.onAudioGainLine && state->tool == ToolMode::Select) {
    state->dragMode = TimelineDragMode::AudioGain;
    setStatus(state, "Drag audio gain line");
    refreshAll(state);
    return TRUE;
  }

  const auto midpoint = start + clip->duration.frames() / 2;
  if (hit.onLeftEdge || (state->tool == ToolMode::Trim && hit.frame < midpoint)) {
    state->dragMode = TimelineDragMode::TrimStart;
    setTimelineCursor(widget, GDK_SB_H_DOUBLE_ARROW, "ew-resize");
    setStatus(state, "Drag to trim clip start");
  } else if (hit.onRightEdge || state->tool == ToolMode::Trim) {
    state->dragMode = TimelineDragMode::TrimEnd;
    setTimelineCursor(widget, GDK_SB_H_DOUBLE_ARROW, "ew-resize");
    setStatus(state, "Drag to trim clip end");
  } else {
    state->dragMode = TimelineDragMode::Move;
    resetTimelineCursor(widget);
    setStatus(state, "Drag to move clip");
  }

  refreshAll(state);
  return TRUE;
}

gboolean onTimelineMotion(GtkWidget *widget, GdkEventMotion *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event == nullptr) {
    return FALSE;
  }
  gdk_event_request_motions(event);
  if (state->dragMode == TimelineDragMode::None || (event->state & GDK_BUTTON1_MASK) == 0) {
    const bool hoverChanged = updateTimelineHover(state, widget, event->x, event->y);
    if (state->skimming && state->dragMode == TimelineDragMode::None) {
      state->playheadFrame = frameFromTimelineX(state, widget, event->x);
      syncViewerToPlayhead(state, false, false, true);
      refreshTimeline(state);
      if (state->audioSkimming) {
        setStatus(state, "Skimming with audio");
      }
      return TRUE;
    }
    return hoverChanged ? TRUE : FALSE;
  }

  const auto frame = frameFromTimelineX(state, widget, event->x);
  if (state->dragMode == TimelineDragMode::Playhead) {
    state->playheadFrame = frame;
    state->dragChanged = true;
    if (shouldRunDragViewerSync(state)) {
      syncViewerToPlayhead(state, false, false, true);
    }
    refreshTimelineDuringDrag(state);
    return TRUE;
  }

  if (state->dragMode == TimelineDragMode::Range) {
    state->rangeEndFrame = frame;
    state->playheadFrame = frame;
    state->dragChanged = true;
    if (shouldRunDragViewerSync(state)) {
      syncViewerToPlayhead(state, false, false, true);
    }
    setDragStatus(state, "Range " + std::to_string(std::min(state->rangeStartFrame, state->rangeEndFrame)) + "-" +
                             std::to_string(std::max(state->rangeStartFrame, state->rangeEndFrame)));
    refreshTimelineDuringDrag(state);
    return TRUE;
  }

  if (state->dragMode == TimelineDragMode::TrackResize) {
    if (state->dragTrackId.empty()) {
      return TRUE;
    }

    const int requestedHeight = state->dragTrackStartHeight +
                                static_cast<int>(std::lround(event->y - state->dragTrackStartY));
    const int nextHeight = std::clamp(requestedHeight, kTimelineTrackHeightMin, kTimelineTrackHeightMax);
    const int currentHeight = timelineTrackHeightForIndex(state, trackIndexById(state, state->dragTrackId));
    if (nextHeight != currentHeight) {
      state->timelineTrackHeights[state->dragTrackId] = nextHeight;
      state->dragChanged = true;
      std::ostringstream status;
      status << "Timeline height " << nextHeight << " px";
      setDragStatus(state, status.str());
      refreshTimelineDuringDrag(state);
    }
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
    const int visibleTracks = timelineScrollableTrackPage(state, height);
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
        setDragStatus(state, "Timeline reordered to row " + std::to_string(state->dragTrackTargetIndex + 1));
        refreshTimelineDuringDrag(state);
      }
    }
    return TRUE;
  }

  if (!state->dragClip.valid()) {
    return TRUE;
  }

  if (state->dragMode == TimelineDragMode::VolumeCurveHandle) {
    auto *clip = state->session.project().timeline().findClip(state->dragClip.trackId, state->dragClip.clipId);
    if (clip == nullptr ||
        state->dragKeyframeIndex < 0 ||
        state->dragCurveHandleSide == 0 ||
        state->dragKeyframeIndex >= static_cast<int>(clip->keyframes.size()) ||
        !isAudioVolumeKeyframe(clip->keyframes.at(static_cast<std::size_t>(state->dragKeyframeIndex)))) {
      return TRUE;
    }

    const int width = gtk_widget_get_allocated_width(widget);
    const double pxPerFrame = timelinePixelsPerFrame(state, width);
    const auto indexes = audioVolumeKeyframeIndexes(*clip);
    const auto sortedIt = std::find(indexes.begin(), indexes.end(), state->dragKeyframeIndex);
    if (sortedIt == indexes.end()) {
      return TRUE;
    }

    const int sortedIndex = static_cast<int>(std::distance(indexes.begin(), sortedIt));
    auto &visibleKeyframe = clip->keyframes.at(static_cast<std::size_t>(state->dragKeyframeIndex));
    int controlKeyframeIndex = state->dragKeyframeIndex;
    std::int64_t segmentFrames = 0;
    double anchorX = timelineFrameToX(state, clip->start.frame() + visibleKeyframe.frame, pxPerFrame);

    if (state->dragCurveHandleSide < 0) {
      if (sortedIndex == 0) {
        segmentFrames = visibleKeyframe.frame;
      } else {
        controlKeyframeIndex = indexes.at(static_cast<std::size_t>(sortedIndex - 1));
        const auto &previous = clip->keyframes.at(static_cast<std::size_t>(controlKeyframeIndex));
        segmentFrames = visibleKeyframe.frame - previous.frame;
      }
      if (segmentFrames <= 1) {
        return TRUE;
      }
    } else {
      if (sortedIndex + 1 >= static_cast<int>(indexes.size())) {
        return TRUE;
      }
      const auto &next = clip->keyframes.at(static_cast<std::size_t>(indexes.at(static_cast<std::size_t>(sortedIndex + 1))));
      segmentFrames = next.frame - visibleKeyframe.frame;
      if (segmentFrames <= 1) {
        return TRUE;
      }
    }

    const double segmentPixels = std::max(1.0, static_cast<double>(segmentFrames) * pxPerFrame);
    const double distance = state->dragCurveHandleSide < 0 ? anchorX - event->x : event->x - anchorX;
    const double strength = std::clamp(distance / segmentPixels, 0.12, 0.85);
    auto &controlKeyframe = clip->keyframes.at(static_cast<std::size_t>(controlKeyframeIndex));
    controlKeyframe.property = kAudioVolumeKeyframeProperty;
    controlKeyframe.interpolation = curveInterpolationValue(strength);

    state->dragChanged = true;
    state->modified = true;
    std::ostringstream status;
    status << "Volume curve tail " << static_cast<int>(std::round(strength * 100.0)) << "%";
    setDragStatus(state, status.str());
    refreshTimelineDuringDrag(state);
    return TRUE;
  }

  if (state->dragMode == TimelineDragMode::VolumeKeyframe) {
    auto *clip = state->session.project().timeline().findClip(state->dragClip.trackId, state->dragClip.clipId);
    if (clip == nullptr ||
        state->dragKeyframeIndex < 0 ||
        state->dragKeyframeIndex >= static_cast<int>(clip->keyframes.size()) ||
        !isAudioVolumeKeyframe(clip->keyframes.at(static_cast<std::size_t>(state->dragKeyframeIndex)))) {
      return TRUE;
    }

    const int trackIndex = trackIndexById(state, state->dragClip.trackId);
    if (trackIndex < 0) {
      return TRUE;
    }

    const int trackHeight = timelineTrackHeightForIndex(state, trackIndex);
    const double clipY = timelineTrackYForIndex(state, trackIndex) + 6.0;
    const double clipH = trackHeight - 12.0;
    double audioY = clipY;
    double audioH = clipH;
    timelineAudioAreaForClip(*clip, clipY, clipH, audioY, audioH);

    auto &keyframe = clip->keyframes.at(static_cast<std::size_t>(state->dragKeyframeIndex));
    keyframe.property = kAudioVolumeKeyframeProperty;
    keyframe.frame = std::clamp<std::int64_t>(
        frame - clip->start.frame(), 0, std::max<std::int64_t>(0, clip->duration.frames() - 1));
    keyframe.value = audioGainFromLineY(event->y, audioY, audioH);
    keyframe.interpolation = keyframe.interpolation.empty() ? "curve" : keyframe.interpolation;
    state->dragChanged = true;
    state->modified = true;

    if (state->loadedTimelineClip.trackId == state->dragClip.trackId &&
        state->loadedTimelineClip.clipId == state->dragClip.clipId &&
        shouldRunDragViewerSync(state)) {
      setPreviewAudioGain(state, clipAudioGainAtTimelineFrame(*clip, state->playheadFrame));
    }

    std::ostringstream status;
    status << "Volume keyframe " << std::showpos << std::fixed << std::setprecision(1) << keyframe.value
           << " dB at frame " << std::noshowpos << keyframe.frame;
    setDragStatus(state, status.str());
    refreshTimelineDuringDrag(state);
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

    const auto *draggedClip = state->session.project().timeline().findClip(state->dragClip.trackId,
                                                                           state->dragClip.clipId);
    if (draggedClip == nullptr) {
      return TRUE;
    }

    const int trackHeight = timelineTrackHeightForIndex(state, trackIndex);
    const double clipY = timelineTrackYForIndex(state, trackIndex) + 6.0;
    const double clipH = trackHeight - 12.0;
    double audioY = clipY;
    double audioH = clipH;
    timelineAudioAreaForClip(*draggedClip, clipY, clipH, audioY, audioH);
    const double gainDb = audioGainFromLineY(event->y, audioY, audioH);
    if (state->session.setClipAudioGain(state->dragClip.trackId, state->dragClip.clipId, gainDb)) {
      state->dragChanged = true;
      state->modified = true;
      const auto *clip = selectedClip(state);
      if (clip != nullptr &&
          state->loadedTimelineClip.trackId == state->dragClip.trackId &&
          state->loadedTimelineClip.clipId == state->dragClip.clipId &&
          shouldRunDragViewerSync(state)) {
        setPreviewAudioGain(state, clip->audioGainDb);
      }
      std::ostringstream status;
      status << "Audio gain " << std::showpos << std::fixed << std::setprecision(1) << gainDb << " dB";
      setDragStatus(state, status.str());
      refreshTimelineDuringDrag(state);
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
      const int visibleTracks = timelineScrollableTrackPage(state, height);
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
          setDragStatus(state, "Clip moved to " + tracks.at(static_cast<std::size_t>(targetTrackIndex)).name);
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
  case TimelineDragMode::VolumeKeyframe:
    break;
  case TimelineDragMode::VolumeCurveHandle:
    break;
  case TimelineDragMode::Range:
    break;
  case TimelineDragMode::TrackReorder:
    break;
  case TimelineDragMode::TrackResize:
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
    if (shouldRunDragViewerSync(state)) {
      syncViewerToPlayhead(state, false, false, true);
    }
    refreshTimelineDuringDrag(state);
  }

  return TRUE;
}

gboolean onTimelineButtonRelease(GtkWidget *widget, GdkEventButton *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (event->button != 1 || state->dragMode == TimelineDragMode::None) {
    return FALSE;
  }

  const auto mode = state->dragMode;
  const bool changed = state->dragChanged;
  const auto dragTrackId = state->dragTrackId;
  clearTimelineDrag(state);
  updateTimelineHover(state, widget, event->x, event->y);

  if (!changed) {
    if (mode == TimelineDragMode::TrackReorder && !dragTrackId.empty()) {
      setStatus(state, "Timeline selected");
    } else if (mode == TimelineDragMode::TrackResize && !dragTrackId.empty()) {
      setStatus(state, "Timeline height unchanged");
    } else {
      setStatus(state, "Playhead at frame " + std::to_string(state->playheadFrame));
    }
    refreshAll(state);
    return TRUE;
  }

  if (mode == TimelineDragMode::Playhead ||
      mode == TimelineDragMode::Range ||
      mode == TimelineDragMode::Move ||
      mode == TimelineDragMode::TrimStart ||
      mode == TimelineDragMode::TrimEnd) {
    syncViewerToPlayhead(state, false, false, true);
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
  case TimelineDragMode::VolumeKeyframe:
    markModified(state, "Volume keyframe adjusted");
    break;
  case TimelineDragMode::VolumeCurveHandle:
    markModified(state, "Volume curve handle adjusted");
    break;
  case TimelineDragMode::Range:
    setStatus(state, "Range selected");
    refreshAll(state);
    break;
  case TimelineDragMode::TrackReorder:
    markModified(state, "Timeline reordered by drag");
    break;
  case TimelineDragMode::TrackResize:
    setStatus(state, "Timeline height adjusted");
    refreshAll(state);
    break;
  case TimelineDragMode::Playhead:
  case TimelineDragMode::None:
    refreshAll(state);
    break;
  }
  refreshAll(state);
  return TRUE;
}

gboolean onTimelineLeave(GtkWidget *widget, GdkEventCrossing *, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->dragMode == TimelineDragMode::None) {
    clearTimelineHover(state, widget);
  }
  return FALSE;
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

  if ((event->state & GDK_MOD1_MASK) != 0) {
    adjustTimelineTrackHeight(state, scrollDelta < 0.0 ? 1 : -1);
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
    const auto visibleTracks = timelineScrollableTrackPage(state, gtk_widget_get_allocated_height(widget));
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

void onTimelineSizeAllocate(GtkWidget *, GdkRectangle *, gpointer userData) {
  updateTimelineScrollbars(static_cast<AppState *>(userData));
}

void onTimelineHAdjustmentChanged(GtkAdjustment *adjustment, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->updatingTimelineScrollbars) {
    return;
  }

  state->timelineViewStartFrame = std::max<std::int64_t>(
      0, static_cast<std::int64_t>(std::llround(gtk_adjustment_get_value(adjustment))));
  if (state->timelineArea != nullptr) {
    clampTimelineView(state, gtk_widget_get_allocated_width(state->timelineArea));
    updateTimelineScrollbars(state);
    gtk_widget_queue_draw(state->timelineArea);
  }
}

void onTimelineVAdjustmentChanged(GtkAdjustment *adjustment, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  if (state->updatingTimelineScrollbars) {
    return;
  }

  state->timelineTrackOffset = std::max(0, static_cast<int>(std::lround(gtk_adjustment_get_value(adjustment))));
  if (state->timelineArea != nullptr) {
    clampTimelineTrackOffset(state, gtk_widget_get_allocated_height(state->timelineArea));
    updateTimelineScrollbars(state);
    gtk_widget_queue_draw(state->timelineArea);
  }
}

void scrollTimelineHorizontalByPage(AppState *state, double direction) {
  if (state->timelineHAdjustment == nullptr) {
    return;
  }

  const double lower = gtk_adjustment_get_lower(state->timelineHAdjustment);
  const double upper = gtk_adjustment_get_upper(state->timelineHAdjustment);
  const double pageSize = gtk_adjustment_get_page_size(state->timelineHAdjustment);
  const double pageStep = std::max(1.0, gtk_adjustment_get_page_increment(state->timelineHAdjustment));
  const double maxValue = std::max(lower, upper - pageSize);
  const double next = std::clamp(gtk_adjustment_get_value(state->timelineHAdjustment) + direction * pageStep,
                                 lower,
                                 maxValue);
  gtk_adjustment_set_value(state->timelineHAdjustment, next);
}

void onTimelineScrollLeft(GtkWidget *, gpointer userData) {
  scrollTimelineHorizontalByPage(static_cast<AppState *>(userData), -1.0);
}

void onTimelineScrollRight(GtkWidget *, gpointer userData) {
  scrollTimelineHorizontalByPage(static_cast<AppState *>(userData), 1.0);
}

std::string iconForActionLabel(const char *label) {
  const std::string text = label == nullptr ? "" : label;
  if (text.find("Keyframe") != std::string::npos ||
      text.find("Curve") != std::string::npos ||
      text.find("Keyer") != std::string::npos) {
    return "key";
  }
  if (text.find("Reset") != std::string::npos ||
      text.find("Linear") != std::string::npos) {
    return "repeat";
  }
  if (text.find("Color") != std::string::npos ||
      text.find("LUT") != std::string::npos ||
      text.find("Distort") != std::string::npos) {
    return "film";
  }
  if (text.find("Mask") != std::string::npos) {
    return "eye";
  }
  if (text.find("Volume") != std::string::npos ||
      text.find("Noise") != std::string::npos) {
    return "play";
  }
  return "film";
}

GtkWidget *makeButton(const char *label, GCallback callback, AppState *state) {
  auto *button = gtk_button_new();
  const auto path = iconPath(iconForActionLabel(label));
  if (std::filesystem::exists(path)) {
    GError *error = nullptr;
    auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(path.string().c_str(), kToolbarIconSize, kToolbarIconSize, TRUE, &error);
    if (pixbuf != nullptr) {
      auto *image = gtk_image_new_from_pixbuf(pixbuf);
      g_object_unref(pixbuf);
      gtk_container_add(GTK_CONTAINER(button), image);
    } else {
      if (error != nullptr) {
        g_error_free(error);
      }
      gtk_container_add(GTK_CONTAINER(button), gtk_image_new_from_icon_name("image-missing", GTK_ICON_SIZE_BUTTON));
    }
  } else {
    gtk_container_add(GTK_CONTAINER(button), gtk_image_new_from_icon_name("image-missing", GTK_ICON_SIZE_BUTTON));
  }
  gtk_widget_set_tooltip_text(button, label);
  gtk_widget_set_size_request(button, 26, 24);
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
      auto *image = gtk_image_new_from_icon_name("image-missing", GTK_ICON_SIZE_BUTTON);
      gtk_container_add(GTK_CONTAINER(button), image);
    }
  } else {
    auto *image = gtk_image_new_from_icon_name("image-missing", GTK_ICON_SIZE_BUTTON);
    gtk_container_add(GTK_CONTAINER(button), image);
  }
  (void)fallbackLabel;
  gtk_widget_set_tooltip_text(button, tooltip);
  gtk_widget_set_size_request(button, 26, 24);
  g_signal_connect(button, "clicked", callback, state);
  return button;
}

GtkWidget *makeExportProgressButton(AppState *state) {
  auto *button = gtk_button_new();
  gtk_widget_set_tooltip_text(button, state->exportStatusText.c_str());
  gtk_widget_set_size_request(button, 28, 24);
  gtk_style_context_add_class(gtk_widget_get_style_context(button), "toolbar-progress-button");

  auto *area = gtk_drawing_area_new();
  gtk_widget_set_size_request(area, 17, 17);
  gtk_container_add(GTK_CONTAINER(button), area);
  g_signal_connect(area, "draw", G_CALLBACK(onExportProgressDraw), state);
  g_signal_connect(button, "clicked", G_CALLBACK(onExportProgressClicked), state);

  state->exportProgressButton = button;
  state->exportProgressArea = area;
  return button;
}

GtkWidget *makeExportMenuButton(AppState *state) {
  auto *button = gtk_menu_button_new();
  gtk_widget_set_tooltip_text(button, "Export / Share");
  gtk_widget_set_size_request(button, 30, 24);
  gtk_menu_button_set_direction(GTK_MENU_BUTTON(button), GTK_ARROW_DOWN);

  const auto exportIcon = iconPath("file-export");
  if (std::filesystem::exists(exportIcon)) {
    GError *error = nullptr;
    auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(exportIcon.string().c_str(),
                                                     kToolbarIconSize,
                                                     kToolbarIconSize,
                                                     TRUE,
                                                     &error);
    if (pixbuf != nullptr) {
      auto *image = gtk_image_new_from_pixbuf(pixbuf);
      g_object_unref(pixbuf);
      gtk_button_set_image(GTK_BUTTON(button), image);
      gtk_button_set_always_show_image(GTK_BUTTON(button), TRUE);
    } else if (error != nullptr) {
      g_error_free(error);
    }
  }

  auto *menu = gtk_menu_new();
  auto *allSettings = gtk_menu_item_new_with_label("Export Settings...");
  g_signal_connect(allSettings, "activate", G_CALLBACK(onExport), state);
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), allSettings);
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

  const std::vector<std::string> popularOrder = {
      "prores-422",
      "h264-1080p",
      "h264-4k",
      "h265-4k",
      "h265-mov-4k",
      "av1-webm-1440p",
      "av1-mkv-4k",
      "dnxhr-hq",
  };
  const auto presets = tune::exporting::defaultExportPresets();
  for (const auto &presetId : popularOrder) {
    const auto *preset = findExportPreset(presets, presetId);
    if (preset == nullptr) {
      continue;
    }

    std::ostringstream label;
    label << preset->name << "  ." << preset->container;
    auto *item = gtk_menu_item_new_with_label(label.str().c_str());
    g_object_set_data_full(G_OBJECT(item), "export-preset-id", g_strdup(preset->id.c_str()), g_free);
    g_signal_connect(item, "activate", G_CALLBACK(onExportPresetSelected), state);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
  }

  gtk_widget_show_all(menu);
  gtk_menu_button_set_popup(GTK_MENU_BUTTON(button), menu);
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
  addMenuItem(clipMenu, "Cantum Semula Audio", G_CALLBACK(onMergeAudioBack), state);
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
  addMenuItem(modifyMenu, "Add Volume Keyframe", G_CALLBACK(onAddVolumeKeyframe), state);
  addMenuItem(modifyMenu, "Set Volume Curve", G_CALLBACK(onSetVolumeKeyframesCurve), state);
  addMenuItem(modifyMenu, "Set Volume Linear", G_CALLBACK(onSetVolumeKeyframesLinear), state);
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
  addMenuItem(modifyMenu, "Apply Distort", G_CALLBACK(onApplyDistort), state);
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
  addMenuItem(viewMenu, "Increase Timeline Height", G_CALLBACK(onIncreaseTimelineHeight), state);
  addMenuItem(viewMenu, "Decrease Timeline Height", G_CALLBACK(onDecreaseTimelineHeight), state);
  addMenuItem(viewMenu, "Reset Timeline Height", G_CALLBACK(onResetTimelineHeight), state);
  addContextMenuSeparator(viewMenu);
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
  addMenuItem(helpMenu, "About Tune Video Editor", G_CALLBACK(onAbout), state);
  addContextMenuSeparator(helpMenu);
  addMenuItem(helpMenu, "GPL License", G_CALLBACK(onLicense), state);

  return menuBar;
}

GtkWidget *buildToolbar(AppState *state) {
  auto *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_style_context_add_class(gtk_widget_get_style_context(bar), "app-toolbar");
  gtk_widget_set_margin_start(bar, 6);
  gtk_widget_set_margin_end(bar, 6);
  gtk_widget_set_margin_top(bar, 4);
  gtk_widget_set_margin_bottom(bar, 4);

  gtk_box_pack_start(GTK_BOX(bar), makeExportProgressButton(state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("plus", "New", "New Project", G_CALLBACK(onNewProject), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("folder-open", "Open", "Open Project", G_CALLBACK(onOpenProject), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("floppy-disk", "Save", "Save Project", G_CALLBACK(onSaveProject), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(bar), makeIconButton("file-import", "Import", "Import Media...", G_CALLBACK(onImportMedia), state), FALSE, FALSE, 0);

  auto *rightBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_box_pack_start(GTK_BOX(rightBox), state->projectLabel, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(rightBox), makeExportMenuButton(state), FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(bar), rightBox, FALSE, FALSE, 0);
  return bar;
}

GtkWidget *buildLibrary(AppState *state) {
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_style_context_add_class(gtk_widget_get_style_context(box), "workspace-panel");
  gtk_style_context_add_class(gtk_widget_get_style_context(box), "library-panel");
  gtk_widget_set_size_request(box, kLibraryMinWidth, -1);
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
  gtk_style_context_add_class(gtk_widget_get_style_context(notebook), "panel-notebook");

  state->mediaList = gtk_list_box_new();
  gtk_widget_add_events(state->mediaList,
                        GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK);
  g_signal_connect(state->mediaList, "row-selected", G_CALLBACK(onMediaSelected), state);
  g_signal_connect(state->mediaList, "row-activated", G_CALLBACK(onMediaRowActivated), state);
  g_signal_connect(state->mediaList, "button-press-event", G_CALLBACK(onMediaListButtonPress), state);
  g_signal_connect(state->mediaList, "button-release-event", G_CALLBACK(onMediaListButtonRelease), state);
  gtk_drag_source_set(state->mediaList, GDK_BUTTON1_MASK, kMediaDragTargets, 1, GDK_ACTION_COPY);
  g_signal_connect(state->mediaList, "drag-data-get", G_CALLBACK(onMediaDragDataGet), state);
  gtk_drag_dest_set(state->mediaList, GTK_DEST_DEFAULT_ALL, kMediaDragTargets, 2, GDK_ACTION_COPY);
  g_signal_connect(state->mediaList, "drag-data-received", G_CALLBACK(onLibraryDragDataReceived), state);
  auto *mediaScroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(mediaScroll), FALSE);
  gtk_container_add(GTK_CONTAINER(mediaScroll), state->mediaList);
  gtk_notebook_append_page(GTK_NOTEBOOK(notebook), mediaScroll, gtk_label_new("Media"));

  state->effectsList = gtk_list_box_new();
  g_signal_connect(state->effectsList, "row-selected", G_CALLBACK(onEffectSelected), state);
  g_signal_connect(state->effectsList, "row-activated", G_CALLBACK(onEffectActivated), state);
  auto *effectsScroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(effectsScroll), FALSE);
  gtk_container_add(GTK_CONTAINER(effectsScroll), state->effectsList);
  gtk_notebook_append_page(GTK_NOTEBOOK(notebook), effectsScroll, gtk_label_new("Effects"));

  state->textStyleList = gtk_list_box_new();
  g_signal_connect(state->textStyleList, "row-selected", G_CALLBACK(onTextStyleSelected), state);
  g_signal_connect(state->textStyleList, "row-activated", G_CALLBACK(onTextStyleActivated), state);
  auto *textScroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(textScroll), FALSE);
  gtk_container_add(GTK_CONTAINER(textScroll), state->textStyleList);
  gtk_notebook_append_page(GTK_NOTEBOOK(notebook), textScroll, gtk_label_new("Text"));

  gtk_box_pack_start(GTK_BOX(box), notebook, TRUE, TRUE, 0);
  return box;
}

GtkWidget *buildViewer(AppState *state) {
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
  gtk_style_context_add_class(gtk_widget_get_style_context(box), "workspace-panel");
  gtk_style_context_add_class(gtk_widget_get_style_context(box), "viewer-panel");
  gtk_widget_set_size_request(box, -1, kTopPaneMinHeight);
  gtk_container_set_border_width(GTK_CONTAINER(box), 6);

  auto *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_pack_start(GTK_BOX(header), makeSectionTitle("Viewer"), TRUE, TRUE, 0);
  auto *zoomBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
  state->viewerZoomSpin = gtk_spin_button_new_with_range(kViewerZoomMinPercent, kViewerZoomMaxPercent, 5.0);
  gtk_spin_button_set_digits(GTK_SPIN_BUTTON(state->viewerZoomSpin), 0);
  gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(state->viewerZoomSpin), TRUE);
  gtk_spin_button_set_value(GTK_SPIN_BUTTON(state->viewerZoomSpin), state->viewerZoomPercent);
  gtk_widget_set_size_request(state->viewerZoomSpin, 58, 22);
  gtk_widget_set_tooltip_text(state->viewerZoomSpin, "Viewer size percent");
  g_signal_connect(state->viewerZoomSpin, "value-changed", G_CALLBACK(onViewerZoomChanged), state);
  gtk_box_pack_start(GTK_BOX(zoomBox), state->viewerZoomSpin, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(zoomBox), gtk_label_new("%"), FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(header), zoomBox, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(box), header, FALSE, FALSE, 0);

  state->videoHost = gtk_overlay_new();
  gtk_widget_set_size_request(state->videoHost, kViewerMinWidth, kViewerMinHeight);
  gtk_style_context_add_class(gtk_widget_get_style_context(state->videoHost), "viewer");
  g_signal_connect(state->videoHost, "size-allocate", G_CALLBACK(onViewerSizeAllocate), state);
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

GtkWidget *makeInspectorScroll(GtkWidget **bodyOut) {
  auto *scroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(scroll), FALSE);
  gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(scroll), kInspectorMinWidth);
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
  gtk_container_set_border_width(GTK_CONTAINER(box), 6);
  gtk_widget_set_margin_end(box, 12);
  gtk_container_add(GTK_CONTAINER(scroll), box);
  *bodyOut = box;
  return scroll;
}

GtkWidget *makeInspectorGrid() {
  auto *grid = gtk_grid_new();
  gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
  gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
  return grid;
}

GtkWidget *addInspectorSpin(GtkWidget *grid,
                            int row,
                            const char *label,
                            const char *property,
                            double min,
                            double max,
                            double step,
                            int digits,
                            AppState *state) {
  auto *text = gtk_label_new(label);
  gtk_label_set_xalign(GTK_LABEL(text), 0.0F);
  gtk_grid_attach(GTK_GRID(grid), text, 0, row, 1, 1);

  auto *spin = gtk_spin_button_new_with_range(min, max, step);
  gtk_spin_button_set_digits(GTK_SPIN_BUTTON(spin), digits);
  gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(spin), TRUE);
  gtk_widget_set_hexpand(spin, TRUE);
  g_object_set_data(G_OBJECT(spin), "inspector-property", const_cast<char *>(property));
  g_signal_connect(spin, "value-changed", G_CALLBACK(onInspectorSpinChanged), state);
  gtk_grid_attach(GTK_GRID(grid), spin, 1, row, 1, 1);
  return spin;
}

GtkWidget *addInspectorCheck(GtkWidget *box, const char *label, const char *property, AppState *state) {
  auto *check = gtk_check_button_new_with_label(label);
  g_object_set_data(G_OBJECT(check), "inspector-property", const_cast<char *>(property));
  g_signal_connect(check, "toggled", G_CALLBACK(onInspectorCheckToggled), state);
  gtk_box_pack_start(GTK_BOX(box), check, FALSE, FALSE, 0);
  return check;
}

GtkWidget *addInspectorCombo(GtkWidget *grid,
                             int row,
                             const char *label,
                             const char *property,
                             std::initializer_list<std::pair<const char *, const char *>> items,
                             AppState *state) {
  auto *text = gtk_label_new(label);
  gtk_label_set_xalign(GTK_LABEL(text), 0.0F);
  gtk_grid_attach(GTK_GRID(grid), text, 0, row, 1, 1);

  auto *combo = gtk_combo_box_text_new();
  for (const auto &[id, itemLabel] : items) {
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), id, itemLabel);
  }
  gtk_widget_set_hexpand(combo, TRUE);
  g_object_set_data(G_OBJECT(combo), "inspector-property", const_cast<char *>(property));
  g_signal_connect(combo, "changed", G_CALLBACK(onInspectorComboChanged), state);
  gtk_grid_attach(GTK_GRID(grid), combo, 1, row, 1, 1);
  return combo;
}

GtkWidget *makeInspectorButtonRow(std::initializer_list<GtkWidget *> buttons) {
  auto *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  for (auto *button : buttons) {
    gtk_box_pack_start(GTK_BOX(row), button, TRUE, TRUE, 0);
  }
  return row;
}

GtkWidget *makeIconTabLabel(const std::string &iconName, const char *tooltip) {
  GtkWidget *label = nullptr;
  const auto path = iconPath(iconName);
  if (std::filesystem::exists(path)) {
    GError *error = nullptr;
    auto *pixbuf = gdk_pixbuf_new_from_file_at_scale(path.string().c_str(), 14, 14, TRUE, &error);
    if (pixbuf != nullptr) {
      label = gtk_image_new_from_pixbuf(pixbuf);
      g_object_unref(pixbuf);
    } else if (error != nullptr) {
      g_error_free(error);
    }
  }
  if (label == nullptr) {
    label = gtk_label_new(tooltip);
  }
  gtk_widget_set_tooltip_text(label, tooltip);
  return label;
}

GtkWidget *buildVideoInspectorPage(AppState *state) {
  GtkWidget *body = nullptr;
  auto *scroll = makeInspectorScroll(&body);

  gtk_box_pack_start(GTK_BOX(body), makeSectionTitle("Transform"), FALSE, FALSE, 0);
  auto *transformGrid = makeInspectorGrid();
  state->inspectorPositionXSpin = addInspectorSpin(transformGrid, 0, "Position X", "position_x", -4096, 4096, 1, 1, state);
  state->inspectorPositionYSpin = addInspectorSpin(transformGrid, 1, "Position Y", "position_y", -4096, 4096, 1, 1, state);
  state->inspectorScaleSpin = addInspectorSpin(transformGrid, 2, "Scale", "scale", 10, 800, 1, 1, state);
  state->inspectorRotationSpin = addInspectorSpin(transformGrid, 3, "Rotation", "rotation", -3600, 3600, 1, 1, state);
  state->inspectorOpacitySpin = addInspectorSpin(transformGrid, 4, "Opacity", "opacity", 0, 100, 1, 1, state);
  state->inspectorBlendModeCombo =
      addInspectorCombo(transformGrid,
                        5,
                        "Blend",
                        "blend_mode",
                        {{"normal", "Normal"},
                         {"multiply", "Multiply"},
                         {"screen", "Screen"},
                         {"overlay", "Overlay"},
                         {"darken", "Darken"},
                         {"lighten", "Lighten"},
                         {"addition", "Add"},
                         {"difference", "Difference"},
                         {"exclusion", "Exclusion"},
                         {"softlight", "Soft Light"},
                         {"hardlight", "Hard Light"}},
                        state);
  gtk_box_pack_start(GTK_BOX(body), transformGrid, FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(body), makeSectionTitle("Crop"), FALSE, FALSE, 0);
  auto *cropGrid = makeInspectorGrid();
  state->inspectorCropLeftSpin = addInspectorSpin(cropGrid, 0, "Left", "crop_left", 0, 100, 1, 1, state);
  state->inspectorCropRightSpin = addInspectorSpin(cropGrid, 1, "Right", "crop_right", 0, 100, 1, 1, state);
  state->inspectorCropTopSpin = addInspectorSpin(cropGrid, 2, "Top", "crop_top", 0, 100, 1, 1, state);
  state->inspectorCropBottomSpin = addInspectorSpin(cropGrid, 3, "Bottom", "crop_bottom", 0, 100, 1, 1, state);
  gtk_box_pack_start(GTK_BOX(body), cropGrid, FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(body), makeSectionTitle("Distort"), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(body),
                     makeInspectorButtonRow({makeButton("Distort", G_CALLBACK(onApplyDistort), state),
                                             makeButton("Mask", G_CALLBACK(onApplyMask), state)}),
                     FALSE,
                     FALSE,
                     0);

  gtk_box_pack_start(GTK_BOX(body),
                     makeInspectorButtonRow({makeButton("Keyer", G_CALLBACK(onApplyChromaKey), state)}),
                     FALSE,
                     FALSE,
                     0);

  gtk_box_pack_start(GTK_BOX(body), makeSectionTitle("Retime"), FALSE, FALSE, 0);
  auto *retimeGrid = makeInspectorGrid();
  state->inspectorSpeedSpin = addInspectorSpin(retimeGrid, 0, "Speed", "speed", 0.05, 16.0, 0.05, 2, state);
  gtk_box_pack_start(GTK_BOX(body), retimeGrid, FALSE, FALSE, 0);
  state->inspectorReverseCheck = addInspectorCheck(body, "Reverse", "reverse", state);

  gtk_box_pack_start(GTK_BOX(body),
                     makeInspectorButtonRow({makeButton("Keyframe", G_CALLBACK(onAddTransformKeyframe), state),
                                             makeButton("Reset", G_CALLBACK(onResetTransform), state)}),
                     FALSE,
                     FALSE,
                     0);
  return scroll;
}

GtkWidget *buildColorInspectorPage(AppState *state) {
  GtkWidget *body = nullptr;
  auto *scroll = makeInspectorScroll(&body);

  gtk_box_pack_start(GTK_BOX(body), makeSectionTitle("Color Grade"), FALSE, FALSE, 0);
  auto *grid = makeInspectorGrid();
  state->inspectorColorExposureSpin = addInspectorSpin(grid, 0, "Exposure", "color_exposure", -5, 5, 0.05, 2, state);
  state->inspectorColorContrastSpin = addInspectorSpin(grid, 1, "Contrast", "color_contrast", -100, 100, 1, 1, state);
  state->inspectorColorSaturationSpin = addInspectorSpin(grid, 2, "Saturation", "color_saturation", 0, 4, 0.05, 2, state);
  state->inspectorColorTemperatureSpin = addInspectorSpin(grid, 3, "Temperature", "color_temperature", -100, 100, 1, 1, state);
  state->inspectorColorTintSpin = addInspectorSpin(grid, 4, "Tint", "color_tint", -100, 100, 1, 1, state);
  state->inspectorColorHighlightsSpin = addInspectorSpin(grid, 5, "Highlights", "color_highlights", -100, 100, 1, 1, state);
  state->inspectorColorMidtonesSpin = addInspectorSpin(grid, 6, "Midtones", "color_midtones", -100, 100, 1, 1, state);
  state->inspectorColorShadowsSpin = addInspectorSpin(grid, 7, "Shadows", "color_shadows", -100, 100, 1, 1, state);
  gtk_box_pack_start(GTK_BOX(body), grid, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(body),
                     makeInspectorButtonRow({makeButton("Color", G_CALLBACK(onApplyColorCorrection), state),
                                             makeButton("LUT", G_CALLBACK(onApplyLut), state),
                                             makeButton("Reset", G_CALLBACK(onResetColorGrade), state)}),
                     FALSE,
                     FALSE,
                     0);
  return scroll;
}

GtkWidget *buildAudioInspectorPage(AppState *state) {
  GtkWidget *body = nullptr;
  auto *scroll = makeInspectorScroll(&body);
  gtk_box_pack_start(GTK_BOX(body), makeSectionTitle("Audio"), FALSE, FALSE, 0);
  auto *grid = makeInspectorGrid();
  state->inspectorAudioGainSpin = addInspectorSpin(grid, 0, "Gain dB", "audio_gain", -60, 24, 0.5, 1, state);
  state->inspectorAudioFadeInSpin = addInspectorSpin(grid, 1, "Fade In", "fade_in", 0, 10000, 1, 0, state);
  state->inspectorAudioFadeOutSpin = addInspectorSpin(grid, 2, "Fade Out", "fade_out", 0, 10000, 1, 0, state);
  gtk_box_pack_start(GTK_BOX(body), grid, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(body),
                     makeInspectorButtonRow({makeButton("Volume Keyframe", G_CALLBACK(onAddVolumeKeyframe), state),
                                             makeButton("Curve", G_CALLBACK(onSetVolumeKeyframesCurve), state),
                                             makeButton("Linear", G_CALLBACK(onSetVolumeKeyframesLinear), state)}),
                     FALSE,
                     FALSE,
                     0);
  gtk_box_pack_start(GTK_BOX(body),
                     makeInspectorButtonRow({makeButton("Noise Reduction", G_CALLBACK(onApplyNoiseReduction), state)}),
                     FALSE,
                     FALSE,
                     0);
  return scroll;
}

GtkWidget *buildTextInspectorPage(AppState *state) {
  GtkWidget *body = nullptr;
  auto *scroll = makeInspectorScroll(&body);

  gtk_box_pack_start(GTK_BOX(body), makeSectionTitle("Text"), FALSE, FALSE, 0);
  state->inspectorTextEditor = gtk_text_view_new();
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(state->inspectorTextEditor), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(state->inspectorTextEditor), TRUE);
  gtk_widget_set_size_request(state->inspectorTextEditor, -1, 96);
  auto *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->inspectorTextEditor));
  g_signal_connect(buffer, "changed", G_CALLBACK(onInspectorTextChanged), state);
  g_signal_connect(state->inspectorTextEditor, "focus-out-event", G_CALLBACK(onInspectorTextFocusOut), state);
  gtk_box_pack_start(GTK_BOX(body), state->inspectorTextEditor, FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(body), makeSectionTitle("Style"), FALSE, FALSE, 0);
  auto *styleGrid = makeInspectorGrid();
  auto *fontLabel = gtk_label_new("Font");
  gtk_label_set_xalign(GTK_LABEL(fontLabel), 0.0F);
  gtk_grid_attach(GTK_GRID(styleGrid), fontLabel, 0, 0, 1, 1);
  state->inspectorTextFontCombo = gtk_combo_box_text_new();
  for (const char *family : {"Sans", "Serif", "Monospace", "Helvetica", "Impact", "Georgia", "Times New Roman", "Courier New"}) {
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(state->inspectorTextFontCombo), family, family);
  }
  g_signal_connect(state->inspectorTextFontCombo, "changed", G_CALLBACK(onInspectorTextStyleComboChanged), state);
  gtk_grid_attach(GTK_GRID(styleGrid), state->inspectorTextFontCombo, 1, 0, 1, 1);

  auto *layoutLabel = gtk_label_new("Layout");
  gtk_label_set_xalign(GTK_LABEL(layoutLabel), 0.0F);
  gtk_grid_attach(GTK_GRID(styleGrid), layoutLabel, 0, 1, 1, 1);
  state->inspectorTextLayoutCombo = gtk_combo_box_text_new();
  gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(state->inspectorTextLayoutCombo), "straight", "Straight");
  gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(state->inspectorTextLayoutCombo), "arc", "Arc");
  gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(state->inspectorTextLayoutCombo), "circle", "Circle");
  gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(state->inspectorTextLayoutCombo), "rainbow", "Rainbow");
  g_signal_connect(state->inspectorTextLayoutCombo, "changed", G_CALLBACK(onInspectorTextStyleComboChanged), state);
  gtk_grid_attach(GTK_GRID(styleGrid), state->inspectorTextLayoutCombo, 1, 1, 1, 1);

  auto *colorLabel = gtk_label_new("Text Color");
  gtk_label_set_xalign(GTK_LABEL(colorLabel), 0.0F);
  gtk_grid_attach(GTK_GRID(styleGrid), colorLabel, 0, 2, 1, 1);
  state->inspectorTextColorButton = gtk_color_button_new();
  g_signal_connect(state->inspectorTextColorButton, "color-set", G_CALLBACK(onInspectorTextColorSet), state);
  gtk_grid_attach(GTK_GRID(styleGrid), state->inspectorTextColorButton, 1, 2, 1, 1);

  auto *borderColorLabel = gtk_label_new("Border Color");
  gtk_label_set_xalign(GTK_LABEL(borderColorLabel), 0.0F);
  gtk_grid_attach(GTK_GRID(styleGrid), borderColorLabel, 0, 3, 1, 1);
  state->inspectorTextBorderColorButton = gtk_color_button_new();
  g_signal_connect(state->inspectorTextBorderColorButton, "color-set", G_CALLBACK(onInspectorTextColorSet), state);
  gtk_grid_attach(GTK_GRID(styleGrid), state->inspectorTextBorderColorButton, 1, 3, 1, 1);

  state->inspectorTextBorderWidthSpin =
      addInspectorSpin(styleGrid, 4, "Border", "text_border_width", 0, 24, 1, 1, state);
  state->inspectorTextAlphaSpin =
      addInspectorSpin(styleGrid, 5, "Text Opacity", "text_alpha", 0, 100, 1, 1, state);
  gtk_box_pack_start(GTK_BOX(body), styleGrid, FALSE, FALSE, 0);
  state->inspectorTextBorderCheck = addInspectorCheck(body, "Enable Border", "text_border", state);

  gtk_box_pack_start(GTK_BOX(body), makeSectionTitle("Transform"), FALSE, FALSE, 0);
  auto *grid = makeInspectorGrid();
  state->inspectorTextPositionXSpin = addInspectorSpin(grid, 0, "Position X", "position_x", -4096, 4096, 1, 1, state);
  state->inspectorTextPositionYSpin = addInspectorSpin(grid, 1, "Position Y", "position_y", -4096, 4096, 1, 1, state);
  state->inspectorTextScaleSpin = addInspectorSpin(grid, 2, "Size", "scale", 10, 800, 1, 1, state);
  state->inspectorTextOpacitySpin = addInspectorSpin(grid, 3, "Opacity", "opacity", 0, 100, 1, 1, state);
  gtk_box_pack_start(GTK_BOX(body), grid, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(body),
                     makeInspectorButtonRow({makeButton("Keyframe", G_CALLBACK(onAddTransformKeyframe), state),
                                             makeButton("Reset", G_CALLBACK(onResetTransform), state)}),
                     FALSE,
                     FALSE,
                     0);
  return scroll;
}

GtkWidget *buildInfoInspectorPage(AppState *state) {
  GtkWidget *body = nullptr;
  auto *scroll = makeInspectorScroll(&body);
  state->inspectorText = gtk_label_new("");
  gtk_label_set_xalign(GTK_LABEL(state->inspectorText), 0.0F);
  gtk_label_set_yalign(GTK_LABEL(state->inspectorText), 0.0F);
  gtk_label_set_line_wrap(GTK_LABEL(state->inspectorText), TRUE);
  gtk_label_set_line_wrap_mode(GTK_LABEL(state->inspectorText), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_max_width_chars(GTK_LABEL(state->inspectorText), 34);
  gtk_label_set_selectable(GTK_LABEL(state->inspectorText), TRUE);
  gtk_box_pack_start(GTK_BOX(body), state->inspectorText, FALSE, FALSE, 0);
  return scroll;
}

GtkWidget *buildInspector(AppState *state) {
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_style_context_add_class(gtk_widget_get_style_context(box), "workspace-panel");
  gtk_style_context_add_class(gtk_widget_get_style_context(box), "inspector-panel");
  gtk_widget_set_size_request(box, kInspectorMinWidth, -1);
  gtk_container_set_border_width(GTK_CONTAINER(box), 6);
  gtk_box_pack_start(GTK_BOX(box), makeSectionTitle("Editor"), FALSE, FALSE, 0);

  state->inspectorNotebook = gtk_notebook_new();
  gtk_style_context_add_class(gtk_widget_get_style_context(state->inspectorNotebook), "panel-notebook");
  state->videoInspectorPage = buildVideoInspectorPage(state);
  state->colorInspectorPage = buildColorInspectorPage(state);
  state->audioInspectorPage = buildAudioInspectorPage(state);
  state->textInspectorPage = buildTextInspectorPage(state);
  state->infoInspectorPage = buildInfoInspectorPage(state);
  gtk_notebook_append_page(GTK_NOTEBOOK(state->inspectorNotebook),
                           state->videoInspectorPage,
                           makeIconTabLabel("film", "Video"));
  gtk_notebook_append_page(GTK_NOTEBOOK(state->inspectorNotebook),
                           state->colorInspectorPage,
                           makeIconTabLabel("eye", "Color Grade"));
  gtk_notebook_append_page(GTK_NOTEBOOK(state->inspectorNotebook),
                           state->audioInspectorPage,
                           makeIconTabLabel("play", "Audio"));
  gtk_notebook_append_page(GTK_NOTEBOOK(state->inspectorNotebook),
                           state->textInspectorPage,
                           makeIconTabLabel("font", "Text"));
  gtk_notebook_append_page(GTK_NOTEBOOK(state->inspectorNotebook),
                           state->infoInspectorPage,
                           makeIconTabLabel("bookmark", "Info"));
  gtk_box_pack_start(GTK_BOX(box), state->inspectorNotebook, TRUE, TRUE, 0);

  return box;
}

GtkWidget *buildTimeline(AppState *state) {
  auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_style_context_add_class(gtk_widget_get_style_context(box), "workspace-panel");
  gtk_style_context_add_class(gtk_widget_get_style_context(box), "timeline-panel");
  gtk_container_set_border_width(GTK_CONTAINER(box), 6);

  auto *timelineHeader = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_style_context_add_class(gtk_widget_get_style_context(timelineHeader), "timeline-toolbar");

  auto *toolBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("film", "Select", "Select Tool", G_CALLBACK(onToolSelect), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("scissors", "Blade", "Blade Tool", G_CALLBACK(onToolBlade), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("compress", "Trim", "Trim Tool", G_CALLBACK(onToolTrim), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("font", "Text", "Add Text Title", G_CALLBACK(onAddTextTitle), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("key", "Keyer", "Chroma Key Tool", G_CALLBACK(onToolKeyer), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 4);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("plus", "Append", "Append Media to Timeline", G_CALLBACK(onAddMediaToTimeline), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("film", "Video", "Add Video Timeline", G_CALLBACK(onAddVideoTimeline), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("play", "Audio", "Add Audio Timeline", G_CALLBACK(onAddAudioTimeline), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("trash", "Remove", "Remove Timeline", G_CALLBACK(onRemoveSelectedTimeline), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("compress", "Up", "Move Timeline Up", G_CALLBACK(onMoveSelectedTimelineUp), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(toolBox), makeIconButton("expand", "Down", "Move Timeline Down", G_CALLBACK(onMoveSelectedTimelineDown), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(timelineHeader), toolBox, FALSE, FALSE, 0);

  auto *positionBox = gtk_event_box_new();
  gtk_style_context_add_class(gtk_widget_get_style_context(positionBox), "timeline-position");
  state->timelinePositionLabel = gtk_label_new(nullptr);
  gtk_label_set_markup(GTK_LABEL(state->timelinePositionLabel),
                       "<span size=\"smaller\">FRAME</span> "
                       "<span font_family=\"monospace\" weight=\"bold\">000000</span>"
                       "    "
                       "<span size=\"smaller\">LINE</span> "
                       "<span font_family=\"monospace\" weight=\"bold\">00</span>");
  gtk_label_set_xalign(GTK_LABEL(state->timelinePositionLabel), 0.5F);
  gtk_label_set_single_line_mode(GTK_LABEL(state->timelinePositionLabel), TRUE);
  gtk_widget_set_margin_start(state->timelinePositionLabel, 18);
  gtk_widget_set_margin_end(state->timelinePositionLabel, 18);
  gtk_widget_set_margin_top(state->timelinePositionLabel, 5);
  gtk_widget_set_margin_bottom(state->timelinePositionLabel, 5);
  gtk_container_add(GTK_CONTAINER(positionBox), state->timelinePositionLabel);
  gtk_widget_set_halign(positionBox, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand(positionBox, TRUE);
  gtk_box_pack_start(GTK_BOX(timelineHeader), positionBox, TRUE, TRUE, 0);

  auto *viewBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
  gtk_box_pack_start(GTK_BOX(viewBox), makeIconButton("backward", "Prev", "Previous Edit", G_CALLBACK(onPreviousEdit), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(viewBox), makeIconButton("forward", "Next", "Next Edit", G_CALLBACK(onNextEdit), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(viewBox), makeIconButton("bookmark", "Marker", "Add Marker", G_CALLBACK(onAddMarker), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(viewBox), makeIconButton("expand", "Fit", "Zoom to Fit", G_CALLBACK(onZoomToFit), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(viewBox), makeIconButton("magnet", "Snap", "Toggle Snapping", G_CALLBACK(onToggleSnapping), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(viewBox), makeIconButton("eye", "Skim", "Toggle Skimming", G_CALLBACK(onToggleSkimming), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(viewBox), makeIconButton("repeat", "Loop", "Toggle Loop Playback", G_CALLBACK(onToggleLoopPlayback), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(viewBox), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 4);
  gtk_box_pack_start(GTK_BOX(viewBox), makeIconButton("expand", "Tall", "Increase Timeline Height", G_CALLBACK(onIncreaseTimelineHeight), state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(viewBox), makeIconButton("compress", "Short", "Decrease Timeline Height", G_CALLBACK(onDecreaseTimelineHeight), state), FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(timelineHeader), viewBox, FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(box), timelineHeader, FALSE, FALSE, 0);

  state->timelineArea = gtk_drawing_area_new();
  gtk_widget_set_name(state->timelineArea, "timeline-canvas");
  gtk_widget_set_can_focus(state->timelineArea, TRUE);
  gtk_widget_set_size_request(state->timelineArea, -1, kTimelineMinHeight);
  gtk_widget_add_events(state->timelineArea,
                        GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
                            GDK_POINTER_MOTION_HINT_MASK | GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK |
                            GDK_LEAVE_NOTIFY_MASK);
  g_signal_connect(state->timelineArea, "draw", G_CALLBACK(drawTimeline), state);
  g_signal_connect(state->timelineArea, "button-press-event", G_CALLBACK(onTimelineButtonPress), state);
  g_signal_connect(state->timelineArea, "motion-notify-event", G_CALLBACK(onTimelineMotion), state);
  g_signal_connect(state->timelineArea, "button-release-event", G_CALLBACK(onTimelineButtonRelease), state);
  g_signal_connect(state->timelineArea, "leave-notify-event", G_CALLBACK(onTimelineLeave), state);
  g_signal_connect(state->timelineArea, "scroll-event", G_CALLBACK(onTimelineScroll), state);
  g_signal_connect(state->timelineArea, "size-allocate", G_CALLBACK(onTimelineSizeAllocate), state);
  gtk_drag_dest_set(state->timelineArea, GTK_DEST_DEFAULT_ALL, kMediaDragTargets, 2, GDK_ACTION_COPY);
  g_signal_connect(state->timelineArea, "drag-data-received", G_CALLBACK(onTimelineDragDataReceived), state);

  state->timelineHAdjustment = GTK_ADJUSTMENT(gtk_adjustment_new(0.0, 0.0, 360.0, 1.0, 30.0, 90.0));
  state->timelineVAdjustment = GTK_ADJUSTMENT(gtk_adjustment_new(0.0, 0.0, 1.0, 1.0, 1.0, 1.0));
  g_signal_connect(state->timelineHAdjustment, "value-changed", G_CALLBACK(onTimelineHAdjustmentChanged), state);
  g_signal_connect(state->timelineVAdjustment, "value-changed", G_CALLBACK(onTimelineVAdjustmentChanged), state);

  state->timelineHScrollbar = gtk_scrollbar_new(GTK_ORIENTATION_HORIZONTAL, state->timelineHAdjustment);
  state->timelineVScrollbar = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL, state->timelineVAdjustment);
  gtk_range_set_round_digits(GTK_RANGE(state->timelineHScrollbar), 0);
  gtk_widget_set_name(state->timelineHScrollbar, "timeline-h-scrollbar");
  gtk_widget_set_name(state->timelineVScrollbar, "timeline-v-scrollbar");
  gtk_style_context_add_class(gtk_widget_get_style_context(state->timelineHScrollbar), "timeline-scrollbar");
  gtk_style_context_add_class(gtk_widget_get_style_context(state->timelineVScrollbar), "timeline-scrollbar");
  gtk_widget_set_size_request(state->timelineHScrollbar, -1, kEditorScrollbarSize);
  gtk_widget_set_size_request(state->timelineVScrollbar, kEditorScrollbarSize, -1);
  gtk_widget_set_hexpand(state->timelineHScrollbar, TRUE);
  gtk_widget_set_vexpand(state->timelineVScrollbar, TRUE);
  gtk_widget_set_tooltip_text(state->timelineHScrollbar, "Scroll timeline left and right");
  gtk_widget_set_tooltip_text(state->timelineVScrollbar, "Scroll timeline up and down");
  auto *timelineScrollCorner = gtk_drawing_area_new();
  gtk_widget_set_size_request(timelineScrollCorner, kEditorScrollbarSize, kEditorScrollbarSize);
  gtk_style_context_add_class(gtk_widget_get_style_context(timelineScrollCorner), "timeline-scroll-corner");
  auto *timelineHScrollRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_style_context_add_class(gtk_widget_get_style_context(timelineHScrollRow), "timeline-scroll-row");
  gtk_box_pack_start(GTK_BOX(timelineHScrollRow), state->timelineHScrollbar, TRUE, TRUE, 0);

  auto *timelineGrid = gtk_grid_new();
  gtk_grid_set_row_spacing(GTK_GRID(timelineGrid), 2);
  gtk_grid_set_column_spacing(GTK_GRID(timelineGrid), 2);
  gtk_widget_set_hexpand(timelineGrid, TRUE);
  gtk_widget_set_vexpand(timelineGrid, TRUE);
  gtk_widget_set_hexpand(state->timelineArea, TRUE);
  gtk_widget_set_vexpand(state->timelineArea, TRUE);
  gtk_grid_attach(GTK_GRID(timelineGrid), state->timelineArea, 0, 0, 1, 1);
  gtk_grid_attach(GTK_GRID(timelineGrid), state->timelineVScrollbar, 1, 0, 1, 1);
  gtk_grid_attach(GTK_GRID(timelineGrid), timelineHScrollRow, 0, 1, 1, 1);
  gtk_grid_attach(GTK_GRID(timelineGrid), timelineScrollCorner, 1, 1, 1, 1);
  gtk_box_pack_start(GTK_BOX(box), timelineGrid, TRUE, TRUE, 0);
  updateTimelineScrollbars(state);
  return box;
}

GtkWidget *currentFocusWidget(AppState *state) {
  if (state == nullptr || state->window == nullptr) {
    return nullptr;
  }
  return gtk_window_get_focus(GTK_WINDOW(state->window));
}

bool focusIsTextEditingWidget(GtkWidget *focus) {
  for (auto *widget = focus; widget != nullptr; widget = gtk_widget_get_parent(widget)) {
    if (GTK_IS_TEXT_VIEW(widget) || GTK_IS_ENTRY(widget) || GTK_IS_SPIN_BUTTON(widget) || GTK_IS_EDITABLE(widget)) {
      return true;
    }
  }
  return false;
}

bool timelineHasKeyboardFocus(AppState *state) {
  return state != nullptr &&
         state->timelineArea != nullptr &&
         gtk_widget_has_focus(state->timelineArea);
}

gboolean onKeyPress(GtkWidget *, GdkEventKey *event, gpointer userData) {
  auto *state = static_cast<AppState *>(userData);
  const bool ctrl = (event->state & GDK_CONTROL_MASK) != 0;
  const bool shift = (event->state & GDK_SHIFT_MASK) != 0;
  const bool alt = (event->state & GDK_MOD1_MASK) != 0;
  const bool timelineFocused = timelineHasKeyboardFocus(state);

  if (event->keyval == GDK_KEY_F11) {
    onToggleFullscreen(nullptr, state);
    return TRUE;
  }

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

  if (focusIsTextEditingWidget(currentFocusWidget(state))) {
    return FALSE;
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
  if (ctrl && alt && (event->keyval == GDK_KEY_minus || event->keyval == GDK_KEY_KP_Subtract)) {
    onDecreaseTimelineHeight(nullptr, state);
    return TRUE;
  }
  if (ctrl && alt &&
      (event->keyval == GDK_KEY_plus || event->keyval == GDK_KEY_equal || event->keyval == GDK_KEY_KP_Add)) {
    onIncreaseTimelineHeight(nullptr, state);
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
    if (!timelineFocused) {
      return FALSE;
    }
    if (state->timelinePlaying) {
      onPause(nullptr, state);
    } else {
      onPlay(nullptr, state);
    }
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
	      auto *balance = gst_element_factory_make("videobalance", nullptr);
	      auto *videoBox = gst_element_factory_make("videobox", nullptr);
	      auto *rotate = gst_element_factory_make("rotate", nullptr);
	      auto *scale = gst_element_factory_make("videoscale", nullptr);
	      if (bin != nullptr && queue != nullptr && convert != nullptr && scale != nullptr) {
	        gst_bin_add_many(GST_BIN(bin), queue, convert, nullptr);
	        if (balance != nullptr) {
	          gst_bin_add(GST_BIN(bin), balance);
	        }
	        if (videoBox != nullptr) {
	          gst_bin_add(GST_BIN(bin), videoBox);
	        }
        if (rotate != nullptr) {
          gst_bin_add(GST_BIN(bin), rotate);
        }
        gst_bin_add_many(GST_BIN(bin), scale, sink, nullptr);

	        bool linked = gst_element_link(queue, convert);
	        GstElement *previous = convert;
	        if (linked && balance != nullptr) {
	          linked = gst_element_link(previous, balance);
	          previous = balance;
	        }
	        if (linked && videoBox != nullptr) {
	          linked = gst_element_link(previous, videoBox);
	          previous = videoBox;
        }
        if (linked && rotate != nullptr) {
          linked = gst_element_link(previous, rotate);
          previous = rotate;
        }
        if (linked) {
          linked = gst_element_link_many(previous, scale, sink, nullptr);
        }
	        if (linked) {
	          state->previewVideoBox = videoBox;
	          state->previewRotate = rotate;
	          state->previewBalance = balance;
	          GstPad *queueSinkPad = gst_element_get_static_pad(queue, "sink");
	          GstPad *ghostPad = gst_ghost_pad_new("sink", queueSinkPad);
          gst_object_unref(queueSinkPad);
          gst_element_add_pad(bin, ghostPad);
          return bin;
        }
      }

	      state->previewVideoBox = nullptr;
	      state->previewRotate = nullptr;
	      state->previewBalance = nullptr;
	      if (bin != nullptr) {
	        gst_object_unref(bin);
	      } else {
        if (queue != nullptr) {
          gst_object_unref(queue);
        }
	        if (convert != nullptr) {
	          gst_object_unref(convert);
	        }
	        if (balance != nullptr) {
	          gst_object_unref(balance);
	        }
	        if (videoBox != nullptr) {
	          gst_object_unref(videoBox);
	        }
        if (rotate != nullptr) {
          gst_object_unref(rotate);
        }
        if (scale != nullptr) {
          gst_object_unref(scale);
        }
        gst_object_unref(sink);
      }
      state->videoWidget = nullptr;
      continue;
    }

    gst_object_unref(sink);
  }

	  state->videoWidget = gtk_label_new("GTK video sink is unavailable");
	  state->previewVideoBox = nullptr;
	  state->previewRotate = nullptr;
	  state->previewBalance = nullptr;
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
  state->videoCanvas = gtk_fixed_new();
  gtk_widget_set_size_request(state->videoCanvas, kViewerMinWidth, kViewerMinHeight);
  gtk_widget_set_halign(state->videoCanvas, GTK_ALIGN_FILL);
  gtk_widget_set_valign(state->videoCanvas, GTK_ALIGN_FILL);
  gtk_widget_set_hexpand(state->videoCanvas, TRUE);
  gtk_widget_set_vexpand(state->videoCanvas, TRUE);
  gtk_widget_set_halign(state->videoWidget, GTK_ALIGN_FILL);
  gtk_widget_set_valign(state->videoWidget, GTK_ALIGN_FILL);
  gtk_widget_set_hexpand(state->videoWidget, TRUE);
  gtk_widget_set_vexpand(state->videoWidget, TRUE);
  gtk_container_add(GTK_CONTAINER(state->videoHost), state->videoCanvas);
  gtk_fixed_put(GTK_FIXED(state->videoCanvas), state->videoWidget, 0, 0);
  state->imagePreviewWidget = gtk_image_new();
  gtk_widget_set_size_request(state->imagePreviewWidget, 1, 1);
  gtk_widget_set_halign(state->imagePreviewWidget, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(state->imagePreviewWidget, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand(state->imagePreviewWidget, TRUE);
  gtk_widget_set_vexpand(state->imagePreviewWidget, TRUE);
  gtk_overlay_add_overlay(GTK_OVERLAY(state->videoHost), state->imagePreviewWidget);
  gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(state->videoHost), state->imagePreviewWidget, TRUE);
  gtk_widget_hide(state->imagePreviewWidget);

  state->textPreviewBox = gtk_event_box_new();
  gtk_event_box_set_visible_window(GTK_EVENT_BOX(state->textPreviewBox), FALSE);
  gtk_widget_set_halign(state->textPreviewBox, GTK_ALIGN_START);
  gtk_widget_set_valign(state->textPreviewBox, GTK_ALIGN_START);
  gtk_widget_set_hexpand(state->textPreviewBox, FALSE);
  gtk_widget_set_vexpand(state->textPreviewBox, FALSE);

  state->textPreviewWidget = gtk_text_view_new();
  gtk_widget_set_name(state->textPreviewWidget, "viewer-text-preview");
  gtk_style_context_add_class(gtk_widget_get_style_context(state->textPreviewWidget), "viewer-text-editor");
  gtk_widget_set_app_paintable(state->textPreviewWidget, TRUE);
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(state->textPreviewWidget), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_justification(GTK_TEXT_VIEW(state->textPreviewWidget), GTK_JUSTIFY_CENTER);
  gtk_text_view_set_editable(GTK_TEXT_VIEW(state->textPreviewWidget), FALSE);
  gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(state->textPreviewWidget), FALSE);
  gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(state->textPreviewWidget), TRUE);
  gtk_text_view_set_left_margin(GTK_TEXT_VIEW(state->textPreviewWidget), 24);
  gtk_text_view_set_right_margin(GTK_TEXT_VIEW(state->textPreviewWidget), 24);
  gtk_text_view_set_top_margin(GTK_TEXT_VIEW(state->textPreviewWidget), 72);
  gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(state->textPreviewWidget), 24);
  gtk_widget_set_can_focus(state->textPreviewWidget, TRUE);
  gtk_widget_set_halign(state->textPreviewWidget, GTK_ALIGN_START);
  gtk_widget_set_valign(state->textPreviewWidget, GTK_ALIGN_START);
  gtk_widget_set_hexpand(state->textPreviewWidget, FALSE);
  gtk_widget_set_vexpand(state->textPreviewWidget, FALSE);
  gtk_widget_add_events(state->textPreviewWidget,
                        GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                            GDK_POINTER_MOTION_MASK | GDK_BUTTON_MOTION_MASK |
                            GDK_POINTER_MOTION_HINT_MASK | GDK_ENTER_NOTIFY_MASK);
  auto *textBuffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->textPreviewWidget));
  g_signal_connect(textBuffer, "changed", G_CALLBACK(onTextPreviewBufferChanged), state);
  g_signal_connect(state->textPreviewWidget, "realize", G_CALLBACK(onTextPreviewRealize), state);
  g_signal_connect(state->textPreviewWidget, "enter-notify-event", G_CALLBACK(onTextPreviewEnterNotify), state);
  g_signal_connect(state->textPreviewWidget, "focus-out-event", G_CALLBACK(onTextPreviewFocusOut), state);
  g_signal_connect(state->textPreviewWidget, "button-press-event", G_CALLBACK(onTextPreviewButtonPress), state);
  g_signal_connect(state->textPreviewWidget, "motion-notify-event", G_CALLBACK(onTextPreviewMotion), state);
  g_signal_connect(state->textPreviewWidget, "button-release-event", G_CALLBACK(onTextPreviewButtonRelease), state);
  gtk_container_add(GTK_CONTAINER(state->textPreviewBox), state->textPreviewWidget);
  gtk_fixed_put(GTK_FIXED(state->videoCanvas), state->textPreviewBox, 0, 0);
  gtk_widget_hide(state->textPreviewWidget);
  gtk_widget_hide(state->textPreviewBox);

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
	  state->previewVideoBox = nullptr;
	  state->previewRotate = nullptr;
	  state->previewBalance = nullptr;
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
  if (state->textEditRefreshSourceId != 0) {
    g_source_remove(state->textEditRefreshSourceId);
    state->textEditRefreshSourceId = 0;
  }
  releaseExportProcess(state, true);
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
	    window {
	      background-color: @theme_bg_color;
	      color: @theme_fg_color;
	    }
	    menubar {
	      background-color: @theme_bg_color;
	    }
	    .app-toolbar,
	    .status-bar {
	      background-color: @theme_bg_color;
	    }
	    button {
	      border-radius: 3px;
	      padding: 2px 4px;
	      min-height: 18px;
	      min-width: 18px;
	      background-color: @theme_bg_color;
	      border: 1px solid alpha(@theme_fg_color, 0.20);
	      color: @theme_fg_color;
	    }
	    button:hover {
	      background-color: alpha(@theme_selected_bg_color, 0.14);
	      border-color: alpha(@theme_selected_bg_color, 0.42);
	    }
	    button:active,
	    button:checked {
	      background-color: alpha(@theme_selected_bg_color, 0.28);
	      border-color: alpha(@theme_selected_bg_color, 0.62);
	    }
    entry,
    spinbutton,
    combobox button,
	    textview {
	      background-color: @theme_base_color;
	      color: @theme_text_color;
	      border: 1px solid alpha(@theme_fg_color, 0.20);
	      border-radius: 3px;
	    }
    entry:focus,
    spinbutton:focus,
    combobox button:focus,
    textview:focus {
      border-color: alpha(@theme_selected_bg_color, 0.72);
    }
    textview text {
      background-color: @theme_base_color;
      color: @theme_text_color;
    }
	    list {
	      background-color: @theme_base_color;
	      color: @theme_text_color;
	    }
	    list row {
	      border-bottom: 1px solid alpha(@theme_fg_color, 0.05);
	    }
    list row:hover {
      background-color: alpha(@theme_selected_bg_color, 0.14);
    }
    list row:selected {
      background-color: alpha(@theme_selected_bg_color, 0.42);
      color: @theme_selected_fg_color;
    }
    list row:selected label {
      color: @theme_selected_fg_color;
    }
	    .workspace-panel {
	      background-color: @theme_bg_color;
	      border: 1px solid alpha(@theme_fg_color, 0.18);
	      border-radius: 3px;
	    }
	    .library-panel,
	    .inspector-panel {
	      background-color: @theme_bg_color;
	      border-color: alpha(@theme_fg_color, 0.18);
	    }
	    .viewer-panel {
	      background-color: @theme_bg_color;
	    }
	    .timeline-panel {
	      background-color: @theme_bg_color;
	    }
    .toolbar-progress-button {
      padding: 1px;
    }
    progressbar trough {
      min-height: 8px;
      border-radius: 4px;
    }
    progressbar progress {
      border-radius: 4px;
    }
    scrollbar {
      min-width: 12px;
      min-height: 12px;
    }
    scrollbar trough {
      background-color: alpha(@theme_fg_color, 0.08);
      border-radius: 4px;
      min-width: 6px;
      min-height: 6px;
    }
    scrollbar slider {
      background-color: alpha(@theme_fg_color, 0.34);
      border-radius: 6px;
      min-width: 10px;
      min-height: 10px;
    }
    scrollbar slider:hover {
      background-color: alpha(@theme_selected_bg_color, 0.55);
    }
    scrollbar.vertical slider {
      min-height: 36px;
    }
    scrollbar.horizontal slider {
      min-width: 36px;
    }
	    notebook tab {
	      padding: 4px 7px;
	      background-color: @theme_bg_color;
	      border: 1px solid transparent;
	      color: alpha(@theme_fg_color, 0.72);
	    }
	    notebook tab:checked {
	      background-color: @theme_base_color;
	      border-color: alpha(@theme_fg_color, 0.20);
	      color: @theme_fg_color;
	    }
	    .panel-notebook {
	      background-color: @theme_bg_color;
	      border: 1px solid alpha(@theme_fg_color, 0.14);
	      border-radius: 3px;
	    }
    .section-title {
	      font-weight: 700;
	      font-size: 11px;
	      color: @theme_fg_color;
	      padding: 4px 7px;
	      margin-top: 2px;
	      margin-bottom: 2px;
    }
    .media-row {
      padding: 5px 6px;
    }
	    .media-preview-thumb {
	      background-color: @theme_bg_color;
	      border: 1px solid alpha(@theme_fg_color, 0.18);
	      border-radius: 3px;
    }
    .media-preview-placeholder {
      color: alpha(@theme_fg_color, 0.66);
      font-size: 9px;
      font-weight: 700;
    }
    .media-title {
      font-weight: 600;
      color: @theme_fg_color;
    }
    .media-kind {
      color: alpha(@theme_fg_color, 0.66);
      font-size: 10px;
    }
    .dim-label {
      color: alpha(@theme_fg_color, 0.62);
    }
	    .project-pill {
	      padding: 3px 8px;
	      color: @theme_fg_color;
	    }
    .status-primary {
      color: @theme_fg_color;
    }
    .text-style-row {
      padding: 5px 6px;
    }
    .text-style-preview {
      background-color: alpha(@theme_selected_bg_color, 0.20);
      border: 1px solid alpha(@theme_selected_bg_color, 0.45);
      border-radius: 5px;
      color: @theme_fg_color;
      font-size: 18px;
      font-weight: 700;
    }
    textview.viewer-text-editor,
    textview.viewer-text-editor.view {
      background-color: transparent;
      background-image: none;
      border: none;
      font-size: 22px;
      font-weight: 600;
    }
    textview.viewer-text-editor text,
    textview.viewer-text-editor text.view {
      background-color: transparent;
      background-image: none;
      color: @theme_fg_color;
    }
	    .viewer {
	      background-color: #101217;
	      border: 1px solid alpha(@theme_fg_color, 0.28);
	      border-radius: 3px;
	    }
	    .timeline-toolbar {
	      padding: 4px 5px;
	      background-color: @theme_bg_color;
	      border: 1px solid alpha(@theme_fg_color, 0.14);
	      border-radius: 3px;
	    }
	    .timeline-position {
	      background-color: @theme_base_color;
	      border: 1px solid alpha(@theme_fg_color, 0.20);
	      border-radius: 3px;
	      min-width: 230px;
	      color: @theme_fg_color;
	    }
    .timeline-position label {
      font-family: monospace;
      font-weight: 700;
      font-size: 11px;
      color: @theme_fg_color;
    }
    .timeline-scroll-row {
      background-color: alpha(@theme_fg_color, 0.055);
      border-radius: 4px;
      padding: 2px;
    }
    #timeline-h-scrollbar {
      min-height: 12px;
      margin: 2px 3px;
    }
    #timeline-v-scrollbar {
      min-width: 12px;
      margin-left: 2px;
    }
    #timeline-h-scrollbar trough {
      background-color: alpha(@theme_fg_color, 0.11);
      border-radius: 4px;
      min-height: 6px;
    }
    #timeline-v-scrollbar trough {
      background-color: alpha(@theme_fg_color, 0.11);
      border-radius: 4px;
      min-width: 6px;
    }
    #timeline-h-scrollbar slider {
      background-color: alpha(@theme_fg_color, 0.34);
      border-radius: 6px;
      min-height: 10px;
      min-width: 36px;
    }
    #timeline-v-scrollbar slider {
      background-color: alpha(@theme_fg_color, 0.34);
      border-radius: 6px;
      min-height: 36px;
      min-width: 10px;
    }
    #timeline-h-scrollbar slider:hover,
    #timeline-v-scrollbar slider:hover {
      background-color: alpha(@theme_fg_color, 0.48);
    }
    .timeline-scroll-corner {
      background-color: alpha(@theme_fg_color, 0.04);
      border-radius: 4px;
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
  applyAppLogo(GTK_WINDOW(state->window));
  g_signal_connect(state->window, "destroy", G_CALLBACK(onDestroy), state);
  g_signal_connect(state->window, "window-state-event", G_CALLBACK(onWindowState), state);
  g_signal_connect(state->window, "key-press-event", G_CALLBACK(onKeyPress), state);

  auto *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_container_add(GTK_CONTAINER(state->window), root);

  state->projectLabel = gtk_label_new("Project: Unsaved Project");
  gtk_style_context_add_class(gtk_widget_get_style_context(state->projectLabel), "project-pill");
  gtk_label_set_xalign(GTK_LABEL(state->projectLabel), 1.0F);
  gtk_label_set_ellipsize(GTK_LABEL(state->projectLabel), PANGO_ELLIPSIZE_MIDDLE);
  gtk_label_set_single_line_mode(GTK_LABEL(state->projectLabel), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(state->projectLabel), 42);
  gtk_widget_set_tooltip_text(state->projectLabel, "Project: Unsaved Project");

  gtk_box_pack_start(GTK_BOX(root), buildMenuBar(state), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(root), buildToolbar(state), FALSE, FALSE, 0);

  state->mainPaned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
  state->topPaned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
  state->rightPaned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
  gtk_widget_set_size_request(state->topPaned, -1, kTopPaneMinHeight);

  g_signal_connect(state->mainPaned, "size-allocate", G_CALLBACK(onMainPanedSizeAllocate), state);
  g_signal_connect(state->topPaned, "size-allocate", G_CALLBACK(onTopPanedSizeAllocate), state);
  g_signal_connect(state->rightPaned, "size-allocate", G_CALLBACK(onRightPanedSizeAllocate), state);

  gtk_paned_pack1(GTK_PANED(state->topPaned), buildLibrary(state), FALSE, TRUE);
  gtk_paned_pack2(GTK_PANED(state->topPaned), state->rightPaned, TRUE, TRUE);
  gtk_paned_pack1(GTK_PANED(state->rightPaned), buildViewer(state), TRUE, TRUE);
  gtk_paned_pack2(GTK_PANED(state->rightPaned), buildInspector(state), FALSE, TRUE);
  gtk_paned_pack1(GTK_PANED(state->mainPaned), state->topPaned, TRUE, FALSE);
  gtk_paned_pack2(GTK_PANED(state->mainPaned), buildTimeline(state), FALSE, TRUE);

  gtk_paned_set_position(GTK_PANED(state->topPaned), 280);
  gtk_paned_set_position(GTK_PANED(state->rightPaned), 720);
  gtk_paned_set_position(GTK_PANED(state->mainPaned), 395);
  gtk_box_pack_start(GTK_BOX(root), state->mainPaned, TRUE, TRUE, 0);

  auto *statusBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_style_context_add_class(gtk_widget_get_style_context(statusBar), "status-bar");
  gtk_widget_set_margin_start(statusBar, 6);
  gtk_widget_set_margin_end(statusBar, 6);
  gtk_widget_set_margin_top(statusBar, 3);
  gtk_widget_set_margin_bottom(statusBar, 3);
  state->statusLabel = gtk_label_new("Ready. GPL-3.0-or-later. Developed by Tunnelbiz Studio Sdn Bhd.");
  gtk_style_context_add_class(gtk_widget_get_style_context(state->statusLabel), "status-primary");
  gtk_label_set_xalign(GTK_LABEL(state->statusLabel), 0.0F);
  gtk_label_set_ellipsize(GTK_LABEL(state->statusLabel), PANGO_ELLIPSIZE_END);
  gtk_label_set_single_line_mode(GTK_LABEL(state->statusLabel), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(state->statusLabel), 80);
  gtk_widget_set_hexpand(state->statusLabel, TRUE);
  gtk_box_pack_start(GTK_BOX(statusBar), state->statusLabel, TRUE, TRUE, 0);
  auto *shortcutLabel =
      gtk_label_new("Shortcuts: A Select, B Blade, Ctrl+D Duplicate, Alt+Left/Right Move, [ ] Trim, -/+ Scale");
  gtk_style_context_add_class(gtk_widget_get_style_context(shortcutLabel), "dim-label");
  gtk_box_pack_end(GTK_BOX(statusBar), shortcutLabel, FALSE, FALSE, 0);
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
  rebuildTextStyleList(&state);
  rebuildMediaList(&state);
  resetEditHistory(&state, "Initial project");
  state.autosaveTimerId = g_timeout_add_seconds(10, onAutosaveTick, &state);
  refreshAll(&state);
  gtk_widget_show_all(window);
  refreshAll(&state);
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
