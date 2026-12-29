// The folders for terrain and map tiles of Standalone, and their settings:
// moving, starting empty, a drive that is away, and what a crash leaves behind.
#include "config/gui_preferences.h"
#include "services/standalone_map_storage.h"
#include "settings/map_storage_widget.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>

#include <functional>
#include <iostream>

namespace
{
using Storage = StandaloneMapStorage;
using Kind = Storage::Kind;
using Outcome = Aowis::Map::CacheMove::Outcome;

int failures = 0;

bool check(bool valid, const char *message)
{
    if (!valid)
    {
        ++failures;
        std::cerr << "standalone_map_storage: " << message << '\n';
    }
    return valid;
}

bool waitFor(const std::function<bool()> &finished, int timeout_ms = 20000)
{
    QElapsedTimer timer;
    timer.start();
    while (!finished() && timer.elapsed() < timeout_ms)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(2);
    }
    return finished();
}

bool idle()
{
    return Storage::instance().state(Kind::Raster).work == Storage::Work::None
        && Storage::instance().state(Kind::Terrain).work == Storage::Work::None;
}

void restart()
{
    delete &Storage::instance();
    check(waitFor(idle), "ready after a restart");
}

bool write(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
        && file.write(data) == data.size();
}

QString tile(const QString &folder, int x) { return QStringLiteral("%1/osm/10/%2/7.png").arg(folder).arg(x); }
QString source(const QString &folder) { return folder + QStringLiteral("/providers/copernicus/glo30/N50.tif"); }
QString height(const QString &folder) { return folder + QStringLiteral("/normalized/v2/copernicus-glo30/14/1/2.aowterrain"); }

QJsonValue preference(const char *name)
{
    return GuiPreferences::value(QStringLiteral("standalone_map_storage"), QLatin1String(name));
}

void checkFolders(const QString &disk)
{
    Storage &storage = Storage::instance();
    check(waitFor(idle), "ready");
    const QString tiles = Storage::defaultFolder(Kind::Raster);
    const QString terrain = Storage::defaultFolder(Kind::Terrain);
    check(storage.state(Kind::Raster).is_default && storage.state(Kind::Raster).available
              && storage.location(Kind::Terrain)->read() != nullptr, "the default folders at first");
    check(write(tile(tiles, 1), "one") && write(tile(tiles, 2), "two") && write(source(terrain), "source")
              && write(height(terrain), "height"), "files to move");

    // Both kinds in one folder that the user picked.
    const QString new_tiles = Storage::targetFolder(Kind::Raster, disk);
    const QString new_terrain = Storage::targetFolder(Kind::Terrain, disk);
    check(new_tiles == disk + QStringLiteral("/aowis-map-tiles")
              && new_terrain == disk + QStringLiteral("/aowis-terrain"), "each has a folder of its own");
    check(Storage::targetFolder(Kind::Terrain, terrain) == terrain, "the default folder is taken as it is");
    storage.changeFolder(Kind::Raster, new_tiles, true);
    storage.changeFolder(Kind::Terrain, new_terrain, true);
    check(waitFor(idle) && storage.state(Kind::Raster).last.outcome == Outcome::Done
              && storage.state(Kind::Terrain).last.outcome == Outcome::Done, "both are moved");
    check(QFile::exists(tile(new_tiles, 1)) && QFile::exists(tile(new_tiles, 2)) && QFile::exists(source(new_terrain))
              && QFile::exists(height(new_terrain)) && !QFile::exists(tile(tiles, 1)) && !QFile::exists(source(terrain)),
          "with their files");
    check(storage.state(Kind::Raster).folder == new_tiles && !storage.state(Kind::Raster).is_default
              && storage.location(Kind::Raster)->read()->root.string() == new_tiles.toStdString(), "and used from there");
    check(preference("tiles_copying").isUndefined() && preference("tiles_left").isUndefined(), "nothing is unfinished");
    check(Storage::targetFolder(Kind::Raster, new_tiles) == new_tiles, "a storage folder is taken as it is");

    storage.changeFolder(Kind::Raster, new_terrain + QStringLiteral("/aowis-map-tiles"), true);
    check(idle() && storage.state(Kind::Raster).last.problem == Storage::Problem::Overlap
              && storage.state(Kind::Raster).folder == new_tiles, "not inside the other folder");

    restart();
    Storage &again = Storage::instance();
    check(again.state(Kind::Terrain).folder == new_terrain && again.state(Kind::Terrain).available, "remembered");

    // The drive is away: an empty folder can be left in its place.
    const QString away = disk + QStringLiteral("-away");
    check(QDir().rename(disk, away) && QDir().mkpath(new_terrain), "disconnect");
    check(waitFor([&] { return !again.state(Kind::Terrain).available && !again.state(Kind::Raster).available; }),
          "a missing drive is noticed");
    check(again.location(Kind::Terrain)->read() == nullptr
              && QString::fromStdString(again.location(Kind::Terrain)->closedReason())
                     == QStringLiteral("Terrain folder not available: ") + new_terrain, "and why there is no terrain");
    restart();
    Storage &without = Storage::instance();
    check(!without.state(Kind::Terrain).available && without.state(Kind::Terrain).folder == new_terrain,
          "the same after a start without the drive");
    check(QDir(new_terrain).isEmpty(), "nothing is written to its place");
    check(QDir(disk).removeRecursively() && QDir().rename(away, disk), "connect");
    check(waitFor([&] { return without.location(Kind::Terrain)->read() && without.location(Kind::Raster)->read(); }),
          "it comes back by itself");

    // Back, leaving the files there; then the folder with files again.
    without.changeFolder(Kind::Raster, tiles, false);
    check(waitFor(idle) && without.state(Kind::Raster).is_default && QFile::exists(tile(new_tiles, 1))
              && !QFile::exists(tile(tiles, 1)), "start empty");
    check(write(tile(tiles, 3), "three"), "a new tile");
    without.changeFolder(Kind::Raster, new_tiles, true);
    check(waitFor(idle) && QFile::exists(tile(new_tiles, 1)) && QFile::exists(tile(new_tiles, 3))
              && !QFile::exists(tile(tiles, 3)), "moved to those that were left there");
    without.changeFolder(Kind::Raster, tiles, true);
    check(waitFor(idle) && QFile::exists(tile(tiles, 1)) && !QFileInfo::exists(new_tiles),
          "a folder of ours is gone when it is empty");

    // A folder that cannot be written to.
    const QString blocked = disk + QStringLiteral("/file");
    check(write(blocked, "x"), "a file instead of a folder");
    without.changeFolder(Kind::Raster, blocked + QStringLiteral("/aowis-map-tiles"), true);
    check(waitFor(idle) && without.state(Kind::Raster).last.problem == Storage::Problem::CannotWrite
              && without.state(Kind::Raster).is_default && QFile::exists(tile(tiles, 1)), "refused, nothing changed");

    without.clear(Kind::Terrain);
    check(waitFor(idle) && without.state(Kind::Terrain).last.outcome == Outcome::Done
              && !QFile::exists(source(new_terrain)) && !QFile::exists(height(new_terrain))
              && QFile::exists(new_terrain + QStringLiteral("/aowis-map-storage.json")), "cleared, still the same folder");
}

