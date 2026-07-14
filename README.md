# Tune Video Editor

Developed by Tunnelbiz Studio Sdn Bhd.

<p align="center">
  <img src="logo.png" alt="Tune Video Editor logo" width="140">
</p>

![Tune Video Editor GUI screenshot](docs/images/tune-editor-screenshot.png)

Foundation awal untuk sistem video editor C++ di Linux berdasarkan draf dalam `agent.md`.

## Status Semasa

Yang sudah dibina:

- CMake project C++20.
- GUI desktop GTK/GStreamer sebagai aplikasi default `tune-editor`.
- Menu File untuk New Project, Open Project, Import Media, Export, dan Quit.
- New Project kini membuka dialog Project Properties gaya NLE: project name, event, starting timecode, video format/resolution/rate, render codec, color space, audio channels/sample rate, dan folder simpanan. Projek baru terus disimpan sebagai `.fcpxml` dalam folder pilihan.
- Selepas projek sudah ada path `.fcpxml`, edit timeline seperti Add Media, drag media ke timeline, trim, blade, delete, effect, keyframe dan markers akan terus menulis semula fail projek utama. Status bar akan papar `project saved`.
- Editor GUI berfungsi: media browser, drag media ke timeline, GStreamer preview, fullscreen toggle, inspector, toolbar ikon padat, timeline multi-track, clip select/blade/delete, add media to timeline, add text title, dan apply effect.
- Menu bar kini disusun ikut aliran kerja FCP-like: File, Edit, Trim, Mark, Clip, Modify, View, Window, Help.
- Import media kini menerima video, audio, imej, dan subtitle (`.srt`, `.vtt`, `.ass`, `.ssa`, `.sub`, `.ttml`, `.dfxp`). Subtitle masuk timeline sebagai caption/text metadata dan tidak dihantar ke GStreamer sebagai stream preview.
- Media browser ada menu klik kanan untuk Import Media, Add To Timeline, Preview, Remove From Library, Reveal In Folder, Copy Path, dan Clear Preview Cache.
- Preview viewer kini main dari playhead timeline dan ikut clip playable di timeline.
- Still image (`png`, `jpg`, `tiff`, dan lain-lain) dipreview melalui GTK pixbuf dalam Viewer, bukan melalui GStreamer video sink, supaya image clip tidak mencetuskan error frame mapping.
- Text/title dan subtitle clip dipaparkan sebagai teks sahaja dalam Viewer, boleh diedit dan digerakkan terus di Viewer, dan overlay transparent di atas video/image layer bawah.
- Dalam Viewer, text/title boleh digerakkan dengan drag mouse; cursor bertukar kepada ikon move, dan double-click mengaktifkan edit text.
- Panel kanan Viewer kini menjadi Editor/Inspector ber-tab: video clip ada Video, Audio dan Info; image clip ada Video dan Info; text/subtitle clip ada Text sahaja.
- Transform/crop/opacity/rotation pada video clip kini dipakai terus pada preview Viewer untuk clip yang dipilih di timeline.
- Bila playhead line digerakkan pada timeline/ruler atau dekat garis playhead di atas clip, viewer akan accurate seek dan paparkan frame pada kedudukan itu.
- Timeline video/image clip kini paparkan thumbnail frame dalam clip; tile di bawah playhead akan ikut frame semasa yang sedang dimainkan.
- Timeline audio clip kini paparkan waveform dan garis gain; drag garis gain pada audio clip untuk laras volume clip.
- Mouse wheel/trackpad scroll pada timeline kini zoom in/out timeline dengan anchor pada posisi cursor.
- Kolum nama track di kiri timeline kekal tetap semasa zoom/scroll; klip, grid, marker dan playhead tidak lagi menutup nama track.
- Timeline kini ada foundation profesional: undo/redo snapshot, edit history, autosave/crash recovery, project snapshots, markers, chapters, Timeline Index, snapping, skimming, audio skimming toggle, range selection, horizontal scroll (`Shift+wheel`), dan vertical track scroll (`Ctrl+wheel`).
- Preview monitor kini ada frame forward/backward, jump next/previous edit, loop playback, full/proxy playback quality toggle, safe area/center/grid guide toggles, dan scope mode toggles untuk Waveform, RGB Parade, Vectorscope, Histogram, dan Luma.
- Edit menu kini tambah Copy Attributes, Paste Attributes, Paste Effects, Detach Audio, dan Join Through Edit.
- Apabila MP4/video yang ada audio ditambah ke timeline, app akan cuba cipta companion audio clip tepat di bawah track video supaya waveform boleh dilihat dan dilaras.
- Double-click video clip di timeline untuk extract/separate audio ke track audio di bawah video; jika audio sudah wujud di track lain, ia dipindahkan ke bawah video.
- Preview player menggunakan GStreamer `playbin`/`playbin3`, GTK video sink, dan audio sink sistem (`autoaudiosink`/PipeWire/PulseAudio/ALSA fallback) supaya audio preview keluar.
- Preview memaksa software decoder dan `queue ! videoconvert ! videoscale ! gtksink` untuk elak `stream link failed` daripada hardware decoder GPU/CUDA/VAAPI yang tidak serasi dengan GTK sink.
- Video timeline preview menggunakan proxy/cache kecil seperti konsep FCP. Cache dibuat di `~/.cache/tune-videoeditor/proxies` sebagai MP4 H.264 960px/yuv420p + AAC audio menggunakan `ffmpeg`, kemudian viewer memainkan cache itu.
- Thumbnail timeline dibuat sebagai JPEG kecil di `~/.cache/tune-videoeditor/timeline-thumbnails` menggunakan `ffmpeg`.
- Waveform audio timeline dibuat sebagai PNG kecil di `~/.cache/tune-videoeditor/audio-waveforms` menggunakan `ffmpeg`.
- GStreamer Discoverer digunakan sebagai fallback/diagnostik untuk fail tanpa extension jelas; format video biasa terus diberi kepada player.
- Timeline edit asas melalui mouse: click/scrub playhead, drag clip untuk move, drag tepi clip untuk trim start/end.
- Timeline menyokong Add Video Timeline, Add Audio Timeline, Remove Timeline, Move Timeline Up/Down, dan Move Clip to Timeline Above/Below. Track paling atas menjadi layer visual utama untuk viewer apabila video/gambar/text bertindih pada playhead.
- Susunan timeline/layer boleh diubah dengan mouse: drag nama track di kolum kiri timeline ke atas atau ke bawah untuk reorder layer.
- Klip video/audio/text/gambar boleh dipindahkan merentas timeline dengan mouse: drag klip ke atas/bawah ke track serasi. Audio hanya masuk timeline audio; video, text, subtitle dan gambar masuk timeline video/overlay.
- Right-click pada timeline kini buka context menu. Atas clip: Open in Viewer, Move Clip to Timeline Above/Below, Blade, Blade All, Trim Start/End, Join Clips, Copy/Paste Attributes, Duplicate, Replace with Gap, Delete/Ripple Delete, Detach/Expand/Collapse Audio, Marker/Chapter, Keyframe, Retime dan kawalan timeline. Atas ruang kosong: Import Media, Append, Add Title/Subtitle Draft, Add/Remove/Move Timeline, Marker/Chapter, Blade All, Zoom to Fit, Snapping dan Skimming.
- Clip kini menyimpan transform produksi dalam `.fcpxml`: position, scale, rotation, crop, opacity, speed, reverse, audio fade, roles/subroles, dan keyframe transform.
- Edit/Tools menu kini ada operasi transform, nudge position, rotate, opacity, crop, reset transform, add keyframe, half/double speed, reverse, audio fade, color correction, LUT, chroma key, mask, noise reduction, multicam metadata, dan auto subtitle draft.
- Timeline memaparkan indikator subtitle, speed/reverse, audio fade, dan keyframe marker pada clip.
- Modul `core` untuk project, timeline, track, clip, frame time, dan simpan/buka `.fcpxml`.
- Modul timeline profesional baharu:
  - `core::TimelineModel` menjadi akses model utama untuk clip, storyline, connected clip, transition metadata, marker validation dan dirty timeline range foundation.
  - `core::PrimaryStoryline`, `core::MagneticTimelineEngine`, `core::ConnectedClipManager`, dan `core::TrimEngine` menyediakan append/insert/connect/ripple delete/replace gap/duplicate/blade/ripple trim/roll/slip/slide asas secara non-destructive.
  - `editor::TimelineController` dan `editor::CommandManager` menjalankan operasi utama melalui Command Pattern dengan undo/redo snapshot.
  - `editor::TimelineView` membina scene item visible untuk custom painting dan hit-test tanpa mencipta widget berat bagi setiap clip.
  - Metadata clip kini menyimpan media asset id, source in/out, enabled state, volume, pan, audio/video role, storyline id, parent clip id, connection point, offline state, color correction dan speed segment dalam `.fcpxml` sebagai `com.tune.*`.
