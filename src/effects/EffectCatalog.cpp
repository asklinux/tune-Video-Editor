#include "effects/EffectCatalog.hpp"

#include <algorithm>

namespace tune::effects {

EffectCatalog::EffectCatalog() : items_(defaultProfessionalEffects()) {}

const std::vector<EffectDefinition> &EffectCatalog::items() const {
  return items_;
}

std::vector<EffectDefinition> EffectCatalog::byKind(AssetKind kind) const {
  std::vector<EffectDefinition> result;
  std::copy_if(items_.begin(), items_.end(), std::back_inserter(result), [&](const EffectDefinition &item) {
    return item.kind == kind;
  });
  return result;
}

const EffectDefinition *EffectCatalog::find(const std::string &id) const {
  const auto it = std::find_if(items_.begin(), items_.end(), [&](const EffectDefinition &item) {
    return item.id == id;
  });
  return it == items_.end() ? nullptr : &(*it);
}

const char *assetKindName(AssetKind kind) {
  switch (kind) {
  case AssetKind::VideoEffect:
    return "Video Effect";
  case AssetKind::AudioEffect:
    return "Audio Effect";
  case AssetKind::Transition:
    return "Transition";
  case AssetKind::Title:
    return "Title";
  case AssetKind::Generator:
    return "Generator";
  }
  return "Unknown";
}

std::vector<EffectDefinition> defaultProfessionalEffects() {
  return {
      {"video.transform",
       "Transform",
       AssetKind::VideoEffect,
       "Basic",
       "Position, scale, rotation, anchor, opacity, crop, and keyframed motion.",
       true,
       {{"position_x", "Position X", 0, -4096, 4096},
        {"position_y", "Position Y", 0, -4096, 4096},
        {"scale", "Scale", 100, 0, 800},
        {"rotation", "Rotation", 0, -360, 360},
        {"opacity", "Opacity", 100, 0, 100}}},
      {"video.color_board",
       "Color Board",
       AssetKind::VideoEffect,
       "Color",
       "Exposure, contrast, saturation, temperature, tint, lift, gamma, and gain.",
       true,
       {{"exposure", "Exposure", 0, -5, 5},
        {"contrast", "Contrast", 1, 0, 4},
        {"saturation", "Saturation", 1, 0, 4},
        {"temperature", "Temperature", 0, -100, 100}}},
      {"video.chroma_key",
       "Chroma Key",
       AssetKind::VideoEffect,
       "Keying",
       "Green screen key with tolerance, edge softness, matte cleanup, and spill suppression.",
       true,
       {{"similarity", "Similarity", 45, 0, 100},
        {"softness", "Edge Softness", 12, 0, 100},
        {"spill", "Spill Suppression", 30, 0, 100},
        {"matte_clip", "Matte Clip", 0, 0, 100}}},
      {"video.mask",
       "Mask",
       AssetKind::VideoEffect,
       "Compositing",
       "Rectangle, ellipse, and path mask with feather, invert, and animated shape.",
       true,
       {{"feather", "Feather", 0, 0, 500}, {"opacity", "Opacity", 100, 0, 100}}},
      {"video.blur",
       "Gaussian Blur",
       AssetKind::VideoEffect,
       "Stylize",
       "GPU-friendly blur for background, privacy, and transition builds.",
       true,
       {{"radius", "Radius", 8, 0, 200}}},
      {"video.lut",
       "LUT",
       AssetKind::VideoEffect,
       "Color",
       "Apply .cube creative or technical LUT with mix control.",
       true,
       {{"mix", "Mix", 100, 0, 100}}},
      {"audio.gain",
       "Gain",
       AssetKind::AudioEffect,
       "Level",
       "Clip gain with keyframe automation.",
       false,
       {{"gain_db", "Gain dB", 0, -60, 24}}},
      {"audio.compressor",
       "Compressor",
       AssetKind::AudioEffect,
       "Dynamics",
       "Threshold, ratio, attack, release, and makeup gain.",
       false,
       {{"threshold", "Threshold", -18, -60, 0},
        {"ratio", "Ratio", 3, 1, 20},
        {"makeup", "Makeup Gain", 0, 0, 24}}},
      {"audio.noise_reduction",
       "Noise Reduction",
       AssetKind::AudioEffect,
       "Repair",
       "Noise print, broadband reduction, and smoothing metadata for the audio backend.",
       false,
       {{"amount", "Amount", 35, 0, 100}, {"sensitivity", "Sensitivity", 50, 0, 100}}},
      {"audio.fade",
       "Audio Fade",
       AssetKind::AudioEffect,
       "Level",
       "Fade in/out envelope stored per clip and rendered by the audio mixer.",
       false,
       {{"fade_in", "Fade In Frames", 15, 0, 600}, {"fade_out", "Fade Out Frames", 15, 0, 600}}},
      {"video.speed",
       "Speed / Reverse",
       AssetKind::VideoEffect,
       "Retiming",
       "Constant speed, slow motion, speed ramp metadata, and reverse playback.",
       true,
       {{"rate", "Rate", 1, 0.05, 16}, {"reverse", "Reverse", 0, 0, 1}}},
      {"video.multicam",
       "Multicam Angle",
       AssetKind::VideoEffect,
       "Multicam",
       "Angle and synchronization metadata for multicam workflows.",
       true,
       {{"angle", "Angle", 1, 1, 16}, {"sync_offset", "Sync Offset Frames", 0, -10000, 10000}}},
      {"transition.cross_dissolve",
       "Cross Dissolve",
       AssetKind::Transition,
       "Dissolve",
       "Blend outgoing and incoming clips with easing.",
       true,
       {{"duration", "Duration Frames", 30, 1, 600}}},
      {"transition.luma_fade",
       "Luma Fade",
       AssetKind::Transition,
       "Dissolve",
       "Use luma threshold progression for stylized dissolve.",
       true,
       {{"softness", "Softness", 20, 0, 100}}},
      {"transition.push",
       "Push",
       AssetKind::Transition,
       "Motion",
       "Push incoming clip from an edge.",
       true,
       {{"direction", "Direction", 0, 0, 3}}},
      {"title.basic",
       "Basic Title",
       AssetKind::Title,
       "Text",
       "Editable text layer with fill, stroke, shadow, and transform.",
       true,
       {{"size", "Size", 72, 8, 512}, {"opacity", "Opacity", 100, 0, 100}}},
      {"title.lower_third",
       "Lower Third",
       AssetKind::Title,
       "Text",
       "Two-line lower third template with animated in/out.",
       true,
       {{"size", "Size", 48, 8, 256}, {"slide", "Slide", 40, 0, 500}}},
      {"title.subtitle",
       "Subtitle",
       AssetKind::Title,
       "Text",
       "Caption/subtitle layer with role metadata and optional burn-in on export.",
       true,
       {{"size", "Size", 42, 8, 160}, {"opacity", "Opacity", 100, 0, 100}}},
      {"generator.solid",
       "Solid Color",
       AssetKind::Generator,
       "Generator",
       "Solid background clip for titles, mattes, and slates.",
       true,
       {{"opacity", "Opacity", 100, 0, 100}}},
  };
}

} // namespace tune::effects
