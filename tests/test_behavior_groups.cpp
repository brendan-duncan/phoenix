#include "test_util.h"

#include "../src/edit/behavior_groups.h"

using namespace fla::behaviors;

namespace {

/// "a b:G c:G d": behaviors by type, each with its group.
std::vector<Applied> stack(const std::vector<std::pair<std::string, std::string>>& entries)
{
    std::vector<Applied> list;
    for (const auto& [type, group] : entries)
    {
        Applied applied;
        applied.type = type;
        if (!group.empty())
            applied.params["@group"] = group;
        list.push_back(applied);
    }
    return list;
}

std::string text(const std::vector<Applied>& list)
{
    std::string out;
    for (const Applied& each : list)
        out += (out.empty() ? "" : " ") + each.type + (groupOf(each).empty() ? "" : ":" + groupOf(each));
    return out;
}

} // namespace

TEST(behavior_groups_list_under_headings_and_fold)
{
    const std::vector<Applied> list = stack({{"a", ""}, {"b", "G"}, {"c", "G"}, {"d", ""}, {"e", "G"}});
    std::vector<GroupRow> rows = groupRows(list, {});
    CHECK(rows.size() == 7);
    CHECK(!rows[0].heading && rows[1].heading && rows[1].first == 1 && rows[1].count == 2 && !rows[1].folded);
    CHECK(rows[2].first == 1 && rows[2].group == "G" && rows[4].first == 3 && rows[4].group.empty());
    // The same name further down is a heading of its own.
    CHECK(rows[5].heading && rows[5].first == 4 && rows[5].count == 1);
    rows = groupRows(list, {"G"});
    CHECK(rows.size() == 4 && rows[1].folded && rows[2].first == 3 && rows[3].folded);
    CHECK(groupRows({}, {}).empty());
}

TEST(behavior_groups_drop_into_out_of_and_beside_groups)
{
    const std::vector<Applied> start = stack({{"a", ""}, {"b", "G"}, {"c", "G"}, {"d", ""}, {"e", "H"}, {"f", "H"}});
    const std::vector<GroupRow> rows = groupRows(start, {});
    // a, G, b, c, d, H, e, f
    CHECK(rows.size() == 8);
    const auto drop = [&](int from, int onto, bool below) {
        std::vector<Applied> list = start;
        moveTo(list, rows[static_cast<size_t>(from)], placeAt(rows, onto, below));
        return text(list);
    };
    CHECK(drop(0, 3, false) == "b:G a:G c:G d e:H f:H"); // between two of a group: joins it
    CHECK(drop(0, 1, true) == "a:G b:G c:G d e:H f:H");  // under its heading: its first
    CHECK(drop(2, 0, false) == "b a c:G d e:H f:H");     // out of it
    CHECK(drop(2, -1, false) == "a c:G d e:H f:H b");    // past the end
    CHECK(drop(3, 4, false) == "a b:G c d e:H f:H");     // just out, where it is
    CHECK(drop(2, 7, false) == "a c:G d e:H b:H f:H");   // from one to another
    CHECK(drop(1, 0, false) == "b:G c:G a d e:H f:H");   // a group moves as one
    CHECK(drop(1, -1, false) == "a d e:H f:H b:G c:G");
    CHECK(drop(1, 6, false) == "a d b:G c:G e:H f:H"); // never inside another
    CHECK(drop(1, 7, true) == "a d e:H f:H b:G c:G");
    CHECK(drop(5, 3, false) == "a b:G c:G e:H f:H d" || drop(5, 3, false) == "a e:H f:H b:G c:G d");
    CHECK(drop(1, 2, true) == text(start)); // onto itself
    // Dropped above a folded group, or below it, stays out of it.
    const std::vector<GroupRow> folded = groupRows(start, {"G"});
    std::vector<Applied> list = start;
    CHECK(moveTo(list, folded[0], placeAt(folded, 1, true)) == 2);
    CHECK(text(list) == "b:G c:G a d e:H f:H");
}

TEST(behavior_groups_step_past_whole_groups)
{
    std::vector<Applied> list = stack({{"a", ""}, {"b", "G"}, {"c", "G"}, {"d", ""}});
    size_t at = step(list, groupRows(list, {})[0], 1);
    CHECK(at == 2 && text(list) == "b:G c:G a d");
    at = step(list, {at, 1, "", false, false}, -1);
    CHECK(at == 0 && text(list) == "a b:G c:G d");
    CHECK(step(list, groupRows(list, {})[0], -1) == 0 && text(list) == "a b:G c:G d");
    // A heading moves its group.
    at = step(list, groupRows(list, {})[1], 1);
    CHECK(at == 2 && text(list) == "a d b:G c:G");
    CHECK(step(list, groupRows(list, {})[2], 1) == 2 && text(list) == "a d b:G c:G");
    // Inside a group, then out at its edge.
    at = step(list, {3, 1, "G", false, false}, -1);
    CHECK(at == 2 && text(list) == "a d c:G b:G");
    at = step(list, {2, 1, "G", false, false}, -1);
    CHECK(at == 2 && text(list) == "a d c b:G");
}

TEST(behavior_groups_share_their_mute_switch_with_what_joins)
{
    std::vector<Applied> list = stack({{"a", ""}, {"b", "G"}});
    list[1].params["@mute"] = "1";
    moveTo(list, groupRows(list, {})[0], {2, "G"});
    CHECK(text(list) == "b:G a:G" && list[1].number("@mute", 0) == 1);
}
