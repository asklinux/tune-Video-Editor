#include "export/ExportEngine.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>

namespace tune::exporting {
namespace {

std::string secondsText(double seconds) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(3) << std::max(0.0, seconds);
  return out.str();
}

std::string bitrateText(std::int32_t kbps) {
  return std::to_string(std::max<std::int32_t>(1, kbps)) + "k";
}

void appendVideoCodecArgs(std::vector<std::string> &args, const ExportPreset &preset) {
  if (preset.videoCodec == "h264") {
    args.insert(args.end(), {"-c:v", "libx264", "-preset", "medium", "-pix_fmt", "yuv420p"});
    if (preset.videoBitrateKbps > 0) {
      args.insert(args.end(), {"-b:v", bitrateText(preset.videoBitrateKbps)});
    }
    return;
  }

  if (preset.videoCodec == "hevc") {
    args.insert(args.end(), {"-c:v", "libx265", "-preset", "medium", "-pix_fmt", "yuv420p"});
    if (preset.videoBitrateKbps > 0) {
      args.insert(args.end(), {"-b:v", bitrateText(preset.videoBitrateKbps)});
    }
    return;
  }

  if (preset.videoCodec == "av1") {
    args.insert(args.end(), {"-c:v", "libaom-av1", "-cpu-used", "6", "-pix_fmt", "yuv420p"});
    if (preset.videoBitrateKbps > 0) {
      args.insert(args.end(), {"-b:v", bitrateText(preset.videoBitrateKbps)});
    } else {
      args.insert(args.end(), {"-crf", "30", "-b:v", "0"});
    }
    return;
  }

  if (preset.videoCodec == "prores_ks") {
    args.insert(args.end(), {"-c:v", "prores_ks", "-profile:v", "3", "-pix_fmt", "yuv422p10le"});
    return;
  }

  if (preset.videoCodec == "dnxhr") {
    args.insert(args.end(), {"-c:v", "dnxhd", "-profile:v", "dnxhr_hq", "-pix_fmt", "yuv422p"});
    return;
  }

  args.insert(args.end(), {"-c:v", preset.videoCodec});
}

void appendAudioCodecArgs(std::vector<std::string> &args, const ExportPreset &preset) {
  if (preset.audioCodec == "aac") {
    args.insert(args.end(), {"-c:a", "aac"});
    if (preset.audioBitrateKbps > 0) {
      args.insert(args.end(), {"-b:a", bitrateText(preset.audioBitrateKbps)});
    }
    return;
  }

  if (preset.audioCodec == "opus") {
    args.insert(args.end(), {"-c:a", "libopus"});
    if (preset.audioBitrateKbps > 0) {
      args.insert(args.end(), {"-b:a", bitrateText(preset.audioBitrateKbps)});
    }
    return;
  }

  if (preset.audioCodec == "pcm_s24le") {
    args.insert(args.end(), {"-c:a", "pcm_s24le"});
    return;
  }

  args.insert(args.end(), {"-c:a", preset.audioCodec});
}

std::string scaleFilter(const ExportPreset &preset) {
  std::ostringstream filter;
  filter << "scale=" << preset.width << ":" << preset.height
         << ":force_original_aspect_ratio=decrease,pad="
         << preset.width << ":" << preset.height << ":(ow-iw)/2:(oh-ih)/2";
  return filter.str();
}

bool isVideoLike(ExportSourceKind kind) {
  return kind == ExportSourceKind::Video || kind == ExportSourceKind::Image;
}

bool hasTimeline(const ExportJobSpec &job) {
  return job.timeline.durationFrames > 0 && !job.timeline.clips.empty();
}

double framesToSeconds(std::int64_t frames, double frameRate) {
  return static_cast<double>(std::max<std::int64_t>(0, frames)) / std::max(1.0, frameRate);
}

std::string decimalText(double value, int precision = 3) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(precision) << value;
  return out.str();
}

