# Draf Sistem Video Editor C++ Untuk Linux

## Matlamat Produk

Bina aplikasi video editor profesional menggunakan C++ untuk Linux yang menyokong aliran kerja produksi: import media, edit timeline multi-layer, preview real-time, transisi, video effect, green screen/chroma key, teks beranimasi, kawalan audio, dan render akhir dengan GPU kepada format standard produksi.

UI/UX mengambil inspirasi daripada Final Cut Pro dari segi kelajuan workflow, susun atur profesional, timeline magnetik/trim moden, browser media, inspector, viewer, dan shortcut key. Elakkan penggunaan aset, nama, ikon, atau reka bentuk proprietary secara langsung; gunakan konsep workflow yang serasi.

## Sasaran Platform

- OS utama: Linux desktop 64-bit.
- Bahasa: C++20 minimum, C++23 jika toolchain stabil.
- Build system: CMake.
- UI toolkit semasa: GTK 3.
- Preview semasa: GStreamer dengan `gtksink`.
- Backend produksi sasaran: MLT/FFmpeg.
- GPU: Vulkan sebagai backend utama untuk render/effect; sokongan tambahan CUDA/NVENC, VA-API, Intel QSV/oneVPL, dan AMD AMF/VA-API mengikut hardware.
- Audio subsystem: PipeWire sebagai sasaran utama, fallback kepada ALSA/JACK.
- Packaging: AppImage, Flatpak, dan pakej distro jika perlu.

## Keperluan Fungsi Utama

### 1. Projek Dan Media

- Cipta, buka, simpan, autosave, dan versioning project.
- Project format utama: `.fcpxml` berasaskan Final Cut Pro XML interchange subset.
- SQLite boleh digunakan kemudian untuk cache/index dalaman, bukan format project utama.
- Import video, audio, image sequence, still image, subtitle, LUT, font, dan preset.
- Media browser dengan folder, tags, rating, search, metadata, waveform, thumbnail, dan proxy status.
- Bin/library media seperti NLE profesional.
- Relink offline media.
- Detect duplicate media.
- Generate thumbnail, waveform, peak file, dan proxy secara background.
- Sokong drag and drop dari file manager.

### 2. Format Video, Audio, Dan Imej

Gunakan FFmpeg sebagai lapisan utama decode/encode/demux/mux supaya menyokong format utama:

- Container: MP4, MOV, MKV, AVI, MXF, WebM, MPEG-TS, M4V, M2TS.
- Video codec: H.264/AVC, H.265/HEVC, AV1, ProRes, DNxHD/DNxHR, VP8, VP9, MPEG-2, Theora.
- Audio codec: AAC, PCM/WAV, AIFF, MP3, FLAC, Opus, Vorbis, AC-3 jika legal/build membenarkan.
- Image: PNG, JPEG, TIFF, EXR, DPX, WebP, BMP, TGA.
- Subtitle/caption: SRT, WebVTT, ASS/SSA sebagai fasa lanjutan.

Nota legal: sesetengah codec tertakluk kepada paten, lesen, atau pilihan build distro. Build rasmi perlu nyatakan codec yang diaktifkan dan gunakan dependency yang lesen komersialnya jelas.

### 3. Timeline Editing

- Timeline multi-track video dan audio.
- Sokong beberapa layer video serentak.
- Sokong beberapa layer audio serentak.
- Clip trim: ripple, roll, slip, slide, blade, range selection, trim start/end.
- Magnetic timeline mode dan track-based mode.
- Snapping kepada playhead, marker, clip edge, frame, beat, dan keyframe.
- Compound clip/nested timeline.
- Adjustment layer untuk effect global.
- Marker, chapter marker, notes, dan timeline comments.
- Speed change: constant speed, ramping, reverse, freeze frame.
- Stabilize clip sebagai fasa lanjutan.
- Multicam editing sebagai fasa lanjutan.
- Undo/redo penuh dengan command stack.
- Clipboard edit: cut/copy/paste/duplicate/paste attributes.

### 4. Preview UI/UX

