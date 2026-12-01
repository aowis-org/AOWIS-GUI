#pragma once

#include "tabs/hydraulic_library_editor.h"
#include <QWidget>
#include <functional>
#include <optional>

class QComboBox;
class QPushButton;
class QAction;

// A reusable reference field. The binding is owned by the inspector and must
// address a fixed asset UUID, never a currently selected row. Embedded demand
// categories are index-addressed and must also guard their row generation and
// pending creation revision. A missing optional means the target is no longer
// available; a null UUID means unset.
class HydraulicLibraryReferenceWidget final : public QWidget
{
public:
    // Optional non-library choices (e.g. global or constant pump inputs)
    // use a separate mode key, never a fabricated UUID.
    struct Alternative { int key; QString text; };
    struct Binding
    {
        std::function<std::optional<QUuid>()> current;
        std::function<bool(const QUuid &)> assign;
        HydraulicLibraryEditor::Create createAndAssign;
        std::function<QList<Alternative>()> alternatives;
        std::function<std::optional<int>()> currentAlternative;
        std::function<bool(int)> assignAlternative;
        // Compact tables use one menu rather than three action buttons.
        bool compact = false;
        // Index-addressed targets can invalidate pending creation on a change.
        std::function<quint64()> creationRevision;
        QString selectorObjectName;
        std::function<QString()> unsetText;
        std::function<QString(const QUuid &)> missingText;
    };
    HydraulicLibraryReferenceWidget(HydraulicData *data, int collection,
                                    Binding binding, QWidget *parent = nullptr);
    void refresh();

private:
    void editCurrent();
    void createAndAssign();
    HydraulicData *data;
    int collection;
    Binding binding;
    QComboBox *selector = nullptr;
    QPushButton *edit_button = nullptr;
    QPushButton *create_button = nullptr;
    QPushButton *library_button = nullptr;
    QAction *edit_action = nullptr;
    QAction *create_action = nullptr;
    QAction *library_action = nullptr;
    void openLibrary();
};
