#include "settings/map_storage_widget.h"

#include "drainage/storm.h"

#include <QCheckBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace
{
using Kind = StandaloneMapStorage::Kind;
using Work = StandaloneMapStorage::Work;
using Problem = StandaloneMapStorage::Problem;
using Outcome = Aowis::Map::CacheMove::Outcome;
using Stage = Aowis::Map::CacheMove::Stage;

constexpr int ProgressSteps = 1000;
constexpr int SectionSpacing = 10;
constexpr double BytesPerGigabyte = 1e9;
constexpr double SmallestLimit = 0.1;
constexpr double LargestLimit = 100000.0;
constexpr double UsualLimit = 10.0;

QString sizeText(quint64 bytes)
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

// Not modal for the application: the map stays usable.
QMessageBox *createQuestion(QMessageBox::Icon icon, const QString &title, const QString &text, QWidget *parent)
{
    QMessageBox *box = new QMessageBox(icon, title, text, QMessageBox::NoButton, parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    return box;
}
}

MapStorageWidget::MapStorageWidget(QWidget *parent)
    : QGroupBox(parent), storage(StandaloneMapStorage::instance())
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    this->introduction = createTextLabel(QStringLiteral("mapStorageIntroduction"), this);
    layout->addWidget(this->introduction);
    buildSection(this->sections[0], Kind::Terrain, QStringLiteral("terrain"));
    buildSection(this->sections[1], Kind::Raster, QStringLiteral("tiles"));

    QHBoxLayout *limit = new QHBoxLayout();
    this->limit_check = new QCheckBox(this);
    this->limit_check->setObjectName(QStringLiteral("tilesLimit"));
    this->limit_value = new QDoubleSpinBox(this);
    this->limit_value->setObjectName(QStringLiteral("tilesLimitValue"));
    this->limit_value->setRange(SmallestLimit, LargestLimit);
    this->limit_value->setDecimals(1);
    this->limit_value->setSuffix(QStringLiteral(" GB"));
    limit->addWidget(this->limit_check);
    limit->addWidget(this->limit_value);
    limit->addStretch();
    layout->addLayout(limit);
    this->limit_help = createTextLabel(QStringLiteral("tilesLimitHelp"), this);
    layout->addWidget(this->limit_help);

    connect(this->limit_check, &QCheckBox::toggled, this, [this](bool limited)
    {
        if (limited)
        {
            // Not below what is there, so that a click alone deletes nothing.
            const double used = double(this->storage.state(Kind::Raster).used_bytes.value_or(0)) / BytesPerGigabyte;
            const QSignalBlocker blocker(this->limit_value);
            this->limit_value->setValue(std::max(UsualLimit, std::ceil(used * 1.5)));
        }
        limitEdited();
    });
    // Only a finished number counts: a limit deletes tiles.
    connect(this->limit_value, &QDoubleSpinBox::editingFinished, this, &MapStorageWidget::limitEdited);
    connect(&this->storage, &StandaloneMapStorage::changed, this, &MapStorageWidget::refresh);
    refreshLimit();
    retranslate();
}

void MapStorageWidget::buildSection(Section &section, Kind kind, const QString &object_name)
{
    QVBoxLayout *layout = new QVBoxLayout();
    layout->setContentsMargins(0, SectionSpacing, 0, 0);
    section.kind = kind;
    section.title = createTextLabel(object_name + QStringLiteral("Title"), this);
    QFont font = section.title->font();
    font.setBold(true);
    section.title->setFont(font);
    layout->addWidget(section.title);
    section.folder = createTextLabel(object_name + QStringLiteral("Folder"), this);
    section.folder->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(section.folder);
    section.space = createTextLabel(object_name + QStringLiteral("Space"), this);
    layout->addWidget(section.space);

    QHBoxLayout *buttons = new QHBoxLayout();
    const auto addButton = [this, buttons, &object_name](const char *name)
    {
        QPushButton *button = new QPushButton(this);
        button->setObjectName(object_name + QLatin1String(name));
        buttons->addWidget(button);
        return button;
    };
    section.change_button = addButton("Change");
    section.default_button = addButton("Default");
    section.clear_button = addButton("Clear");
    buttons->addStretch();
    layout->addLayout(buttons);

    section.status = createTextLabel(object_name + QStringLiteral("Status"), this);
    layout->addWidget(section.status);
    QHBoxLayout *running = new QHBoxLayout();
    section.progress = new QProgressBar(this);
    section.progress->setObjectName(object_name + QStringLiteral("Progress"));
    section.abort_button = new QPushButton(this);
    section.abort_button->setObjectName(object_name + QStringLiteral("Abort"));
    running->addWidget(section.progress, 1);
    running->addWidget(section.abort_button);
    layout->addLayout(running);
    static_cast<QVBoxLayout *>(this->layout())->addLayout(layout);

    connect(section.change_button, &QPushButton::clicked, this, [this, kind] { chooseFolder(kind); });
    connect(section.default_button, &QPushButton::clicked, this,
            [this, kind] { askToMove(kind, StandaloneMapStorage::defaultFolder(kind)); });
    connect(section.clear_button, &QPushButton::clicked, this, [this, kind] { askToClear(kind); });
    connect(section.abort_button, &QPushButton::clicked, this, [this, kind] { this->storage.abort(kind); });
}