- Layout utama:
  - Media browser di kiri/atas.
  - Viewer/preview besar.
  - Inspector untuk properties clip/effect/text/audio.
  - Timeline di bawah.
  - Audio meter di sisi viewer atau timeline.
- Preview real-time dengan adaptive quality.
- Pilihan preview: full, half, quarter resolution.
- Playback controls: play, pause, shuttle, jog, step frame, loop range.
- Viewer overlay: safe area, grid, transform handles, crop guides, mask/path controls.
- Skimming dan hover preview seperti workflow FCP.
- Background render indicator.
- Render cache indicator pada timeline.
- Fullscreen viewer.
- Dual viewer mode source/program sebagai fasa lanjutan.

### 5. Render Dan GPU

- Render preview menggunakan GPU.
- Export final menggunakan GPU jika hardware menyokong.
- CPU fallback wajib tersedia untuk semua mesin.
- Backend render:
  - Vulkan/libplacebo untuk compositing, color transform, scaling, dan GPU shader effect.
  - FFmpeg filtergraph untuk fallback CPU dan beberapa effect standard.
  - NVENC untuk NVIDIA H.264/H.265/AV1 encode jika tersedia.
  - VA-API untuk Intel/AMD Linux hardware encode/decode.
  - Intel oneVPL/QSV untuk Intel hardware acceleration jika tersedia.
  - Vulkan Video sebagai pilihan masa depan apabila sokongan distro stabil.
- Render cache:
  - Cache effect berat.
  - Cache proxy.
  - Cache optimized media.
  - Cache waveform dan thumbnail.
- Export preset:
  - YouTube/Vimeo 1080p, 1440p, 4K.
  - H.264 MP4.
  - H.265 MP4/MOV.
  - AV1 MP4/WebM.
  - ProRes MOV.
  - DNxHR MXF/MOV.
  - WAV/FLAC audio only.
  - Image sequence PNG/TIFF/EXR.
- Production output:
  - 8-bit dan 10-bit.
  - Rec.709.
  - Rec.2020/HDR sebagai fasa lanjutan.
  - Timecode.
  - Metadata.
  - Loudness normalization.
  - Optional burn-in subtitle/timecode.

### 6. Video Transitions

- Cross dissolve.
- Dip to black/white.
- Wipe.
- Slide.
- Push.
- Zoom.
- Blur transition.
- Luma fade.
- Custom shader transition.
- Transition duration boleh dilaras pada timeline.
- Easing curve untuk transition.
- Preview transition real-time.

### 7. Video Effects

- Transform: position, scale, rotation, anchor, opacity.
- Crop dan ken burns.
- Color correction:
  - Exposure, contrast, saturation, temperature, tint.
  - Lift/gamma/gain.
  - Curves.
  - Hue/saturation curves.
  - LUT import/export.
- Blur, sharpen, vignette, glow, noise/grain.
- Masking:
  - Rectangle/ellipse/path mask.
  - Feather.
  - Invert mask.
  - Animate mask dengan keyframe.
- Keying:
  - Chroma key green screen.
  - Color picker.
  - Spill suppression.
  - Edge soften.
  - Matte view.
  - Garbage mask.
- Compositing:
  - Blend modes.
  - Alpha channel.
  - Track matte.
  - Luma matte.
- Stabilization, denoise, dan optical flow boleh diletakkan sebagai modul lanjutan.

### 8. Green Screen / Chroma Key

- Pilih warna key dengan eyedropper.
- Tolerance/similarity.
- Edge feather.
- Spill suppression.
- Matte cleanup: black clip, white clip, shrink/grow.
- Preview mode: final, alpha matte, foreground, background.
- Keyframe semua parameter.
- Boleh digunakan pada mana-mana layer video.

### 9. Text, Title, Dan Grafik

- Add text/title pada timeline.
- Edit teks terus di viewer dan inspector.
- Font picker melalui Fontconfig.
- Style:
  - Font family, size, weight, italic.
  - Fill color.
  - Stroke.
  - Shadow.
  - Background box.
  - Alignment.
  - Tracking dan line spacing.
