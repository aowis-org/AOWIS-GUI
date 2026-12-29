#pragma once

#include "services/standalone_map_storage.h"

#include <QGroupBox>
#include <QMessageBox>
#include <QPointer>

#include <array>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;

// Where Standalone keeps terrain and map tiles: one folder each, how much is in
// it, moving it, emptying it, and a size limit for the tiles.
class MapStorageWidget final : public QGroupBox
{
    Q_OBJECT
public:
    explicit MapStorageWidget(QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    using Kind = StandaloneMapStorage::Kind;
    struct Section
    {
        Kind kind = Kind::Terrain;
        QLabel *title = nullptr;
        QLabel *folder = nullptr;
        QLabel *space = nullptr;
        QPushButton *change_button = nullptr;
        QPushButton *default_button = nullptr;
        QPushButton *clear_button = nullptr;
        QLabel *status = nullptr;
        QProgressBar *progress = nullptr;
        QPushButton *abort_button = nullptr;
    };

    void buildSection(Section &section, Kind kind, const QString &object_name);
    void retranslate();
    void refresh();
    void refreshSection(const Section &section);
    void refreshLimit();
    QString statusText(Kind kind) const;
    QString resultText(Kind kind) const;

    void chooseFolder(Kind kind);
    void askToMove(Kind kind, const QString &folder);
    void askToClear(Kind kind);
    void limitEdited();
    void applyLimit(quint64 bytes);

    StandaloneMapStorage &storage;
    QLabel *introduction = nullptr;
    std::array<Section, 2> sections;
    QCheckBox *limit_check = nullptr;
    QDoubleSpinBox *limit_value = nullptr;
    QLabel *limit_help = nullptr;
    QPointer<QMessageBox> limit_question;
};
