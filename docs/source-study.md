# Source Study: Kdenlive And Shotcut

This project uses Kdenlive and Shotcut only as architectural references. Code in this repository is original and does not copy implementation from those GPL projects.

## Kdenlive Patterns Observed

- Backend timeline model is the main gate for edits. The GUI asks the timeline to perform operations, and the model validates whether the edit is legal.
- Timeline data is identity based. Tracks, clips, compositions, markers, and effects have stable IDs instead of relying only on UI row order.
- Undo/redo is designed around atomic edit operations that can be composed into larger operations.
- Effects are stored as an effect stack attached to a clip, track, or service. Effects expose parameters, keyframes, enabled state, and XML serialization.
- Built-in effects such as transform, audio/video fades, and compositing are treated as normal stack items where possible.
- The application is split into media bin, monitor/viewer, timeline model/view, effect stack, transitions, jobs, render presets, and background workers.

## Shotcut Patterns Observed

- MLT producer/playlist/multitrack objects sit behind higher-level Qt models, controllers, docks, and commands.
- Timeline commands are explicit undoable operations: append, insert, overwrite, lift, remove, group, ungroup, trim, fade, and move.
- Actions are centrally registered, grouped, assigned default shortcuts, and later customizable by user settings.
- Filters, keyers, profiles, layout actions, playlist, timeline, and export are separated into controllers/models instead of being embedded directly in the main window.

## Direction For Tune Video Editor

- Keep an original C++ core model independent from GTK/Qt/MLT so it remains testable.
- Add a central `CommandRegistry` with FCP-compatible shortcut defaults.
- Add an `EffectCatalog` containing built-in effects, transitions, titles, and generators. Later this can load OpenFX/frei0r/MLT metadata.
- Add an `EditingSession` as the safe API used by GUI actions. GUI should not mutate clips/tracks directly.
- Keep operations frame-accurate and ID-based.
- Prepare effect IDs and parameter names now so FFmpeg/Vulkan/libplacebo render adapters can map them later.