- Modul `editor` untuk command registry, FCP-compatible shortcuts, dan editing session.
- Modul `effects` untuk catalog video effects, audio effects, transitions, titles, subtitle, retiming, multicam metadata, dan generators.
- Modul `media` untuk pengenalan awal jenis media berdasarkan extension.
- Modul `render` untuk render plan CPU/GPU placeholder dengan hardware decode fallback.
- Modul `export` untuk preset produksi awal MP4, MOV, MKV, WebM dengan H.264, H.265, AV1, ProRes, dan DNxHR metadata.
- Smoke test melalui CTest.
- Preset shortcut gaya FCP di `presets/shortcuts/fcp-compatible.json`.
- Preset export produksi di `presets/export/production.json`.
- Laporan dependency semasa configure di `build/dependency-report.txt`.
- Skrip semakan dependency di `scripts/check-deps.sh`.
- Nota kajian source Kdenlive/Shotcut di `docs/source-study.md`.

Ini belum lagi renderer FFmpeg/Vulkan/MLT final, auto subtitle AI sebenar, atau multicam switching penuh. GUI sudah 100% desktop dan fungsi asas timeline sudah disambungkan kepada model project.

Timeline architecture status:
- Siap foundation: TimelineModel, Primary Storyline, Magnetic insert, connected clip anchor/follow, ripple delete, gap replacement, blade, ripple trim, roll/slip/slide edit, selection model, hit-test scene model, command undo/redo, FCPXML metadata persistence, validation, dan tests.
- Integration separa: GTK timeline lama masih melukis secara langsung tetapi boleh dipindahkan ke `editor::TimelineView`; operasi utama `EditingSession` kini melalui `TimelineController`, sementara beberapa inspector/effect transform handler lama masih mutate clip terus.
- Backend belum lengkap: real background render invalidation range, job cancellation, multicam angle viewer/editor, audition UI, compound nested timeline editor, audio channel engine, AI subtitle, dan production renderer masih memerlukan backend lanjut.

