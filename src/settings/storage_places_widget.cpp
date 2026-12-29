#include "settings/storage_places_widget.h"

#include "drainage/storage_places.h"

#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace
{
enum Column { NameColumn, SizeColumn, FreeColumn, FolderColumn, ColumnCount };
constexpr int IdRole = Qt::UserRole;
constexpr int ProgressSteps = 1000;
constexpr int MaximumNameLength = 128;
constexpr int TreeHeight = 260;

QString sizeText(double bytes)
{
    return QLocale().formattedDataSize(qint64(bytes), 1, QLocale::DataSizeSIFormat);
}

QLabel *createTextLabel(const QString &object_name, QWidget *parent)
{
    QLabel *label = new QLabel(parent);
    label->setObjectName(object_name);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}

// Not modal for the application: Hydrology goes on, and so does the display.
QMessageBox *createQuestion(QMessageBox::Icon icon, const QString &title, const QString &text, QWidget *parent)
{
    QMessageBox *box = new QMessageBox(icon, title, text, QMessageBox::NoButton, parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    return box;
}
}

StoragePlacesWidget::StoragePlacesWidget(HydrologyServerClient *client, QWidget *parent)
    : QGroupBox(parent), places(new StoragePlaces(client, this))
{
    buildUi();
    connect(this->places, &StoragePlaces::changed, this, &StoragePlacesWidget::refresh);
    connect(this->places, &StoragePlaces::activated, this, &StoragePlacesWidget::askToMoveExisting);
    connect(this->tree, &QTreeWidget::itemSelectionChanged, this, &StoragePlacesWidget::refreshButtons);
    connect(this->add_button, &QPushButton::clicked, this, &StoragePlacesWidget::chooseFolder);
    connect(this->rename_button, &QPushButton::clicked, this, &StoragePlacesWidget::askForName);
    connect(this->remove_button, &QPushButton::clicked, this, &StoragePlacesWidget::askToRemove);
    connect(this->activate_button, &QPushButton::clicked, this, [this]
    {
        if (const StoragePlace *place = selectedPlace())
            this->places->activate(place->id);
    });
    connect(this->move_menu, &QMenu::aboutToShow, this, &StoragePlacesWidget::fillMoveMenu);
    connect(this->abort_button, &QPushButton::clicked, this->places, &StoragePlaces::cancelMove);
    retranslate();
}

void StoragePlacesWidget::buildUi()
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    this->introduction = createTextLabel(QStringLiteral("storageIntroduction"), this);
    layout->addWidget(this->introduction);
    this->tree = new QTreeWidget(this);
    this->tree->setObjectName(QStringLiteral("storagePlaces"));
    this->tree->setColumnCount(ColumnCount);
    this->tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    this->tree->setUniformRowHeights(true);
    this->tree->setMinimumHeight(TreeHeight);
    this->tree->header()->setStretchLastSection(true);
    this->tree->header()->setSectionResizeMode(NameColumn, QHeaderView::ResizeToContents);
    this->tree->header()->setSectionResizeMode(SizeColumn, QHeaderView::ResizeToContents);
    this->tree->header()->setSectionResizeMode(FreeColumn, QHeaderView::ResizeToContents);
    layout->addWidget(this->tree);

    QHBoxLayout *buttons = new QHBoxLayout();
    const auto addButton = [this, buttons](const char *object_name)
    {
        QPushButton *button = new QPushButton(this);
        button->setObjectName(QLatin1String(object_name));
        buttons->addWidget(button);
        return button;
    };
    this->add_button = addButton("storageAdd");
    this->activate_button = addButton("storageActivate");
    this->move_button = addButton("storageMove");
    this->rename_button = addButton("storageRename");
    this->remove_button = addButton("storageRemove");
    buttons->addStretch();
    layout->addLayout(buttons);
    this->move_menu = new QMenu(this->move_button);
    this->move_button->setMenu(this->move_menu);

    this->problems = createTextLabel(QStringLiteral("storageProblems"), this);
    layout->addWidget(this->problems);
    this->move_status = createTextLabel(QStringLiteral("storageMoveStatus"), this);
    layout->addWidget(this->move_status);
    QHBoxLayout *running = new QHBoxLayout();
    this->progress = new QProgressBar(this);
    this->progress->setObjectName(QStringLiteral("storageProgress"));
    this->abort_button = new QPushButton(this);
    this->abort_button->setObjectName(QStringLiteral("storageAbort"));
    running->addWidget(this->progress, 1);
    running->addWidget(this->abort_button);
    layout->addLayout(running);
}