void MapStorageWidget::retranslate()
{
    setTitle(tr("Storage"));
    this->introduction->setText(tr("What AOWIS has downloaded is kept here, so that it is there at once the next time and without an internet connection."));
    this->sections[0].title->setText(tr("Terrain"));
    this->sections[1].title->setText(tr("Map tiles"));
    for (const Section &section : this->sections)
    {
        section.change_button->setText(tr("Change folder…"));
        section.default_button->setText(tr("Use default folder"));
        section.clear_button->setText(tr("Clear…"));
        section.abort_button->setText(tr("Abort"));
    }
    this->limit_check->setText(tr("Limit the size of map tiles to"));
    this->limit_help->setText(tr("When the limit is reached, the tiles that were not used for the longest time are deleted. Terrain is never deleted automatically."));
    refresh();
}

// --- What there is ----------------------------------------------------------------------

void MapStorageWidget::refresh()
{
    for (const Section &section : this->sections)
        refreshSection(section);
}

void MapStorageWidget::refreshSection(const Section &section)
{
    const StandaloneMapStorage::State &state = this->storage.state(section.kind);
    const bool working = state.work != Work::None;
    section.folder->setText(QDir::toNativeSeparators(state.folder));
    const QString unknown = QStringLiteral("…");
    section.space->setText(state.available
        ? tr("Used: %1. Free on this drive: %2.")
            .arg(state.used_bytes ? sizeText(*state.used_bytes) : unknown,
                 state.free_bytes ? sizeText(*state.free_bytes) : unknown)
        : tr("Not available"));
    section.space->setVisible(!working);
    section.change_button->setEnabled(!working);
    section.default_button->setVisible(!state.is_default);
    section.default_button->setEnabled(!working);
    section.clear_button->setEnabled(!working && state.available && state.used_bytes.value_or(1) > 0);

    const QString text = statusText(section.kind);
    section.status->setText(text);
    section.status->setVisible(!text.isEmpty());
    // Without a percentage the bar only shows that something is going on.
    const bool counted = state.progress.stage == Stage::Copying && state.progress.bytes_total > 0;
    section.progress->setRange(0, counted ? ProgressSteps : 0);
    if (counted)
        section.progress->setValue(int(std::lround(double(ProgressSteps) * double(state.progress.bytes_done)
                                                   / double(state.progress.bytes_total))));
    section.progress->setVisible(working);
    section.abort_button->setVisible(state.work == Work::Moving && state.progress.stage != Stage::Deleting);
    section.abort_button->setEnabled(!state.aborting);
}

QString MapStorageWidget::statusText(Kind kind) const
{
    const StandaloneMapStorage::State &state = this->storage.state(kind);
    QStringList lines;
    switch (state.work)
    {
    case Work::Preparing: return tr("Changing the folder");
    case Work::Clearing: return tr("Deleting");
    case Work::Finishing: return tr("Finishing what was interrupted the last time");
    case Work::Moving:
        if (state.aborting && state.progress.stage != Stage::Deleting) return tr("Aborting");
        switch (state.progress.stage)
        {
        case Stage::Counting: return tr("Looking what there is to move");
        case Stage::Copying:
            lines << tr("Copying and checking: %1 of %2")
                         .arg(sizeText(state.progress.bytes_done), sizeText(state.progress.bytes_total));
            break;
        case Stage::Waiting: return tr("Waiting until running downloads have finished");
        case Stage::Deleting: return tr("Deleting the files that are not needed any more");
        }
        if (state.remaining_seconds)
            lines << stormRemainingText(*state.remaining_seconds);
        return lines.join(QLatin1Char('\n'));
    case Work::None: break;
    }
    if (!state.available)
        lines << (kind == Kind::Terrain
            ? tr("This folder is not available. Connect its drive, or choose another folder. Until then there is no terrain, and storms cannot be calculated.")
            : tr("This folder is not available. Connect its drive, or choose another folder. Until then map tiles are loaded from the internet and not saved."));
    // That it once went well does not help now.
    if (state.available || state.last.outcome != Outcome::Done)
        if (const QString result = resultText(kind); !result.isEmpty())
            lines << result;
    return lines.join(QLatin1Char('\n'));
}