## Build

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

## Run GUI

```bash
./build/tune-editor
```

Run tanpa argumen akan buka aplikasi desktop dengan:

- New Project
- New Project Properties dengan pilihan folder simpanan
- Open Project
- Import Media
- Add Media terus ke Timeline
- Export
- Media browser
- GStreamer preview viewer
- Inspector
- Timeline multi-track
- Drag video/audio/image/subtitle dari file manager ke Media browser
- Klik kanan dalam Media browser untuk import media, add selected media ke timeline, preview, remove dari library, reveal folder, copy path, atau clear preview cache
- Drag garis gain pada audio clip untuk laras volume dalam dB; nilai ini disimpan ke `.fcpxml`
- Double-click video clip untuk asingkan audio ke track bawah video
- Add Media melalui dialog untuk import dan terus letak ke Timeline
- Add selected media to timeline
- Drag media dari Media browser ke Timeline
- Drag video/audio/image/subtitle terus dari file manager ke Timeline
- Select clip from timeline
- Preview dari timeline playhead dengan Play/Space
- Scrub timeline dengan click/drag pada ruler atau ruang kosong; Viewer ikut frame playhead
- Scroll mouse/trackpad atas Timeline untuk zoom in/out sekitar posisi cursor
- `Shift+scroll` atas Timeline untuk horizontal scrolling dan `Ctrl+scroll` untuk vertical track scrolling
- `Shift+drag` atas Timeline untuk range selection
- Double-click baris Timeline Index untuk lompat playhead ke clip/marker/chapter
- Drag badan clip untuk move
- Drag tepi kiri/kanan clip untuk trim start/end
- Blade/delete selected clip
- Replace with Gap untuk ganti klip dengan gap clip tanpa mengubah durasi timeline
- Ripple delete, duplicate, move left/right
- Trim start/end lebih pendek atau panjang
- Scale clip kecil/besar dan simpan dalam `.fcpxml`
- Transform clip: position nudge, scale, rotate, crop, opacity, reset transform, dan add transform keyframe
- Retime clip: half speed, double speed, reverse, serta metadata speed disimpan dalam `.fcpxml`
- Audio fade in/out dan noise reduction metadata
- Apply color correction, LUT, chroma key, mask, multicam metadata, dan subtitle/title effect dari menu/toolbar
- Auto Subtitle Draft untuk tambah caption layer placeholder; transkripsi AI sebenar belum disambung
- Apply effect by double-clicking the effect list
- Add text title
- Save/open project `.fcpxml`
- GPL license dialog
- Font Awesome Free SVG icons, CC BY 4.0 attribution di `NOTICE.md`

Shortcut edit utama:

- `Ctrl+B`: blade selected clip
- `Ctrl+D`: duplicate selected clip
- `Ctrl+K`: add transform keyframe
- `Ctrl+R`: toggle reverse
- `Ctrl+,` / `Ctrl+.`: half speed / double speed
- `Shift+Z`: zoom timeline to fit
- `Alt+Left` / `Alt+Right`: move selected clip
- `[` / `{`: trim start later/earlier
- `]` / `}`: trim end shorter/longer
- `-` / `+`: scale selected clip smaller/larger
- `Delete`: delete selected clip
- `Shift+Delete`: ripple delete selected clip

## Semak Dependency Produksi

```bash
scripts/check-deps.sh
```

Pada mesin semasa, GUI build lulus dengan GTK/GStreamer. Beberapa dependency produksi belum tersedia, termasuk FFmpeg development libraries, MLT development libraries, libplacebo, PipeWire, OpenColorIO, OpenImageIO, OpenEXR, dan libebur128.

Untuk paksa CMake gagal jika dependency media utama tiada:

```bash
cmake -S . -B build -G Ninja -DTUNE_REQUIRE_PRO_DEPS=ON
```

## Langkah Pembangunan Seterusnya

1. Tambah MLT/FFmpeg media probe dan decode adapter.
2. Sambung export sebenar melalui MLT/FFmpeg dan hardware encoder.
3. Tambah Vulkan/libplacebo preview compositor untuk effect GPU.
4. Tambah audio mixer asas dan waveform generation.
5. Tambah undo/redo command stack penuh untuk semua operasi timeline.