void StoragePlacesWidget::retranslate()
{
    setTitle(tr("Storage places for storms"));
    this->introduction->setText(tr("New storms are saved in the active place. Existing storms stay where they are until you move them. The storm list always shows the storms of all places."));
    this->tree->setHeaderLabels({tr("Place and storms"), tr("Size"), tr("Free"), tr("Folder")});
    this->add_button->setText(tr("Add folder…"));
    this->activate_button->setText(tr("Make active"));
    this->activate_button->setToolTip(tr("Save new storms in the selected place."));
    this->move_button->setText(tr("Move to"));
    this->move_button->setToolTip(tr("Move the selected storms, or all storms of the selected place."));
    this->rename_button->setText(tr("Rename…"));
    this->remove_button->setText(tr("Remove from list…"));
    this->abort_button->setText(tr("Abort"));
    refresh();
}

QString StoragePlacesWidget::name(const QString &place_id) const
{
    const StoragePlace *place = this->places->place(place_id);
    return place != nullptr ? place->name : QString();
}

// --- What there is ---------------------------------------------------------------------

void StoragePlacesWidget::refresh()
{
    setVisible(this->places->supported());
    if (!this->places->supported())
        return;
    refreshTree();
    refreshButtons();

    QStringList problems;
    if (!this->places->error().isEmpty())
        problems << this->places->error();
    for (const StoragePlace &place : this->places->places())
    {
        const QString problem = storagePlaceProblemText(place);
        if (!problem.isEmpty())
            problems << (place.active ? problem + QLatin1Char(' ')
                             + tr("New storms cannot be saved until then, unless you make another place active.")
                                      : problem);
        if (place.skipped_storms > 0)
            problems << tr("Storms in “%1” that are left out because another place has them, too: %2")
                            .arg(place.name).arg(place.skipped_storms);
    }
    this->problems->setText(problems.join(QLatin1Char('\n')));
    this->problems->setVisible(!problems.isEmpty());

    const StorageMove &move = this->places->move();
    const QString text = storageMoveText(move, name(move.to));
    this->move_status->setText(text);
    this->move_status->setVisible(!text.isEmpty());
    // Without a percentage the bar only shows that something is going on.
    this->progress->setRange(0, move.progress ? ProgressSteps : 0);
    if (move.progress)
        this->progress->setValue(int(std::lround(*move.progress * ProgressSteps)));
    this->progress->setVisible(this->places->moving());
    this->abort_button->setVisible(this->places->moving());
}

void StoragePlacesWidget::showPlace(QTreeWidgetItem *item, const StoragePlace &place)
{
    QFont font = this->tree->font();
    font.setBold(place.active);
    item->setFont(NameColumn, font);
    item->setText(NameColumn, place.active ? tr("%1 (active)").arg(place.name) : place.name);
    item->setText(SizeColumn, place.available ? sizeText(place.bytes) : tr("Not available"));
    item->setText(FreeColumn, place.free_bytes ? sizeText(*place.free_bytes) : QString());
    item->setText(FolderColumn, QDir::toNativeSeparators(place.directory));
    item->setToolTip(FolderColumn, item->text(FolderColumn));
    const QBrush brush = this->tree->palette().brush(place.available ? QPalette::Active : QPalette::Disabled,
                                                     QPalette::Text);
    for (int column = 0; column < ColumnCount; ++column)
        item->setForeground(column, brush);
}

