#include "config/figure_pictures.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace
{
// Kept in the picture. Goes up when the pictures are to look different.
constexpr int PictureVersion = 1;
const QString VersionKey = QStringLiteral("Figure");

QString versionOf(const AssetPackFigure &figure, const QString &variant)
{
    return QStringLiteral("%1|%2|%3").arg(PictureVersion).arg(figure.version, variant);
}

QString pathOf(const AssetPackFigure &figure, const QString &variant, const QString &directory)
{
    return QDir(directory).filePath(QStringLiteral("cache/") + figure.file_name + (variant.isEmpty() ? QString() : QLatin1Char('.') + variant)
                                    + QStringLiteral(".png"));
}
}

QImage cachedFigurePicture(const AssetPackFigure &figure, const QString &variant, const QString &directory)
{
    if (directory.isEmpty() || figure.file_name.isEmpty())
        return {};
    const QString path = pathOf(figure, variant, directory);
    if (!QFile::exists(path))
        return {};
    const QImage picture(path, "PNG");
    return picture.text(VersionKey) == versionOf(figure, variant) ? picture : QImage();
}

void cacheFigurePicture(const AssetPackFigure &figure, const QImage &picture, const QString &variant, const QString &directory)
{
    if (directory.isEmpty() || figure.file_name.isEmpty() || picture.isNull())
        return;
    QImage kept = picture;
    kept.setText(VersionKey, versionOf(figure, variant));
    // Two maps may do this at the same time.
    const QString path = pathOf(figure, variant, directory);
    QSaveFile file(path);
    if (!QDir(directory).mkpath(QStringLiteral("cache")) || !file.open(QIODevice::WriteOnly) || !kept.save(&file, "PNG") || !file.commit())
        qWarning() << "The picture of a figure cannot be kept:" << path;
}
