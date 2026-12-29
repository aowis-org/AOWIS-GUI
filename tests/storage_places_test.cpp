#include "hydrology_fixture.h"

#include "config/hydrology_server_client_configuration.h"
#include "drainage/storage_places.h"
#include "drainage/storm_store.h"
#include "settings/storage_places_widget.h"

#include <QApplication>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTreeWidget>

// The storage places in the Hydrology Settings, and what the list of storms
// makes of a place that is away, against a local HTTP fixture.
using HydrologyFixture::check;
using HydrologyFixture::waitFor;

namespace
{
const QString Post = QStringLiteral("POST");
const QString Move = QStringLiteral("/v1/storage-move");

QJsonObject storedStorm(const QString &id, const QString &name, const QJsonArray &moves_with = {})
{
    return {{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("bytes"), 1.5e9},
            {QStringLiteral("moves_with"), moves_with}};
}

// The body of the last request of this kind.
QJsonObject lastBody(const HydrologyFixture::Server &server, const QString &method, const QString &path)
{
    for (qsizetype index = server.calls.size() - 1; index >= 0; --index)
        if (server.calls.at(index).method == method && server.calls.at(index).path.contains(path))
            return server.calls.at(index).body;
    return {};
}

// Answers the question that is open with the button of this role.
bool answer(QWidget *parent, QMessageBox::ButtonRole role, const QString &expected_text)
{
    QMessageBox *box = nullptr;
    // The one before may not be deleted yet.
    if (!waitFor([&]
        {
            for (QMessageBox *open : parent->findChildren<QMessageBox *>())
                if (open->isVisible()) box = open;
            return box != nullptr;
        }) || !box->text().contains(expected_text))
        return false;
    for (QAbstractButton *button : box->buttons())
        if (box->buttonRole(button) == role)
        {
            button->click();
            return true;
        }
    return false;
}

void checkTexts()
{
    check(storageProblemText(QStringLiteral("Storage place not available: Big disk")).contains(QStringLiteral("“Big disk”")),
          "a known problem in the user's words");
    check(storageProblemText(QStringLiteral("Storage place has too little space: 12.5 GB needed, 3.1 GB free"))
              .contains(QStringLiteral("12.5 GB")), "too little space");
    check(storageProblemText(QStringLiteral("Something else")) == QStringLiteral("Something else"), "other messages");
    StorageMove move;
    check(storageMoveText(move, {}).isEmpty(), "nothing moved yet");
    move.state = StorageMove::State::Failed;
    move.error = QStringLiteral("Cannot write to the folder: /x");
    check(storageMoveText(move, {}).contains(QStringLiteral("/x")), "why a move failed");
}

void checkWidget(HydrologyFixture::Server &server, HydrologyServerClient &client)
{
    const QString a = QStringLiteral("30000000-0000-4000-8000-000000000001");
    const QString b = QStringLiteral("30000000-0000-4000-8000-000000000002");
    const QString c = QStringLiteral("30000000-0000-4000-8000-000000000003");
    server.places.first().insert(QStringLiteral("storms"), QJsonArray{storedStorm(a, QStringLiteral("Autumn")),
        storedStorm(b, QStringLiteral("Summer"), {c}), storedStorm(c, QStringLiteral("Summer (copy)"), {b})});
    const QString home = server.places.first().value(QStringLiteral("id")).toString();
    StoragePlacesWidget widget(&client);
    widget.resize(900, 600);
    check(widget.isHidden(), "nothing to choose until Hydrology is there");
    client.start();
    QTreeWidget *tree = widget.findChild<QTreeWidget *>();
    const auto button = [&widget](const char *name) { return widget.findChild<QPushButton *>(QLatin1String(name)); };
    const auto label = [&widget](const char *name) { return widget.findChild<QLabel *>(QLatin1String(name)); };
    const auto select = [tree](QTreeWidgetItem *item)
    {
        tree->clearSelection();
        item->setSelected(true);
    };
    const auto place = [tree](int index) { return tree->topLevelItem(index); };
    check(waitFor([&] { return tree->topLevelItemCount() == 1; }) && !widget.isHidden(), "the places are listed");
    check(place(0)->childCount() == 3 && place(0)->isExpanded() && place(0)->font(0).bold()
              && place(0)->text(0) == QStringLiteral("Default folder (active)"), "with their storms");
    select(place(0));
    check(!button("storageRemove")->isEnabled() && !button("storageActivate")->isEnabled()
              && !button("storageMove")->isEnabled() && button("storageRename")->isEnabled(),
          "a single place can only be renamed");

    button("storageAdd")->click();
    QFileDialog *dialog = widget.findChild<QFileDialog *>();
    check(dialog != nullptr && dialog->fileMode() == QFileDialog::Directory, "asks for a folder");
    emit dialog->fileSelected(QStringLiteral("/mnt/Big & new"));
    dialog->close();
    check(waitFor([&] { return tree->topLevelItemCount() == 2; }) && place(0)->isSelected()
              && place(1)->text(3) == QStringLiteral("/mnt/Big & new"), "added, the selection stays");
    const QString big = server.places.last().value(QStringLiteral("id")).toString();

    // A refused folder is explained.
    server.refuse_method = Post;
    server.refuse_status = 409;
    button("storageAdd")->click();
    check(waitFor([&]
    {
        for (QFileDialog *open : widget.findChildren<QFileDialog *>())
            if (open->isVisible()) dialog = open;
        return dialog != nullptr && dialog->isVisible();
    }), "asks again");
    emit dialog->fileSelected(QStringLiteral("/mnt/other"));
    dialog->close();
    check(waitFor([&] { return label("storageProblems")->text().contains(QStringLiteral("refused")); }),
          "why a folder was refused");

    select(place(1));
    button("storageRename")->click();
    QInputDialog *names = widget.findChild<QInputDialog *>();
    check(names != nullptr && names->textValue() == QStringLiteral("Big & new"), "asks for a name");
    names->setTextValue(QStringLiteral(" Big disk "));
    names->accept();
    check(waitFor([&] { return place(1)->text(0) == QStringLiteral("Big disk"); })
              && label("storageProblems")->text().isEmpty(), "renamed");

    // Switching asks about the storms that are there, and moves nothing itself.
    button("storageActivate")->click();
    check(answer(&widget, QMessageBox::RejectRole, QStringLiteral(": 3 (")), "asks about the existing storms");
    check(waitFor([&] { return place(1)->font(0).bold() && !place(0)->font(0).bold(); })
              && server.count(Post, Move) == 0, "switched without moving");
    check(!button("storageActivate")->isEnabled() && !button("storageRemove")->isEnabled(), "the active place stays");

    // One storm, then one that shares its terrain.
    const auto moveTo = [&widget](const QString &name)
    {
        QMenu *menu = widget.findChild<QPushButton *>(QStringLiteral("storageMove"))->menu();
        emit menu->aboutToShow();
        for (QAction *action : menu->actions())
            if (action->text() == name)
            {
                action->trigger();
                return menu->actions().size();
            }
        return qsizetype(0);
    };
    select(place(0)->child(0));
    check(button("storageMove")->isEnabled() && moveTo(QStringLiteral("Big disk")) == 1, "the other place is offered");
    check(waitFor([&] { return server.count(Post, Move) == 1; })
              && lastBody(server, Post, Move) == QJsonObject{{QStringLiteral("to"), big}, {QStringLiteral("storms"), QJsonArray{a}}},
          "one storm");
    const QProgressBar *progress = widget.findChild<QProgressBar *>();
    check(waitFor([&] { return !progress->isHidden(); }) && progress->value() * 4 == progress->maximum()
              && label("storageMoveStatus")->text().contains(QStringLiteral("1 of 2"))
              && label("storageMoveStatus")->text().contains(QStringLiteral("2 min"))
              && !button("storageMove")->isEnabled(), "progress, and one move at a time");
    button("storageAbort")->click();
    check(waitFor([&] { return progress->isHidden(); }) && button("storageAbort")->isHidden()
              && label("storageMoveStatus")->text().contains(QStringLiteral("aborted")), "aborted");
    select(place(0)->child(1));
    moveTo(QStringLiteral("Big disk"));
    check(answer(&widget, QMessageBox::AcceptRole, QStringLiteral("“Summer (copy)”"))
              && waitFor([&] { return server.count(Post, Move) == 2; }), "names what moves along");
    server.move.insert(QStringLiteral("state"), QStringLiteral("completed"));
    server.move.insert(QStringLiteral("storms_moved"), 2);
    check(waitFor([&] { return label("storageMoveStatus")->text().contains(QStringLiteral("“Big disk”: 2")); }), "done");

    // Back to the first place, this time with everything.
    server.places.last().insert(QStringLiteral("storms"), QJsonArray{storedStorm(a, QStringLiteral("Autumn"))});
    check(waitFor([&] { return place(1)->childCount() == 1; }), "looks again by itself");
    select(place(0));
    button("storageActivate")->click();
    check(answer(&widget, QMessageBox::AcceptRole, QStringLiteral(": 1 ("))
              && waitFor([&] { return server.count(Post, Move) == 3; })
              && lastBody(server, Post, Move) == QJsonObject{{QStringLiteral("from"), big}, {QStringLiteral("to"), home}},
          "all storms of the former place");
    server.move.insert(QStringLiteral("state"), QStringLiteral("completed"));

    // The drive is gone.
    server.places.last().insert(QStringLiteral("available"), false);
    server.places.last().insert(QStringLiteral("problem"), QStringLiteral("missing"));
    check(waitFor([&] { return label("storageProblems")->text().contains(QStringLiteral("“Big disk” is not available")); }),
          "a missing drive is named");
    select(place(0));
    check(!button("storageMove")->isEnabled(), "nowhere to move to");
    select(place(1));
    check(!button("storageMove")->isEnabled() && !button("storageActivate")->isEnabled(), "nothing to do with it");
    button("storageRemove")->click();
    check(answer(&widget, QMessageBox::AcceptRole, QStringLiteral("No files are deleted"))
              && waitFor([&] { return tree->topLevelItemCount() == 1; }), "taken off the list");
    client.stop();
}

void checkStorms(HydrologyFixture::Server &server, HydrologyServerClient &client)
{
    StormStore store(&client);
    store.activate();
    check(waitFor([&] { return store.listed(); }), "storms listed");
    store.create();
    check(waitFor([&] { return store.selected() != nullptr; }), "a storm");
    const QString id = store.selectedId();
    QJsonObject &saved = server.storms[id];
    saved.insert(QStringLiteral("storage_place"), QStringLiteral("x"));
    saved.insert(QStringLiteral("storage_place_name"), QStringLiteral("Big disk"));
    saved.insert(QStringLiteral("moving"), true);
    // Nobody asks for it: the store looks from time to time.
    check(waitFor([&] { return store.selected() != nullptr && store.selected()->moving; })
              && stormPlaceText(*store.selected()) == QStringLiteral("Big disk")
              && !stormPlaceProblemText(*store.selected()).isEmpty(), "on its way to another place");
    server.storms[id].remove(QStringLiteral("moving"));
    server.storms[id].insert(QStringLiteral("state"), QStringLiteral("unavailable"));
    check(waitFor([&] { return store.selected() != nullptr && store.selected()->state == Storm::State::Unavailable; })
              && stormPlaceProblemText(*store.selected()).contains(QStringLiteral("“Big disk”")), "its drive is away");
    server.calls.clear();
    store.edit({{QStringLiteral("name"), QStringLiteral("Lost")}});
    waitFor([] { return false; }, 600);
    check(server.count(QStringLiteral("PATCH"), QString()) == 0 && store.selected()->name != QStringLiteral("Lost"),
          "it cannot be edited meanwhile");
    client.stop();
}
}

int main(int argc, char **argv)
{
    QTemporaryDir root;
    qputenv("XDG_CONFIG_HOME", root.path().toUtf8());
    QApplication application(argc, argv);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QLocale::setDefault(QLocale::c());
    HydrologyFixture::Server server;
    if (!check(root.isValid() && server.listen(), "fixture"))
        return 1;
    server.places = {{{QStringLiteral("id"), QStringLiteral("home")}, {QStringLiteral("name"), QString()},
        {QStringLiteral("directory"), QStringLiteral("/home/x/storms")}, {QStringLiteral("home"), true},
        {QStringLiteral("active"), true}, {QStringLiteral("available"), true},
        {QStringLiteral("free_bytes"), 1.0e11}, {QStringLiteral("bytes"), 4.5e9}}};
    HydrologyServerClientConfiguration configuration;
    configuration.base_url = server.url();
    check(saveHydrologyServerClientConfiguration(configuration), "configuration");

    HydrologyServerClient client;
    checkTexts();
    checkWidget(server, client);
    checkStorms(server, client);
    if (HydrologyFixture::failures == 0)
        std::puts("Storage places passed.");
    return HydrologyFixture::failures == 0 ? 0 : 1;
}
