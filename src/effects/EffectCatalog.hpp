#pragma once

#include <string>
#include <vector>

namespace tune::effects {

enum class AssetKind {
  VideoEffect,
  AudioEffect,
  Transition,
  Title,
  Generator
};

struct EffectParameter {
  std::string id;
  std::string label;
  double defaultValue = 0.0;
  double minimum = 0.0;
  double maximum = 1.0;
  bool keyframeable = true;
};

struct EffectDefinition {
  std::string id;
  std::string name;
  AssetKind kind = AssetKind::VideoEffect;
  std::string category;
  std::string description;
  bool gpuPreferred = true;
  std::vector<EffectParameter> parameters;
};

class EffectCatalog {
public:
  EffectCatalog();

  [[nodiscard]] const std::vector<EffectDefinition> &items() const;
  [[nodiscard]] std::vector<EffectDefinition> byKind(AssetKind kind) const;
  [[nodiscard]] const EffectDefinition *find(const std::string &id) const;

private:
  std::vector<EffectDefinition> items_;
};

[[nodiscard]] const char *assetKindName(AssetKind kind);
[[nodiscard]] std::vector<EffectDefinition> defaultProfessionalEffects();

} // namespace tune::effects