void StoragePlacesWidget::refreshTree()
{
    // Entries are changed in place, so that selection and opened places stay.
    const auto place_item = [](QTreeWidgetItem *parent, int index, const QString &id)
    {
        for (int other = index; other < parent->childCount(); ++other)
            if (parent->child(other)->data(NameColumn, IdRole).toString() == id)
            {
                while (other-- > index)
                    delete parent->child(index);
                return parent->child(index);
            }
        QTreeWidgetItem *item = new QTreeWidgetItem();
        item->setData(NameColumn, IdRole, id);
        parent->insertChild(index, item);
        return item;
    };
    const auto cut = [](QTreeWidgetItem *parent, qsizetype count)
    {
        while (parent->childCount() > count)
            delete parent->child(parent->childCount() - 1);
    };
    const QSignalBlocker blocker(this->tree);
    QTreeWidgetItem *root = this->tree->invisibleRootItem();
    const QList<StoragePlace> &list = this->places->places();
    for (int index = 0; index < list.size(); ++index)
    {
        const StoragePlace &place = list.at(index);
        const int before = root->childCount();
        QTreeWidgetItem *item = place_item(root, index, place.id);
        const bool added = root->childCount() > before;
        showPlace(item, place);
        for (int number = 0; number < place.storms.size(); ++number)
        {
            const StoragePlace::StoredStorm &storm = place.storms.at(number);
            QTreeWidgetItem *entry = place_item(item, number, storm.id);
            entry->setText(NameColumn, storm.name);
            entry->setText(SizeColumn, storm.bytes > 0.0 ? sizeText(storm.bytes) : QString());
            for (int column = 0; column < ColumnCount; ++column)
                entry->setForeground(column, item->foreground(column));
        }
        cut(item, place.storms.size());
        if (added)
            item->setExpanded(true);
    }
    cut(root, list.size());
}

const StoragePlace *StoragePlacesWidget::selectedPlace() const
{
    const QList<QTreeWidgetItem *> selected = this->tree->selectedItems();
    return selected.size() == 1 && selected.first()->parent() == nullptr
        ? this->places->place(selected.first()->data(NameColumn, IdRole).toString()) : nullptr;
}

QStringList StoragePlacesWidget::selectedStorms() const
{
    QStringList storms;
    for (const QTreeWidgetItem *item : this->tree->selectedItems())
    {
        if (item->parent() == nullptr)
            return {};
        const StoragePlace *place = this->places->place(item->parent()->data(NameColumn, IdRole).toString());
        if (place == nullptr || !place->available)
            return {};
        storms.append(item->data(NameColumn, IdRole).toString());
    }
    return storms;
}

void StoragePlacesWidget::refreshButtons()
{
    const StoragePlace *place = selectedPlace();
    const bool moving = this->places->moving();
    const qsizetype usable = std::count_if(this->places->places().cbegin(), this->places->places().cend(),
        [](const StoragePlace &other) { return other.available; });
    this->add_button->setEnabled(this->places->listed());
    this->activate_button->setEnabled(place != nullptr && !place->active && place->available);
    this->rename_button->setEnabled(place != nullptr);
    this->remove_button->setEnabled(place != nullptr && !place->active && !place->home && !moving);
    this->remove_button->setToolTip(place != nullptr && place->home
        ? tr("This one stays: AOWIS keeps files of its own there.")
        : place != nullptr && place->active ? tr("Make another place active first.")
        : tr("Takes the place off the list. No files are deleted."));
    this->move_button->setEnabled(!moving && usable > 1
        && ((place != nullptr && place->available && !place->storms.isEmpty()) || !selectedStorms().isEmpty()));
}

// --- Changing the list --------------------------------------------------------------------

void StoragePlacesWidget::chooseFolder()
{
    QFileDialog *dialog = new QFileDialog(this, tr("Choose a folder for storms"), QDir::homePath());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(QFileDialog::Directory);
    dialog->setOption(QFileDialog::ShowDirsOnly);
    connect(dialog, &QFileDialog::fileSelected, this->places, &StoragePlaces::add);
    dialog->open();
}

void StoragePlacesWidget::askForName()
{
    const StoragePlace *place = selectedPlace();
    if (place == nullptr)
        return;
    QInputDialog *dialog = new QInputDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Rename storage place"));
    dialog->setLabelText(tr("Name"));
    dialog->setTextValue(place->name);
    connect(dialog, &QInputDialog::textValueSelected, this, [this, id = place->id](const QString &text)
    {
        const QString name = text.trimmed().left(MaximumNameLength);
        if (!name.isEmpty())
            this->places->rename(id, name);
    });
    dialog->open();
}