- Bentuk teks:
  - Lower third.
  - Caption title.
  - Center title.
  - Credit roll.
  - Callout label.
  - Text on path sebagai fasa lanjutan.
- Animasi teks:
  - Fade in/out.
  - Slide.
  - Scale.
  - Typewriter.
  - Tracking reveal.
  - Per-word/per-character animation sebagai fasa lanjutan.
- Shape overlay:
  - Rectangle, circle, line, arrow, polygon.
  - Fill/stroke/shadow.
  - Keyframe transform dan opacity.
- Template title boleh disimpan sebagai preset.

### 10. Audio Editing

- Multi-track audio.
- Volume per clip dan per track.
- Pan kiri/kanan.
- Mute, solo, lock track.
- Fade in/out dan crossfade.
- Audio waveform pada timeline.
- Audio meter dengan peak dan loudness.
- Keyframe volume/pan.
- Normalize audio.
- Loudness target LUFS untuk export.
- Audio effect:
  - EQ.
  - Compressor.
  - Limiter.
  - Noise reduction sebagai fasa lanjutan.
  - Reverb/delay sebagai fasa lanjutan.
- Sync audio/video berdasarkan waveform.
- Audio sample rate conversion.

### 11. Keyframe Dan Animation System

- Semua parameter effect, transform, text, audio, dan transition boleh dikeyframe jika relevan.
- Curve editor.
- Easing: linear, ease in, ease out, ease in-out, bezier.
- Copy/paste keyframe.
- Reset parameter.
- Preset animation.

### 12. Shortcut Key Gaya Final Cut Pro

Sediakan preset shortcut "FCP Compatible". Contoh wajib:

- Space: Play/Pause.
- J/K/L: Reverse/Stop/Forward playback.
- Left/Right: Step frame.
- Shift + Left/Right: Step beberapa frame.
- I/O: Set in/out.
- A: Select tool.
- B: Blade tool.
- T: Trim tool.
- Z: Zoom tool.
- H: Hand tool.
- P: Position tool.
- Cmd/Ctrl + Z: Undo.
- Shift + Cmd/Ctrl + Z: Redo.
- Cmd/Ctrl + C/V/X: Copy/Paste/Cut.
- Cmd/Ctrl + B: Blade selected clip/playhead.
- Cmd/Ctrl + A: Select all.
- Cmd/Ctrl + S: Save.
- Cmd/Ctrl + I: Import media.
- Cmd/Ctrl + E: Export/share.
- M: Add marker.
- Shift + Z: Fit timeline to window.
- Cmd/Ctrl + Plus/Minus: Zoom timeline.
- Home/End: Go timeline start/end.

Sistem shortcut mesti:

- Boleh ditukar pengguna.
- Simpan preset.
- Import/export shortcut map.
- Sokong keyboard layout Linux berbeza.
- Konflik shortcut mesti dipaparkan dalam UI.

### 13. Inspector Dan Parameter Panel

- Inspector untuk clip video.
- Inspector untuk audio.
- Inspector untuk text/title.
- Inspector untuk transition.
- Inspector untuk project/export.
- Semua parameter penting boleh dikeyframe.
- Reset parameter individu atau semua.
- Copy/paste attributes antara clip.

### 14. Background Jobs

- Proxy generation.
- Optimized media transcode.
- Waveform generation.
- Thumbnail generation.
- Render cache.
- Export.
- Job queue dengan pause/resume/cancel.
- Progress bar dan log error.

### 15. Stability Dan Production Standard

- Crash recovery/autosave.
- Non-destructive editing.
- Deterministic render: hasil export sama dengan timeline.
- Color management konsisten antara preview dan export.
- Audio/video sync tepat.
- Frame-accurate editing.
- Unit test untuk timeline model dan render graph.
- Regression test untuk export.
- Sample project test 1080p, 4K, mixed frame rate, variable frame rate, dan multi-audio.

## Cadangan Seni Bina

### Modul Utama

