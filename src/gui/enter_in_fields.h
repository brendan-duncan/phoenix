#pragma once

#include <QAbstractSpinBox>
#include <QKeyEvent>
#include <QLineEdit>

/// Keeps a plain Enter for the text field being typed into. A line edit takes
/// letters ahead of the window's shortcuts but not Enter, so Play would get
/// the Enter that finishes a layer's or a library item's new name. Installed
/// on the application.
class EnterInFields : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() != QEvent::ShortcutOverride)
            return false;
        auto* key = static_cast<QKeyEvent*>(event);
        if ((key->key() != Qt::Key_Return && key->key() != Qt::Key_Enter) ||
            (key->modifiers() & ~Qt::KeypadModifier) != Qt::NoModifier)
            return false;
        const auto* line = qobject_cast<const QLineEdit*>(watched);
        const auto* spin = qobject_cast<const QAbstractSpinBox*>(watched);
        if (!(line && !line->isReadOnly()) && !(spin && !spin->isReadOnly()))
            return false;
        event->accept();
        return true;
    }
};
