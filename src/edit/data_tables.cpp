#include "data_tables.h"

#include "behaviors.h"
#include "number_format.h"

#include "../data/document.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace fla::tables {

const char* const kAttribute = "phoenixDataTables";

namespace {

std::string numberText(double value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.15g", value);
    return text;
}

bool blank(const std::string& text)
{
    return text.find_first_not_of(" \t\r\n") == std::string::npos;
}

/// \a text on one line, for a list with a line for each.
std::string oneLine(std::string text)
{
    std::replace(text.begin(), text.end(), '\n', ' ');
    std::replace(text.begin(), text.end(), '\r', ' ');
    return text;
}

/// The mark between cells: the one the first line has most of, outside
/// quotes.
char separatorOf(const std::string& csv, size_t from)
{
    int counts[3] = {0, 0, 0};
    const char marks[3] = {',', ';', '\t'};
    bool quoted = false;
    for (size_t i = from; i < csv.size(); ++i)
    {
        if (csv[i] == '"')
            quoted = !quoted;
        else if (!quoted && (csv[i] == '\n' || csv[i] == '\r'))
            break;
        else if (!quoted)
            for (int m = 0; m < 3; ++m)
                counts[m] += csv[i] == marks[m];
    }
    return marks[std::max_element(counts, counts + 3) - counts];
}

} // namespace

int Table::columnCount() const
{
    size_t count = 0;
    for (const auto& row : rows)
        count = std::max(count, row.size());
    return static_cast<int>(count);
}

int Table::columnOf(const std::string& column) const
{
    if (rows.empty() || column.empty())
        return -1;
    const auto found = std::find(rows.front().begin(), rows.front().end(), column);
    return found == rows.front().end() ? -1 : static_cast<int>(found - rows.front().begin());
}

std::string Table::cell(int row, int column) const
{
    if (row < 0 || column < 0 || row >= static_cast<int>(rows.size()) ||
        column >= static_cast<int>(rows[static_cast<size_t>(row)].size()))
        return std::string();
    return rows[static_cast<size_t>(row)][static_cast<size_t>(column)];
}

const std::vector<Table>& of(const Document& document)
{
    // Read again only when the text changes: settings bound to a table ask
    // on every frame drawn.
    thread_local std::string last;
    thread_local std::vector<Table> tables;
    const auto kept = std::find_if(document.extraAttributes.begin(), document.extraAttributes.end(),
        [](const auto& each) { return each.first == kAttribute; });
    if (kept == document.extraAttributes.end())
    {
        last.clear();
        tables.clear();
    }
    else if (kept->second != last)
    {
        last = kept->second;
        tables.clear();
        for (const behaviors::Applied& entry : behaviors::decode(last))
        {
            const auto text = [&entry](const char* key) {
                const auto found = entry.params.find(key);
                return found == entry.params.end() ? std::string() : found->second;
            };
            if (entry.type != "table" || text("name").empty())
                continue;
            Table table;
            table.name = text("name");
            table.file = text("file");
            table.live = text("live") != "0";
            table.rows = parse(text("csv"));
            tables.push_back(std::move(table));
        }
    }
    return tables;
}

std::vector<std::pair<std::string, std::string>> withTables(const Document& document, const std::vector<Table>& tables)
{
    std::vector<std::pair<std::string, std::string>> attributes;
    for (const auto& each : document.extraAttributes)
        if (each.first != kAttribute)
            attributes.push_back(each);
    std::vector<behaviors::Applied> list;
    for (const Table& table : tables)
    {
        behaviors::Applied entry;
        entry.type = "table";
        entry.params["name"] = table.name;
        if (!table.file.empty())
        {
            entry.params["file"] = table.file;
            entry.params["live"] = table.live ? "1" : "0";
        }
        entry.params["csv"] = write(table.rows);
        list.push_back(std::move(entry));
    }
    if (!list.empty())
        attributes.emplace_back(kAttribute, behaviors::encode(list));
    return attributes;
}

