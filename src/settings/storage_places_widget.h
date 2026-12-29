#pragma once

#include <QGroupBox>
#include <QStringList>

class HydrologyServerClient;
class QLabel;
class QMenu;
class QProgressBar;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class StoragePlaces;
struct StoragePlace;

// The folders in which the Hydrology of this application keeps storms: which
// ones there are, where new storms go, and moving storms between them. Hidden
// with a server, which decides itself where it saves.
class StoragePlacesWidget final : public QGroupBox
{
    Q_OBJECT
public:
    explicit StoragePlacesWidget(HydrologyServerClient *client, QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *event) override;

private:
    void buildUi();
    void retranslate();
    void refresh();
    void refreshTree();
    void refreshButtons();
    void showPlace(QTreeWidgetItem *item, const StoragePlace &place);

    // The one selected place; null for storms.
    const StoragePlace *selectedPlace() const;
    // Null unless storms are selected.
    QStringList selectedStorms() const;
    QString name(const QString &place_id) const;

    void chooseFolder();
    void askForName();
    void askToMoveExisting(const QString &former, const QString &current);
    void askToRemove();
    void fillMoveMenu();
    void moveSelectedTo(const QString &place_id);

    StoragePlaces *places;
    QLabel *introduction = nullptr;
    QTreeWidget *tree = nullptr;
    QPushButton *add_button = nullptr;
    QPushButton *activate_button = nullptr;
    QPushButton *move_button = nullptr;
    QPushButton *rename_button = nullptr;
    QPushButton *remove_button = nullptr;
    QMenu *move_menu = nullptr;
    QLabel *problems = nullptr;
    QProgressBar *progress = nullptr;
    QLabel *move_status = nullptr;
    QPushButton *abort_button = nullptr;
};
