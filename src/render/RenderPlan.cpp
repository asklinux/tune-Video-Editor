#include "render/RenderPlan.hpp"

#include <sstream>

namespace tune::render {

namespace {

std::string backendName(RenderBackend backend) {
  switch (backend) {
  case RenderBackend::Cpu:
    return "CPU";
  case RenderBackend::Vulkan:
    return "Vulkan";
  case RenderBackend::Nvenc:
    return "NVENC";
  case RenderBackend::Vaapi:
    return "VA-API";
  case RenderBackend::OneVpl:
    return "oneVPL";
  }
  return "unknown";
}

} // namespace

void RenderPlan::addStep(RenderStep step) {
  steps_.push_back(std::move(step));
}

const std::vector<RenderStep> &RenderPlan::steps() const {
  return steps_;
}

std::string RenderPlan::describe() const {
  std::ostringstream out;
  for (const auto &step : steps_) {
    out << "- " << step.name << " [" << backendName(step.backend) << "]: "
        << step.description << '\n';
  }
  return out.str();
}

RenderPlan buildPreviewPlan(const tune::core::Timeline &timeline) {
  RenderPlan plan;
  plan.addStep({"Hardware decode", RenderBackend::Vaapi,
                "Prefer VA-API/NVDEC/oneVPL hardware decode for H.264, H.265, AV1, and ProRes; fall back to CPU"});
  plan.addStep({"Composite", RenderBackend::Vulkan,
                "Composite " + std::to_string(timeline.tracks().size()) +
                    " tracks with transforms, opacity, crop, masks, color, keying, transitions, and text"});
  plan.addStep({"Display", RenderBackend::Vulkan, "Present preview frame to viewer"});
  plan.addStep({"Audio mix", RenderBackend::Cpu, "Mix active audio tracks with gain, fades, waveform cache, and effects"});
  return plan;
}

} // namespace tune::render