std::vector<std::vector<std::string>> parse(const std::string& csv)
{
    // A byte order mark is not part of the first name.
    size_t i = csv.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
    const char separator = separatorOf(csv, i);
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string cell;
    bool quoted = false;
    const auto endCell = [&]() {
        // A tab in a cell would not come back from the document's XML.
        std::replace(cell.begin(), cell.end(), '\t', ' ');
        row.push_back(std::move(cell));
        cell.clear();
    };
    const auto endRow = [&]() {
        endCell();
        if (std::any_of(row.begin(), row.end(), [](const std::string& each) { return !blank(each); }))
            rows.push_back(std::move(row));
        row.clear();
    };
    for (; i < csv.size(); ++i)
    {
        const char c = csv[i];
        if (quoted)
        {
            if (c != '"')
                cell += c;
            else if (i + 1 < csv.size() && csv[i + 1] == '"')
            {
                cell += '"';
                ++i;
            }
            else
                quoted = false;
        }
        else if (c == '"' && blank(cell))
        {
            cell.clear();
            quoted = true;
        }
        else if (c == separator)
            endCell();
        else if (c == '\n' || c == '\r')
        {
            if (c == '\r' && i + 1 < csv.size() && csv[i + 1] == '\n')
                ++i;
            endRow();
        }
        else
            cell += c;
    }
    if (!cell.empty() || !row.empty())
        endRow();
    return rows;
}

std::string write(const std::vector<std::vector<std::string>>& rows)
{
    std::string out;
    for (const auto& row : rows)
    {
        for (size_t c = 0; c < row.size(); ++c)
        {
            if (c)
                out += ',';
            if (row[c].find_first_of(",;\t\"\r\n") == std::string::npos)
            {
                out += row[c];
                continue;
            }
            out += '"';
            for (char each : row[c])
                out += each == '"' ? std::string("\"\"") : std::string(1, each);
            out += '"';
        }
        out += '\n';
    }
    return out;
}

std::string Binding::encode() const
{
    behaviors::Applied entry;
    entry.type = "data";
    entry.params["table"] = table;
    entry.params["row"] = std::to_string(row);
    if (number)
        entry.params["number"] = "1";
    entry.params["columns"] = write({columns});
    return behaviors::encode({entry});
}

bool Binding::decode(const std::string& text)
{
    const auto entries = behaviors::decode(text);
    if (entries.size() != 1 || entries.front().type != "data")
        return false;
    auto params = entries.front().params;
    const auto names = parse(params["columns"]);
    if (params["table"].empty() || names.empty())
        return false;
    table = params["table"];
    columns = names.front();
    row = std::max(-1, std::atoi(params["row"].c_str()));
    number = params["number"] == "1";
    return true;
}

std::string bindingKey(const std::string& setting)
{
    return "@data." + setting;
}

bool value(const std::vector<Table>& tables, const Binding& binding, std::string& out, std::string& error)
{
    const auto table = std::find_if(tables.begin(), tables.end(),
        [&binding](const Table& each) { return each.name == binding.table; });
    if (table == tables.end())
    {
        error = "Missing data table " + binding.table;
        return false;
    }
    std::vector<int> columns;
    for (const std::string& name : binding.columns)
    {
        columns.push_back(table->columnOf(name));
        if (columns.back() < 0)
        {
            error = "No column " + name + " in data table " + binding.table;
            return false;
        }
    }
    const int count = static_cast<int>(table->rows.size());
    if (columns.empty() || (binding.row > 0 && binding.row >= count))
    {
        error = "No row " + std::to_string(binding.row) + " in data table " + binding.table;
        return false;
    }
    if (binding.number && binding.row <= 0)
    {
        error = "Choose a row of data table " + binding.table;
        return false;
    }
    std::string text;
    if (binding.row < 0)
    {
        for (int column : columns)
            text += (text.empty() ? "" : "\n") + oneLine(table->cell(0, column));
    }
    else if (binding.row > 0)
    {
        for (int column : columns)
            text += (text.empty() ? "" : " ") + table->cell(binding.row, column);
        double read = 0.0;
        if (binding.number)
        {
            if (!numbers::parse(text, read))
            {
                error = "Expected a number in " + binding.columns.front() + ", row " + std::to_string(binding.row) +
                    " of data table " + binding.table;
                return false;
            }
            text = numberText(read);
        }
    }
    else
    {
        // Numbers when every cell that has anything is one.
        bool allNumbers = true;
        bool any = false;
        double read = 0.0;
        for (int column : columns)
            for (int r = 1; r < count; ++r)
                if (const std::string cell = table->cell(r, column); !blank(cell))
                {
                    any = true;
                    allNumbers = allNumbers && numbers::parse(cell, read);
                }
        for (size_t c = 0; c < columns.size(); ++c)
        {
            if (c)
                text += allNumbers && any ? "; " : "\n";
            for (int r = 1; r < count; ++r)
            {
                const std::string cell = table->cell(r, columns[c]);
                if (r > 1)
                    text += allNumbers && any ? ", " : "\n";
                text += !(allNumbers && any) ? oneLine(cell) : numbers::parse(cell, read) ? numberText(read) : "nan";
            }
        }
    }
    out = std::move(text);
    return true;
}

} // namespace fla::tables
