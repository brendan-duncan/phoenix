#pragma once

#include <string>
#include <vector>

namespace fla {

/// Numbers written for people to read: what Number Counter and chart labels
/// show. The same in every locale, so a movie comes out alike on any machine.
/// Free of Qt.
namespace numbers {

/// The styles, as settings name them: "Plain" (1234.5), "Thousands"
/// (1,234.5), "Short" (1.2K, 3.4M) and "Time" (seconds as 1:05 or 1:02:05).
const std::vector<std::string>& styles();

/// \a value in \a style with \a places decimals (0 to 6). \a pad gives a
/// plain or grouped number below ten a leading zero. A value that is not
/// finite is empty text.
std::string format(double value, const std::string& style, int places, bool pad = false);

/// \a text as a number, as a spreadsheet cell writes one: thousands commas,
/// a currency sign before it and a percent sign after it are read past, and
/// brackets make it negative. False when it is not a number.
bool parse(const std::string& text, double& value);

} // namespace numbers

} // namespace fla