void StoragePlacesWidget::askToRemove()
{
    const StoragePlace *place = selectedPlace();
    if (place == nullptr)
        return;
    QMessageBox *box = createQuestion(QMessageBox::Question, tr("Remove storage place?"),
        tr("“%1” is taken off the list, and its storms are no longer shown. No files are deleted. Add the folder again to get them back.")
            .arg(place->name), this);
    const QPushButton *confirm = box->addButton(tr("Remove from list"), QMessageBox::AcceptRole);
    box->addButton(QMessageBox::Cancel);
    connect(confirm, &QPushButton::clicked, this->places, [this, id = place->id] { this->places->remove(id); });
    box->open();
}

// --- Moving -------------------------------------------------------------------------------

void StoragePlacesWidget::askToMoveExisting(const QString &former, const QString &current)
{
    const StoragePlace *from = this->places->place(former);
    if (from == nullptr || !from->available || from->storms.isEmpty() || this->places->moving())
        return;
    QMessageBox *box = createQuestion(QMessageBox::Question, tr("Move the existing storms, too?"),
        tr("New storms are now saved in “%1”. Storms that are still in “%2”: %3 (%4)")
            .arg(name(current), from->name).arg(from->storms.size()).arg(sizeText(from->bytes)), this);
    const QPushButton *confirm = box->addButton(tr("Move them"), QMessageBox::AcceptRole);
    QPushButton *leave = box->addButton(tr("Leave them there"), QMessageBox::RejectRole);
    box->setDefaultButton(leave);
    box->setEscapeButton(leave);
    connect(confirm, &QPushButton::clicked, this->places,
            [this, former, current] { this->places->moveAll(former, current); });
    box->open();
}

void StoragePlacesWidget::fillMoveMenu()
{
    this->move_menu->clear();
    const StoragePlace *from = selectedPlace();
    // All of them from one place: it is no target.
    QSet<QString> sources;
    if (from != nullptr)
        sources.insert(from->id);
    for (const QTreeWidgetItem *item : this->tree->selectedItems())
        if (item->parent() != nullptr)
            sources.insert(item->parent()->data(NameColumn, IdRole).toString());
    for (const StoragePlace &place : this->places->places())
    {
        if (!place.available || (sources.size() == 1 && sources.contains(place.id)))
            continue;
        QString text = place.name;
        text.replace(QLatin1Char('&'), QStringLiteral("&&"));
        const QAction *action = this->move_menu->addAction(text);
        connect(action, &QAction::triggered, this, [this, id = place.id] { moveSelectedTo(id); });
    }
}

void StoragePlacesWidget::moveSelectedTo(const QString &place_id)
{
    if (const StoragePlace *from = selectedPlace())
    {
        this->places->moveAll(from->id, place_id);
        return;
    }
    const QStringList storms = selectedStorms();
    if (storms.isEmpty())
        return;
    QStringList companions;
    for (const StoragePlace &place : this->places->places())
        for (const StoragePlace::StoredStorm &storm : place.storms)
            if (place.id != place_id && !storms.contains(storm.id)
                && std::any_of(storm.moves_with.cbegin(), storm.moves_with.cend(),
                               [&storms](const QString &id) { return storms.contains(id); }))
                companions << QStringLiteral("“%1”").arg(storm.name);
    if (companions.isEmpty())
    {
        this->places->moveStorms(storms, place_id);
        return;
    }
    QMessageBox *box = createQuestion(QMessageBox::Question, tr("Move further storms, too?"),
        tr("These storms use the same terrain files and move along: %1").arg(companions.join(QStringLiteral(", "))),
        this);
    QPushButton *confirm = box->addButton(tr("Move all"), QMessageBox::AcceptRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(confirm);
    connect(confirm, &QPushButton::clicked, this->places,
            [this, storms, place_id] { this->places->moveStorms(storms, place_id); });
    box->open();
}

void StoragePlacesWidget::changeEvent(QEvent *event)
{
    QGroupBox::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && this->abort_button != nullptr)
        retranslate();
}
