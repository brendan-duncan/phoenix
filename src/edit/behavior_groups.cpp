#include "behavior_groups.h"

#include <algorithm>

namespace fla::behaviors {
namespace {

const char* const kGroup = "@group";
const char* const kMute = "@mute";

/// The run of behaviors around \a index that share its group.
GroupRow runAt(const std::vector<Applied>& list, size_t index)
{
    GroupRow run;
    run.first = index;
    run.group = groupOf(list[index]);
    if (run.group.empty())
        return run;
    run.heading = true;
    while (run.first > 0 && groupOf(list[run.first - 1]) == run.group)
        --run.first;
    size_t end = index + 1;
    while (end < list.size() && groupOf(list[end]) == run.group)
        ++end;
    run.count = end - run.first;
    return run;
}

} // namespace

std::string groupOf(const Applied& applied)
{
    return applied.valueAt(kGroup, 0, "");
}

std::vector<GroupRow> groupRows(const std::vector<Applied>& list, const std::set<std::string>& folded)
{
    std::vector<GroupRow> rows;
    for (size_t i = 0; i < list.size();)
    {
        GroupRow run = runAt(list, i);
        run.folded = run.heading && folded.count(run.group) > 0;
        if (run.heading)
            rows.push_back(run);
        if (!run.folded)
            for (size_t each = 0; each < run.count; ++each)
                rows.push_back({i + each, 1, run.group, false, false});
        i += run.count;
    }
    return rows;
}

GroupPlace placeAt(const std::vector<GroupRow>& rows, int row, bool below)
{
    if (rows.empty())
        return {};
    if (row < 0 || row >= static_cast<int>(rows.size()))
        return {rows.back().first + rows.back().count, {}};
    const GroupRow& at = rows[static_cast<size_t>(row)];
    if (!at.heading)
        return {at.first + (below ? 1 : 0), at.group};
    // Under an open heading is the group's first place.
    if (below && !at.folded)
        return {at.first, at.group};
    return {at.first + (below ? at.count : 0), {}};
}

size_t moveTo(std::vector<Applied>& list, const GroupRow& moved, GroupPlace to)
{
    const size_t end = moved.first + moved.count;
    if (moved.count == 0 || end > list.size())
        return moved.first;
    to.before = std::min(to.before, list.size());
    if (moved.heading && !to.group.empty())
    {
        // Beside the group it was dropped on, whichever end is nearer.
        const size_t inside = to.before < list.size() && groupOf(list[to.before]) == to.group ? to.before
            : to.before > 0                                                                  ? to.before - 1
                                                                                             : 0;
        const GroupRow run = runAt(list, inside);
        to.before = (to.before - run.first) * 2 < run.count ? run.first : run.first + run.count;
    }
    if (!moved.heading)
    {
        auto& params = list[moved.first].params;
        if (to.group.empty())
            params.erase(kGroup);
        else if (groupOf(list[moved.first]) != to.group)
        {
            // A group shares one mute switch, and a solo when all of it is.
            bool any = false;
            bool solo = true;
            for (const Applied& other : list)
                if (groupOf(other) == to.group)
                {
                    if (!any)
                        params[kMute] = other.number(kMute, 0) != 0 ? "1" : "0";
                    any = true;
                    solo = solo && other.number("@solo", 0) != 0;
                }
            if (any)
                setSolo(list[moved.first], solo);
            params[kGroup] = to.group;
        }
    }
    if (to.before >= moved.first && to.before <= end)
        return moved.first;
    const auto at = [&list](size_t index) { return list.begin() + static_cast<std::ptrdiff_t>(index); };
    if (to.before < moved.first)
    {
        std::rotate(at(to.before), at(moved.first), at(end));
        return to.before;
    }
    std::rotate(at(moved.first), at(end), at(to.before));
    return to.before - moved.count;
}

size_t step(std::vector<Applied>& list, const GroupRow& moved, int by)
{
    const size_t end = moved.first + moved.count;
    if (by == 0 || moved.count == 0 || end > list.size())
        return moved.first;
    if (!moved.heading)
    {
        const GroupRow own = runAt(list, moved.first);
        if (own.heading)
        {
            const bool edge = by < 0 ? moved.first == own.first : end == own.first + own.count;
            if (edge)
                return moveTo(list, moved, {moved.first, {}});
            return moveTo(list, moved, {by < 0 ? moved.first - 1 : end + 1, own.group});
        }
    }
    if (by < 0 ? moved.first == 0 : end == list.size())
        return moved.first;
    const GroupRow next = runAt(list, by < 0 ? moved.first - 1 : end);
    return moveTo(list, moved, {by < 0 ? next.first : next.first + next.count, {}});
}

} // namespace fla::behaviors