QString MapStorageWidget::resultText(Kind kind) const
{
    const StandaloneMapStorage::Result &last = this->storage.state(kind).last;
    if (last.work == Work::None)
        return {};
    if (last.outcome == Outcome::Done)
        return last.work == Work::Moving ? tr("All files were moved.")
            : last.work == Work::Clearing ? tr("All files were deleted.") : tr("The folder was changed.");
    if (last.outcome == Outcome::Canceled)
        return tr("Aborted. All files are where they were.");
    const QString path = QDir::toNativeSeparators(last.detail);
    QString reason;
    switch (last.problem)
    {
    case Problem::None: break;
    case Problem::UsedElsewhere: reason = tr("Another AOWIS application is using this folder."); break;
    case Problem::Overlap: reason = tr("This folder and another one that AOWIS uses are inside each other: %1").arg(path); break;
    case Problem::NoSpace: reason = tr("Too little space there: %1 more needed.").arg(sizeText(last.detail.toULongLong())); break;
    case Problem::CannotRead: reason = tr("Cannot read: %1").arg(path); break;
    case Problem::CannotWrite: reason = tr("Cannot write to: %1").arg(path); break;
    case Problem::Damaged: reason = tr("A copy differs from its original. The drive may be damaged: %1").arg(path); break;
    case Problem::NotSaved: reason = tr("The settings could not be saved."); break;
    case Problem::WrongFolder: reason = tr("This folder is used for other files of AOWIS: %1").arg(path); break;
    }
    if (last.work == Work::Clearing)
        return tr("Not all files were deleted.") + QLatin1Char(' ') + reason;
    return tr("The folder was not changed.") + QLatin1Char(' ') + reason;
}

// --- Changing the folder ----------------------------------------------------------------------

void MapStorageWidget::chooseFolder(Kind kind)
{
    QString start = QFileInfo(this->storage.state(kind).folder).absolutePath();
    if (this->storage.state(kind).is_default || !QFileInfo::exists(start))
        start = QDir::homePath();
    QFileDialog *dialog = new QFileDialog(this, kind == Kind::Terrain
        ? tr("Choose a folder for terrain") : tr("Choose a folder for map tiles"), start);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(QFileDialog::Directory);
    dialog->setOption(QFileDialog::ShowDirsOnly);
    connect(dialog, &QFileDialog::fileSelected, this, [this, kind](const QString &folder)
    {
        askToMove(kind, StandaloneMapStorage::targetFolder(kind, folder));
    });
    dialog->open();
}

void MapStorageWidget::askToMove(Kind kind, const QString &folder)
{
    const StandaloneMapStorage::State &state = this->storage.state(kind);
    if (state.work != Work::None || QDir(folder) == QDir(state.folder))
        return;
    const bool filled = StandaloneMapStorage::hasFiles(kind, folder);
    QStringList lines{tr("New folder: %1").arg(QDir::toNativeSeparators(folder))};
    if (filled)
        lines << tr("There are files from an earlier use in it. They are used again.");
    if (!state.available)
        lines << tr("The present folder is not available, so its files cannot be moved. They stay where they are.");
    else
        lines << (state.used_bytes
            ? tr("Shall the existing files (%1) be moved there? You can go on working meanwhile. Otherwise they stay in the present folder and are not used any more.")
                .arg(sizeText(*state.used_bytes))
            : tr("Shall the existing files be moved there? You can go on working meanwhile. Otherwise they stay in the present folder and are not used any more."));
    QMessageBox *box = createQuestion(QMessageBox::Question,
        kind == Kind::Terrain ? tr("Change the folder for terrain") : tr("Change the folder for map tiles"),
        lines.join(QStringLiteral("\n\n")), this);
    if (state.available)
    {
        QPushButton *move = box->addButton(tr("Move files"), QMessageBox::AcceptRole);
        connect(move, &QPushButton::clicked, &this->storage,
                [this, kind, folder] { this->storage.changeFolder(kind, folder, true); });
        box->setDefaultButton(move);
    }
    QPushButton *leave = box->addButton(!state.available ? tr("Change folder")
        : filled ? tr("Do not move") : tr("Start empty"), QMessageBox::DestructiveRole);
    connect(leave, &QPushButton::clicked, &this->storage,
            [this, kind, folder] { this->storage.changeFolder(kind, folder, false); });
    box->setEscapeButton(box->addButton(QMessageBox::Cancel));
    box->open();
}

