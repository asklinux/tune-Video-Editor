#pragma once

#include "core/Project.hpp"

#include <memory>
#include <string>
#include <vector>

namespace tune::editor {

class TimelineCommand {
public:
  virtual ~TimelineCommand() = default;

  [[nodiscard]] virtual const std::string &name() const = 0;
  [[nodiscard]] virtual bool validate(const tune::core::Project &project) const = 0;
  virtual bool execute(tune::core::Project &project) = 0;
  virtual bool undo(tune::core::Project &project) = 0;
  virtual bool redo(tune::core::Project &project) = 0;
};

class ProjectSnapshotCommand final : public TimelineCommand {
public:
  ProjectSnapshotCommand(std::string commandName,
                         tune::core::Project before,
                         tune::core::Project after);

  [[nodiscard]] const std::string &name() const override;
  [[nodiscard]] bool validate(const tune::core::Project &project) const override;
  bool execute(tune::core::Project &project) override;
  bool undo(tune::core::Project &project) override;
  bool redo(tune::core::Project &project) override;

private:
  std::string name_;
  tune::core::Project before_;
  tune::core::Project after_;
};

class CommandManager {
public:
  bool execute(tune::core::Project &project, std::unique_ptr<TimelineCommand> command);
  bool undo(tune::core::Project &project);
  bool redo(tune::core::Project &project);
  void clear();

  [[nodiscard]] bool canUndo() const;
  [[nodiscard]] bool canRedo() const;
  [[nodiscard]] std::vector<std::string> undoNames() const;
  [[nodiscard]] std::vector<std::string> redoNames() const;

private:
  std::vector<std::unique_ptr<TimelineCommand>> undoStack_;
  std::vector<std::unique_ptr<TimelineCommand>> redoStack_;
};

} // namespace tune::editor
