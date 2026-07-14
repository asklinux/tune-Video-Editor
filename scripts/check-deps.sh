#!/usr/bin/env bash
set -euo pipefail

required_tools=(cmake ninja c++ pkg-config)
pkg_deps=(
  vulkan
  libavformat
  libavcodec
  libavutil
  libavfilter
  libswscale
  libswresample
  libplacebo
  freetype2
  harfbuzz
  fontconfig
  sqlite3
  libpipewire-0.3
  alsa
  jack
  OpenColorIO
  OpenImageIO
  OpenEXR
  sndfile
  samplerate
  soxr
  libebur128
  mlt-framework
  mlt++
  gtk+-3.0
  gstreamer-1.0
  gstreamer-video-1.0
  gstreamer-pbutils-1.0
)

missing=0

echo "Toolchain"
for tool in "${required_tools[@]}"; do
  if command -v "$tool" >/dev/null 2>&1; then
    echo "  [ok] $tool: $(command -v "$tool")"
  else
    echo "  [missing] $tool"
    missing=1
  fi
done

echo
echo "pkg-config libraries"
for dep in "${pkg_deps[@]}"; do
  if pkg-config --exists "$dep"; then
    version="$(pkg-config --modversion "$dep" 2>/dev/null || true)"
    echo "  [ok] $dep ${version}"
  else
    echo "  [missing] $dep"
    missing=1
  fi
done

exit "$missing"