void checkInterrupted(const QString &disk)
{
    const QString group = QStringLiteral("standalone_map_storage");
    const QString tiles = Storage::defaultFolder(Kind::Raster);
    const auto folder = [](const QString &path, const QString &id)
    {
        return QJsonObject{{QStringLiteral("path"), path}, {QStringLiteral("id"), id}};
    };
    const auto marked = [](const QString &path, const QByteArray &id)
    {
        return write(path + QStringLiteral("/aowis-map-storage.json"), "{\"kind\":\"tiles\",\"id\":\"" + id + "\"}");
    };
    // While copying: the copies are deleted, the originals count.
    const QString half = disk + QStringLiteral("/half/aowis-map-tiles");
    check(marked(half, "h") && write(tile(half, 1), "one") && write(tile(half, 9) + QStringLiteral(".aowis-copy"), "ni"),
          "half a copy");
    delete &Storage::instance();
    check(GuiPreferences::update(group, {{QStringLiteral("tiles_copying"), folder(half, QStringLiteral("h"))}}), "a record");
    check(waitFor([] { return idle(); }) && !QFileInfo::exists(half) && QFile::exists(tile(tiles, 1))
              && preference("tiles_copying").isUndefined(), "an unfinished copy is deleted");
    // While deleting the originals: what is missing is still brought along.
    const QString old = disk + QStringLiteral("/old/aowis-map-tiles");
    check(marked(old, "o") && write(tile(old, 1), "one") && write(tile(old, 8), "eight"), "originals that are left");
    delete &Storage::instance();
    check(GuiPreferences::update(group, {{QStringLiteral("tiles_left"),
        QJsonArray{folder(old, QStringLiteral("o")), folder(disk + QStringLiteral("/gone"), QStringLiteral("g"))}}}), "a record");
    check(waitFor([] { return idle(); }) && !QFileInfo::exists(old) && QFile::exists(tile(tiles, 8)),
          "the rest is moved");
    check(preference("tiles_left").toArray().size() == 1, "a drive that is away has to wait");
    check(GuiPreferences::update(group, {}, {QStringLiteral("tiles_left")}), "clean up");
}

