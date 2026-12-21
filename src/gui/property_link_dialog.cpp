#include "property_link_dialog.h"
#include "modal.h"
#include "../edit/property_links.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>

void editPropertyLink(QWidget* parent, const fla::Timeline* timeline, int now, const std::string& previous,
    std::function<void(const std::string&)> apply)
{
    auto choices = fla::links::sources(*timeline, now);
    auto* dialog = new QDialog(parent);
    dialog->setWindowTitle("Link Property");
    auto* form = new QFormLayout(dialog);
    auto* source = new QComboBox(dialog);
    source->addItem("Unlinked (use local value)");
    fla::links::Source existing;
    existing.decode(previous);
    for (const auto& item : choices)
    {
        QString title = QString::fromStdString(item.layer) + " / ";
        if (!item.stack.empty())
            title += QString::fromStdString(item.type) + QString(" %1 / ").arg(item.stack == "phoenixNodeGraph" ? item.occurrence : item.occurrence + 1);
        source->addItem(title + QString::fromStdString(item.property));
        if (item.layer == existing.layer && item.stack == existing.stack && item.type == existing.type &&
            item.occurrence == existing.occurrence && item.property == existing.property)
            source->setCurrentIndex(source->count() - 1);
    }
    if (!previous.empty() && source->currentIndex() == 0)
    {
        choices.push_back(existing);
        source->addItem("Unavailable source");
        source->setCurrentIndex(source->count() - 1);
    }
    form->addRow("Source", source);
    auto number = [&](const char* label, double value) {
        auto* field = new QDoubleSpinBox(dialog);
        field->setRange(-100000, 100000);
        field->setDecimals(5);
        field->setValue(value);
        form->addRow(label, field);
        return field;
    };
    auto* factor = number("Multiply by", existing.factor);
    auto* bias = number("Add", existing.bias);
    auto* delay = number("Delay (frames)", existing.delay);
    delay->setDecimals(0);
    auto* preview = new QLabel(dialog);
    preview->setTextFormat(Qt::PlainText);
    form->addRow(preview);
    auto chosen = [=]() {
        auto result = choices.at(source->currentIndex() - 1);
        result.factor = factor->value();
        result.bias = bias->value();
        result.delay = static_cast<int>(delay->value());
        return result;
    };
    auto update = [=]() {
        std::string error;
        double value;
        preview->setText(!source->currentIndex() ? QString() :
            fla::links::sample(*timeline, chosen(), now, value, error) ?
                QString("Source result %1").arg(value) : QString::fromStdString(error));
    };
    QObject::connect(source, &QComboBox::currentIndexChanged, dialog, update);
    for (auto* field : {factor, bias, delay})
        QObject::connect(field, &QDoubleSpinBox::valueChanged, dialog, update);
    update();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    modal::open(dialog, [=](int result) {
        if (result == QDialog::Accepted)
            apply(source->currentIndex() ? chosen().encode() : std::string());
    });
}
