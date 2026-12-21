#pragma once

#include "behaviors.h"
#include "motion_object.h"

#include <algorithm>
#include <cmath>

namespace fla::behaviors {

enum class KeyEdit { Ease, Linear, Reverse, Shift, Stagger, Stretch };

// Edit a numeric channel in isolation. Keep handles relative to their key,
// and reject a retime that would silently discard keys.
inline bool editKeys(Applied& item, const std::string& name, KeyEdit edit, double amount, int index)
{
    auto keys = item.curve(name);
    if (keys.empty() || keys.size() != item.keys(name).size())
        return false;
    const double first = keys.front().time, last = keys.back().time;
    if (edit == KeyEdit::Reverse)
        std::reverse(keys.begin(), keys.end());
    for (size_t i = 0; i < keys.size(); ++i)
    {
        auto& key = keys[i];
        switch (edit)
        {
        case KeyEdit::Ease:
        case KeyEdit::Linear:
        {
            const double fraction = edit == KeyEdit::Ease ? std::clamp(amount / 100, 0.0, 0.5) : 0;
            key.previousTime = i ? (keys[i-1].time - key.time) * fraction : 0;
            key.nextTime = i+1 < keys.size() ? (keys[i+1].time - key.time) * fraction : 0;
            key.nextValue = key.previousValue = key.value;
            break;
        }
        case KeyEdit::Reverse:
            key.time = last + first - key.time;
            std::swap(key.previousValue, key.nextValue);
            std::swap(key.previousTime, key.nextTime);
            key.previousTime *= -1;
            key.nextTime *= -1;
            break;
        case KeyEdit::Shift:
        case KeyEdit::Stagger:
            key.time += std::round(amount) * (edit == KeyEdit::Stagger ? index : 1);
            break;
        case KeyEdit::Stretch:
            key.time = first + std::round((key.time - first) * amount / 100);
            key.previousTime *= amount / 100;
            key.nextTime *= amount / 100;
            break;
        }
        if (!std::isfinite(key.time) || key.time < 0 || key.time > 2147483647 || (i && keys[i-1].time >= key.time))
            return false;
    }
    item.setCurve(name, keys);
    return true;
}

} // namespace fla::behaviors