- `core`: project model, timeline model, undo/redo, serialization.
- `media`: import, metadata, proxy, thumbnails, waveform.
- `decode`: FFmpeg decode, hardware decode adapter.
- `render`: render graph, compositing, GPU pipeline, CPU fallback.
- `effects`: built-in effect, transition, keyer, shader registry.
- `audio`: audio engine, mixer, effects, meters, sync.
- `text`: text layout, title renderer, font handling.
- `ui`: GTK desktop UI, timeline UI, viewer, inspector.
- `export`: encoding, muxing, preset, job queue.
- `plugins`: optional effect/format plugin interface.

### Pipeline Render

1. Timeline menghasilkan render graph mengikut playhead/range.
2. Decoder membaca frame video/audio.
3. Frame dihantar ke cache/proxy jika perlu.
4. GPU compositor gabungkan layer, transform, effect, transition, text, dan mask.
5. Preview menghantar frame ke viewer.
6. Export menghantar frame kepada encoder FFmpeg/hardware encoder.
7. Audio mixer render semua track kepada stream akhir.
8. Muxer hasilkan file akhir.

## Library Linux Yang Diperlukan

Semua dependency perlu sama ada dipasang sebagai package sistem atau dibundel melalui build rasmi. Untuk build portable, guna `third_party`/CMake FetchContent/vcpkg/Conan hanya jika lesen membenarkan. Jangan bergantung pada library yang tiada dalam sistem tanpa semakan configure-time.

### Wajib

- CMake: build system.
- Ninja: build executor.
- GCC atau Clang: compiler C++20/C++23.
- GTK 3: UI, windowing, input, menu, dialog, dan widget desktop Linux.
- GStreamer: preview media dalam GUI.
- MLT Framework: backend GPL-compatible untuk timeline/render produksi sebagai sasaran integrasi.
- FFmpeg libraries:
  - `libavformat`
  - `libavcodec`
  - `libavutil`
  - `libavfilter`
  - `libswscale`
  - `libswresample`
- Vulkan SDK:
  - `vulkan-headers`
  - `vulkan-loader`
  - `vulkan-validationlayers` untuk debug.
- libplacebo: GPU video processing, shader, color transform, scaling.
- FreeType: font rasterization.
- HarfBuzz: text shaping.
- Fontconfig: font discovery Linux.
- FriBidi: bidirectional text support.
- ICU: Unicode handling.
- OpenColorIO: color management.
- LittleCMS: ICC color profiles.
- OpenImageIO: image format profesional.
- OpenEXR: EXR/HDR image sequence.
- SQLite: project database/cache index.
- nlohmann-json atau simdjson: preset/config dalaman jika diperlukan.
- spdlog: logging.
- fmt: formatting.
- Catch2 atau GoogleTest: testing.

### Audio

- PipeWire: audio IO moden Linux.
- ALSA: fallback low-level audio.
- JACK: optional pro-audio routing.
- libsndfile: audio file IO tambahan.
- libsamplerate atau soxr: sample rate conversion.
- Rubber Band Library: time stretch/pitch shift.
- SoundTouch: alternative time stretch sederhana.
- libebur128: loudness measurement.
- LV2/Lilv: plugin audio effect sebagai fasa lanjutan.

### Hardware Acceleration

- libva dan VA-API driver: Intel/AMD hardware decode/encode.
- Intel oneVPL: QSV acceleration.
- NVIDIA Video Codec SDK headers: NVENC/NVDEC.
- CUDA Toolkit: optional NVIDIA processing/effect acceleration.
- AMD AMF SDK: optional AMD hardware encode jika target build menyokong.
- Mesa Vulkan drivers: AMD/Intel Vulkan.
- NVIDIA proprietary driver: NVIDIA Vulkan/NVENC.

### Effect, Plugin, Dan Rendering Tambahan

- OpenFX headers: plugin video effect sebagai fasa lanjutan.
- frei0r: effect plugin open-source.
- MLT Framework: rujukan/opsyen integrasi NLE, bukan wajib jika engine sendiri dibina.
- Skia: optional 2D graphics/text/title rendering alternatif.
- Rive/Lottie parser: optional motion graphics template.

### Packaging Dan Runtime

- AppImage tools.
- Flatpak builder.
- desktop-file-utils.
- shared-mime-info.
- xdg-utils.
- PipeWire runtime.
- Vulkan runtime drivers mengikut GPU.

