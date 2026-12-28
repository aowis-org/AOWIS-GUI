#pragma once

#include "drainage/storm.h"

#include <QComboBox>

class StormStore;

// Drop-down of the saved storms. The coloured dot tells the state, which the
// tooltip names. All selectors pick the one storm of the shared StormStore.
class StormSelector final : public QComboBox
{
    Q_OBJECT
public:
    // Every storm, or only those with a result to look at.
    enum class Offer { All, WithResult };

    StormSelector(StormStore *storms, Offer offer, QWidget *parent = nullptr);

signals:
    // The user picked a storm, also the one that was already picked.
    void picked();

protected:
    void changeEvent(QEvent *event) override;

private:
    void refresh();

    StormStore *storms;
    Offer offer;
};
