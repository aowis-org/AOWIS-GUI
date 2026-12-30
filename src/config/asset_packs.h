#pragma once

#include <QByteArray>
#include <QString>

// Assets that are not part of the application: ZIP files the user puts into
// the folder "assets" of the GUI's configuration directory, for example
// ~/.config/aowis/gui/assets/lady.zip. They are read where they are, never
// unpacked or changed.
QString assetPackDirectory();

// The human figure of the first pack (by file name) that contains one: a .glb
// with a skeleton and animations, as described in Render's
// docs/host-integration.md. Empty if there is none; damaged packs are skipped
// with a warning. `skip` packs with a figure are passed over first.
QByteArray characterFromAssetPacks(const QString &directory = assetPackDirectory(), int skip = 0);
