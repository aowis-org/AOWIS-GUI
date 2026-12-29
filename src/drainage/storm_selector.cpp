#include "drainage/storm_selector.h"

#include "drainage/storm_store.h"

#include <QEvent>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QSignalBlocker>

namespace
{
QIcon stateIcon(Storm::State state)
{
    QColor color;
    switch (state)
    {
    case Storm::State::NotCalculated: color = QColor(0x9a, 0xa5, 0xab); break;
    case Storm::State::Calculating: color = QColor(0x2f, 0x9b, 0xe0); break;
    case Storm::State::Ready: color = QColor(0x3d, 0xae, 0x5c); break;
    case Storm::State::Outdated: color = QColor(0xf0, 0xa0, 0x20); break;
    case Storm::State::Failed: color = QColor(0xe0, 0x45, 0x45); break;
    case Storm::State::Unavailable: color = QColor(0x9a, 0xa5, 0xab); break;
    }
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    // Hollow: there is nothing to show at the moment.
    if (state == Storm::State::Unavailable)
        painter.setPen(QPen(color, 4));
    else
        painter.setBrush(color);
    painter.drawEllipse(7, 7, 18, 18);
    return QIcon(pixmap);
}
}

StormSelector::StormSelector(StormStore *storms, Offer offer, QWidget *parent)
    : QComboBox(parent), storms(storms), offer(offer)
{
    // Long names must not widen the sidebar.
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    setMinimumContentsLength(8);
    connect(this, &QComboBox::activated, this, [this](int index)
    {
        this->storms->select(itemData(index).toString());
        emit picked();
    });
    connect(storms, &StormStore::changed, this, &StormSelector::refresh);
    refresh();
}

void StormSelector::refresh()
{
    QList<const Storm *> offered;
    for (const Storm &storm : this->storms->storms())
        // The picked storm is always there: both modes share it.
        if (this->offer == Offer::All || storm.result || storm.state == Storm::State::Unavailable
            || storm.id == this->storms->selectedId())
            offered.append(&storm);

    const QSignalBlocker blocker(this);
    // Entries are changed in place, so that an open list stays usable.
    while (count() > offered.size())
        removeItem(count() - 1);
    for (int index = 0; index < offered.size(); ++index)
    {
        const Storm &storm = *offered.at(index);
        if (index == count())
            addItem(QString());
        const QString state = stormStateName(storm.state);
        if (itemData(index).toString() == storm.id && itemText(index) == storm.name
            && itemData(index, Qt::ToolTipRole).toString() == state)
            continue;
        setItemText(index, storm.name);
        setItemData(index, storm.id);
        setItemData(index, state, Qt::ToolTipRole);
        setItemData(index, tr("%1, %2").arg(storm.name, state), Qt::AccessibleTextRole);
        setItemIcon(index, stateIcon(storm.state));
    }
    setCurrentIndex(this->storms->selectedId().isEmpty() ? -1 : findData(this->storms->selectedId()));
    setPlaceholderText(offered.isEmpty() ? tr("No storms") : tr("Choose a storm"));
    setEnabled(!offered.isEmpty());
    setAccessibleName(tr("Storm"));
}

void StormSelector::changeEvent(QEvent *event)
{
    QComboBox::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        refresh();
}
