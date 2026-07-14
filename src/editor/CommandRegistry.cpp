#include "editor/CommandRegistry.hpp"

#include <algorithm>
#include <map>

namespace tune::editor {

CommandRegistry::CommandRegistry() {
  for (auto command : defaultFcpCompatibleCommands()) {
    add(std::move(command));
  }
}

void CommandRegistry::add(EditorCommand command) {
  commands_.push_back(std::move(command));
}

const std::vector<EditorCommand> &CommandRegistry::commands() const {
  return commands_;
}

const EditorCommand *CommandRegistry::findById(const std::string &id) const {
  const auto it = std::find_if(commands_.begin(), commands_.end(), [&](const EditorCommand &command) {
    return command.id == id;
  });
  return it == commands_.end() ? nullptr : &(*it);
}

const EditorCommand *CommandRegistry::findByShortcut(const std::string &shortcut) const {
  for (const auto &command : commands_) {
    if (std::find(command.shortcuts.begin(), command.shortcuts.end(), shortcut) != command.shortcuts.end()) {
      return &command;
    }
  }
  return nullptr;
}

std::vector<std::string> CommandRegistry::conflicts() const {
  std::map<std::string, std::vector<std::string>> owners;
  for (const auto &command : commands_) {
    for (const auto &shortcut : command.shortcuts) {
      owners[shortcut].push_back(command.id);
    }
  }

  std::vector<std::string> result;
  for (const auto &[shortcut, ids] : owners) {
    if (ids.size() > 1) {
      result.push_back(shortcut);
    }
  }
  return result;
}

std::vector<EditorCommand> defaultFcpCompatibleCommands() {
  return {
      {"file.new", "New Project", "File", "Create a new editing project", {"Ctrl+N"}},
      {"file.open", "Open Project", "File", "Open an existing project", {"Ctrl+O"}},
      {"file.import", "Import Media", "File", "Import media into the library", {"Ctrl+I"}},
      {"file.export", "Export", "File", "Open the export panel", {"Ctrl+E"}},
      {"edit.undo", "Undo", "Edit", "Undo the last edit", {"Ctrl+Z"}},
      {"edit.redo", "Redo", "Edit", "Redo the last undone edit", {"Ctrl+Shift+Z"}},
      {"edit.cut", "Cut", "Edit", "Cut selection", {"Ctrl+X"}},
      {"edit.copy", "Copy", "Edit", "Copy selection", {"Ctrl+C"}},
      {"edit.paste", "Paste", "Edit", "Paste selection", {"Ctrl+V"}},
      {"tool.select", "Select Tool", "Tools", "Select and move clips", {"A"}},
      {"tool.blade", "Blade Tool", "Tools", "Cut clips at the playhead", {"B"}},
      {"tool.trim", "Trim Tool", "Tools", "Ripple, roll, slip, and slide trims", {"T"}},
      {"tool.zoom", "Zoom Tool", "Tools", "Zoom the timeline", {"Z"}},
      {"tool.hand", "Hand Tool", "Tools", "Pan timeline/viewer", {"H"}},
      {"tool.position", "Position Tool", "Tools", "Override magnetic placement", {"P"}},
      {"play.toggle", "Play/Pause", "Playback", "Toggle playback", {"Space"}},
      {"play.reverse", "Reverse Playback", "Playback", "Play backward", {"J"}},
      {"play.stop", "Stop", "Playback", "Stop playback", {"K"}},
      {"play.forward", "Forward Playback", "Playback", "Play forward", {"L"}},
      {"mark.in", "Set In Point", "Marks", "Set range start", {"I"}},
      {"mark.out", "Set Out Point", "Marks", "Set range end", {"O"}},
      {"timeline.blade", "Blade At Playhead", "Timeline", "Split selected clips at playhead", {"Ctrl+B"}},
      {"timeline.fit", "Fit Timeline", "Timeline", "Fit timeline to visible range", {"Shift+Z"}},
      {"timeline.zoom_in", "Zoom Timeline In", "Timeline", "Increase timeline zoom", {"Ctrl+Plus"}},
      {"timeline.zoom_out", "Zoom Timeline Out", "Timeline", "Decrease timeline zoom", {"Ctrl+Minus"}},
      {"marker.add", "Add Marker", "Timeline", "Add marker at playhead", {"M"}},
  };
}

} // namespace tune::editor
