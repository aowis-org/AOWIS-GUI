#pragma once

#include <aowis/map/cache_location.h>
#include <aowis/map/cache_move.h>

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QTimer>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QLockFile;

// The folders in which the Standalone application keeps map tiles and terrain.
// All readers of the embedded MAP share the two locations, so a folder changes
// for all of them at once. What was chosen is remembered in the GUI preferences;
// what is slow runs on worker threads. GUI thread only, except for location().
// See docs/STANDALONE_MAP_STORAGE.md.
class StandaloneMapStorage final : public QObject
{
    Q_OBJECT
public:
    using Kind = Aowis::Map::CacheLocationKind;
    using Move = Aowis::Map::CacheMove;

    enum class Work { None, Preparing, Moving, Clearing, Finishing };
    // How the last work that the user started ended.
    enum class Problem
    {
        None, UsedElsewhere, Overlap, NoSpace, CannotRead, CannotWrite, Damaged, NotSaved,
        WrongFolder // it belongs to the other kind of files
    };
    struct Result
    {
        Work work = Work::None; // None: nothing to report
        Move::Outcome outcome = Move::Outcome::Done;
        Problem problem = Problem::None;
        QString detail; // a file or folder, for NoSpace the missing bytes
    };
    struct State
    {
        QString folder;
        bool is_default = true;
        bool available = true;
        // Only known while somebody watches.
        std::optional<quint64> used_bytes;
        std::optional<quint64> free_bytes;
        Work work = Work::None;
        bool aborting = false;
        Move::Progress progress;
        std::optional<double> remaining_seconds;
        Result last;
    };

    static StandaloneMapStorage &instance();
    ~StandaloneMapStorage() override;

    const std::shared_ptr<Aowis::Map::CacheLocation> &location(Kind kind) const;
    const State &state(Kind kind) const;

    // Where the files go when the user picks this folder: into a subfolder that
    // tells what it is, unless the folder is such a one already.
    static QString targetFolder(Kind kind, const QString &chosen);
    static QString defaultFolder(Kind kind);
    static bool hasFiles(Kind kind, const QString &folder);

    // To targetFolder(), or back to defaultFolder(). Without move the files of
    // the present folder stay there.
    void changeFolder(Kind kind, const QString &folder, bool move);
    void clear(Kind kind);
    void abort(Kind kind);

    // Tiles that were not used for the longest time are deleted at this size.
    quint64 tileLimit() const; // 0: none
    void setTileLimit(quint64 bytes);

    // Measures sizes and free space from time to time while true.
    void setWatched(bool watched);

signals:
    void changed();

private:
    struct Folder
    {
        QString path;
        QString id; // of the marker file; empty for the default folder
    };
    struct Storage
    {
        Kind kind = Kind::Raster;
        std::shared_ptr<Aowis::Map::CacheLocation> location;
        Folder folder;
        QString target; // while it changes
        State state;
        std::shared_ptr<Move> move;
        QElapsedTimer copying;
        bool looking = false;
        bool measuring = false;
        QElapsedTimer measured;
        qint64 measure_after_ms = 0;
        std::shared_ptr<std::atomic_bool> stop_measuring;
    };
    struct Finished
    {
        Folder folder;
        Result result;
    };

    explicit StandaloneMapStorage(QObject *parent);
    Storage &storage(Kind kind);

    static bool present(const Folder &folder);
    static std::string missingReason(const Folder &folder);
    static Folder readFolder(Kind kind);
    static bool remember(Kind kind, const Folder &current, const std::optional<Folder> &left);
    static void keepLeft(Kind kind, const std::function<bool(const Folder &)> &keep);
    static Finished change(Kind kind, const std::shared_ptr<Aowis::Map::CacheLocation> &location, Move &move,
                           const Folder &from, const QString &to, bool keep_files);
    // What an earlier run of the application did not get done.
    static void resume(Kind kind, const std::shared_ptr<Aowis::Map::CacheLocation> &location, Move &move,
                       const Folder &current);
    static void leave(Kind kind, const Folder &folder);

    bool lock();
    void start(Storage &storage, Work work, const std::function<Finished(Move &)> &run);
    void finish(Storage &storage, Work work, const Finished &finished);
    void refuse(Storage &storage, Work work, Problem problem, const QString &detail);
    void look(Storage &storage);
    void measure(Storage &storage);
    void tick();
    void updateProgress(Storage &storage);
    void shutDown();

    std::array<Storage, 2> storages;
    std::unique_ptr<QLockFile> lock_file;
    QTimer timer;
    QElapsedTimer looked;
    bool watched = false;
    bool ending = false;
    quint64 tile_limit = 0;
    QThreadPool workers; // moving and deleting
    QThreadPool lookers; // short questions to the drives, and measuring
    QThreadPool limiter; // one at a time, in order
};
