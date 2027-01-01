#include "config/asset_packs.h"
#include "config/figure_pictures.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <cstdio>

// Figures are found in stored and compressed ZIP files, by file name;
// everything else is skipped.
namespace
{
int failures = 0;
void check(bool ok, const char *what)
{
    if (ok)
        return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}
void write(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "test file");
}
QByteArray number(quint32 value, int bytes)
{
    QByteArray result;
    for (int i = 0; i < bytes; ++i)
        result.append(char((value >> (8 * i)) & 0xffu));
    return result;
}
QByteArray glb(const QByteArray &json, int payload)
{
    QByteArray text = json;
    while (text.size() % 4)
        text.append(' ');
    QByteArray data;
    for (int i = 0; i < payload; ++i)
        data.append(char((i * i / 7) & 0x3f));
    return "glTF" + number(2, 4) + number(quint32(28 + text.size() + data.size()), 4) + number(quint32(text.size()), 4) + "JSON" + text
        + number(quint32(data.size()), 4) + QByteArray("BIN\0", 4) + data;
}
quint32 crcOf(const QByteArray &bytes)
{
    quint32 crc = 0xffffffffu;
    for (char byte : bytes)
    {
        crc ^= quint8(byte);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}
QByteArray zip(const QList<std::pair<QByteArray, QByteArray>> &entries, bool compressed)
{
    QByteArray files, directory;
    for (const std::pair<QByteArray, QByteArray> &entry : entries)
    {
        // zlib's format is raw DEFLATE between two header and four check bytes;
        // qCompress puts the size in front.
        const QByteArray packed = qCompress(entry.second, 9);
        const QByteArray data = compressed ? packed.mid(6, packed.size() - 10) : entry.second;
        const QByteArray common = number(0, 2) + number(compressed ? 8 : 0, 2) + number(0, 4) + number(crcOf(entry.second), 4)
            + number(quint32(data.size()), 4) + number(quint32(entry.second.size()), 4) + number(quint32(entry.first.size()), 2);
        directory += number(0x02014b50u, 4) + number(20, 2) + number(20, 2) + common + number(0, 2) + number(0, 2) + number(0, 2)
            + number(0, 2) + number(0, 4) + number(quint32(files.size()), 4) + entry.first;
        files += number(0x04034b50u, 4) + number(20, 2) + common + number(0, 2) + entry.first + data;
    }
    return files + directory + number(0x06054b50u, 4) + number(0, 4) + number(quint32(entries.size()), 2)
        + number(quint32(entries.size()), 2) + number(quint32(directory.size()), 4) + number(quint32(files.size()), 4) + number(0, 2);
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QByteArray figure = glb(R"({"skins":[{}],"animations":[{}]})", 70000);
    const QByteArray other = glb(R"({"skins":[{}],"animations":[{}],"extras":2})", 900);
    const QByteArray chair = glb(R"({"meshes":[{}]})", 500);
    QTemporaryDir temporary;
    const QDir folder(temporary.path());
    check(characterFromAssetPacks(folder.filePath("missing")).glb.isEmpty() && characterFromAssetPacks(folder.path()).glb.isEmpty(), "nothing there");
    write(folder.filePath("a-broken.zip"), "This is no archive, only some text that is long enough.");
    write(folder.filePath("b-chair.zip"), zip({{"readme.txt", "hello"}, {"chair.glb", chair}}, true));
    write(folder.filePath("figure.glb"), figure); // not in a pack
    check(characterFromAssetPacks(folder.path()).glb.isEmpty(), "no figure");
    write(folder.filePath("n.zip"), zip({{"LICENSE.txt", "text"}, {"models/chair.glb", chair}, {"models/Figure.GLB", figure}}, true));
    check(characterFromAssetPacks(folder.path()).glb == figure, "compressed, in a sub-directory");
    write(folder.filePath("M.zip"), zip({{"other.glb", other}}, false));
    check(characterFromAssetPacks(folder.path()).glb == other, "stored, first by name");
    QByteArray damaged = zip({{"figure.glb", figure}}, true);
    damaged[damaged.size() / 2] = char(damaged.at(damaged.size() / 2) ^ 0x55);
    write(folder.filePath("c.zip"), damaged);
    write(folder.filePath("d.zip"), zip({{"figure.glb", figure}}, true).chopped(400));
    check(characterFromAssetPacks(folder.path()).glb == other, "damaged packs are skipped");
    // All of them: named after the pack, or after the figure where there are several.
    write(folder.filePath("z.zip"), zip({{"in/One.glb", figure}, {"chair.glb", chair}, {"two.glb", other}}, true));
    const std::vector<AssetPackFigure> all = figuresInAssetPacks(folder.path());
    check(all.size() == 4 && all[0].name == "M" && all[1].name == "n" && all[2].name == "One" && all[3].name == "two", "names of all figures");
    check(all.size() == 4 && all[0].load().glb == characterFromAssetPacks(folder.path()).glb && all[1].load().glb == figure
              && all[2].load().glb == figure && all[3].load().glb == other && all[2].id != all[3].id, "each loads its own");
    check(all.size() == 4 && characterFromAssetPacks(folder.path(), all[3].id).glb == other && characterFromAssetPacks(folder.path(), all[2].id).glb == figure
              && characterFromAssetPacks(folder.path(), "gone.zip/x.glb").glb == other, "the wanted figure, or else the first");
    // Pictures are kept until the pack changes.
    QImage picture(24, 32, QImage::Format_ARGB32);
    picture.fill(qRgba(10, 200, 30, 255));
    check(cachedFigurePicture(all[2], {}, folder.path()).isNull(), "no picture yet");
    cacheFigurePicture(all[2], picture, {}, folder.path());
    check(QFile::exists(folder.filePath("cache/One.png")), "picture named after the figure");
    check(cachedFigurePicture(all[2], {}, folder.path()).pixel(5, 5) == picture.pixel(5, 5) && cachedFigurePicture(all[3], {}, folder.path()).isNull(), "the same picture");
    write(folder.filePath("y.zip"), zip({{"a/one.glb", figure}, {"b/one.glb", other}}, true));
    const std::vector<AssetPackFigure> more = figuresInAssetPacks(folder.path());
    check(more.size() == 6 && more[2].file_name == "one" && more[3].file_name == "y-one" && more[4].file_name == "z-One", "file names differ");
    check(more.size() == 6 && more[5].version == all[3].version && cachedFigurePicture(more[2], {}, folder.path()).isNull(), "another figure of that name");
    QFile::remove(folder.filePath("y.zip"));
    write(folder.filePath("z.zip"), zip({{"in/One.glb", other}, {"two.glb", other}}, false));
    const std::vector<AssetPackFigure> changed = figuresInAssetPacks(folder.path());
    check(changed.size() == 4 && changed[2].file_name == "One" && cachedFigurePicture(changed[2], {}, folder.path()).isNull(), "the pack has changed");
    QFile::remove(folder.filePath("z.zip"));
    check(all.size() == 4 && all[3].load().glb.isEmpty(), "pack removed meanwhile");
    // A config belongs to the figure of the same name beside it, wherever it is in the archive.
    const QByteArray config = R"({"version": 1})";
    write(folder.filePath("k.zip"), zip({{"in/One.json", config}, {"two.json", "other"}, {"in/One.glb", figure}, {"three.glb", other}}, true));
    const AssetPackFigureFile configured = characterFromAssetPacks(folder.path(), "k.zip/in/One.glb");
    check(configured.glb == figure && configured.config == config, "with its config");
    check(characterFromAssetPacks(folder.path(), "k.zip/three.glb").config.isEmpty(), "without one");
    for (const AssetPackFigure &one : figuresInAssetPacks(folder.path()))
    {
        if (one.id == "k.zip/in/One.glb")
        {
            check(one.config == config, "the list has it as well");
            QImage red(8, 8, QImage::Format_ARGB32), blue = red;
            red.fill(Qt::red);
            blue.fill(Qt::blue);
            cacheFigurePicture(one, red, "a", folder.path());
            cacheFigurePicture(one, blue, "b", folder.path());
            check(cachedFigurePicture(one, "a", folder.path()).pixelColor(1, 1) == Qt::red && cachedFigurePicture(one, "b", folder.path()).pixelColor(1, 1) == Qt::blue
                && cachedFigurePicture(one, {}, folder.path()).isNull(), "a picture for each variant");
        }
    }
    QFile::remove(folder.filePath("k.zip"));
    // An archive of a common ZIP program, if the caller has one.
    if (argc == 3)
    {
        QFile expected(QString::fromLocal8Bit(argv[2]));
        check(expected.open(QIODevice::ReadOnly) && characterFromAssetPacks(QString::fromLocal8Bit(argv[1])).glb == expected.readAll(), "real pack");
    }
    if (failures == 0)
        std::puts("Asset pack tests passed");
    return failures == 0 ? 0 : 1;
}
