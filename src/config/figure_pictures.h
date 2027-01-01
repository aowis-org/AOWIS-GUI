#pragma once

#include "config/asset_packs.h"

#include <QImage>

// Pictures of the figures in asset packs, so that they need not be drawn anew
// at every start: <name of the figure>.png or <name>.<variant>.png in the folder "cache" beside the
// packs. May be deleted at any time. Works in any thread.
//
// Null without a picture, or if the pack has changed since it was drawn. `variant`: the id
// of one of the figure's variants, which has letters, digits, - . and _ only; empty without.
QImage cachedFigurePicture(const AssetPackFigure &figure, const QString &variant = {}, const QString &directory = assetPackDirectory());
void cacheFigurePicture(const AssetPackFigure &figure, const QImage &picture, const QString &variant = {}, const QString &directory = assetPackDirectory());
