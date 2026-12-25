#pragma once

#include "behaviors.h"

#include <cstddef>
#include <set>
#include <string>
#include <vector>

namespace fla::behaviors {

/// Named groups in a stack of behaviors. A behavior carries its group's name
/// in "@group"; neighbors with the same name are listed under one heading,
/// which folds and moves as a unit. Free of Qt; the Behaviors panel lists
/// and moves by these.

/// One line of the list: a behavior, or the heading over a group's.
struct GroupRow
{
    /// The first behavior it stands for, and how many (1 but for a heading).
    size_t first = 0;
    size_t count = 1;
    /// The group a heading names, or the one the behavior is in.
    std::string group;
    bool heading = false;
    /// A heading with its behaviors hidden.
    bool folded = false;

    bool covers(size_t index) const { return index >= first && index < first + count; }
};

std::string groupOf(const Applied& applied);

/// The list's lines, the groups named in \a folded showing only a heading.
std::vector<GroupRow> groupRows(const std::vector<Applied>& list, const std::set<std::string>& folded);

/// Where something dropped goes: before the behavior \a before, in \a group.
struct GroupPlace
{
    size_t before = 0;
    std::string group;
};

/// Dropped at the top or bottom edge of line \a row; past the last line for
/// a row out of range, at the end and in no group.
GroupPlace placeAt(const std::vector<GroupRow>& rows, int row, bool below);

/// Moves the \a moved line's behaviors to \a to. A behavior takes on the
/// group it lands in (and whether it is muted) or leaves its own. A group
/// keeps its name and never lands inside another. Returns where the first
/// one went.
size_t moveTo(std::vector<Applied>& list, const GroupRow& moved, GroupPlace to);

/// Moves the \a moved line up (\a by -1) or down (1): past a whole group, or
/// out of its own from the group's edge. Returns where the first one went.
size_t step(std::vector<Applied>& list, const GroupRow& moved, int by);

} // namespace fla::behaviors