## Polisi Dependency "Built In Dalam Sistem"

Untuk memastikan library lengkap dalam sistem build:

1. Sediakan skrip `scripts/check-deps.sh` yang menyemak semua header dan library melalui `pkg-config`, `cmake --find-package`, atau executable check.
2. CMake configure mesti gagal dengan mesej jelas jika dependency wajib tiada.
3. Dependency optional seperti CUDA/NVENC/oneVPL/AMF mesti dikesan automatik dan dipaparkan sebagai enabled/disabled.
4. Build rasmi perlu menyediakan `third_party/manifest.lock` atau fail lock package manager supaya versi dependency boleh diulang.
5. Untuk AppImage/Flatpak, bundle dependency bukan sistem kecuali driver GPU, codec yang tertakluk lesen, dan komponen kernel/audio.
6. Jangan hardcode path `/usr/lib`; guna `pkg-config`, `find_package`, dan CMake imported targets.
7. Simpan laporan configure dalam `build/dependency-report.txt`.

## Struktur Folder Dicadangkan

```text
tune-videoeditor/
  CMakeLists.txt
  cmake/
  docs/
  src/
    core/
    media/
    decode/
    render/
    effects/
    audio/
    text/
    ui/
    export/
    plugins/
  shaders/
  presets/
    export/
    shortcuts/
    effects/
    titles/
  tests/
  tools/
  scripts/
  third_party/
```

## Milestone Pembangunan

### Milestone 1: Foundation

- CMake project C++20.
- GTK/GStreamer app shell.
- FFmpeg import metadata.
- Basic media browser.
- Basic timeline data model.
- Basic viewer.
- Save/load project.

### Milestone 2: Basic Editing

- Import video/audio/image.
- Timeline video/audio track.
- Trim, split/blade, move clip.
- Playback preview.
- Waveform dan thumbnail.
- Undo/redo.

### Milestone 3: Render Pipeline

- CPU render fallback.
- GPU preview pipeline Vulkan/libplacebo.
- Export H.264 MP4.
- Audio mixdown.
- Export progress job.

### Milestone 4: Professional Editing Tools

- Multi-layer video/audio.
- Transitions.
- Transform/effect stack.
- Keyframe system.
- Text/title editor.
- Shortcut preset gaya FCP.

### Milestone 5: Production Output

- Hardware encode NVENC/VA-API/oneVPL.
- ProRes/DNxHR output.
- LUT dan OpenColorIO.
- Loudness normalization.
- Render cache.
- Proxy workflow.

### Milestone 6: Advanced Features

- Green screen lengkap.
- Mask/path animation.
- Motion text templates.
- Plugin effect.
- HDR/10-bit workflow.
- Multicam.
- Stabilization/denoise.

## Risiko Teknikal

- Real-time preview 4K multi-layer memerlukan pipeline GPU dan cache yang matang.
- Codec support bergantung kepada build FFmpeg dan lesen codec.
- Hardware acceleration berbeza mengikut vendor GPU, driver, distro, dan versi kernel.
- Color management mesti direka awal supaya preview sama dengan export.
- Timeline model dan render graph perlu frame-accurate dari awal untuk elak rewrite besar.
- Shortcut "sepenuhnya FCP" perlu dianggap sebagai compatibility preset, bukan salinan UI/proprietary branding.

## Definisi Siap Minimum

Sistem dianggap MVP profesional apabila boleh:

- Import MP4/MOV/MKV, WAV/MP3/AAC, PNG/JPEG/TIFF.
- Edit sekurang-kurangnya 4 layer video dan 8 layer audio.
- Preview timeline dengan proxy/adaptive resolution.
- Tambah transition, transform, color correction asas, chroma key, text title, dan audio volume keyframe.
- Export H.264 MP4 1080p/4K dengan audio sync tepat.
- Gunakan hardware encode pada NVIDIA/Intel/AMD jika tersedia.
- Simpan dan buka semula project tanpa kehilangan edit.
- Shortcut utama gaya FCP tersedia dan boleh diubah.
