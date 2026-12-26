#pragma once

#include <string>

namespace fla {

/// Files that replace others only once they are whole. Paths are UTF-8. Free
/// of Qt.

/// One name for one file: \a path in full, its links followed, as a
/// ByteLocation holds it.
std::string samePath(const std::string& path);

/// Sees that a file just written and closed is on the disk and not only in
/// the system's memory, so a crash cannot leave its name with nothing in it.
/// False when it could not be written out.
bool commitFile(const std::string& path);

/// Moves \a from over \a to in one step: \a to is the old file or the new
/// one, never part of either. False with \a error in words when it cannot,
/// and \a from is then removed.
bool replaceFile(const std::string& from, const std::string& to, std::string& error);

} // namespace fla
