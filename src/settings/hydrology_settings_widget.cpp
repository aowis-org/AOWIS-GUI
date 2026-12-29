#include "settings/hydrology_settings_widget.h"
#include "config/hydrology_server_client_configuration.h"
#include "services/hydrology_server_client.h"
#include "settings/storage_places_widget.h"
#ifdef AOWIS_GUI_WIREGUARD_PROBE
#include "config/wireguard_profile_storage.h"
#endif

#include <QComboBox>
#include <QEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

HydrologySettingsWidget::HydrologySettingsWidget(QWidget *parent)
    : QWidget(parent), client(new HydrologyServerClient(this))
{
    auto *layout = new QVBoxLayout(this);
    connection_group = new QGroupBox(this);
    auto *form = new QFormLayout(connection_group);
    url_label = new QLabel(connection_group);
    transport_label = new QLabel(connection_group);
    url_edit = new QLineEdit(connection_group);
    url_edit->setObjectName(QStringLiteral("hydrologyServerUrl"));
    transport = new QComboBox(connection_group);
    transport->setObjectName(QStringLiteral("hydrologyServerTransport"));
    form->addRow(url_label, url_edit);
    form->addRow(transport_label, transport);
    url_label->setBuddy(url_edit);
    transport_label->setBuddy(transport);
    auto *buttons = new QHBoxLayout();
    save_button = new QPushButton(connection_group);
    save_button->setObjectName(QStringLiteral("saveHydrologyConnection"));
    check_button = new QPushButton(connection_group);
    manage_button = new QPushButton(connection_group);
    buttons->addWidget(save_button);
    buttons->addWidget(check_button);
    buttons->addWidget(manage_button);
    buttons->addStretch();
    form->addRow(buttons);
    save_status = new QLabel(connection_group);
    save_status->setWordWrap(true);
    save_status->setTextFormat(Qt::PlainText);
    form->addRow(save_status);
    connection_status = new QLabel(connection_group);
    connection_status->setObjectName(QStringLiteral("hydrologyConnectionStatus"));
    connection_status->setWordWrap(true);
    connection_status->setTextFormat(Qt::PlainText);
    form->addRow(connection_status);
    capabilities = new QLabel(connection_group);
    capabilities->setWordWrap(true);
    capabilities->setTextFormat(Qt::PlainText);
    form->addRow(capabilities);
    layout->addWidget(connection_group);
    // Shows itself with a Hydrology that has storage places.
    this->storage_places = new StoragePlacesWidget(this->client, this);
    layout->addWidget(this->storage_places, 1);
    layout->addStretch();

    connect(save_button, &QPushButton::clicked, this, &HydrologySettingsWidget::save);
    connect(check_button, &QPushButton::clicked, client, &HydrologyServerClient::start);
    connect(manage_button, &QPushButton::clicked, this, &HydrologySettingsWidget::manageWireGuardProfilesRequested);
    connect(client, &HydrologyServerClient::statusChanged, this, &HydrologySettingsWidget::updateStatus);
#if defined(__EMSCRIPTEN__) || defined(Q_OS_WASM)
    url_edit->setReadOnly(true);
    transport->setEnabled(false);
    save_button->hide();
    manage_button->hide();
#endif
#ifdef AOWIS_STANDALONE_HYDROLOGY_ENABLED
    // Hydrology is part of this application: there is nothing to connect to.
    for (QWidget *widget : {static_cast<QWidget *>(this->url_label), static_cast<QWidget *>(this->url_edit),
                            static_cast<QWidget *>(this->transport_label), static_cast<QWidget *>(this->transport),
                            static_cast<QWidget *>(this->save_button), static_cast<QWidget *>(this->check_button),
                            static_cast<QWidget *>(this->manage_button), static_cast<QWidget *>(this->save_status)})
        widget->hide();
    this->capabilities->setTextInteractionFlags(Qt::TextSelectableByMouse);
    retranslate();
#else
    retranslate();
    reload();
#endif
}

