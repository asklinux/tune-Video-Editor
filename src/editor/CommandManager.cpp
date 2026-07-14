#include "editor/CommandManager.hpp"

#include <utility>

namespace tune::editor {

ProjectSnapshotCommand::ProjectSnapshotCommand(std::string commandName,
                                               tune::core::Project before,
                                               tune::core::Project after)
    : name_(std::move(commandName)), before_(std::move(before)), after_(std::move(after)) {}

const std::string &ProjectSnapshotCommand::name() const {
  return name_;
}

bool ProjectSnapshotCommand::validate(const tune::core::Project &) const {
  return true;
}

bool ProjectSnapshotCommand::execute(tune::core::Project &project) {
  project = after_;
  return true;
}

bool ProjectSnapshotCommand::undo(tune::core::Project &project) {
  project = before_;
  return true;
}

bool ProjectSnapshotCommand::redo(tune::core::Project &project) {
  project = after_;
  return true;
}

bool CommandManager::execute(tune::core::Project &project, std::unique_ptr<TimelineCommand> command) {
  if (command == nullptr || !command->validate(project) || !command->execute(project)) {
    return false;
  }
  undoStack_.push_back(std::move(command));
  redoStack_.clear();
  return true;
}

bool CommandManager::undo(tune::core::Project &project) {
  if (undoStack_.empty()) {
    return false;
  }
  auto command = std::move(undoStack_.back());
  undoStack_.pop_back();
  if (!command->undo(project)) {
    undoStack_.push_back(std::move(command));
    return false;
  }
  redoStack_.push_back(std::move(command));
  return true;
}

bool CommandManager::redo(tune::core::Project &project) {
  if (redoStack_.empty()) {
    return false;
  }
  auto command = std::move(redoStack_.back());
  redoStack_.pop_back();
  if (!command->redo(project)) {
    redoStack_.push_back(std::move(command));
    return false;
  }
  undoStack_.push_back(std::move(command));
  return true;
}

void CommandManager::clear() {
  undoStack_.clear();
  redoStack_.clear();
}

bool CommandManager::canUndo() const {
  return !undoStack_.empty();
}

bool CommandManager::canRedo() const {
  return !redoStack_.empty();
}

std::vector<std::string> CommandManager::undoNames() const {
  std::vector<std::string> names;
  names.reserve(undoStack_.size());
  for (const auto &command : undoStack_) {
    names.push_back(command->name());
  }
  return names;
}

std::vector<std::string> CommandManager::redoNames() const {
  std::vector<std::string> names;
  names.reserve(redoStack_.size());
  for (const auto &command : redoStack_) {
    names.push_back(command->name());
  }
  return names;
}

} // namespace tune::editor
