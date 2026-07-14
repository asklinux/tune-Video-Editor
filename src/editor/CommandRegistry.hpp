#pragma once

#include <optional>
#include <string>
#include <vector>

namespace tune::editor {

struct EditorCommand {
  std::string id;
  std::string label;
  std::string group;
  std::string description;
  std::vector<std::string> shortcuts;
};

class CommandRegistry {
public:
  CommandRegistry();

  void add(EditorCommand command);
  [[nodiscard]] const std::vector<EditorCommand> &commands() const;
  [[nodiscard]] const EditorCommand *findById(const std::string &id) const;
  [[nodiscard]] const EditorCommand *findByShortcut(const std::string &shortcut) const;
  [[nodiscard]] std::vector<std::string> conflicts() const;

private:
  std::vector<EditorCommand> commands_;
};

[[nodiscard]] std::vector<EditorCommand> defaultFcpCompatibleCommands();

} // namespace tune::editor
