#pragma once

#include "../edit/data_tables.h"

#include <QString>

#include <functional>
#include <string>
#include <vector>

class QWidget;

/// Data tables: where a document's tables are brought in, typed and looked
/// over, and where a setting is bound to one.
namespace data_dialogs {

/// The CSV file \a table is linked to, from the folder of \a documentPath;
/// empty for a table that has none.
QString fileOf(const fla::tables::Table& table, const QString& documentPath);

/// Reads \a path as rows. False, with \a error saying why, when it can't be
/// read, has nothing in it, or is too big to keep in a document.
bool readRows(const QString& path, std::vector<std::vector<std::string>>& rows, QString& error);

/// Shows \a tables to change; \a apply gets them as they are left, once the
/// dialog is accepted.
void editTables(QWidget* parent, const std::vector<fla::tables::Table>& tables, const QString& documentPath,
    std::function<void(const std::vector<fla::tables::Table>&)> apply);

/// Chooses the table, columns and row a setting takes: \a number for one that
/// is a number. \a previous is its binding now, or empty; \a apply gets the
/// new one.
void editBinding(QWidget* parent, const std::vector<fla::tables::Table>& tables, const std::string& previous, bool number,
    std::function<void(const std::string&)> apply);

} // namespace data_dialogs
