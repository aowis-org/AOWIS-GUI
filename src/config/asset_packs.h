#pragma once

#include <QByteArray>
#include <QString>

#include <functional>
#include <vector>

// Assets that are not part of the application: ZIP files the user puts into
// the folder "assets" of the GUI's configuration directory, for example
// ~/.config/aowis/gui/assets/figure.zip. They are read where they are, never
// unpacked or changed.
QString assetPackDirectory();

// A figure and, if the pack has one, its config: figure.json beside figure.glb says
// what the clips of the figure are for. Render reads it.
struct AssetPackFigureFile
{
    QByteArray glb;
    QByteArray config;
};

// The human figure of the first pack (by file name) that contains one: a .glb
// with a skeleton and animations, as described in Render's
// docs/host-integration.md. Empty if there is none; damaged packs are skipped
// with a warning. `wanted`: AssetPackFigure::id of the one to take, if it is still there.
AssetPackFigureFile characterFromAssetPacks(const QString &directory = assetPackDirectory(), const QString &wanted = {});

// All figures of all packs in the same order, so the first is the one above.
// Reads every pack; may run in any thread.
struct AssetPackFigure
{
    QString id;   // pack and entry
    QString name; // the pack's file name; the figure's where a pack has several
    std::function<AssetPackFigureFile()> load; // reads the pack again
    QString file_name; // the name as part of a file name, different for each
    QString version;   // changes with the pack
    QByteArray config; // AssetPackFigureFile::config
};
std::vector<AssetPackFigure> figuresInAssetPacks(const QString &directory = assetPackDirectory());
