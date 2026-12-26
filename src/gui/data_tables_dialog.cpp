#include "data_tables_dialog.h"

#include "file_pick.h"
#include "modal.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace data_dialogs {

namespace {

/// The most a table's file may hold: it is kept in the document, and read
/// again for each setting bound to it.
constexpr qint64 kMostBytes = 4 * 1024 * 1024;

using Tables = std::vector<fla::tables::Table>;

} // namespace

QString fileOf(const fla::tables::Table& table, const QString& documentPath)
{
    const QString file = QString::fromStdString(table.file);
    if (file.isEmpty() || QFileInfo(file).isAbsolute() || documentPath.isEmpty())
        return file;
    return QDir::cleanPath(QFileInfo(documentPath).absoluteDir().absoluteFilePath(file));
}

bool readRows(const QString& path, std::vector<std::vector<std::string>>& rows, QString& error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        error = QString("Could not read %1.").arg(QDir::toNativeSeparators(path));
        return false;
    }
    if (file.size() > kMostBytes)
    {
        error = QString("%1 is larger than 4 MB, more than a document keeps.").arg(QFileInfo(path).fileName());
        return false;
    }
    const QByteArray bytes = file.readAll();
    // Not UTF-8: as the system writes text, which spreadsheets may use.
    const QString text = QString::fromUtf8(bytes);
    const QByteArray utf8 = text.contains(QChar::ReplacementCharacter) ? QString::fromLocal8Bit(bytes).toUtf8() : bytes;
    std::vector<std::vector<std::string>> read = fla::tables::parse(utf8.toStdString());
    if (read.empty())
    {
        error = QString("%1 has no rows.").arg(QFileInfo(path).fileName());
        return false;
    }
    rows = std::move(read);
    return true;
}

