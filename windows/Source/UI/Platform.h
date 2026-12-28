// What Windows does for the app that the Mac's NSOpenPanel, NSSavePanel and NSWorkspace did: the system's file
// dialogs (IFileOpenDialog, IFileSaveDialog), showing a file in Explorer and opening a folder.
#pragma once
#include "Base/Base.h"

namespace mt::Platform {

struct FileKind { std::string name, patterns; };   // e.g. { "Video", "*.mp4;*.mov" }

/// A folder chosen by the user, or empty when cancelled.
std::optional<Path> chooseFolder (const std::string& title, const Path& start = {});
/// Files chosen by the user (one unless `many`), or none when cancelled.
std::vector<Path> chooseFiles (const std::string& title, const std::vector<FileKind>& kinds, bool many = false, const Path& start = {});
/// A place to save under, with the name the user typed, or empty when cancelled.
std::optional<Path> chooseSave (const std::string& title, const std::string& name, const Path& start = {}, const std::vector<FileKind>& kinds = {});

/// Opens Explorer with the file or folder selected.
void showInExplorer (const Path&);
/// Moves a file or folder to the Recycle Bin, never deleting it outright, with no dialog. False if it could not.
bool recycle (const Path&);
/// Opens a folder (or a file with its own app).
void openPath (const Path&);

/// A small modal box owned by the main window (the Mac's NSAlert with a text field): a title, a line of help, the
/// text to start from, Set and Cancel. The typed text, or nothing when cancelled.
std::optional<std::string> askText (const std::string& title, const std::string& info, const std::string& value, const std::string& setLabel = "Set");
/// A question with Yes and No, owned by the main window.
bool askYesNo (const std::string& title, const std::string& text);
/// Save / Don't Save / Cancel, as Windows apps ask before leaving a document (Save is the default button).
enum class SaveChoice { save, dontSave, cancel };
SaveChoice askSave (const std::string& title, const std::string& text);

/// The video and audio files the app takes (FoleyApp.swift videoTypes, audioTypes).
const std::vector<FileKind>& videoKinds();
const std::vector<FileKind>& audioKinds();

} // namespace mt::Platform