void checkWidget(const QString &disk)
{
    Storage &storage = Storage::instance();
    MapStorageWidget widget;
    widget.resize(700, 600);
    widget.show();
    const auto button = [&widget](const char *name) { return widget.findChild<QPushButton *>(QLatin1String(name)); };
    const auto label = [&widget](const char *name) { return widget.findChild<QLabel *>(QLatin1String(name)); };
    const auto answer = [&widget](const QString &text)
    {
        QMessageBox *box = widget.findChild<QMessageBox *>();
        if (box == nullptr)
            return false;
        for (QAbstractButton *option : box->buttons())
            if (option->text().remove(QLatin1Char('&')) == text)
            {
                option->click();
                return waitFor([&widget] { return widget.findChild<QMessageBox *>() == nullptr; });
            }
        return false;
    };
    const auto choose = [&](const char *name, const QString &folder)
    {
        button(name)->click();
        QFileDialog *dialog = widget.findChild<QFileDialog *>();
        if (dialog == nullptr)
            return false;
        emit dialog->fileSelected(folder);
        dialog->close();
        return waitFor([&widget] { return widget.findChild<QFileDialog *>() == nullptr; });
    };
    check(waitFor([&] { return storage.state(Kind::Raster).used_bytes && storage.state(Kind::Raster).free_bytes; }),
          "sizes are measured while the settings are open");
    check(!label("tilesSpace")->text().contains(QStringLiteral("…")) && button("tilesDefault")->isHidden()
              && !button("terrainDefault")->isHidden(), "and shown");

    check(choose("tilesChange", disk), "asks for a folder");
    const QMessageBox *question = widget.findChild<QMessageBox *>();
    check(question != nullptr && question->defaultButton() != nullptr
              && question->defaultButton()->text().remove(QLatin1Char('&')) == QStringLiteral("Move files"), "move is the suggestion");
    check(answer(QStringLiteral("Cancel")) && idle() && storage.state(Kind::Raster).is_default, "nothing happens");
    check(choose("tilesChange", disk) && answer(QStringLiteral("Move files")) && waitFor(idle)
              && !storage.state(Kind::Raster).is_default, "moved");
    check(label("tilesFolder")->text().endsWith(QStringLiteral("aowis-map-tiles"))
              && label("tilesStatus")->text() == QStringLiteral("All files were moved."), "shown as well");

    // 200 tiles of 1 MB, and a limit of 0.1 GB.
    const QByteArray large(1000000, 't');
    const QString folder = storage.state(Kind::Raster).folder;
    bool written = true;
    for (int x = 100; x < 300; ++x)
        written = written && write(tile(folder, x), large);
    check(written, "many tiles");
    widget.hide();
    storage.clear(Kind::Terrain);
    check(waitFor(idle), "measure again");
    QCheckBox *limited = widget.findChild<QCheckBox *>(QStringLiteral("tilesLimit"));
    QDoubleSpinBox *limit = widget.findChild<QDoubleSpinBox *>(QStringLiteral("tilesLimitValue"));
    limited->setChecked(true);
    if (widget.findChild<QMessageBox *>() != nullptr)
        check(answer(QStringLiteral("Set limit")), "confirm");
    check(storage.tileLimit() == 10000000000ULL, "a limit that deletes nothing");
    limit->setValue(0.1);
    emit limit->editingFinished();
    check(answer(QStringLiteral("Cancel")) && storage.tileLimit() == 10000000000ULL && limit->value() == 10.0,
          "a smaller one has to be confirmed");
    limit->setValue(0.1);
    emit limit->editingFinished();
    check(answer(QStringLiteral("Set limit")) && storage.tileLimit() == 100000000ULL, "set");
    check(waitFor([&]
    {
        return Aowis::Map::cacheFolderSize(Kind::Raster, folder.toStdString()).bytes <= 100000000ULL;
    }), "tiles above the limit are deleted");
    limited->setChecked(false);
    check(storage.tileLimit() == 0, "no limit again");

    widget.show();
    button("tilesClear")->click();
    check(answer(QStringLiteral("Delete")) && waitFor(idle)
              && !Storage::hasFiles(Kind::Raster, folder), "cleared");
    button("tilesDefault")->click();
    check(answer(QStringLiteral("Start empty")) && waitFor(idle) && storage.state(Kind::Raster).is_default, "back");
}
}

int main(int argc, char **argv)
{
    QTemporaryDir root;
    if (!check(root.isValid(), "a temporary folder"))
        return 1;
    qputenv("XDG_CONFIG_HOME", root.filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_DATA_HOME", root.filePath(QStringLiteral("data")).toUtf8());
    qputenv("XDG_CACHE_HOME", root.filePath(QStringLiteral("cache")).toUtf8());
    QApplication application(argc, argv);
    const QString disk = root.filePath(QStringLiteral("disk"));
    check(QDir().mkpath(disk), "a disk");
    checkFolders(disk);
    checkInterrupted(disk);
    checkWidget(disk);
    delete &Storage::instance();
    if (failures == 0)
        std::cout << "standalone_map_storage: passed\n";
    return failures == 0 ? 0 : 1;
}
