#include "number_format.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace fla::numbers {

namespace {

std::string fixed(double value, int places)
{
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::fixed << std::setprecision(places) << value;
    return text.str();
}

/// Whether \a digits, as written, is all zeros: a small negative number
/// rounded away has no sign.
bool zero(const std::string& digits)
{
    return digits.find_first_of("123456789") == std::string::npos;
}

std::string grouped(std::string digits)
{
    const size_t point = digits.find('.');
    for (size_t at = point == std::string::npos ? digits.size() : point; at > 3; at -= 3)
        digits.insert(at - 3, 1, ',');
    return digits;
}

} // namespace

const std::vector<std::string>& styles()
{
    static const std::vector<std::string> list = {"Plain", "Thousands", "Short", "Time"};
    return list;
}

std::string format(double value, const std::string& style, int places, bool pad)
{
    if (!std::isfinite(value))
        return std::string();
    places = std::clamp(places, 0, 6);
    double size = std::abs(value);
    std::string text;
    if (style == "Time")
    {
        // Rounded first, so 59.96 with one place is 1:00.0 and not 0:60.0.
        const double unit = std::pow(10.0, places);
        size = std::round(size * unit) / unit;
        const double whole = std::floor(size);
        const long long total = static_cast<long long>(std::min(whole, 1.0e15));
        const auto two = [](long long n) { return (n < 10 ? "0" : "") + std::to_string(n); };
        const long long hours = total / 3600;
        text = hours > 0 ? std::to_string(hours) + ":" + two(total / 60 % 60) : std::to_string(total / 60);
        text += ":" + two(total % 60);
        if (places > 0)
            text += fixed(size - whole, places).substr(1);
    }
    else if (style == "Short")
    {
        static const char* const suffixes[] = {"", "K", "M", "B", "T"};
        int step = 0;
        const double unit = std::pow(10.0, places);
        // Up a step when it would round to a thousand: 999,960 is 1.0M.
        while (step < 4 && std::round(size * unit) / unit >= 1000.0)
        {
            size /= 1000.0;
            ++step;
        }
        text = fixed(size, places) + suffixes[step];
    }
    else
    {
        text = fixed(size, places);
        if (style == "Thousands")
            text = grouped(text);
        if (pad && size < 10.0 && (text.size() < 2 || text[1] == '.'))
            text.insert(0, 1, '0');
    }
    return value < 0.0 && !zero(text) ? "-" + text : text;
}

bool parse(const std::string& text, double& value)
{
    std::string digits;
    bool negative = false;
    bool any = false;
    bool ended = false;
    for (size_t i = 0; i < text.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (std::isdigit(c))
        {
            if (ended)
                return false;
            digits += text[i];
            any = true;
        }
        else if (c == '.' || ((c == 'e' || c == 'E') && any && i + 1 < text.size()))
        {
            if (ended)
                return false;
            digits += text[i];
            if (c != '.' && (text[i + 1] == '-' || text[i + 1] == '+'))
                digits += text[++i];
        }
        else if (c == '-' && !any && !negative)
            negative = true;
        else if (c == '(' && !any)
            negative = true;
        else if (c == ')' || c == '%')
            ended = true;
        else if (std::isspace(c))
            ended = any;
        // Thousands commas; a plus sign; a currency sign, which may be more
        // than one byte.
        else if ((c == ',' && any && !ended) || ((c == '+' || c == '$' || c >= 0x80) && !any))
            continue;
        else if (c >= 0x80)
            ended = true;
        else
            return false;
    }
    if (!any)
        return false;
    std::istringstream in(digits);
    in.imbue(std::locale::classic());
    double read = 0.0;
    if (!(in >> read) || !(in >> std::ws).eof() || !std::isfinite(read))
        return false;
    value = negative ? -read : read;
    return true;
}

} // namespace fla::numbers
