#include "services/standalone_map_storage.h"

#include "config/gui_preferences.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QPointer>
#include <QSaveFile>
#include <QSemaphore>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUuid>

#include <algorithm>
#include <filesystem>

namespace
{
using Kind = StandaloneMapStorage::Kind;
using Outcome = Aowis::Map::CacheMove::Outcome;

constexpr int TickMs = 500;
constexpr qint64 LookEveryMs = 4000;
constexpr qint64 MeasureEveryMs = 30000;
// Reading a folder with millions of tiles takes a while; it is not to go on all the time.
constexpr qint64 MeasurePause = 20;
// The start does not wait longer for a drive that does not answer.
constexpr int StartWaitMs = 2000;
constexpr qint64 RemainingAfterMs = 3000;
constexpr unsigned CleanupTargetPercent = 85;

const QString PreferencesGroup = QStringLiteral("standalone_map_storage");
const QString TileLimitKey = QStringLiteral("tile_limit_bytes");
// In a chosen folder. Its id proves that the right drive is there: below the
// place where a drive belongs there can be an empty folder without it.
const QString MarkerName = QStringLiteral("aowis-map-storage.json");

QString kindName(Kind kind)
{
    return kind == Kind::Raster ? QStringLiteral("tiles") : QStringLiteral("terrain");
}

QString key(Kind kind, const char *name) { return kindName(kind) + QLatin1Char('_') + QLatin1String(name); }

QString subfolderName(Kind kind)
{
    return kind == Kind::Raster ? QStringLiteral("aowis-map-tiles") : QStringLiteral("aowis-terrain");
}

std::filesystem::path filePath(const QString &path) { return std::filesystem::path(path.toStdU16String()); }

QString absolute(const QString &path) { return QDir::cleanPath(QFileInfo(path).absoluteFilePath()); }

// Links resolved as far as the folder exists.
QString resolved(const QString &path)
{
    QString existing = absolute(path);
    QString rest;
    while (!QFileInfo::exists(existing) && !QDir(existing).isRoot())
    {
        const QFileInfo info(existing);
        rest = info.fileName() + (rest.isEmpty() ? QString() : QLatin1Char('/') + rest);
        existing = info.absolutePath();
    }
    const QString canonical = QFileInfo(existing).canonicalFilePath();
    return QDir::cleanPath((canonical.isEmpty() ? existing : canonical) + QLatin1Char('/') + rest);
}

Qt::CaseSensitivity pathCase()
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

bool samePath(const QString &a, const QString &b) { return resolved(a).compare(resolved(b), pathCase()) == 0; }

bool inside(const QString &path, const QString &folder)
{
    const QString prefix = resolved(folder) + QLatin1Char('/');
    return (resolved(path) + QLatin1Char('/')).startsWith(prefix, pathCase());
}

bool overlap(const QString &a, const QString &b) { return inside(a, b) || inside(b, a); }

QJsonObject readMarker(const QString &folder)
{
    QFile file(QDir(folder).filePath(MarkerName));
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool writeMarker(const QString &folder, Kind kind, const QString &id)
{
    QSaveFile file(QDir(folder).filePath(MarkerName));
    const QByteArray data = QJsonDocument(QJsonObject{{QStringLiteral("kind"), kindName(kind)},
                                                      {QStringLiteral("id"), id}}).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

StandaloneMapStorage::Problem problemOf(Aowis::Map::CacheMove::Problem problem)
{
    using From = Aowis::Map::CacheMove::Problem;
    using To = StandaloneMapStorage::Problem;
    switch (problem)
    {
    case From::None: return To::None;
    case From::UsedElsewhere: return To::UsedElsewhere;
    case From::Overlap: return To::Overlap;
    case From::NoSpace: return To::NoSpace;
    case From::CannotRead: return To::CannotRead;
    case From::CannotWrite: return To::CannotWrite;
    case From::Damaged: return To::Damaged;
    case From::NotSaved: return To::NotSaved;
    }
    return To::None;
}

QString detailOf(const Aowis::Map::CacheMove &move) { return QString::fromStdString(move.detail()); }
}

// --- What is remembered ------------------------------------------------------------------

// Records of folders: {"path": ..., "id": ...}; the id of the default folder is
// empty. "<kind>_folder" is the one in use, absent for the default one,
// "<kind>_copying" the target of an unfinished move, "<kind>_left" are folders
// whose files were moved but not all deleted yet.
namespace
{
template<typename Folder>
QJsonObject toJson(const Folder &folder)
{
    return {{QStringLiteral("path"), folder.path}, {QStringLiteral("id"), folder.id}};
}

template<typename Folder>
Folder fromJson(const QJsonValue &value)
{
    const QJsonObject json = value.toObject();
    return {json.value(QStringLiteral("path")).toString(), json.value(QStringLiteral("id")).toString()};
}
}

QString StandaloneMapStorage::defaultFolder(Kind kind)
{
#ifdef Q_OS_WIN
    // Terrain is disposable cache data. Do not put large Copernicus source and
    // normalized tile caches into Windows Roaming AppData. Qt's CacheLocation
    // resolves below AppData/Local and is the correct per-user storage class.
    const QStandardPaths::StandardLocation place = kind == Kind::Terrain
        ? QStandardPaths::CacheLocation : QStandardPaths::AppDataLocation;
#else
    const QStandardPaths::StandardLocation place = QStandardPaths::AppDataLocation;
#endif
    return absolute(QDir(QStandardPaths::writableLocation(place))
        .filePath(kind == Kind::Raster ? QStringLiteral("maptiles") : QStringLiteral("terrain")));
}

QString StandaloneMapStorage::targetFolder(Kind kind, const QString &chosen)
{
    const QString folder = absolute(chosen);
    if (samePath(folder, defaultFolder(kind)))
        return defaultFolder(kind);
    if (readMarker(folder).value(QStringLiteral("kind")).toString() == kindName(kind)
        || QFileInfo(folder).fileName().compare(subfolderName(kind), pathCase()) == 0)
        return folder;
    return QDir::cleanPath(QDir(folder).filePath(subfolderName(kind)));
}

bool StandaloneMapStorage::hasFiles(Kind kind, const QString &folder)
{
    return Aowis::Map::cacheFolderHasFiles(kind, filePath(folder));
}

StandaloneMapStorage::Folder StandaloneMapStorage::readFolder(Kind kind)
{
    const Folder folder = fromJson<Folder>(GuiPreferences::value(PreferencesGroup, key(kind, "folder")));
    return folder.path.isEmpty() || folder.id.isEmpty() ? Folder{defaultFolder(kind), {}} : folder;
}

bool StandaloneMapStorage::remember(Kind kind, const Folder &current, const std::optional<Folder> &left)
{
    QJsonObject changes;
    QStringList removed{key(kind, "copying")};
    if (current.id.isEmpty()) removed << key(kind, "folder");
    else changes.insert(key(kind, "folder"), toJson(current));
    // The present folder must never be among those whose files are deleted.
    QJsonArray folders;
    for (const QJsonValue &value : GuiPreferences::value(PreferencesGroup, key(kind, "left")).toArray())
        if (!samePath(fromJson<Folder>(value).path, current.path)
            && (!left || !samePath(fromJson<Folder>(value).path, left->path)))
            folders.append(value);
    if (left)
        folders.append(toJson(*left));
    if (folders.isEmpty()) removed << key(kind, "left");
    else changes.insert(key(kind, "left"), folders);
    return GuiPreferences::update(PreferencesGroup, changes, removed);
}

void StandaloneMapStorage::keepLeft(Kind kind, const std::function<bool(const Folder &)> &keep)
{
    const QJsonArray before = GuiPreferences::value(PreferencesGroup, key(kind, "left")).toArray();
    QJsonArray after;
    for (const QJsonValue &value : before)
        if (keep(fromJson<Folder>(value)))
            after.append(value);
    if (after.isEmpty() && !before.isEmpty())
        (void)GuiPreferences::update(PreferencesGroup, {}, {key(kind, "left")});
    else if (after != before)
        (void)GuiPreferences::update(PreferencesGroup, {{key(kind, "left"), after}});
}

bool StandaloneMapStorage::present(const Folder &folder)
{
    return folder.id.isEmpty() || readMarker(folder.path).value(QStringLiteral("id")).toString() == folder.id;
}

std::string StandaloneMapStorage::missingReason(const Folder &folder)
{
    // Shown by stormFailureText() in the language of the user.
    return "Terrain folder not available: " + QDir::toNativeSeparators(folder.path).toStdString();
}

// --- Start and end -------------------------------------------------------------------------

StandaloneMapStorage &StandaloneMapStorage::instance()
{
    static QPointer<StandaloneMapStorage> current;
    if (current.isNull())
        current = new StandaloneMapStorage(QCoreApplication::instance());
    return *current;
}

StandaloneMapStorage::StandaloneMapStorage(QObject *parent) : QObject(parent)
{
    this->workers.setMaxThreadCount(int(this->storages.size()));
    this->lookers.setMaxThreadCount(4);
    this->limiter.setMaxThreadCount(1);
    this->tile_limit = quint64(std::max(0.0, GuiPreferences::value(PreferencesGroup, TileLimitKey).toDouble()));

    const bool alone = lock();
    const std::shared_ptr<QSemaphore> opened = std::make_shared<QSemaphore>();
    for (const Kind kind : {Kind::Raster, Kind::Terrain})
    {
        Storage &entry = storage(kind);
        entry.kind = kind;
        entry.location = std::make_shared<Aowis::Map::CacheLocation>(kind);
        entry.location->close("Terrain folder is being opened");
        entry.folder = readFolder(kind);
        entry.state.folder = entry.folder.path;
        entry.state.is_default = entry.folder.id.isEmpty();
        // On a worker, because a drive that is away can take long to say so.
        this->lookers.start([location = entry.location, folder = entry.folder, opened]
        {
            if (present(folder)) location->open(filePath(folder.path), !folder.id.isEmpty());
            else location->close(missingReason(folder));
            opened->release();
        });
    }
    (void)opened->tryAcquire(int(this->storages.size()), StartWaitMs);
    for (Storage &entry : this->storages)
    {
        entry.state.available = entry.location->read() != nullptr;
        if (alone && entry.state.available)
            start(entry, Work::Finishing, [kind = entry.kind, location = entry.location, folder = entry.folder]
                                          (Move &move)
            {
                resume(kind, location, move, folder);
                return Finished{folder, {}};
            });
    }
    if (this->tile_limit != 0)
        setTileLimit(this->tile_limit);

    this->looked.start();
    connect(&this->timer, &QTimer::timeout, this, &StandaloneMapStorage::tick);
    this->timer.start(TickMs);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &StandaloneMapStorage::shutDown);
}

StandaloneMapStorage::~StandaloneMapStorage() { shutDown(); }

void StandaloneMapStorage::shutDown()
{
    this->ending = true;
    this->timer.stop();
    for (Storage &entry : this->storages)
    {
        if (entry.move) entry.move->stop();
        if (entry.stop_measuring) entry.stop_measuring->store(true);
    }
    this->limiter.clear();
    this->workers.waitForDone();
    this->lookers.waitForDone();
    this->limiter.waitForDone();
}

bool StandaloneMapStorage::lock()
{
    if (!this->lock_file)
    {
        const QString directory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (!QDir().mkpath(directory))
            return false;
        this->lock_file = std::make_unique<QLockFile>(QDir(directory).filePath(QStringLiteral("map-storage.lock")));
        // Only a lock whose application is gone may be taken over.
        this->lock_file->setStaleLockTime(0);
    }
    return this->lock_file->isLocked() || this->lock_file->tryLock(0);
}

StandaloneMapStorage::Storage &StandaloneMapStorage::storage(Kind kind)
{
    return this->storages[kind == Kind::Raster ? 0 : 1];
}

const std::shared_ptr<Aowis::Map::CacheLocation> &StandaloneMapStorage::location(Kind kind) const
{
    return this->storages[kind == Kind::Raster ? 0 : 1].location;
}

const StandaloneMapStorage::State &StandaloneMapStorage::state(Kind kind) const
{
    return this->storages[kind == Kind::Raster ? 0 : 1].state;
}

// --- Work ------------------------------------------------------------------------------------

void StandaloneMapStorage::changeFolder(Kind kind, const QString &folder, bool move)
{
    Storage &entry = storage(kind);
    if (entry.state.work != Work::None || this->ending)
        return;
    const QString to = absolute(folder);
    if (samePath(to, entry.folder.path))
        return;
    const Kind other_kind = kind == Kind::Raster ? Kind::Terrain : Kind::Raster;
    const Storage &other = storage(other_kind);
    for (const QString &taken : {entry.folder.path, other.folder.path, other.target,
                                 defaultFolder(kind), defaultFolder(other_kind)})
        if (!taken.isEmpty() && overlap(to, taken) && !(samePath(to, taken) && samePath(taken, defaultFolder(kind))))
        {
            refuse(entry, Work::Moving, Problem::Overlap, taken);
            return;
        }
    if (!lock())
    {
        refuse(entry, Work::Moving, Problem::UsedElsewhere, entry.folder.path);
        return;
    }
    entry.target = to;
    start(entry, move ? Work::Moving : Work::Preparing,
          [kind, location = entry.location, from = entry.folder, to, move](Move &work)
    {
        return change(kind, location, work, from, to, !move);
    });
}

StandaloneMapStorage::Finished StandaloneMapStorage::change(
    Kind kind, const std::shared_ptr<Aowis::Map::CacheLocation> &location, Move &move,
    const Folder &from, const QString &to, bool keep_files)
{
    const Work work = keep_files ? Work::Preparing : Work::Moving;
    Folder target{to, {}};
    if (!QDir().mkpath(to))
        return {from, {work, Outcome::Failed, Problem::CannotWrite, to}};
    bool marked = false;
    if (!samePath(to, defaultFolder(kind)))
    {
        const QJsonObject marker = readMarker(to);
        target.id = marker.value(QStringLiteral("id")).toString();
        if (!target.id.isEmpty() && marker.value(QStringLiteral("kind")).toString() != kindName(kind))
            return {from, {work, Outcome::Failed, Problem::WrongFolder, to}};
        if (target.id.isEmpty())
        {
            target.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            marked = writeMarker(to, kind, target.id);
            if (!marked)
            {
                QDir().rmdir(to);
                return {from, {work, Outcome::Failed, Problem::CannotWrite, to}};
            }
        }
    }
    if (keep_files)
    {
        if (!remember(kind, target, std::nullopt))
        {
            if (marked) leave(kind, target);
            return {from, {work, Outcome::Failed, Problem::NotSaved, {}}};
        }
        location->open(filePath(to), !target.id.isEmpty());
        return {target, {work, Outcome::Done, Problem::None, {}}};
    }
    // Copies in a folder that had files before are not told apart from those
    // after a crash. They do no harm there and are used the next time.
    const bool was_empty = !hasFiles(kind, to);
    if (was_empty && !GuiPreferences::update(PreferencesGroup, {{key(kind, "copying"), toJson(target)}}))
    {
        if (marked) leave(kind, target);
        return {from, {work, Outcome::Failed, Problem::NotSaved, {}}};
    }
    std::atomic_bool remembered{false};
    const Outcome outcome = move.move(*location, filePath(to), !target.id.isEmpty(), [&]
    {
        remembered.store(remember(kind, target, from));
        return remembered.load();
    });
    if (remembered.load())
    {
        // Canceled: the application ends, and resume() deletes the rest.
        if (outcome == Outcome::Done)
        {
            leave(kind, from);
            keepLeft(kind, [&from](const Folder &folder) { return !samePath(folder.path, from.path); });
        }
        return {target, {work, outcome, problemOf(move.problem()), detailOf(move)}};
    }
    if (outcome != Outcome::Canceled || !hasFiles(kind, to) || !was_empty)
    {
        (void)GuiPreferences::update(PreferencesGroup, {}, {key(kind, "copying")});
        if (marked) leave(kind, target);
    }
    return {from, {work, outcome, problemOf(move.problem()), detailOf(move)}};
}

void StandaloneMapStorage::leave(Kind kind, const Folder &folder)
{
    // Whatever else is there stays, and so does the marker with it.
    if (folder.id.isEmpty() || !present(folder) || hasFiles(kind, folder.path))
        return;
    QFile::remove(QDir(folder.path).filePath(MarkerName));
    QDir().rmdir(folder.path);
}

void StandaloneMapStorage::resume(Kind kind, const std::shared_ptr<Aowis::Map::CacheLocation> &location, Move &move,
                                  const Folder &current)
{
    const Folder copying = fromJson<Folder>(GuiPreferences::value(PreferencesGroup, key(kind, "copying")));
    if (!copying.path.isEmpty())
    {
        if (samePath(copying.path, current.path))
            (void)GuiPreferences::update(PreferencesGroup, {}, {key(kind, "copying")});
        else if (present(copying) && move.discard(kind, filePath(copying.path)) == Outcome::Done)
        {
            leave(kind, copying);
            (void)GuiPreferences::update(PreferencesGroup, {}, {key(kind, "copying")});
        }
    }
    keepLeft(kind, [&](const Folder &folder)
    {
        if (folder.path.isEmpty() || overlap(folder.path, current.path))
            return false;
        if (!present(folder) || move.finish(kind, filePath(folder.path), filePath(current.path)) != Outcome::Done)
            return true; // the next time
        leave(kind, folder);
        return false;
    });
    if (location->read())
        (void)move.sweep(kind, filePath(current.path));
}

void StandaloneMapStorage::clear(Kind kind)
{
    Storage &entry = storage(kind);
    if (entry.state.work != Work::None || this->ending)
        return;
    if (!lock())
    {
        refuse(entry, Work::Clearing, Problem::UsedElsewhere, entry.folder.path);
        return;
    }
    start(entry, Work::Clearing, [location = entry.location, folder = entry.folder](Move &move)
    {
        const Outcome outcome = move.clear(*location);
        return Finished{folder, {Work::Clearing, outcome, problemOf(move.problem()), detailOf(move)}};
    });
}

void StandaloneMapStorage::abort(Kind kind)
{
    Storage &entry = storage(kind);
    if (!entry.move)
        return;
    entry.move->cancel();
    entry.state.aborting = true;
    emit changed();
}

void StandaloneMapStorage::refuse(Storage &entry, Work work, Problem problem, const QString &detail)
{
    entry.state.last = {work, Outcome::Failed, problem, detail};
    emit changed();
}

void StandaloneMapStorage::start(Storage &entry, Work work, const std::function<Finished(Move &)> &run)
{
    if (entry.stop_measuring)
        entry.stop_measuring->store(true);
    entry.move = std::make_shared<Move>();
    entry.copying.invalidate();
    entry.state.work = work;
    entry.state.aborting = false;
    entry.state.progress = {};
    entry.state.remaining_seconds.reset();
    entry.state.last = {};
    this->workers.start([this, kind = entry.kind, work, run, move = entry.move]
    {
        const Finished finished = run(*move);
        QMetaObject::invokeMethod(this, [this, kind, work, finished] { finish(storage(kind), work, finished); },
                                  Qt::QueuedConnection);
    });
    emit changed();
}

void StandaloneMapStorage::finish(Storage &entry, Work work, const Finished &finished)
{
    entry.move.reset();
    entry.target.clear();
    entry.folder = finished.folder;
    entry.state.folder = entry.folder.path;
    entry.state.is_default = entry.folder.id.isEmpty();
    entry.state.available = entry.location->read() != nullptr;
    entry.state.work = Work::None;
    entry.state.aborting = false;
    entry.state.remaining_seconds.reset();
    if (work != Work::Finishing)
    {
        entry.state.last = finished.result;
        if (finished.result.outcome == Outcome::Failed)
            qWarning().noquote() << "Map storage:" << kindName(entry.kind) << "problem"
                                 << int(finished.result.problem) << finished.result.detail;
        entry.state.used_bytes.reset();
        entry.state.free_bytes.reset();
    }
    entry.measured.invalidate();
    look(entry);
    emit changed();
}

quint64 StandaloneMapStorage::tileLimit() const { return this->tile_limit; }

void StandaloneMapStorage::setTileLimit(quint64 bytes)
{
    if (bytes != this->tile_limit)
    {
        this->tile_limit = bytes;
        if (!GuiPreferences::update(PreferencesGroup,
                bytes != 0 ? QJsonObject{{TileLimitKey, double(bytes)}} : QJsonObject(),
                bytes != 0 ? QStringList() : QStringList{TileLimitKey}))
            refuse(storage(Kind::Raster), Work::Preparing, Problem::NotSaved, {});
        emit changed();
    }
    this->limiter.clear();
    // Can wait for a cleanup that is under way.
    this->limiter.start([this, location = location(Kind::Raster), bytes]
    {
        Aowis::Map::CacheStoragePolicy policy;
        policy.maximum_bytes = bytes;
        policy.cleanup_target_percent = CleanupTargetPercent;
        if (!location->setStoragePolicy(policy))
            qWarning() << "Unable to apply the size limit for map tiles";
        QMetaObject::invokeMethod(this, [this] { storage(Kind::Raster).measured.invalidate(); }, Qt::QueuedConnection);
    });
}

// --- What there is ------------------------------------------------------------------------------

void StandaloneMapStorage::setWatched(bool watched)
{
    this->watched = watched;
    for (Storage &entry : this->storages)
    {
        if (watched) look(entry);
        else if (entry.stop_measuring) entry.stop_measuring->store(true);
    }
}

void StandaloneMapStorage::tick()
{
    const bool time_to_look = this->looked.hasExpired(LookEveryMs);
    if (time_to_look)
        this->looked.restart();
    for (Storage &entry : this->storages)
    {
        if (entry.move) updateProgress(entry);
        if (time_to_look) look(entry);
        if (this->watched) measure(entry);
    }
}

void StandaloneMapStorage::updateProgress(Storage &entry)
{
    State &state = entry.state;
    const Move::Stage stage = state.progress.stage;
    state.progress = entry.move->progress();
    if (state.progress.stage != stage)
        state.remaining_seconds.reset();
    if (state.progress.stage == Move::Stage::Copying)
    {
        if (!entry.copying.isValid())
            entry.copying.start();
        const double done = double(state.progress.bytes_done);
        if (entry.copying.elapsed() >= RemainingAfterMs && done > 0.0)
            state.remaining_seconds = double(entry.copying.elapsed()) / 1000.0
                * (double(state.progress.bytes_total) - done) / done;
    }
    emit changed();
}

void StandaloneMapStorage::look(Storage &entry)
{
    // The default folder is always there; MAP creates it.
    if (entry.looking || entry.state.work != Work::None || this->ending
        || (entry.folder.id.isEmpty() && !this->watched))
        return;
    entry.looking = true;
    this->lookers.start([this, kind = entry.kind, folder = entry.folder, with_space = this->watched]
    {
        const bool there = present(folder);
        std::optional<quint64> free;
        if (there && with_space)
        {
            QString existing = folder.path;
            while (!QFileInfo::exists(existing) && !QDir(existing).isRoot())
                existing = QFileInfo(existing).absolutePath();
            const QStorageInfo info(existing);
            if (info.isValid() && info.isReady())
                free = quint64(std::max<qint64>(0, info.bytesAvailable()));
        }
        QMetaObject::invokeMethod(this, [this, kind, folder, there, free]
        {
            Storage &found = storage(kind);
            found.looking = false;
            // Meanwhile it can be another folder, or files are on their way.
            if (found.state.work != Work::None || found.folder.path != folder.path || found.folder.id != folder.id)
                return;
            if (free) found.state.free_bytes = free;
            const bool open = found.location->read() != nullptr;
            if (there && !open)
            {
                found.looking = true;
                this->lookers.start([this, kind, folder, location = found.location]
                {
                    location->open(filePath(folder.path), !folder.id.isEmpty());
                    QMetaObject::invokeMethod(this, [this, kind]
                    {
                        Storage &opened = storage(kind);
                        opened.looking = false;
                        opened.state.available = opened.location->read() != nullptr;
                        opened.measured.invalidate();
                        emit changed();
                    }, Qt::QueuedConnection);
                });
            }
            else if (!there && open)
            {
                qWarning().noquote() << "Map storage is not available:" << folder.path;
                found.location->close(missingReason(folder));
            }
            found.state.available = there;
            if (!there)
            {
                found.state.used_bytes.reset();
                found.state.free_bytes.reset();
            }
            emit changed();
        }, Qt::QueuedConnection);
    });
}

void StandaloneMapStorage::measure(Storage &entry)
{
    if (entry.measuring || !entry.state.available || entry.state.work != Work::None || this->ending
        || (entry.measured.isValid() && !entry.measured.hasExpired(entry.measure_after_ms)))
        return;
    entry.measuring = true;
    entry.stop_measuring = std::make_shared<std::atomic_bool>(false);
    this->lookers.start([this, kind = entry.kind, folder = entry.folder, stop = entry.stop_measuring]
    {
        QElapsedTimer duration;
        duration.start();
        const Aowis::Map::CacheFolderSize size = Aowis::Map::cacheFolderSize(
            kind, filePath(folder.path), [stop] { return stop->load(); });
        QMetaObject::invokeMethod(this, [this, kind, folder, size, stop, elapsed = duration.elapsed()]
        {
            Storage &found = storage(kind);
            found.measuring = false;
            if (stop->load() || found.state.work != Work::None || found.folder.path != folder.path)
                return;
            found.measure_after_ms = std::max(MeasureEveryMs, elapsed * MeasurePause);
            found.measured.start();
            // Something is unreadable: the rest is still a good answer.
            found.state.used_bytes = size.bytes;
            emit changed();
        }, Qt::QueuedConnection);
    });
}
