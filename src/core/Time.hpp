#pragma once

#include <cstdint>
#include <stdexcept>

namespace tune::core {

class FrameRate {
public:
  constexpr FrameRate(std::int32_t numerator = 24, std::int32_t denominator = 1)
      : numerator_(numerator), denominator_(denominator) {
    if (numerator_ <= 0 || denominator_ <= 0) {
      throw std::invalid_argument("FrameRate values must be positive");
    }
  }

  [[nodiscard]] constexpr std::int32_t numerator() const { return numerator_; }
  [[nodiscard]] constexpr std::int32_t denominator() const { return denominator_; }
  [[nodiscard]] double asDouble() const {
    return static_cast<double>(numerator_) / static_cast<double>(denominator_);
  }

private:
  std::int32_t numerator_;
  std::int32_t denominator_;
};

class FrameDuration {
public:
  constexpr explicit FrameDuration(std::int64_t frames = 0) : frames_(frames) {
    if (frames_ < 0) {
      throw std::invalid_argument("FrameDuration cannot be negative");
    }
  }

  [[nodiscard]] constexpr std::int64_t frames() const { return frames_; }
  [[nodiscard]] constexpr bool empty() const { return frames_ == 0; }

private:
  std::int64_t frames_;
};

class FrameTime {
public:
  constexpr explicit FrameTime(std::int64_t frame = 0) : frame_(frame) {
    if (frame_ < 0) {
      throw std::invalid_argument("FrameTime cannot be negative");
    }
  }

  [[nodiscard]] constexpr std::int64_t frame() const { return frame_; }
  [[nodiscard]] constexpr FrameTime operator+(FrameDuration duration) const {
    return FrameTime(frame_ + duration.frames());
  }

private:
  std::int64_t frame_;
};

} // namespace tune::core
