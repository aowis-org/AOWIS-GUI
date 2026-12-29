#pragma once

#include <QWidget>

class HydrologyServerClient;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QGroupBox;
class StoragePlacesWidget;

class HydrologySettingsWidget final : public QWidget
{
    Q_OBJECT
public:
    explicit HydrologySettingsWidget(QWidget *parent = nullptr);

signals:
    void manageWireGuardProfilesRequested();

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void reload();
    void fillProfiles(const QString &profile_id);
    void save();
    void updateStatus();
    void retranslate();

    HydrologyServerClient *client;
    QGroupBox *connection_group;
    QLabel *url_label;
    QLabel *transport_label;
    QLineEdit *url_edit;
    QComboBox *transport;
    QPushButton *save_button;
    QPushButton *check_button;
    QPushButton *manage_button;
    QLabel *save_status;
    QLabel *connection_status;
    QLabel *capabilities;
    StoragePlacesWidget *storage_places;
};
