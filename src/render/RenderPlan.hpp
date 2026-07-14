#pragma once

#include "core/Timeline.hpp"

#include <string>
#include <vector>

namespace tune::render {

enum class RenderBackend {
  Cpu,
  Vulkan,
  Nvenc,
  Vaapi,
  OneVpl
};

struct RenderStep {
  std::string name;
  RenderBackend backend = RenderBackend::Cpu;
  std::string description;
};

class RenderPlan {
public:
  void addStep(RenderStep step);
  [[nodiscard]] const std::vector<RenderStep> &steps() const;
  [[nodiscard]] std::string describe() const;

private:
  std::vector<RenderStep> steps_;
};

[[nodiscard]] RenderPlan buildPreviewPlan(const tune::core::Timeline &timeline);

} // namespace tune::render