std::string ffmpegFilterTextEscape(const std::string &value) {
  std::string escaped;
  escaped.reserve(value.size());
  for (const char ch : value) {
    switch (ch) {
    case '\\':
    case '\'':
    case ':':
    case ',':
    case '[':
    case ']':
      escaped.push_back('\\');
      escaped.push_back(ch);
      break;
    case '\n':
    case '\r':
      escaped += ' ';
      break;
    default:
      escaped.push_back(ch);
      break;
    }
  }
  return escaped;
}

std::string ffmpegColorText(const std::string &hexColor, double opacityPercent) {
  std::string clean = "ffffff";
  if (hexColor.size() == 7 && hexColor.front() == '#') {
    clean = hexColor.substr(1);
  }
  std::transform(clean.begin(), clean.end(), clean.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  const bool valid = clean.size() == 6 && std::all_of(clean.begin(), clean.end(), [](unsigned char ch) {
    return std::isxdigit(ch) != 0;
  });
  if (!valid) {
    clean = "ffffff";
  }
  return "0x" + clean + "@" + decimalText(std::clamp(opacityPercent / 100.0, 0.0, 1.0), 3);
}

struct TimelineInput {
  const ExportTimelineClip *clip = nullptr;
  int inputIndex = 0;
};

std::string clipDurationText(const ExportTimelineClip &clip) {
  return secondsText(framesToSeconds(clip.durationFrames, clip.frameRate));
}

std::string clipStartText(const ExportTimelineClip &clip, const ExportTimeline &timeline) {
  return secondsText(framesToSeconds(clip.timelineStartFrames, timeline.frameRate));
}

std::string clipSourceInText(const ExportTimelineClip &clip) {
  return secondsText(framesToSeconds(clip.sourceInFrames, clip.frameRate));
}

std::string audioDelayText(const ExportTimelineClip &clip, const ExportTimeline &timeline) {
  const auto delayMs = static_cast<std::int64_t>(std::llround(framesToSeconds(clip.timelineStartFrames, timeline.frameRate) * 1000.0));
  return std::to_string(std::max<std::int64_t>(0, delayMs)) + ":all=1";
}

std::string audioFadeDurationText(std::int64_t frames, double frameRate) {
  return secondsText(framesToSeconds(frames, frameRate));
}

bool usesMediaInput(const ExportTimelineClip &clip) {
  return clip.kind != ExportSourceKind::Audio || clip.hasAudio || clip.hasVideo;
}

std::vector<const ExportTimelineClip *> sortedVisualTimelineClips(const ExportTimeline &timeline) {
  std::vector<const ExportTimelineClip *> clips;
  for (const auto &clip : timeline.clips) {
    if (clip.durationFrames <= 0 || !clip.hasVideo) {
      continue;
    }
    clips.push_back(&clip);
  }
  std::sort(clips.begin(), clips.end(), [](const auto *left, const auto *right) {
    if (left->layer != right->layer) {
      return left->layer < right->layer;
    }
    if (left->timelineStartFrames != right->timelineStartFrames) {
      return left->timelineStartFrames < right->timelineStartFrames;
    }
    return left->text < right->text;
  });
  return clips;
}

std::string findInputLabel(const std::vector<TimelineInput> &inputs, const ExportTimelineClip *clip) {
  const auto it = std::find_if(inputs.begin(), inputs.end(), [&](const TimelineInput &input) {
    return input.clip == clip;
  });
  return it == inputs.end() ? std::string{} : std::to_string(it->inputIndex);
}

std::string normalizedBlendMode(const std::string &mode) {
  std::string normalized = mode;
  std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  static const std::vector<std::string> supported = {
      "multiply", "screen", "overlay", "darken", "lighten",
      "addition", "difference", "exclusion", "softlight", "hardlight"};
  return std::find(supported.begin(), supported.end(), normalized) == supported.end() ? "normal" : normalized;
}

std::string blendNeutralColor(const std::string &mode) {
  if (mode == "multiply" || mode == "darken") {
    return "white";
  }
  if (mode == "overlay" || mode == "softlight" || mode == "hardlight") {
    return "gray";
  }
  return "black";
}

bool hasColorGrade(const ExportTimelineClip &clip) {
  return std::abs(clip.colorExposure) > 0.001 ||
         std::abs(clip.colorContrast) > 0.001 ||
         std::abs(clip.colorSaturation - 1.0) > 0.001 ||
         std::abs(clip.colorTemperature) > 0.001 ||
         std::abs(clip.colorTint) > 0.001 ||
         std::abs(clip.colorHighlights) > 0.001 ||
         std::abs(clip.colorMidtones) > 0.001 ||
         std::abs(clip.colorShadows) > 0.001;
}

void appendColorGradeFilter(std::ostringstream &filter, const ExportTimelineClip &clip) {
  if (!hasColorGrade(clip)) {
    return;
  }

  const double brightness = std::clamp(clip.colorExposure * 0.08 +
                                           clip.colorHighlights * 0.0015 -
                                           clip.colorShadows * 0.0015,
                                       -1.0,
                                       1.0);
  const double contrast = std::clamp(1.0 + clip.colorContrast / 100.0, 0.0, 4.0);
  const double saturation = std::clamp(clip.colorSaturation, 0.0, 4.0);
  const double gamma = std::clamp(1.0 - clip.colorMidtones / 160.0, 0.1, 10.0);
  const double warm = std::clamp(clip.colorTemperature / 100.0, -1.0, 1.0);
  const double tint = std::clamp(clip.colorTint / 100.0, -1.0, 1.0);
  const double gammaR = std::clamp(gamma * (1.0 - warm * 0.16 + tint * 0.04), 0.1, 10.0);
  const double gammaG = std::clamp(gamma * (1.0 - tint * 0.14), 0.1, 10.0);
  const double gammaB = std::clamp(gamma * (1.0 + warm * 0.16 + tint * 0.04), 0.1, 10.0);

  filter << ",eq=brightness=" << decimalText(brightness, 4)
         << ":contrast=" << decimalText(contrast, 4)
         << ":saturation=" << decimalText(saturation, 4)
         << ":gamma_r=" << decimalText(gammaR, 4)
         << ":gamma_g=" << decimalText(gammaG, 4)
         << ":gamma_b=" << decimalText(gammaB, 4);
}

void appendMediaInputs(std::vector<std::string> &args,
                       const ExportTimeline &timeline,
                       std::vector<TimelineInput> &inputs) {
  int inputIndex = 2;
  for (const auto &clip : timeline.clips) {
    if (clip.durationFrames <= 0 || clip.path.empty() || !usesMediaInput(clip)) {
      continue;
    }

    if (clip.kind == ExportSourceKind::Image) {
      args.insert(args.end(), {"-loop", "1", "-framerate", secondsText(std::max(1.0, timeline.frameRate)),
                               "-t", clipDurationText(clip), "-i", clip.path.string()});
    } else {
      if (clip.sourceInFrames > 0) {
        args.insert(args.end(), {"-ss", clipSourceInText(clip)});
      }
      args.insert(args.end(), {"-t", clipDurationText(clip), "-i", clip.path.string()});
    }

    inputs.push_back({&clip, inputIndex++});
  }
}

void appendVisualFilter(std::ostringstream &filter,
                        const ExportTimeline &timeline,
                        const std::vector<TimelineInput> &inputs,
                        const ExportTimelineClip &clip,
                        const std::string &currentVideo,
                        std::string &nextVideo,
                        int visualIndex) {
  nextVideo = "v" + std::to_string(visualIndex + 1);
  const auto clipVideo = "clipv" + std::to_string(visualIndex);
  const auto start = clipStartText(clip, timeline);
  const auto end = secondsText(framesToSeconds(clip.timelineStartFrames + clip.durationFrames, timeline.frameRate));
  const auto opacity = std::clamp(clip.opacityPercent / 100.0, 0.0, 1.0);
  const auto blendMode = normalizedBlendMode(clip.blendMode);

  if (clip.path.empty() && !clip.text.empty()) {
    const auto fontSize = std::max(8, static_cast<int>(std::llround(72.0 * std::max(0.1, clip.scaleYPercent / 100.0))));
    const auto textOpacity = opacity * std::clamp(clip.textOpacityPercent / 100.0, 0.0, 1.0) * 100.0;
    filter << "[" << currentVideo << "]drawtext=text='" << ffmpegFilterTextEscape(clip.text) << "'"
           << ":font='" << ffmpegFilterTextEscape(clip.textFontFamily.empty() ? "Sans" : clip.textFontFamily) << "'"
           << ":fontcolor=" << ffmpegColorText(clip.textColor, textOpacity)
           << ":fontsize=" << fontSize
           << ":borderw=" << std::clamp(static_cast<int>(std::lround(clip.textBorderWidth)), 0, 24)
           << ":bordercolor=" << ffmpegColorText(clip.textBorderColor, textOpacity)
           << ":x=(w-text_w)/2+" << decimalText(clip.positionX)
           << ":y=(h-text_h)/2-" << decimalText(clip.positionY)
           << ":enable='between(t," << start << "," << end << ")'"
           << "[" << nextVideo << "];";
    return;
  }

  const auto inputLabel = findInputLabel(inputs, &clip);
  if (inputLabel.empty()) {
    nextVideo = currentVideo;
    return;
  }

  filter << "[" << inputLabel << ":v]"
         << "setpts=PTS-STARTPTS+" << start << "/TB"
         << ",fps=" << decimalText(timeline.frameRate, 3)
         << ",scale=" << timeline.width << ":" << timeline.height << ":force_original_aspect_ratio=decrease";

  const auto cropLeft = std::clamp(clip.cropLeftPercent, 0.0, 95.0);
  const auto cropRight = std::clamp(clip.cropRightPercent, 0.0, 95.0);
  const auto cropTop = std::clamp(clip.cropTopPercent, 0.0, 95.0);
  const auto cropBottom = std::clamp(clip.cropBottomPercent, 0.0, 95.0);
  if (cropLeft + cropRight < 95.0 && cropTop + cropBottom < 95.0 &&
      (cropLeft > 0.0 || cropRight > 0.0 || cropTop > 0.0 || cropBottom > 0.0)) {
    filter << ",crop=iw*" << decimalText((100.0 - cropLeft - cropRight) / 100.0, 5)
           << ":ih*" << decimalText((100.0 - cropTop - cropBottom) / 100.0, 5)
           << ":iw*" << decimalText(cropLeft / 100.0, 5)
           << ":ih*" << decimalText(cropTop / 100.0, 5);
  }

  const auto scaleX = std::max(0.01, clip.scaleXPercent / 100.0);
  const auto scaleY = std::max(0.01, clip.scaleYPercent / 100.0);
  if (std::abs(scaleX - 1.0) > 0.001 || std::abs(scaleY - 1.0) > 0.001) {
    filter << ",scale=trunc(iw*" << decimalText(scaleX, 5) << "/2)*2:trunc(ih*" << decimalText(scaleY, 5) << "/2)*2";
  }

  if (std::abs(clip.rotationDegrees) > 0.001) {
    constexpr double pi = 3.14159265358979323846;
    filter << ",rotate=" << decimalText(clip.rotationDegrees * pi / 180.0, 6) << ":c=none:ow=rotw(iw):oh=roth(ih)";
  }

  appendColorGradeFilter(filter, clip);

  filter << ",format=rgba";
  if (blendMode == "normal" && opacity < 0.999) {
    filter << ",colorchannelmixer=aa=" << decimalText(opacity, 4);
  }
  filter << "[" << clipVideo << "];";

  const auto overlayX = "(W-w)/2+" + decimalText(clip.positionX);
  const auto overlayY = "(H-h)/2-" + decimalText(clip.positionY);
  if (blendMode == "normal") {
    filter << "[" << currentVideo << "][" << clipVideo << "]"
           << "overlay=x=" << overlayX
           << ":y=" << overlayY
           << ":eof_action=pass:shortest=0"
           << "[" << nextVideo << "];";
    return;
  }

  const auto neutral = "blendbase" + std::to_string(visualIndex);
  const auto placed = "blendtop" + std::to_string(visualIndex);
  filter << "color=c=" << blendNeutralColor(blendMode)
         << ":s=" << timeline.width << "x" << timeline.height
         << ":d=" << secondsText(framesToSeconds(timeline.durationFrames, timeline.frameRate))
         << ",format=rgba[" << neutral << "];";
  filter << "[" << neutral << "][" << clipVideo << "]"
         << "overlay=x=" << overlayX
         << ":y=" << overlayY
         << ":enable='between(t," << start << "," << end << ")'"
         << ":eof_action=pass:shortest=0"
         << "[" << placed << "];";
  filter << "[" << placed << "][" << currentVideo << "]"
         << "blend=all_mode=" << blendMode
         << ":all_opacity=" << decimalText(opacity, 4)
         << ":shortest=1"
         << "[" << nextVideo << "];";
}

void appendAudioFilter(std::ostringstream &filter,
                       const ExportTimeline &timeline,
                       const std::vector<TimelineInput> &inputs,
                       const ExportTimelineClip &clip,
                       std::vector<std::string> &audioLabels,
                       int audioIndex) {
  if (!clip.hasAudio || clip.muted || clip.path.empty() || clip.durationFrames <= 0) {
    return;
  }
  const auto inputLabel = findInputLabel(inputs, &clip);
  if (inputLabel.empty()) {
    return;
  }

  const auto label = "a" + std::to_string(audioIndex);
  filter << "[" << inputLabel << ":a]"
         << "atrim=duration=" << clipDurationText(clip)
         << ",asetpts=PTS-STARTPTS";
  if (std::abs(clip.audioGainDb) > 0.001) {
    filter << ",volume=" << decimalText(clip.audioGainDb, 3) << "dB";
  }
  if (clip.audioFadeInFrames > 0) {
    filter << ",afade=t=in:st=0:d=" << audioFadeDurationText(clip.audioFadeInFrames, clip.frameRate);
  }
  if (clip.audioFadeOutFrames > 0 && clip.durationFrames > clip.audioFadeOutFrames) {
    const auto start = framesToSeconds(clip.durationFrames - clip.audioFadeOutFrames, clip.frameRate);
    filter << ",afade=t=out:st=" << secondsText(start)
           << ":d=" << audioFadeDurationText(clip.audioFadeOutFrames, clip.frameRate);
  }
  filter << ",adelay=" << audioDelayText(clip, timeline)
         << "[" << label << "];";
  audioLabels.push_back(label);
}

std::string buildTimelineFilter(const ExportTimeline &timeline, const std::vector<TimelineInput> &inputs) {
  std::ostringstream filter;
  filter << "[0:v]format=rgba[v0];";

  std::string currentVideo = "v0";
  int visualIndex = 0;
  for (const auto *clip : sortedVisualTimelineClips(timeline)) {
    std::string nextVideo;
    appendVisualFilter(filter, timeline, inputs, *clip, currentVideo, nextVideo, visualIndex++);
    currentVideo = nextVideo;
  }
  filter << "[" << currentVideo << "]trim=duration=" << secondsText(exportDurationSeconds(timeline))
         << ",setpts=PTS-STARTPTS[vout];";

  std::vector<std::string> audioLabels;
  int audioIndex = 0;
  for (const auto &clip : timeline.clips) {
    appendAudioFilter(filter, timeline, inputs, clip, audioLabels, audioIndex++);
  }

  if (audioLabels.empty()) {
    filter << "[1:a]atrim=duration=" << secondsText(exportDurationSeconds(timeline)) << "[aout]";
  } else {
    filter << "[1:a]";
    for (const auto &label : audioLabels) {
      filter << "[" << label << "]";
    }
    filter << "amix=inputs=" << (audioLabels.size() + 1)
           << ":duration=longest:dropout_transition=0,"
           << "atrim=duration=" << secondsText(exportDurationSeconds(timeline))
           << "[aout]";
  }
  return filter.str();
}

ExportCommand buildTimelineCommand(const ExportJobSpec &job) {
  ExportCommand command;
  command.engineId = "ffmpeg";
  command.description = "FFmpeg timeline " + job.preset.name;

  const auto &preset = job.preset;
  const auto &timeline = job.timeline;
  auto &args = command.arguments;
  args = {"ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-progress", "pipe:1", "-nostats"};
  args.insert(args.end(), {"-f", "lavfi", "-t", secondsText(exportDurationSeconds(timeline)),
                           "-i", "color=c=black:s=" + std::to_string(timeline.width) + "x" +
                                     std::to_string(timeline.height) + ":r=" + decimalText(timeline.frameRate, 3)});
  args.insert(args.end(), {"-f", "lavfi", "-t", secondsText(exportDurationSeconds(timeline)),
                           "-i", "anullsrc=channel_layout=stereo:sample_rate=" + std::to_string(timeline.audioSampleRate)});

  std::vector<TimelineInput> inputs;
  appendMediaInputs(args, timeline, inputs);

  args.insert(args.end(), {"-filter_complex", buildTimelineFilter(timeline, inputs), "-map", "[vout]", "-map", "[aout]"});
  appendVideoCodecArgs(args, preset);
  appendAudioCodecArgs(args, preset);
  if (preset.container == "mp4" || preset.container == "mov") {
    args.insert(args.end(), {"-movflags", "+faststart"});
  }
  args.push_back(job.outputPath.string());
  return command;
}

} // namespace

