#include "config/asset_packs.h"

#include "config/gui_config_store.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace
{
constexpr qint64 LargestPack = 1024LL * 1024 * 1024;
constexpr quint32 LargestFigure = 512u * 1024 * 1024;
constexpr quint32 LargestConfig = 1024 * 1024;

quint32 u16(const QByteArray &bytes, qsizetype at)
{
    return qFromLittleEndian<quint16>(bytes.constData() + at);
}

quint32 u32(const QByteArray &bytes, qsizetype at)
{
    return qFromLittleEndian<quint32>(bytes.constData() + at);
}

quint32 crc32(const QByteArray &bytes)
{
    static const std::array<quint32, 256> table = []()
    {
        std::array<quint32, 256> result{};
        for (quint32 i = 0; i < 256; ++i)
        {
            quint32 value = i;
            for (int bit = 0; bit < 8; ++bit)
                value = (value >> 1) ^ ((value & 1u) ? 0xedb88320u : 0u);
            result[i] = value;
        }
        return result;
    }();
    quint32 crc = 0xffffffffu;
    for (char byte : bytes)
        crc = (crc >> 8) ^ table[(crc ^ quint8(byte)) & 0xffu];
    return ~crc;
}

// Raw DEFLATE (RFC 1951) into a known size. Qt only offers the zlib format,
// which ZIP does not use.
class Inflater
{
public:
    Inflater(const QByteArray &input, qsizetype size) : source(input) { this->output.reserve(size); this->size = size; }

    bool run(QByteArray &result)
    {
        bool last = false;
        while (!last)
        {
            last = bits(1) == 1;
            const quint32 type = bits(2);
            if (this->failed || !(type == 0 ? stored() : type == 1 ? fixed() : type == 2 ? dynamic() : false))
                return false;
        }
        if (this->failed || this->output.size() != this->size)
            return false;
        result = std::move(this->output);
        return true;
    }

private:
    struct Codes
    {
        std::array<quint16, 16> count{};
        std::vector<quint16> symbols;

        bool build(const quint8 *lengths, int number)
        {
            this->count.fill(0);
            for (int i = 0; i < number; ++i)
                ++this->count[lengths[i]];
            this->count[0] = 0;
            int left = 1;
            std::array<int, 16> start{};
            for (std::size_t length = 1; length < 16; ++length)
            {
                left = (left << 1) - this->count[length];
                if (left < 0)
                    return false;
                if (length < 15)
                    start[length + 1] = start[length] + this->count[length];
            }
            this->symbols.assign(std::size_t(number), 0);
            for (int i = 0; i < number; ++i)
                if (lengths[i] != 0)
                    this->symbols[std::size_t(start[lengths[i]]++)] = quint16(i);
            return true;
        }
    };

    quint32 bits(int number)
    {
        while (this->held < number)
        {
            if (this->position >= this->source.size())
            {
                this->failed = true;
                return 0;
            }
            this->buffer |= quint32(quint8(this->source.at(this->position++))) << this->held;
            this->held += 8;
        }
        const quint32 value = this->buffer & ((1u << number) - 1u);
        this->buffer >>= number;
        this->held -= number;
        return value;
    }

    int symbol(const Codes &codes)
    {
        int code = 0;
        int first = 0;
        int index = 0;
        for (std::size_t length = 1; length < 16; ++length)
        {
            code |= int(bits(1));
            if (this->failed)
                return -1;
            const int count = codes.count[length];
            if (code - count < first)
                return codes.symbols[std::size_t(index + code - first)];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }

    bool stored()
    {
        this->buffer = 0;
        this->held = 0;
        if (this->source.size() - this->position < 4)
            return false;
        const quint32 length = u16(this->source, this->position);
        if ((length ^ 0xffffu) != u16(this->source, this->position + 2))
            return false;
        this->position += 4;
        if (this->source.size() - this->position < qsizetype(length) || this->size - this->output.size() < qsizetype(length))
            return false;
        this->output.append(this->source.constData() + this->position, qsizetype(length));
        this->position += length;
        return true;
    }

    bool fixed()
    {
        std::array<quint8, 288> lengths{};
        for (std::size_t i = 0; i < lengths.size(); ++i)
            lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        std::array<quint8, 30> distances{};
        distances.fill(5);
        Codes literal, distance;
        return literal.build(lengths.data(), 288) && distance.build(distances.data(), 30) && copy(literal, distance);
    }

    bool dynamic()
    {
        const int literals = int(bits(5)) + 257;
        const int distances = int(bits(5)) + 1;
        const int code_lengths = int(bits(4)) + 4;
        if (this->failed || literals > 286 || distances > 30)
            return false;
        static constexpr std::array<quint8, 19> order{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        std::array<quint8, 320> lengths{};
        for (int i = 0; i < code_lengths; ++i)
            lengths[order[std::size_t(i)]] = quint8(bits(3));
        Codes codes;
        if (this->failed || !codes.build(lengths.data(), 19))
            return false;
        lengths.fill(0);
        for (int i = 0; i < literals + distances;)
        {
            const int value = symbol(codes);
            if (value < 0)
                return false;
            if (value < 16)
            {
                lengths[std::size_t(i++)] = quint8(value);
                continue;
            }
            if (value == 16 && i == 0)
                return false;
            const quint8 repeated = value == 16 ? lengths[std::size_t(i - 1)] : quint8(0);
            const int times = value == 16 ? 3 + int(bits(2)) : value == 17 ? 3 + int(bits(3)) : 11 + int(bits(7));
            if (this->failed || i + times > literals + distances)
                return false;
            for (int k = 0; k < times; ++k)
                lengths[std::size_t(i++)] = repeated;
        }
        Codes literal, distance;
        return literal.build(lengths.data(), literals) && distance.build(lengths.data() + literals, distances)
            && copy(literal, distance);
    }

    bool copy(const Codes &literal, const Codes &distance)
    {
        static constexpr std::array<quint16, 29> length_base{3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
            35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static constexpr std::array<quint8, 29> length_bits{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
            3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static constexpr std::array<quint16, 30> distance_base{1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
            257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        static constexpr std::array<quint8, 30> distance_bits{0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
            7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
        while (true)
        {
            const int value = symbol(literal);
            if (value < 0)
                return false;
            if (value == 256)
                return true;
            if (value < 256)
            {
                if (this->output.size() >= this->size)
                    return false;
                this->output.append(char(value));
                continue;
            }
            const std::size_t kind = std::size_t(value - 257);
            if (kind >= length_base.size())
                return false;
            const qsizetype length = length_base[kind] + qsizetype(bits(length_bits[kind]));
            const int far = symbol(distance);
            if (far < 0 || far >= int(distance_base.size()))
                return false;
            const qsizetype back = distance_base[std::size_t(far)] + qsizetype(bits(distance_bits[std::size_t(far)]));
            if (this->failed || back > this->output.size() || this->size - this->output.size() < length)
                return false;
            for (qsizetype i = 0; i < length; ++i)
                this->output.append(this->output.at(this->output.size() - back));
        }
    }

    const QByteArray &source;
    QByteArray output;
    qsizetype size = 0;
    qsizetype position = 0;
    quint32 buffer = 0;
    int held = 0;
    bool failed = false;
};

// Has a skeleton and animations, so it is a figure and not a vehicle or a
// piece of furniture.
bool isFigure(const QByteArray &glb)
{
    if (glb.size() < 20 || !glb.startsWith("glTF") || u32(glb, 16) != 0x4e4f534au
        || qint64(u32(glb, 12)) > qint64(glb.size()) - 20)
        return false;
    const QJsonObject root = QJsonDocument::fromJson(glb.mid(20, qsizetype(u32(glb, 12)))).object();
    return !root.value(QStringLiteral("skins")).toArray().isEmpty()
        && !root.value(QStringLiteral("animations")).toArray().isEmpty();
}

struct Entry
{
    QString name;
    quint32 flags = 0;
    quint32 method = 0;
    quint32 crc = 0;
    quint32 packed = 0;
    quint32 size = 0;
    qint64 local = 0;
};

// Of the whole archive; error says why it could not be read.
std::vector<Entry> entriesOf(const QByteArray &zip, QString &error)
{
    std::vector<Entry> result;
    // The end record is the last thing in the file, before a comment.
    qsizetype end = zip.size() - 22;
    const qsizetype earliest = std::max<qsizetype>(0, end - 65535);
    while (end >= earliest && u32(zip, end) != 0x06054b50u)
        --end;
    if (end < earliest || end < 0)
    {
        error = QStringLiteral("not a ZIP file");
        return result;
    }
    qint64 entry = u32(zip, end + 16);
    for (quint32 left = u16(zip, end + 10); left > 0; --left)
    {
        if (entry > zip.size() - 46 || u32(zip, qsizetype(entry)) != 0x02014b50u)
        {
            error = QStringLiteral("damaged directory");
            return result;
        }
        const qsizetype at = qsizetype(entry);
        const qint64 name_length = u16(zip, at + 28);
        entry += 46 + name_length + u16(zip, at + 30) + u16(zip, at + 32);
        if (entry > zip.size())
        {
            error = QStringLiteral("damaged directory");
            return result;
        }
        result.push_back({QString::fromUtf8(zip.constData() + at + 46, qsizetype(name_length)), u16(zip, at + 8), u16(zip, at + 10),
                          u32(zip, at + 16), u32(zip, at + 20), u32(zip, at + 24), u32(zip, at + 42)});
    }
    return result;
}

std::optional<QByteArray> contentsOf(const QByteArray &zip, const Entry &entry, quint32 largest, QString &error)
{
    if ((entry.flags & 1u) || (entry.method != 0 && entry.method != 8) || entry.size > largest
        || entry.local > zip.size() - 30 || u32(zip, qsizetype(entry.local)) != 0x04034b50u)
    {
        error = QStringLiteral("unsupported entry");
        return std::nullopt;
    }
    const qint64 data = entry.local + 30 + u16(zip, qsizetype(entry.local) + 26) + u16(zip, qsizetype(entry.local) + 28);
    if (data + entry.packed > zip.size())
    {
        error = QStringLiteral("truncated entry");
        return std::nullopt;
    }
    QByteArray bytes = zip.mid(qsizetype(data), qsizetype(entry.packed));
    if (entry.method == 8)
    {
        const QByteArray deflated = bytes;
        if (!Inflater(deflated, qsizetype(entry.size)).run(bytes))
        {
            error = QStringLiteral("damaged entry");
            return std::nullopt;
        }
    }
    if (bytes.size() != qsizetype(entry.size) || crc32(bytes) != entry.crc)
    {
        error = QStringLiteral("damaged entry");
        return std::nullopt;
    }
    return bytes;
}

struct Figure
{
    QString entry;
    AssetPackFigureFile file;
};

// Only the first one or the one of this name, or all; error says why an
// archive could not be read.
enum class Wanted { First, Named, All };
std::vector<Figure> figuresIn(const QByteArray &zip, QString &error, Wanted wanted, const QString &wanted_name = {})
{
    std::vector<Figure> result;
    const std::vector<Entry> entries = entriesOf(zip, error);
    for (const Entry &entry : entries)
    {
        if (!entry.name.endsWith(QStringLiteral(".glb"), Qt::CaseInsensitive) || (wanted == Wanted::Named && entry.name != wanted_name))
            continue;
        const std::optional<QByteArray> glb = contentsOf(zip, entry, LargestFigure, error);
        if (!glb || !isFigure(*glb))
            continue;
        AssetPackFigureFile file{*glb, {}};
        const QString config = entry.name.chopped(4) + QStringLiteral(".json");
        for (const Entry &other : entries)
            if (other.name.compare(config, Qt::CaseInsensitive) == 0)
            {
                QString problem;
                const std::optional<QByteArray> text = contentsOf(zip, other, LargestConfig, problem);
                if (text)
                    file.config = *text;
                else
                    qWarning() << "The config of a figure cannot be read," << problem << ":" << other.name;
                break;
            }
        result.push_back({entry.name, std::move(file)});
        if (wanted != Wanted::All)
            return result;
    }
    return result;
}

QFileInfoList packsIn(const QString &directory)
{
    const QDir folder(directory);
    if (directory.isEmpty() || !folder.exists())
        return {};
    return folder.entryInfoList({QStringLiteral("*.zip")}, QDir::Files | QDir::Readable, QDir::Name | QDir::IgnoreCase);
}

std::vector<Figure> figuresOf(const QFileInfo &pack, Wanted wanted, const QString &wanted_name = {})
{
    QFile file(pack.filePath());
    if (pack.size() < 22 || pack.size() > LargestPack || !file.open(QIODevice::ReadOnly))
    {
        qWarning() << "Asset pack skipped, cannot be read:" << pack.filePath();
        return {};
    }
    QString error;
    std::vector<Figure> figures = figuresIn(file.readAll(), error, wanted, wanted_name);
    if (figures.empty() && !error.isEmpty())
        qWarning() << "Asset pack skipped," << error << ":" << pack.filePath();
    return figures;
}
}

QString assetPackDirectory()
{
#ifdef __EMSCRIPTEN__
    return {}; // a browser has no such folder
#else
    return QDir(QDir::fromNativeSeparators(guiConfigStoreLocation())).filePath(QStringLiteral("assets"));
#endif
}

AssetPackFigureFile characterFromAssetPacks(const QString &directory, const QString &wanted)
{
    for (const QFileInfo &pack : wanted.isEmpty() ? QFileInfoList() : packsIn(directory))
        if (wanted.startsWith(pack.fileName() + QLatin1Char('/')))
        {
            const std::vector<Figure> figures = figuresOf(pack, Wanted::Named, wanted.mid(pack.fileName().size() + 1));
            if (!figures.empty())
                return figures.front().file;
        }
    for (const QFileInfo &pack : packsIn(directory))
    {
        const std::vector<Figure> figures = figuresOf(pack, Wanted::First);
        if (figures.empty())
            continue;
        qInfo() << "Walking figure from" << pack.filePath();
        return figures.front().file;
    }
    return {};
}

std::vector<AssetPackFigure> figuresInAssetPacks(const QString &directory)
{
    std::vector<AssetPackFigure> result;
    QSet<QString> file_names;
    for (const QFileInfo &pack : packsIn(directory))
    {
        const std::vector<Figure> figures = figuresOf(pack, Wanted::All);
        for (const Figure &figure : figures)
        {
            const QString entry = figure.entry;
            result.push_back({pack.fileName() + QLatin1Char('/') + entry,
                              figures.size() == 1 ? pack.completeBaseName() : QFileInfo(entry).completeBaseName(),
                              [pack, entry]()
                              {
                                  const std::vector<Figure> again = figuresOf(pack, Wanted::Named, entry);
                                  return again.empty() ? AssetPackFigureFile() : again.front().file;
                              }, {}, {}, figure.file.config});
            AssetPackFigure &own = result.back();
            own.version = QStringLiteral("%1|%2|%3").arg(own.id).arg(pack.size()).arg(pack.lastModified().toMSecsSinceEpoch());
            static const QRegularExpression Unusual(QStringLiteral(R"([<>:"/\\|?*\x00-\x1f])"));
            own.file_name = QString(own.name).replace(Unusual, QStringLiteral("_"));
            // Figures of different packs may have the same name.
            if (file_names.contains(own.file_name.toLower()))
                own.file_name = QString(pack.completeBaseName() + QLatin1Char('-') + own.file_name).replace(Unusual, QStringLiteral("_"));
            const QString base = own.file_name;
            for (int number = 2; file_names.contains(own.file_name.toLower()); ++number)
                own.file_name = base + QLatin1Char('-') + QString::number(number);
            file_names.insert(own.file_name.toLower());
        }
    }
    return result;
}