void HydrologySettingsWidget::fillProfiles(const QString &profile_id)
{
    transport->clear();
    transport->addItem(tr("Direct connection"), QString());
    int selected = profile_id.isEmpty() ? 0 : -1;
#ifdef AOWIS_GUI_WIREGUARD_PROBE
    for (const auto &entry : listWireGuardProfiles())
    {
        transport->addItem(tr("WireGuard: %1").arg(entry.name), entry.id);
        if (entry.id == profile_id) selected = transport->count() - 1;
    }
#endif
    if (selected < 0)
    {
        transport->addItem(tr("Missing or unavailable WireGuard profile"), profile_id);
        selected = transport->count() - 1;
    }
    transport->setCurrentIndex(selected);
}

void HydrologySettingsWidget::reload()
{
    const auto &configuration = hydrologyServerClientConfiguration();
    url_edit->setText(configuration.base_url);
    fillProfiles(configuration.wireguard_profile_id);
}

void HydrologySettingsWidget::save()
{
    HydrologyServerClientConfiguration configuration;
    configuration.base_url = url_edit->text().trimmed();
    configuration.wireguard_profile_id = transport->currentData().toString();
    if (!configuration.base_url.isEmpty() &&
        HydrologyServerClient::statusUrl(configuration.base_url).isEmpty())
    {
        save_status->setText(tr("Enter a valid HTTP or HTTPS server URL."));
        return;
    }
    if (!saveHydrologyServerClientConfiguration(configuration))
    {
        save_status->setText(tr("Could not save the Hydrology connection."));
        return;
    }
    save_status->setText(tr("Connection saved."));
    reload();
    // Saving a changed configuration already reconnects the client via its
    // observer; unchanged saves keep the existing health monitor running.
}

void HydrologySettingsWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
#ifndef AOWIS_STANDALONE_HYDROLOGY_ENABLED
    reload();
    save_status->clear();
#endif
    client->start();
}

void HydrologySettingsWidget::hideEvent(QHideEvent *event)
{
    client->stop();
    QWidget::hideEvent(event);
}

void HydrologySettingsWidget::updateStatus()
{
    using State = HydrologyServerClient::State;
    const auto state = client->state();
    const auto data = client->capabilities();
#ifdef AOWIS_STANDALONE_HYDROLOGY_ENABLED
    if (state == State::Checking)
        this->connection_status->setText(tr("Opening the saved storms…"));
    else if (state == State::Healthy)
        this->connection_status->setText(tr("Built into this application. No server is needed."));
    else
        this->connection_status->setText(tr("Hydrology is unavailable: %1").arg(this->client->error()));
    if (state != State::Healthy)
        this->capabilities->clear();
    else
        this->capabilities->setText(tr("Terrain cell limit: %1")
            .arg(QLocale().toString(data.value(QStringLiteral("max_cells")).toDouble(), 'f', 0)));
#else
    if (state == State::Checking)
        connection_status->setText(tr("Checking Hydrology server…"));
    else if (state == State::Healthy)
        connection_status->setText(data.value(QStringLiteral("authentication_required")).toBool()
            ? tr("Hydrology server reachable, but requires authentication. Authentication is not supported yet.")
            : tr("Hydrology server reachable."));
    else
        connection_status->setText(tr("Hydrology server unavailable: %1").arg(client->error()));
    if (state == State::Healthy && data.value(QStringLiteral("max_cells")).isDouble())
        capabilities->setText(tr("Server terrain cell limit: %1")
            .arg(QLocale().toString(data.value(QStringLiteral("max_cells")).toDouble(), 'f', 0)));
    else
        capabilities->clear();
#endif
}

void HydrologySettingsWidget::retranslate()
{
#ifdef AOWIS_STANDALONE_HYDROLOGY_ENABLED
    this->connection_group->setTitle(tr("Hydrology"));
#else
    connection_group->setTitle(tr("Hydrology server connection"));
#endif
    url_label->setText(tr("Server URL"));
    transport_label->setText(tr("Transport"));
    save_button->setText(tr("Save"));
    check_button->setText(tr("Check connection"));
    check_button->setToolTip(tr("Check the saved server connection."));
    manage_button->setText(tr("Manage WireGuard profiles…"));
    url_edit->setPlaceholderText(QStringLiteral("http://127.0.0.1:8123"));
    updateStatus();
}

void HydrologySettingsWidget::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
    {
        retranslate();
        fillProfiles(transport->currentData().toString());
    }
}