double exportDurationSeconds(const ExportSource &source) {
  const double fps = std::max(1.0, source.frameRate);
  return static_cast<double>(std::max<std::int64_t>(1, source.durationFrames)) / fps;
}

double exportDurationSeconds(const ExportTimeline &timeline) {
  const double fps = std::max(1.0, timeline.frameRate);
  return static_cast<double>(std::max<std::int64_t>(1, timeline.durationFrames)) / fps;
}

std::string FFmpegExportEngine::id() const {
  return "ffmpeg";
}

bool FFmpegExportEngine::canExport(const ExportJobSpec &job) const {
  if (job.outputPath.empty()) {
    return false;
  }
  if (hasTimeline(job)) {
    return true;
  }
  return !job.source.path.empty() && job.source.durationFrames > 0;
}

ExportCommand FFmpegExportEngine::buildCommand(const ExportJobSpec &job) const {
  ExportCommand command;
  command.engineId = id();
  command.description = "FFmpeg " + job.preset.name;

  if (!canExport(job)) {
    return command;
  }

  if (hasTimeline(job)) {
    return buildTimelineCommand(job);
  }

  const auto &preset = job.preset;
  const auto &source = job.source;
  const auto duration = exportDurationSeconds(source);
  const auto sourceIn = static_cast<double>(std::max<std::int64_t>(0, source.sourceInFrames)) /
                        std::max(1.0, source.frameRate);

  auto &args = command.arguments;
  args = {"ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-progress", "pipe:1", "-nostats"};

  if (source.kind == ExportSourceKind::Image) {
    args.insert(args.end(), {"-loop", "1", "-framerate", secondsText(std::max(1.0, source.frameRate))});
  } else if (sourceIn > 0.0) {
    args.insert(args.end(), {"-ss", secondsText(sourceIn)});
  }

  args.insert(args.end(), {"-i", source.path.string(), "-t", secondsText(duration)});

  if (isVideoLike(source.kind) && source.hasVideo) {
    appendVideoCodecArgs(args, preset);
    args.insert(args.end(), {"-vf", scaleFilter(preset)});
  } else {
    args.push_back("-vn");
  }

  if (source.hasAudio) {
    appendAudioCodecArgs(args, preset);
  } else {
    args.push_back("-an");
  }

  if (preset.container == "mp4" || preset.container == "mov") {
    args.insert(args.end(), {"-movflags", "+faststart"});
  }

  args.push_back(job.outputPath.string());
  return command;
}

std::string MltExportEngine::id() const {
  return "mlt";
}

bool MltExportEngine::canExport(const ExportJobSpec &) const {
  return false;
}

ExportCommand MltExportEngine::buildCommand(const ExportJobSpec &) const {
  return {{}, id(), "MLT export engine integration point"};
}

std::vector<std::unique_ptr<ExportEngine>> defaultExportEngines() {
  std::vector<std::unique_ptr<ExportEngine>> engines;
  engines.push_back(std::make_unique<FFmpegExportEngine>());
  engines.push_back(std::make_unique<MltExportEngine>());
  return engines;
}

} // namespace tune::exporting
