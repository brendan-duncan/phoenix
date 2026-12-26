#pragma once

#include <string>
#include <utility>
#include <vector>

namespace fla {

class Document;

/// Data tables: small spreadsheets kept in the document, whose columns and
/// cells settings can be bound to. A chart's Values bound to a column shows
/// that column; a Source Text bound to a cell shows its words. A table can
/// be linked to a CSV file and read again when the file changes; the
/// document keeps the last rows read, so it opens and exports the same
/// without the file. Kept in the document's phoenixDataTables attribute.
/// Free of Qt.
namespace tables {

extern const char* const kAttribute;

struct Table
{
    std::string name;
    /// The CSV file it is read from, relative to the document or whole;
    /// empty for a table typed in.
    std::string file;
    /// Whether it is read again whenever the file changes.
    bool live = true;
    /// The first row names the columns.
    std::vector<std::vector<std::string>> rows;

    int columnCount() const;
    /// The column named \a column, or -1.
    int columnOf(const std::string& column) const;
    /// The cell under the names on row \a row (from 1); empty past the edges.
    std::string cell(int row, int column) const;
};

/// The document's tables, and its attributes with \a tables in them. The
/// reference is good until the next call on the same thread.
const std::vector<Table>& of(const Document& document);
std::vector<std::pair<std::string, std::string>> withTables(const Document& document, const std::vector<Table>& tables);

/// The cells of a CSV file: quoted fields, line breaks inside quotes, and
/// commas, semicolons or tabs between cells, whichever the first line uses.
/// Rows with nothing in them are left out.
std::vector<std::vector<std::string>> parse(const std::string& csv);
std::string write(const std::vector<std::vector<std::string>>& rows);

/// What a setting is bound to.
struct Binding
{
    std::string table;
    /// The columns' names. Several make several series.
    std::vector<std::string> columns;
    /// 0 for the whole column, -1 for the columns' names, else that row.
    int row = 0;
    /// Whether the setting is a number, which takes one cell.
    bool number = false;

    std::string encode() const;
    bool decode(const std::string& text);
};

/// The setting a binding of \a setting is kept under, beside it.
std::string bindingKey(const std::string& setting);

/// The text \a binding gives: a column of numbers as "1, 2, 3" (a cell with
/// none as "nan", so the others keep their places), of words with a line for
/// each; several number columns with "; " between them; a cell as it is
/// written, or for a number setting as a plain number. False, with \a error
/// saying why, when there is no such table, column, row or number.
bool value(const std::vector<Table>& tables, const Binding& binding, std::string& out, std::string& error);

} // namespace tables

} // namespace fla