// --- Deleting --------------------------------------------------------------------------------

void MapStorageWidget::askToClear(Kind kind)
{
    const StandaloneMapStorage::State &state = this->storage.state(kind);
    const QString size = state.used_bytes ? sizeText(*state.used_bytes) : QString();
    QStringList lines;
    if (!size.isEmpty())
        lines << tr("Files that will be deleted: %1").arg(size);
    lines << (kind == Kind::Terrain
        ? tr("All terrain has to be downloaded again when it is needed, which can take long. A storm that is being calculated can fail. Saved storms and their results stay.")
        : tr("All map tiles are downloaded again when they are needed. Without an internet connection the background map stays empty."));
    QMessageBox *box = createQuestion(QMessageBox::Warning,
        kind == Kind::Terrain ? tr("Delete all terrain?") : tr("Delete all map tiles?"),
        lines.join(QStringLiteral("\n\n")), this);
    const QPushButton *confirm = box->addButton(tr("Delete"), QMessageBox::DestructiveRole);
    QPushButton *cancel = box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    connect(confirm, &QPushButton::clicked, &this->storage, [this, kind] { this->storage.clear(kind); });
    box->open();
}

void MapStorageWidget::refreshLimit()
{
    const quint64 limit = this->storage.tileLimit();
    const QSignalBlocker check_blocker(this->limit_check);
    const QSignalBlocker value_blocker(this->limit_value);
    this->limit_check->setChecked(limit != 0);
    this->limit_value->setValue(limit != 0 ? double(limit) / BytesPerGigabyte : UsualLimit);
    this->limit_value->setEnabled(limit != 0);
}

void MapStorageWidget::limitEdited()
{
    if (!this->limit_question.isNull()) // which took the focus away
        return;
    this->limit_value->setEnabled(this->limit_check->isChecked());
    const quint64 limit = this->limit_check->isChecked()
        ? quint64(std::llround(this->limit_value->value() * BytesPerGigabyte)) : 0;
    const quint64 former = this->storage.tileLimit();
    if (limit == former)
        return;
    const std::optional<quint64> used = this->storage.state(Kind::Raster).used_bytes;
    // Raised, or nothing to delete now.
    if (limit == 0 || (former != 0 && limit > former) || (used && *used <= limit))
    {
        applyLimit(limit);
        return;
    }
    QMessageBox *box = createQuestion(QMessageBox::Warning, tr("Delete map tiles?"),
        used ? tr("There are %1 of map tiles, more than the new limit of %2. The tiles that were not used for the longest time will be deleted.")
                   .arg(sizeText(*used), sizeText(limit))
             : tr("If there are more than %1 of map tiles, those that were not used for the longest time will be deleted.")
                   .arg(sizeText(limit)), this);
    this->limit_question = box;
    const QPushButton *confirm = box->addButton(tr("Set limit"), QMessageBox::AcceptRole);
    QPushButton *cancel = box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    connect(confirm, &QPushButton::clicked, this, [this, limit] { applyLimit(limit); });
    // Back to what counts, unless it was confirmed.
    connect(box, &QMessageBox::finished, this, [this]
    {
        this->limit_question.clear();
        refreshLimit();
    });
    box->open();
}

void MapStorageWidget::applyLimit(quint64 bytes)
{
    this->storage.setTileLimit(bytes);
    refreshLimit();
}

void MapStorageWidget::showEvent(QShowEvent *event)
{
    QGroupBox::showEvent(event);
    this->storage.setWatched(true);
}

void MapStorageWidget::hideEvent(QHideEvent *event)
{
    QGroupBox::hideEvent(event);
    this->storage.setWatched(false);
}

void MapStorageWidget::changeEvent(QEvent *event)
{
    QGroupBox::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && this->limit_help != nullptr)
        retranslate();
}