void editTables(QWidget* parent, const Tables& tables, const QString& documentPath, std::function<void(const Tables&)> apply)
{
    auto* dialog = new QDialog(parent);
    dialog->setWindowTitle("Data Tables");
    dialog->resize(720, 480);
    const auto list = std::make_shared<Tables>(tables);
    auto* column = new QVBoxLayout(dialog);

    auto* top = new QHBoxLayout;
    auto* names = new QComboBox(dialog);
    names->setObjectName("dataTableNames");
    names->setMinimumWidth(160);
    top->addWidget(names, 1);
    const auto button = [dialog](QHBoxLayout* row, const char* name, const char* text, const char* tip) {
        auto* made = new QPushButton(text, dialog);
        made->setObjectName(name);
        made->setToolTip(tip);
        made->setAutoDefault(false);
        row->addWidget(made);
        return made;
    };
    auto* import = button(top, "dataTableImport", "Import CSV...", "Bring in a CSV file as a table; its first row names the columns");
    auto* create = button(top, "dataTableNew", "New...", "A table to type in");
    auto* remove = button(top, "dataTableRemove", "Remove", "Take this table out of the document");
    column->addLayout(top);

    auto* grid = new QTableWidget(dialog);
    grid->setObjectName("dataTableCells");
    column->addWidget(grid, 1);

    auto* edits = new QHBoxLayout;
    auto* addRow = button(edits, "dataTableAddRow", "Add Row", "A row under the last");
    auto* addColumn = button(edits, "dataTableAddColumn", "Add Column", "A column after the last");
    auto* removeRow = button(edits, "dataTableRemoveRow", "Remove Row", "Take out the row the cursor is in");
    auto* removeColumn = button(edits, "dataTableRemoveColumn", "Remove Column", "Take out the column the cursor is in");
    edits->addStretch(1);
    column->addLayout(edits);

    auto* source = new QHBoxLayout;
    auto* where = new QLabel(dialog);
    where->setTextFormat(Qt::PlainText);
    source->addWidget(where, 1);
    auto* live = new QCheckBox("Follow the file", dialog);
    live->setObjectName("dataTableLive");
    live->setToolTip("Read the file again each time it is saved, and when the document opens");
    source->addWidget(live);
    auto* refresh = button(source, "dataTableRefresh", "Refresh", "Read the file again now");
    auto* unlink = button(source, "dataTableUnlink", "Unlink", "Keep these rows and let go of the file, to change them here");
    column->addLayout(source);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    column->addWidget(buttons);

    const auto current = [list, names]() -> fla::tables::Table* {
        const int i = names->currentIndex();
        return i >= 0 && i < static_cast<int>(list->size()) ? &(*list)[static_cast<size_t>(i)] : nullptr;
    };
    const auto show = [=]() {
        const QSignalBlocker quiet(grid);
        const QSignalBlocker still(live);
        const fla::tables::Table* table = current();
        const bool linked = table && !table->file.empty();
        const int rows = table ? static_cast<int>(table->rows.size()) : 0;
        const int columns = table ? table->columnCount() : 0;
        grid->clear();
        grid->setRowCount(rows);
        grid->setColumnCount(columns);
        grid->setEditTriggers(linked ? QAbstractItemView::NoEditTriggers
                                     : QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed |
                                         QAbstractItemView::AnyKeyPressed);
        QStringList headings;
        for (int r = 0; r < rows; ++r)
        {
            headings << (r == 0 ? QString("Names") : QString::number(r));
            for (int c = 0; c < columns; ++c)
            {
                auto* item = new QTableWidgetItem(QString::fromStdString(table->cell(r, c)));
                if (r == 0)
                {
                    QFont bold = item->font();
                    bold.setBold(true);
                    item->setFont(bold);
                }
                grid->setItem(r, c, item);
            }
        }
        grid->setVerticalHeaderLabels(headings);
        for (QWidget* each : {static_cast<QWidget*>(addRow), static_cast<QWidget*>(addColumn), static_cast<QWidget*>(removeRow),
                 static_cast<QWidget*>(removeColumn)})
            each->setEnabled(table && !linked);
        remove->setEnabled(table);
        for (QWidget* each : {static_cast<QWidget*>(live), static_cast<QWidget*>(refresh), static_cast<QWidget*>(unlink)})
            each->setVisible(linked);
        live->setChecked(linked && table->live);
        const QString file = linked ? fileOf(*table, documentPath) : QString();
        where->setText(!table ? QString("Import a CSV file, or make a table and type in it. Then use Data beside a setting "
                                        "in the Behaviors panel.")
                : linked      ? QDir::toNativeSeparators(file) + (QFileInfo::exists(file) ? "" : " (not found)")
                              : QString("Kept in the document"));
        where->setWordWrap(!linked);
    };
    const auto fill = [=](int select) {
        {
            const QSignalBlocker quiet(names);
            names->clear();
            for (const fla::tables::Table& table : *list)
                names->addItem(QString::fromStdString(table.name));
            names->setCurrentIndex(std::min(select, names->count() - 1));
        }
        show();
    };
    const auto freeName = [list](const QString& wanted) {
        const QString base = wanted.trimmed().isEmpty() ? QString("Table") : wanted.trimmed();
        QString name = base;
        for (int n = 2; std::any_of(list->begin(), list->end(),
                 [&name](const fla::tables::Table& each) { return each.name == name.toStdString(); });
             ++n)
            name = QString("%1 %2").arg(base).arg(n);
        return name.toStdString();
    };
    QObject::connect(names, &QComboBox::currentIndexChanged, dialog, show);
    QObject::connect(import, &QPushButton::clicked, dialog, [=]() {
        file_pick::open(dialog, "Import Data", documentPath.isEmpty() ? QString() : QFileInfo(documentPath).absolutePath(),
            "CSV files (*.csv *.tsv *.txt);;All files (*)", [=](const QString& path) {
                fla::tables::Table table;
                QString error;
                if (!readRows(path, table.rows, error))
                {
                    modal::warning(dialog, "Import Data", error);
                    return;
                }
                table.name = freeName(QFileInfo(path).completeBaseName());
#ifndef __EMSCRIPTEN__
                // Beside the document, so the two can be moved together; in a
                // browser the file is a copy nobody else can change.
                table.file = (documentPath.isEmpty() ? QFileInfo(path).absoluteFilePath()
                                                     : QFileInfo(documentPath).absoluteDir().relativeFilePath(path))
                                 .toStdString();
#endif
                list->push_back(std::move(table));
                fill(static_cast<int>(list->size()) - 1);
            });
    });
    QObject::connect(create, &QPushButton::clicked, dialog, [=]() {
        modal::getText(dialog, "New Data Table", "Name:", QString::fromStdString(freeName("Table")), [=](const QString& text) {
            fla::tables::Table table;
            table.name = freeName(text);
            table.rows = {{"Name", "Value"}, {"First", "10"}, {"Second", "20"}, {"Third", "15"}};
            list->push_back(std::move(table));
            fill(static_cast<int>(list->size()) - 1);
        });
    });
    QObject::connect(remove, &QPushButton::clicked, dialog, [=]() {
        if (!current())
            return;
        const int at = names->currentIndex();
        list->erase(list->begin() + at);
        fill(std::max(0, at - 1));
    });
    QObject::connect(grid, &QTableWidget::cellChanged, dialog, [=](int r, int c) {
        fla::tables::Table* table = current();
        const QTableWidgetItem* item = grid->item(r, c);
        if (!table || !item || r >= static_cast<int>(table->rows.size()))
            return;
        auto& row = table->rows[static_cast<size_t>(r)];
        if (c >= static_cast<int>(row.size()))
            row.resize(static_cast<size_t>(c) + 1);
        row[static_cast<size_t>(c)] = item->text().toStdString();
    });
    // Rows and columns, with the cursor left where it was.
    const auto change = [=](const std::function<void(fla::tables::Table&, int row, int column)>& act) {
        fla::tables::Table* table = current();
        if (!table || !table->file.empty())
            return;
        const int row = grid->currentRow();
        const int at = grid->currentColumn();
        act(*table, row, at);
        show();
        grid->setCurrentCell(std::min(row, grid->rowCount() - 1), std::min(at, grid->columnCount() - 1));
    };
    QObject::connect(addRow, &QPushButton::clicked, dialog, [=]() {
        change([](fla::tables::Table& table, int, int) {
            table.rows.emplace_back(static_cast<size_t>(std::max(1, table.columnCount())), "0");
        });
    });
    QObject::connect(addColumn, &QPushButton::clicked, dialog, [=]() {
        change([](fla::tables::Table& table, int, int) {
            const size_t count = static_cast<size_t>(table.columnCount());
            if (table.rows.empty())
                table.rows.emplace_back();
            std::string name = "Column " + std::to_string(count + 1);
            while (table.columnOf(name) >= 0)
                name += "a";
            for (size_t r = 0; r < table.rows.size(); ++r)
            {
                table.rows[r].resize(count);
                table.rows[r].push_back(r == 0 ? name : "0");
            }
        });
    });
    QObject::connect(removeRow, &QPushButton::clicked, dialog, [=]() {
        change([](fla::tables::Table& table, int row, int) {
            if (row > 0 && row < static_cast<int>(table.rows.size()))
                table.rows.erase(table.rows.begin() + row);
        });
    });
    QObject::connect(removeColumn, &QPushButton::clicked, dialog, [=]() {
        change([](fla::tables::Table& table, int, int at) {
            if (at < 0 || table.columnCount() < 2)
                return;
            for (auto& row : table.rows)
                if (at < static_cast<int>(row.size()))
                    row.erase(row.begin() + at);
        });
    });
    QObject::connect(live, &QCheckBox::toggled, dialog, [=](bool on) {
        if (fla::tables::Table* table = current())
            table->live = on;
    });
    QObject::connect(refresh, &QPushButton::clicked, dialog, [=]() {
        fla::tables::Table* table = current();
        QString error;
        if (table && !readRows(fileOf(*table, documentPath), table->rows, error))
            modal::warning(dialog, "Refresh Data", error);
        show();
    });
    QObject::connect(unlink, &QPushButton::clicked, dialog, [=]() {
        if (fla::tables::Table* table = current())
            table->file.clear();
        show();
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    fill(0);
    modal::open(dialog, [list, grid, apply](int result) {
        if (result != QDialog::Accepted)
            return;
        // A cell still being typed in is taken too.
        grid->setCurrentItem(nullptr);
        apply(*list);
    });
}

void editBinding(QWidget* parent, const Tables& tables, const std::string& previous, bool number,
    std::function<void(const std::string&)> apply)
{
    auto* dialog = new QDialog(parent);
    dialog->setWindowTitle("Take from Data Table");
    auto* form = new QFormLayout(dialog);
    fla::tables::Binding was;
    was.decode(previous);
    auto* names = new QComboBox(dialog);
    names->setObjectName("bindingTable");
    for (const fla::tables::Table& table : tables)
        names->addItem(QString::fromStdString(table.name));
    names->setCurrentIndex(std::max(0, names->findText(QString::fromStdString(was.table))));
    form->addRow("Table", names);
    auto* columns = new QListWidget(dialog);
    columns->setObjectName("bindingColumns");
    columns->setMaximumHeight(140);
    // Several columns make several series.
    columns->setSelectionMode(number ? QAbstractItemView::SingleSelection : QAbstractItemView::ExtendedSelection);
    form->addRow(number ? "Column" : "Columns", columns);
    auto* take = new QComboBox(dialog);
    take->setObjectName("bindingTake");
    if (!number)
    {
        take->addItem("Every row", 0);
        take->addItem("Column names", -1);
    }
    take->addItem("One row", 1);
    form->addRow("Take", take);
    auto* row = new QSpinBox(dialog);
    row->setObjectName("bindingRow");
    form->addRow("Row", row);
    auto* preview = new QLabel(dialog);
    preview->setTextFormat(Qt::PlainText);
    preview->setWordWrap(true);
    preview->setMinimumWidth(320);
    form->addRow("Gives", preview);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);

    const auto fill = [=]() {
        const QSignalBlocker quiet(columns);
        const fla::tables::Table& table = tables[static_cast<size_t>(names->currentIndex())];
        columns->clear();
        for (const std::string& each : table.rows.empty() ? std::vector<std::string>() : table.rows.front())
        {
            auto* item = new QListWidgetItem(QString::fromStdString(each), columns);
            item->setSelected(table.name == was.table &&
                std::find(was.columns.begin(), was.columns.end(), each) != was.columns.end());
        }
        if (columns->selectedItems().isEmpty() && columns->count() > 0)
            columns->item(columns->count() > 1 ? 1 : 0)->setSelected(true);
        row->setRange(1, std::max(1, static_cast<int>(table.rows.size()) - 1));
    };
    const auto chosen = [=]() {
        fla::tables::Binding binding;
        binding.table = names->currentText().toStdString();
        for (int i = 0; i < columns->count(); ++i)
            if (columns->item(i)->isSelected())
                binding.columns.push_back(columns->item(i)->text().toStdString());
        binding.row = take->currentData().toInt() > 0 ? row->value() : take->currentData().toInt();
        binding.number = number;
        return binding;
    };
    const auto update = [=]() {
        row->setEnabled(take->currentData().toInt() > 0);
        std::string value;
        std::string error;
        const bool good = fla::tables::value(tables, chosen(), value, error);
        QString text = QString::fromStdString(good ? value : error);
        if (text.size() > 200)
            text = text.left(200) + QChar(0x2026);
        preview->setText(text);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(good);
    };
    fill();
    take->setCurrentIndex(std::max(0, take->findData(std::min(was.row, 1))));
    row->setValue(std::max(1, was.row));
    QObject::connect(names, &QComboBox::currentIndexChanged, dialog, [=]() {
        fill();
        update();
    });
    QObject::connect(columns, &QListWidget::itemSelectionChanged, dialog, update);
    QObject::connect(take, &QComboBox::currentIndexChanged, dialog, update);
    QObject::connect(row, &QSpinBox::valueChanged, dialog, update);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    update();
    modal::open(dialog, [=](int result) {
        if (result == QDialog::Accepted)
            apply(chosen().encode());
    });
}

} // namespace data_dialogs
