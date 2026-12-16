#include "projects/project_clone_transfer.h"

#include "projects/dvmdb_identity.h"
#include "projects/model_codec_compatibility.h"
#include "projects/repository_probe.h"

#ifdef AOWIS_STANDALONE_DVMDB_ENABLED
#include "projects/embedded_dvmdb_host.h"
#endif

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QHash>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <utility>

namespace
{
constexpr qint64 json_reply_limit = 4 * 1024 * 1024;
constexpr int json_timeout_ms = 15000;
// Inactivity timeout: a large chunk keeps the transfer alive while it moves.
constexpr int bundle_timeout_ms = 120000;
const QByteArray bundle_mime = QByteArrayLiteral("application/vnd.aowis.revision-bundle-v2");

QString segment(const QString &part)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(part));
}

QString nullableId(const QJsonValue &value)
{
    return value.isString() ? value.toString() : QString();
}

bool validOptionalId(const QJsonValue &value)
{
    return value.isNull() || (value.isString() && DvmdbIdentity::isUuidV7(value.toString()));
}
}

bool ProjectClonePlan::parseHeads(const QJsonObject &page, QVector<ProjectCloneBranch> *branches,
                                  QString *error)
{
    branches->clear();
    const QJsonValue heads = page.value(QStringLiteral("heads"));
    if (!heads.isArray())
    {
        *error = QCoreApplication::translate("ProjectCloneTransfer", "The source database did not list the project's branches.");
        return false;
    }
    QSet<QString> ids;
    QSet<QString> names;
    for (const QJsonValue &value : heads.toArray())
    {
        const QJsonObject head = value.toObject();
        ProjectCloneBranch branch;
        branch.id = head.value(QStringLiteral("branchId")).toString();
        branch.name = head.value(QStringLiteral("branch")).toString();
        const QJsonValue revision = head.value(QStringLiteral("revision"));
        const QJsonValue origin = head.value(QStringLiteral("originBranchId"));
        const QJsonValue fork = head.value(QStringLiteral("forkRevisionId"));
        if (!value.isObject() || !DvmdbIdentity::isUuidV7(branch.id) || branch.name.isEmpty()
            || !validOptionalId(revision) || !validOptionalId(origin) || !validOptionalId(fork)
            || ids.contains(branch.id) || names.contains(branch.name))
        {
            *error = QCoreApplication::translate("ProjectCloneTransfer", "The source database reported an invalid branch.");
            return false;
        }
        branch.head = nullableId(revision);
        branch.origin_branch_id = nullableId(origin);
        branch.fork_revision_id = nullableId(fork);
        branch.description = head.value(QStringLiteral("description")).toString();
        for (const QJsonValue &tag : head.value(QStringLiteral("tags")).toArray())
            branch.tags.append(tag.toString());
        ids.insert(branch.id);
        names.insert(branch.name);
        branches->append(branch);
    }
    return true;
}

bool ProjectClonePlan::order(const QVector<ProjectCloneBranch> &branches,
                             QVector<ProjectCloneBranch> *ordered, QString *error)
{
    ordered->clear();
    QHash<QString, int> index;
    for (int i = 0; i < branches.size(); ++i)
        index.insert(branches.at(i).id, i);
    // 0: not visited, 1: on the current path, 2: placed.
    QVector<int> state(branches.size(), 0);
    const std::function<bool(int)> place = [&](int i) -> bool
    {
        if (state.at(i) == 2) return true;
        if (state.at(i) == 1) return false;
        state[i] = 1;
        const QString &origin = branches.at(i).origin_branch_id;
        if (!origin.isEmpty() && origin != branches.at(i).id && index.contains(origin)
            && !place(index.value(origin)))
            return false;
        state[i] = 2;
        ordered->append(branches.at(i));
        return true;
    };
    for (int i = 0; i < branches.size(); ++i)
    {
        if (!place(i))
        {
            ordered->clear();
            *error = QCoreApplication::translate("ProjectCloneTransfer", "The project's branch provenance contains a cycle.");
            return false;
        }
    }
    return true;
}

qint64 ProjectClonePlan::chunkLimit(const QJsonObject &source_repository,
                                    const QJsonObject &target_repository)
{
    const qint64 source_limit = source_repository.value(QStringLiteral("transferLimits")).toObject()
        .value(QStringLiteral("maxBundleBytes")).toInteger(0);
    const qint64 target_limit = target_repository.value(QStringLiteral("transferLimits")).toObject()
        .value(QStringLiteral("maxBundleBytes")).toInteger(0);
    if (source_limit <= 0 || target_limit <= 0) return 0;
    return std::min(source_limit, target_limit);
}

QByteArray ProjectCloneTransfer::Observation::header() const
{
    if (!this->present) return QByteArrayLiteral("absent");
    return this->revision.isEmpty() ? QByteArrayLiteral("unborn") : this->revision.toUtf8();
}

QString ProjectCloneTransfer::remoteEndpointHint(const ProjectServerProfile &profile, const QString &root)
{
    // An embedded database listens on a port that changes between runs; its
    // folder is what identifies where it is.
    if (profile.connection_type == QStringLiteral("local"))
        return QUrl::fromLocalFile(profile.local_path).toString(QUrl::FullyEncoded);
    return root;
}

QVector<ProjectCloneTransfer::FetchedBranch> ProjectCloneTransfer::fetchedBranches() const
{
    return this->fetched;
}

QJsonObject ProjectCloneTransfer::Response::json() const
{
    const QJsonDocument document = QJsonDocument::fromJson(this->body);
    return document.isObject() ? document.object() : QJsonObject();
}

QString ProjectCloneTransfer::Response::errorMessage() const
{
    return json().value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
}

ProjectCloneTransfer::ProjectCloneTransfer(QObject *parent, ConnectionFor connection_for)
    : QObject(parent), connection_for(std::move(connection_for)), manager(this)
{
}

ProjectCloneTransfer::~ProjectCloneTransfer()
{
    // Never call back into a destroyed owner.
    if (this->reply)
    {
        this->reply->disconnect(this);
        this->reply->abort();
    }
}

bool ProjectCloneTransfer::isBusy() const
{
    return this->busy;
}

bool ProjectCloneTransfer::wroteAnything() const
{
    return this->wrote;
}

bool ProjectCloneTransfer::resolve(const ProjectServerProfile &profile, Endpoint *endpoint,
                                   QString *error) const
{
    endpoint->profile = profile;
    endpoint->connection.reset();
    if (profile.pending || !DvmdbIdentity::isUuidV7(profile.id))
    {
        *error = tr("'%1' is not a verified database.").arg(profile.name);
        return false;
    }
    QString url = profile.endpoint;
    if (profile.connection_type == QStringLiteral("local"))
    {
#ifdef AOWIS_STANDALONE_DVMDB_ENABLED
        QString start_error;
        url = embeddedDvmdbEndpoint(profile.local_path, profile.personal, nullptr, &start_error);
        if (url.isEmpty())
        {
            *error = start_error.isEmpty() ? tr("The embedded database '%1' could not start.").arg(profile.name)
                                           : start_error;
            return false;
        }
#else
        *error = tr("This build does not include embedded DVMDB support.");
        return false;
#endif
    }
    else
    {
        if (!profile.auth_mode.isEmpty() && profile.auth_mode != QStringLiteral("None"))
        {
            *error = tr("DVMDB REST authentication is not implemented; select 'None' for '%1'.").arg(profile.name);
            return false;
        }
        if (this->connection_for)
            endpoint->connection = this->connection_for(profile);
        if (endpoint->connection ? !endpoint->connection->isOpen()
                                 : !profile.wireguard_profile_id.isEmpty())
        {
            *error = tr("The connection to '%1' is not open. Refresh it and try again.").arg(profile.name);
            return false;
        }
    }
    QString root = url.trimmed();
    while (root.endsWith(QLatin1Char('/'))) root.chop(1);
    if (!root.endsWith(QStringLiteral("/dvmdb/v1"))) root += QStringLiteral("/dvmdb/v1");
    const QUrl parsed(root);
    if (!parsed.isValid() || (parsed.scheme() != QStringLiteral("http") && parsed.scheme() != QStringLiteral("https"))
        || parsed.host().isEmpty())
    {
        *error = tr("'%1' has an invalid database endpoint.").arg(profile.name);
        return false;
    }
    endpoint->root = root;
    return true;
}

void ProjectCloneTransfer::send(const Endpoint &endpoint, const QByteArray &method, const QString &path,
                                const QByteArray &body, const QByteArray &content_type, bool pinned,
                                int timeout_ms, qint64 max_bytes, Handler handler, const RawHeaders &headers)
{
    QNetworkRequest request(QUrl(endpoint.root + path));
    for (const QPair<QByteArray, QByteArray> &header : headers)
        request.setRawHeader(header.first, header.second);
    request.setRawHeader("Accept", method == "GET" && content_type == bundle_mime
        ? bundle_mime : QByteArrayLiteral("application/json"));
    if (method != "GET")
        request.setHeader(QNetworkRequest::ContentTypeHeader, QString::fromLatin1(content_type));
    if (pinned)
        request.setRawHeader("X-AOWIS-Expected-Repository-Id", endpoint.profile.id.toUtf8());
    request.setTransferTimeout(timeout_ms);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *pending = nullptr;
    if (endpoint.connection)
        pending = method == "GET" ? endpoint.connection->get(request)
                                  : endpoint.connection->write(request, method, body);
    else
        pending = method == "GET" ? this->manager.get(request)
                                  : this->manager.sendCustomRequest(request, method, body);
    if (pending == nullptr)
    {
        Response response;
        response.transport_error = tr("the connection to '%1' is not open").arg(endpoint.profile.name);
        handler(response);
        return;
    }
    this->reply = pending;
    const bool target_write = method != "GET" && endpoint.profile.id == this->target.profile.id;
    // Stop reading a reply that is larger than it may be.
    const std::shared_ptr<bool> too_large = std::make_shared<bool>(false);
    connect(pending, &QNetworkReply::downloadProgress, this,
            [pending, max_bytes, too_large](qint64 received, qint64)
    {
        if (received <= max_bytes || *too_large) return;
        *too_large = true;
        pending->abort();
    });
    connect(pending, &QNetworkReply::finished, this,
            [this, pending, max_bytes, too_large, target_write, handler = std::move(handler)]()
    {
        if (this->reply == pending) this->reply.clear();
        pending->deleteLater();
        Response response;
        response.status = pending->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (target_write && response.status >= 200 && response.status < 300) this->wrote = true;
        response.body = pending->readAll();
        response.bundle_head = pending->rawHeader("X-AOWIS-Bundle-Head");
        response.bundle_complete = pending->rawHeader("X-AOWIS-Bundle-Complete");
        if (this->cancelled)
        {
            finish(cancelledMessage());
            return;
        }
        if (*too_large || response.body.size() > max_bytes)
        {
            response.status = 0;
            response.body.clear();
            response.transport_error = tr("the reply is larger than expected");
        }
        else if (pending->error() != QNetworkReply::NoError
                 && (response.status == 0 || pending->error() == QNetworkReply::OperationCanceledError))
        {
            // A reply cut short is a transport failure even after its status line.
            response.status = 0;
            response.body.clear();
            response.transport_error = pending->errorString();
        }
        handler(response);
    });
}

QString ProjectCloneTransfer::failure(const QString &what, const Response &response) const
{
    if (response.status == 0)
        return tr("%1: %2.").arg(what, response.transport_error);
    const QString message = response.errorMessage();
    return message.isEmpty() ? tr("%1 (HTTP %2).").arg(what).arg(response.status)
                             : tr("%1 (HTTP %2): %3").arg(what).arg(response.status).arg(message);
}

QString ProjectCloneTransfer::projectPath() const
{
    return QStringLiteral("/projects/") + segment(this->project_id);
}

QString ProjectCloneTransfer::branchPath(const ProjectCloneBranch &branch) const
{
    return projectPath() + QStringLiteral("/branches/") + segment(branch.name);
}

QString ProjectCloneTransfer::tipOf(const ProjectCloneBranch &branch) const
{
    return this->pushing && !this->push_up_to.isEmpty() ? this->push_up_to : branch.head;
}

QString ProjectCloneTransfer::cancelledMessage() const
{
    if (this->merging) return tr("The merge was cancelled.");
    if (this->fetching) return tr("The fetch was cancelled.");
    return this->pushing ? tr("The push was cancelled.") : tr("The clone was cancelled.");
}

void ProjectCloneTransfer::start(const ProjectServerProfile &source, const QString &project_id,
                                 const ProjectServerProfile &target, ProgressCallback progress,
                                 Completion completion)
{
    if (this->busy)
    {
        if (completion) completion(tr("Another clone is in progress."), {});
        return;
    }
    this->pushing = false;
    this->fetching = false;
    this->push_branch_id.clear();
    this->push_up_to.clear();
    begin(source, project_id, target, std::move(progress), std::move(completion));
}

void ProjectCloneTransfer::startFetch(const ProjectServerProfile &remote, const QString &project_id,
                                      const ProjectServerProfile &personal, ProgressCallback progress,
                                      Completion completion)
{
    if (this->busy)
    {
        if (completion) completion(tr("Another clone, push or fetch is in progress."), {});
        return;
    }
    this->pushing = false;
    this->fetching = true;
    this->push_branch_id.clear();
    this->push_up_to.clear();
    this->fetched.clear();
    begin(remote, project_id, personal, std::move(progress), std::move(completion));
}

void ProjectCloneTransfer::begin(const ProjectServerProfile &source, const QString &project_id,
                                 const ProjectServerProfile &target, ProgressCallback progress,
                                 Completion completion)
{
    this->push_created = false;
    this->progress = std::move(progress);
    this->completion = std::move(completion);
    this->busy = true;
    this->cancelled = false;
    this->wrote = false;
    this->project_id = project_id;
    this->project_name.clear();
    this->chunk_limit = 0;
    this->branches.clear();
    this->branch_index = -1;
    this->base.clear();
    this->copied_branches.clear();
    this->warnings.clear();
    this->state = Progress{};
    this->expected_target_head.clear();
    this->published_tracking = Observation{};
    this->tracking.clear();
    this->registered_endpoint.clear();
    this->remote_registered = false;
    if (!DvmdbIdentity::isUuidV7(project_id))
    {
        finish(tr("The copied project has no DVMDB identity."));
        return;
    }
    if (source.id == target.id)
    {
        finish(this->fetching ? tr("A database cannot fetch from itself.")
               : this->pushing ? tr("A branch cannot be pushed to the database it is in.")
                               : tr("A project cannot be cloned into the database it comes from."));
        return;
    }
    QString error;
    if (!resolve(source, &this->source, &error) || !resolve(target, &this->target, &error))
    {
        finish(error);
        return;
    }
    readSourceRepository();
}

void ProjectCloneTransfer::startPush(const ProjectServerProfile &source, const QString &project_id,
                                     const QString &branch_id, const QString &up_to,
                                     const ProjectServerProfile &target, ProgressCallback progress,
                                     Completion completion)
{
    if (this->busy)
    {
        if (completion) completion(tr("Another clone or push is in progress."), {});
        return;
    }
    if (!DvmdbIdentity::isUuidV7(branch_id) || (!up_to.isEmpty() && !DvmdbIdentity::isUuidV7(up_to)))
    {
        if (completion) completion(tr("The branch or revision to push has no DVMDB identity."), {});
        return;
    }
    this->pushing = true;
    this->fetching = false;
    this->push_branch_id = branch_id;
    this->push_up_to = up_to;
    begin(source, project_id, target, std::move(progress), std::move(completion));
}

void ProjectCloneTransfer::cancel()
{
    if (!this->busy) return;
    this->cancelled = true;
    if (this->reply) this->reply->abort();
}

void ProjectCloneTransfer::readSourceRepository()
{
    send(this->source, "GET", QStringLiteral("/repository"), {}, {}, false, json_timeout_ms,
         json_reply_limit, [this](const Response &response)
    {
        const QJsonObject repository = response.json();
        if (response.status != 200)
        {
            finish(failure(tr("Reading the source database identity failed"), response));
            return;
        }
        if (repository.value(QStringLiteral("repositoryId")).toString() != this->source.profile.id)
        {
            finish(tr("The source database identity changed. Nothing was copied."));
            return;
        }
        const QString codec = ModelCodecCompatibility::error(repository);
        if (!codec.isEmpty())
        {
            finish(codec);
            return;
        }
        const QJsonObject source_repository = repository;
        send(this->target, "GET", QStringLiteral("/repository"), {}, {}, false, json_timeout_ms,
             json_reply_limit, [this, source_repository](const Response &target_response)
        {
            const QJsonObject target_repository = target_response.json();
            if (target_response.status != 200)
            {
                finish(failure(tr("Reading the target database identity failed"), target_response));
                return;
            }
            if (target_repository.value(QStringLiteral("repositoryId")).toString() != this->target.profile.id)
            {
                finish(tr("The target database identity changed. Nothing was copied."));
                return;
            }
            const QString codec = ModelCodecCompatibility::error(target_repository);
            if (!codec.isEmpty())
            {
                finish(codec);
                return;
            }
            this->chunk_limit = ProjectClonePlan::chunkLimit(source_repository, target_repository);
            if (this->chunk_limit <= 0)
            {
                finish(tr("A database does not support chunked project transfers. "
                          "Update DVMDB on both databases and try again."));
                return;
            }
            readTargetRole();
        });
    });
}

void ProjectCloneTransfer::readTargetRole()
{
    // Any known role may receive a clone: personal (private), shared, not yet
    // configured, or a former personal database (private forever). Clones go
    // personal to shared, shared to personal, or between any two others.
    send(this->target, "GET", QStringLiteral("/repository/tracking"), {}, {}, false, json_timeout_ms,
         json_reply_limit, [this](const Response &response)
    {
        const QJsonObject tracking = response.json();
        if (response.status != 200)
        {
            finish(failure(tr("Reading the target database role failed"), response));
            return;
        }
        if (tracking.value(QStringLiteral("repositoryId")).toString() != this->target.profile.id)
        {
            finish(tr("The target database identity changed. Nothing was copied."));
            return;
        }
        const QString role = tracking.value(QStringLiteral("role")).toString();
        if (role != QStringLiteral("private") && role != QStringLiteral("shared")
            && role != QStringLiteral("unconfigured"))
        {
            finish(tr("The target database reported an unknown role. Nothing was copied."));
            return;
        }
        if (this->fetching)
        {
            // The personal database records what it fetched from the remote.
            readTracking(tracking, this->source.profile.id);
            ensureRemote(this->target, this->source, [this] { readSourceProject(); });
            return;
        }
        if (this->pushing)
        {
            readPublishTracking();
            return;
        }
        readSourceProject();
    });
}

void ProjectCloneTransfer::readTracking(const QJsonObject &tracking, const QString &remote_id)
{
    this->tracking.clear();
    this->registered_endpoint.clear();
    this->remote_registered = false;
    for (const QJsonValue &value : tracking.value(QStringLiteral("remotes")).toArray())
    {
        const QJsonObject remote = value.toObject();
        if (remote.value(QStringLiteral("repositoryId")).toString() != remote_id) continue;
        this->registered_endpoint = remote.value(QStringLiteral("endpoint")).toString();
        this->remote_registered = true;
    }
    for (const QJsonValue &value : tracking.value(QStringLiteral("tracking")).toArray())
    {
        const QJsonObject ref = value.toObject();
        if (ref.value(QStringLiteral("remoteRepositoryId")).toString() != remote_id
            || ref.value(QStringLiteral("projectId")).toString() != this->project_id) continue;
        const QJsonValue head = ref.value(QStringLiteral("observedHeadRevisionId"));
        if (!head.isNull() && !(head.isString() && DvmdbIdentity::isUuidV7(head.toString()))) continue;
        this->tracking.insert(ref.value(QStringLiteral("branchId")).toString(),
                              Observation{true, nullableId(head)});
    }
}

void ProjectCloneTransfer::ensureRemote(const Endpoint &holder, const Endpoint &remote, std::function<void()> next)
{
    const QString endpoint = remoteEndpointHint(remote.profile, remote.root);
    if (this->remote_registered && this->registered_endpoint == endpoint)
    {
        next();
        return;
    }
    QJsonObject body{{QStringLiteral("repositoryId"), remote.profile.id}, {QStringLiteral("endpoint"), endpoint}};
    // The remote changed its address: move the registration, keep its tracking.
    if (this->remote_registered) body.insert(QStringLiteral("expectedEndpoint"), this->registered_endpoint);
    const QString remote_name = remote.profile.name;
    send(holder, "POST", QStringLiteral("/repository/remotes"), QJsonDocument(body).toJson(QJsonDocument::Compact),
         "application/json", true, json_timeout_ms, json_reply_limit,
         [this, endpoint, remote_name, next = std::move(next)](const Response &response)
    {
        if (response.status == 200)
        {
            this->remote_registered = true;
            this->registered_endpoint = endpoint;
            next();
            return;
        }
        const QString error = failure(tr("Registering '%1' as a remote database failed").arg(remote_name), response);
        if (this->fetching)
        {
            finish(error);
            return;
        }
        // A push still works; only its tracking observation is not recorded.
        this->remote_registered = false;
        this->warnings.append(error);
        next();
    });
}

void ProjectCloneTransfer::readPublishTracking()
{
    send(this->source, "GET", QStringLiteral("/repository/tracking"), {}, {}, false, json_timeout_ms,
         json_reply_limit, [this](const Response &response)
    {
        if (response.status != 200
            || response.json().value(QStringLiteral("repositoryId")).toString() != this->source.profile.id)
        {
            finish(failure(tr("Reading what the source database knows about '%1' failed")
                               .arg(this->target.profile.name), response));
            return;
        }
        readTracking(response.json(), this->target.profile.id);
        this->published_tracking = this->tracking.value(this->push_branch_id);
        ensureRemote(this->source, this->target, [this] { readSourceProject(); });
    });
}

void ProjectCloneTransfer::readSourceProject()
{
    send(this->source, "GET", projectPath(), {}, {}, false, json_timeout_ms, json_reply_limit,
         [this](const Response &response)
    {
        const QJsonObject project = response.json();
        if (response.status != 200)
        {
            finish(failure(tr("Reading the project from the source database failed"), response));
            return;
        }
        this->project_name = project.value(QStringLiteral("name")).toString();
        if (project.value(QStringLiteral("id")).toString() != this->project_id || this->project_name.isEmpty())
        {
            finish(tr("The source database returned a different project. Nothing was copied."));
            return;
        }
        readSourceBranches();
    });
}

void ProjectCloneTransfer::readSourceBranches()
{
    // Every page lists all branch heads; one revision is enough.
    send(this->source, "GET", projectPath() + QStringLiteral("/revision-graph?limit=1"), {}, {}, false,
         json_timeout_ms, json_reply_limit, [this](const Response &response)
    {
        if (response.status != 200)
        {
            finish(failure(tr("Reading the project's branches failed"), response));
            return;
        }
        QVector<ProjectCloneBranch> listed;
        QString error;
        if (!ProjectClonePlan::parseHeads(response.json(), &listed, &error)
            || !ProjectClonePlan::order(listed, &this->branches, &error))
        {
            finish(error);
            return;
        }
        if (this->pushing)
        {
            // A push carries one branch, as it is now in the source.
            QVector<ProjectCloneBranch> pushed;
            for (const ProjectCloneBranch &branch : std::as_const(this->branches))
                if (branch.id == this->push_branch_id) pushed.append(branch);
            this->branches = pushed;
            if (this->branches.isEmpty())
            {
                finish(tr("The branch to push no longer exists in '%1'.").arg(this->source.profile.name));
                return;
            }
            if (this->branches.first().head.isEmpty())
            {
                finish(tr("Branch '%1' has no commits yet. Commit first, then push.")
                    .arg(this->branches.first().name));
                return;
            }
        }
        this->state.branch_count = this->branches.size();
        readTargetProject();
    });
}

void ProjectCloneTransfer::readTargetProject()
{
    send(this->target, "GET", projectPath(), {}, {}, false, json_timeout_ms, json_reply_limit,
         [this](const Response &response)
    {
        if (response.status == 200)
        {
            // An earlier, interrupted clone: continue. Its name may differ.
            if (response.json().value(QStringLiteral("id")).toString() != this->project_id)
            {
                finish(tr("The target database returned a different project. Nothing was copied."));
                return;
            }
            nextBranch();
            return;
        }
        if (response.status != 404)
        {
            finish(failure(tr("Checking the target database for the project failed"), response));
            return;
        }
        if (this->pushing)
        {
            finish(tr("'%1' is not in '%2'. Clone the project there first, then push.")
                .arg(this->project_name, this->target.profile.name));
            return;
        }
        if (this->fetching)
        {
            finish(tr("'%1' is not in your personal database '%2'. Clone it there first, then fetch.")
                .arg(this->project_name, this->target.profile.name));
            return;
        }
        provisionTarget();
    });
}

void ProjectCloneTransfer::provisionTarget()
{
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("projectId"), this->project_id},
                                                      {QStringLiteral("name"), this->project_name}})
                                .toJson(QJsonDocument::Compact);
    send(this->target, "POST", QStringLiteral("/projects/clone-target"), body, "application/json", true,
         json_timeout_ms, json_reply_limit, [this](const Response &response)
    {
        if (response.status != 200 || response.json().value(QStringLiteral("id")).toString() != this->project_id)
        {
            finish(failure(tr("Creating the project on the target database failed"), response));
            return;
        }
        nextBranch();
    });
}

void ProjectCloneTransfer::nextBranch()
{
    ++this->branch_index;
    this->base.clear();
    if (this->branch_index >= this->branches.size())
    {
        finish({});
        return;
    }
    this->state.branch = this->branches.at(this->branch_index).name;
    this->state.branch_index = this->branch_index + 1;
    reportProgress();
    if (this->fetching) fetchBranch();
    else readTargetBranch();
}

void ProjectCloneTransfer::readTargetBranch()
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    send(this->target, "GET", projectPath() + QStringLiteral("/branch-ids/") + segment(branch.id), {}, {},
         false, json_timeout_ms, json_reply_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        const bool exists = response.status == 200;
        if (!exists && response.status != 404)
        {
            finish(failure(tr("Checking branch '%1' on the target database failed").arg(branch.name), response));
            return;
        }
        const QJsonObject existing = exists ? response.json() : QJsonObject();
        if (exists && existing.value(QStringLiteral("branch")).toString() != branch.name)
        {
            const QString warning = tr("Branch '%1' is named '%2' on the target database and was not updated.")
                .arg(branch.name, existing.value(QStringLiteral("branch")).toString());
            if (this->pushing) finish(warning);
            else skipBranch(warning);
            return;
        }
        this->push_created = this->pushing && !exists;
        if (branch.head.isEmpty())
            copyUnbornBranch(existing, exists);
        else
            startHistory(existing, exists);
    });
}

void ProjectCloneTransfer::copyUnbornBranch(const QJsonObject &existing, bool exists)
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    if (exists)
    {
        if (!existing.value(QStringLiteral("revision")).isNull())
        {
            skipBranch(tr("Branch '%1' has no commits here but already has commits on the target database.")
                .arg(branch.name));
            return;
        }
        copyMetadata(existing);
        return;
    }
    if (!branch.origin_branch_id.isEmpty() || !branch.fork_revision_id.isEmpty())
    {
        skipBranch(tr("Branch '%1' has no commits and records the branch it came from; "
                      "DVMDB cannot recreate that.").arg(branch.name));
        return;
    }
    QJsonArray tags;
    for (const QString &tag : branch.tags) tags.append(tag);
    const QByteArray body = QJsonDocument(QJsonObject{
        {QStringLiteral("name"), branch.name}, {QStringLiteral("unborn"), true},
        {QStringLiteral("id"), branch.id}, {QStringLiteral("description"), branch.description},
        {QStringLiteral("tags"), tags}}).toJson(QJsonDocument::Compact);
    send(this->target, "POST", projectPath() + QStringLiteral("/branches"), body, "application/json", true,
         json_timeout_ms, json_reply_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        if (response.status != 201 || response.json().value(QStringLiteral("branchId")).toString() != branch.id)
        {
            finish(failure(tr("Creating branch '%1' on the target database failed").arg(branch.name), response));
            return;
        }
        branchDone();
    });
}

void ProjectCloneTransfer::startHistory(const QJsonObject &existing, bool exists)
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    if (this->pushing)
    {
        const QString target_head = exists ? nullableId(existing.value(QStringLiteral("revision"))) : QString();
        // Publish: refuse a target that moved since the last observation.
        if (this->published_tracking.present
            && (!exists || target_head != this->published_tracking.revision))
        {
            finish(tr("Branch '%1' changed on '%2' since you last fetched it. Fetch, merge the changes, "
                      "then push again. Nothing was overwritten.").arg(branch.name, this->target.profile.name));
            return;
        }
        this->expected_target_head = !exists ? QByteArrayLiteral("absent")
            : target_head.isEmpty() ? QByteArrayLiteral("unborn") : target_head.toUtf8();
    }
    if (exists)
    {
        const QString target_head = nullableId(existing.value(QStringLiteral("revision")));
        if (target_head == tipOf(branch))
        {
            this->copied_branches.insert(branch.id);
            // A push moves commits only; the target keeps its own metadata.
            if (this->pushing) branchDone();
            else copyMetadata(existing);
            return;
        }
        // Resume: the target already has history up to its HEAD. A target
        // that diverged is refused by the import, not overwritten.
        this->base = target_head;
        requestChunk();
        return;
    }
    // A push does not know whether the target has the origin branch: the
    // target answers, and without it the full history is sent instead.
    if (!branch.origin_branch_id.isEmpty() && !branch.fork_revision_id.isEmpty()
        && (this->pushing || this->copied_branches.contains(branch.origin_branch_id)))
    {
        createForkedBranch();
        return;
    }
    requestChunk();
}

void ProjectCloneTransfer::createForkedBranch()
{
    // The origin branch is on the target already: create the fork at its
    // revision with the same identity, then send only what came after.
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    const QByteArray body = QJsonDocument(QJsonObject{
        {QStringLiteral("name"), branch.name}, {QStringLiteral("fromBranchId"), branch.origin_branch_id},
        {QStringLiteral("revision"), branch.fork_revision_id}, {QStringLiteral("id"), branch.id}})
        .toJson(QJsonDocument::Compact);
    send(this->target, "POST", projectPath() + QStringLiteral("/branches"), body, "application/json", true,
         json_timeout_ms, json_reply_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        if (response.status == 201 && response.json().value(QStringLiteral("branchId")).toString() == branch.id)
        {
            this->expected_target_head = branch.fork_revision_id.toUtf8();
            if (tipOf(branch) == branch.fork_revision_id)
            {
                this->copied_branches.insert(branch.id);
                copyMetadata({});
                return;
            }
            this->base = branch.fork_revision_id;
            requestChunk();
            return;
        }
        // The fork revision is no longer on the origin branch there (or the
        // origin is gone): send the branch's full history instead.
        if (response.status == 400 || response.status == 404)
        {
            requestChunk();
            return;
        }
        finish(failure(tr("Creating branch '%1' on the target database failed").arg(branch.name), response));
    });
}

void ProjectCloneTransfer::requestChunk()
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("maxBytes"), QString::number(this->chunk_limit));
    if (!this->base.isEmpty()) query.addQueryItem(QStringLiteral("base"), this->base);
    if (this->pushing && !this->push_up_to.isEmpty())
        query.addQueryItem(QStringLiteral("upTo"), this->push_up_to);
    send(this->source, "GET", branchPath(branch) + QStringLiteral("/bundle?") + query.toString(QUrl::FullyEncoded),
         {}, bundle_mime, false, bundle_timeout_ms, this->chunk_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        const QString head = QString::fromLatin1(response.bundle_head);
        if (response.status == 413)
        {
            const QString warning = tr("Branch '%1' contains a step larger than the transfer limit of %2 MiB and was not copied.")
                .arg(branch.name).arg(double(this->chunk_limit) / (1024.0 * 1024.0), 0, 'f', 1);
            if (this->pushing) finish(warning);
            else skipBranch(warning);
            return;
        }
        // The target's branch is not an ancestor of what is pushed: it is
        // further already, or has history of its own (unknown here).
        if (this->pushing && !this->base.isEmpty() && (response.status == 409 || response.status == 404))
        {
            finish(tr("Branch '%1' on '%2' already has revisions that are not in this push. "
                      "Update the clone from '%2' first, then push again. Nothing was overwritten.")
                .arg(branch.name, this->target.profile.name));
            return;
        }
        if (response.status != 200)
        {
            finish(failure(tr("Reading branch '%1' from the source database failed").arg(branch.name), response));
            return;
        }
        if (!DvmdbIdentity::isUuidV7(head)
            || (response.bundle_complete != "true" && response.bundle_complete != "false")
            || response.body.isEmpty() || head == this->base)
        {
            finish(tr("The source database sent an invalid part of branch '%1'. Nothing more was copied.")
                .arg(branch.name));
            return;
        }
        importChunk(response.body, head, response.bundle_complete == "true");
    });
}

void ProjectCloneTransfer::importChunk(const QByteArray &bundle, const QString &head, bool complete)
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    const qint64 size = bundle.size();
    RawHeaders headers;
    if (this->pushing && !this->expected_target_head.isEmpty())
        headers.append(qMakePair(QByteArrayLiteral("X-AOWIS-Expected-Branch-Head"), this->expected_target_head));
    send(this->target, "POST", branchPath(branch) + QStringLiteral("/bundle"), bundle, bundle_mime, true,
         bundle_timeout_ms, json_reply_limit, [this, head, complete, size](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        const bool wrong_target = response.json().value(QStringLiteral("error")).toObject()
            .value(QStringLiteral("code")).toString() == QStringLiteral("repository_mismatch");
        if (response.status == 409 && wrong_target)
        {
            finish(tr("The target database identity changed. The clone stopped."));
            return;
        }
        if (response.status == 409)
        {
            // Both databases committed to this branch: fast-forward only.
            if (this->pushing)
                finish(tr("Branch '%1' changed on '%2' during the push. Update the clone from '%2' first, "
                          "then push again. Nothing was overwritten.").arg(branch.name, this->target.profile.name));
            else
                skipBranch(tr("Branch '%1' has changed on both databases and was left as it is on the target.")
                    .arg(branch.name));
            return;
        }
        if ((response.status != 200 && response.status != 201)
            || response.json().value(QStringLiteral("head")).toString() != head)
        {
            finish(failure(tr("Copying branch '%1' to the target database failed").arg(branch.name), response));
            return;
        }
        ++this->state.chunks;
        this->state.bytes += size;
        this->expected_target_head = head.toUtf8();
        reportProgress();
        if (complete)
        {
            // A commit made on the source during the clone is included: the
            // last chunk ends at the HEAD at the time of that request.
            this->copied_branches.insert(branch.id);
            if (this->pushing && !this->push_created) branchDone();
            else copyMetadata({});
            return;
        }
        this->base = head;
        requestChunk();
    }, headers);
}

void ProjectCloneTransfer::copyMetadata(const QJsonObject &existing)
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    QStringList existing_tags;
    for (const QJsonValue &tag : existing.value(QStringLiteral("tags")).toArray())
        existing_tags.append(tag.toString());
    const bool known = !existing.isEmpty();
    const bool equal = known ? existing.value(QStringLiteral("description")).toString() == branch.description
                                   && existing_tags == branch.tags
                             : branch.description.isEmpty() && branch.tags.isEmpty();
    if (equal)
    {
        branchDone();
        return;
    }
    QJsonArray tags;
    for (const QString &tag : branch.tags) tags.append(tag);
    const QByteArray body = QJsonDocument(QJsonObject{
        {QStringLiteral("expectedName"), branch.name}, {QStringLiteral("name"), branch.name},
        {QStringLiteral("description"), branch.description}, {QStringLiteral("tags"), tags}})
        .toJson(QJsonDocument::Compact);
    send(this->target, "PATCH", projectPath() + QStringLiteral("/branch-ids/") + segment(branch.id), body,
         "application/json", true, json_timeout_ms, json_reply_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        if (response.status != 200)
        {
            skipBranch(tr("The description and tags of branch '%1' were not copied: %2")
                .arg(branch.name, response.errorMessage().isEmpty()
                    ? QStringLiteral("HTTP %1").arg(response.status) : response.errorMessage()));
            return;
        }
        branchDone();
    });
}

void ProjectCloneTransfer::branchDone()
{
    if (this->pushing)
    {
        recordPublished();
        return;
    }
    nextBranch();
}

void ProjectCloneTransfer::recordPublished()
{
    // The target branch now ends at the pushed revision: that is the source's
    // new observation of it (compare-and-swap on the previous one).
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    if (!this->remote_registered)
    {
        nextBranch();
        return;
    }
    QJsonObject body{{QStringLiteral("remoteRepositoryId"), this->target.profile.id},
                     {QStringLiteral("projectId"), this->project_id}, {QStringLiteral("branchId"), branch.id},
                     {QStringLiteral("observedHead"), tipOf(branch)}};
    if (this->published_tracking.present)
        body.insert(QStringLiteral("expectedObservedHead"), this->published_tracking.revision.isEmpty()
            ? QJsonValue(QJsonValue::Null) : QJsonValue(this->published_tracking.revision));
    send(this->source, "POST", QStringLiteral("/repository/tracking"),
         QJsonDocument(body).toJson(QJsonDocument::Compact), "application/json", true, json_timeout_ms,
         json_reply_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        if (response.status != 200)
            this->warnings.append(failure(tr("Branch '%1' was pushed, but recording its state on '%2' failed")
                .arg(branch.name, this->target.profile.name), response));
        nextBranch();
    });
}

void ProjectCloneTransfer::fetchBranch()
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    send(this->target, "GET", projectPath() + QStringLiteral("/branch-ids/") + segment(branch.id), {}, {},
         false, json_timeout_ms, json_reply_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        this->fetch_local_exists = response.status == 200;
        if (!this->fetch_local_exists && response.status != 404)
        {
            finish(failure(tr("Reading branch '%1' in your personal database failed").arg(branch.name), response));
            return;
        }
        this->fetch_local_head = this->fetch_local_exists
            ? nullableId(response.json().value(QStringLiteral("revision"))) : QString();
        if (branch.head.isEmpty())
        {
            recordUnbornObservation();
            return;
        }
        const Observation known = this->tracking.value(branch.id);
        if (known.present && known.revision == branch.head)
        {
            classifyFetched();
            return;
        }
        // Continue from what the personal database holds of this branch:
        // the last fetched HEAD, else the local HEAD; else everything.
        this->base = known.present && !known.revision.isEmpty() ? known.revision : this->fetch_local_head;
        this->fetch_full_retry = false;
        fetchChunk();
    });
}

void ProjectCloneTransfer::recordUnbornObservation()
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    const Observation known = this->tracking.value(branch.id);
    if (known.present && known.revision.isEmpty())
    {
        classifyFetched();
        return;
    }
    QJsonObject body{{QStringLiteral("remoteRepositoryId"), this->source.profile.id},
                     {QStringLiteral("projectId"), this->project_id}, {QStringLiteral("branchId"), branch.id},
                     {QStringLiteral("observedHead"), QJsonValue(QJsonValue::Null)}};
    if (known.present) body.insert(QStringLiteral("expectedObservedHead"), known.revision);
    send(this->target, "POST", QStringLiteral("/repository/tracking"),
         QJsonDocument(body).toJson(QJsonDocument::Compact), "application/json", true, json_timeout_ms,
         json_reply_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        if (response.status != 200)
        {
            skipBranch(failure(tr("Recording branch '%1' as without commits failed").arg(branch.name), response));
            return;
        }
        this->tracking.insert(branch.id, Observation{true, QString()});
        classifyFetched();
    });
}

void ProjectCloneTransfer::fetchChunk()
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("maxBytes"), QString::number(this->chunk_limit));
    if (!this->base.isEmpty()) query.addQueryItem(QStringLiteral("base"), this->base);
    send(this->source, "GET", branchPath(branch) + QStringLiteral("/bundle?") + query.toString(QUrl::FullyEncoded),
         {}, bundle_mime, false, bundle_timeout_ms, this->chunk_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        const QString head = QString::fromLatin1(response.bundle_head);
        // The remote does not have the local HEAD (local commits), or it is
        // not on the remote's history: fetch the whole branch instead.
        if (!this->base.isEmpty() && !this->fetch_full_retry
            && (response.status == 404 || response.status == 409))
        {
            this->fetch_full_retry = true;
            this->base.clear();
            fetchChunk();
            return;
        }
        if (response.status == 413)
        {
            skipBranch(tr("Branch '%1' contains a step larger than the transfer limit of %2 MiB and was not fetched.")
                .arg(branch.name).arg(double(this->chunk_limit) / (1024.0 * 1024.0), 0, 'f', 1));
            return;
        }
        if (response.status != 200)
        {
            finish(failure(tr("Reading branch '%1' from '%2' failed").arg(branch.name, this->source.profile.name),
                           response));
            return;
        }
        if (!DvmdbIdentity::isUuidV7(head)
            || (response.bundle_complete != "true" && response.bundle_complete != "false")
            || response.body.isEmpty() || head == this->base)
        {
            finish(tr("'%1' sent an invalid part of branch '%2'. Nothing more was fetched.")
                .arg(this->source.profile.name, branch.name));
            return;
        }
        storeFetchedChunk(response.body, head, response.bundle_complete == "true");
    });
}

void ProjectCloneTransfer::storeFetchedChunk(const QByteArray &bundle, const QString &head, bool complete)
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    const qint64 size = bundle.size();
    const RawHeaders headers{
        qMakePair(QByteArrayLiteral("X-AOWIS-Remote-Repository-Id"), this->source.profile.id.toUtf8()),
        qMakePair(QByteArrayLiteral("X-AOWIS-Remote-Branch-Id"), branch.id.toUtf8()),
        qMakePair(QByteArrayLiteral("X-AOWIS-Expected-Tracking-Head"), this->tracking.value(branch.id).header())};
    send(this->target, "POST", projectPath() + QStringLiteral("/remote-fetches"), bundle, bundle_mime, true,
         bundle_timeout_ms, json_reply_limit, [this, head, complete, size](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        const QString code = response.json().value(QStringLiteral("error")).toObject()
            .value(QStringLiteral("code")).toString();
        if (response.status == 409 && code == QStringLiteral("repository_mismatch"))
        {
            finish(tr("The personal database identity changed. The fetch stopped."));
            return;
        }
        if (response.status == 409 && code == QStringLiteral("tracking_mismatch"))
        {
            finish(tr("Another fetch updated what is known about branch '%1' meanwhile. Fetch again.")
                .arg(branch.name));
            return;
        }
        if (response.status != 200 || response.json().value(QStringLiteral("head")).toString() != head)
        {
            finish(failure(tr("Storing branch '%1' in your personal database failed").arg(branch.name), response));
            return;
        }
        this->tracking.insert(branch.id, Observation{true, head});
        ++this->state.chunks;
        this->state.bytes += size;
        reportProgress();
        if (complete)
        {
            classifyFetched();
            return;
        }
        this->base = head;
        fetchChunk();
    }, headers);
}

void ProjectCloneTransfer::classifyFetched()
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    const QString &local = this->fetch_local_head;
    if (!this->fetch_local_exists)
    {
        fetchedDone(FetchRelation::RemoteOnly);
        return;
    }
    if (branch.head.isEmpty())
    {
        fetchedDone(local.isEmpty() ? FetchRelation::UpToDate : FetchRelation::RemoteUnborn);
        return;
    }
    if (local.isEmpty())
    {
        fetchedDone(FetchRelation::Behind);
        return;
    }
    if (local == branch.head)
    {
        fetchedDone(FetchRelation::UpToDate);
        return;
    }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("from"), local);
    query.addQueryItem(QStringLiteral("to"), branch.head);
    send(this->target, "GET", projectPath() + QStringLiteral("/revision-relation?") + query.toString(QUrl::FullyEncoded),
         {}, {}, false, json_timeout_ms, json_reply_limit, [this](const Response &response)
    {
        const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
        const QString relation = response.json().value(QStringLiteral("relation")).toString();
        if (response.status != 200)
        {
            finish(failure(tr("Comparing branch '%1' with your personal database failed").arg(branch.name), response));
            return;
        }
        if (relation == QStringLiteral("equal")) fetchedDone(FetchRelation::UpToDate);
        else if (relation == QStringLiteral("ancestor")) fetchedDone(FetchRelation::Behind);
        else if (relation == QStringLiteral("descendant")) fetchedDone(FetchRelation::Ahead);
        else if (relation == QStringLiteral("diverged")) fetchedDone(FetchRelation::Diverged);
        else finish(tr("Your personal database reported an unknown relation for branch '%1'.").arg(branch.name));
    });
}

void ProjectCloneTransfer::fetchedDone(FetchRelation relation)
{
    const ProjectCloneBranch &branch = this->branches.at(this->branch_index);
    FetchedBranch result;
    result.branch_id = branch.id;
    result.name = branch.name;
    result.remote_head = branch.head;
    result.local_head = this->fetch_local_head;
    result.relation = relation;
    this->fetched.append(result);
    nextBranch();
}

void ProjectCloneTransfer::skipBranch(const QString &warning)
{
    this->warnings.append(warning);
    nextBranch();
}

void ProjectCloneTransfer::reportProgress()
{
    if (this->progress) this->progress(this->state);
}

void ProjectCloneTransfer::mergeRevision(const ProjectServerProfile &personal, const QString &project_id,
                                         const QString &branch_id, const QString &branch_name,
                                         const QString &expected_head, const QString &source_revision,
                                         const QHash<QString, bool> &choices, bool preview,
                                         const MergeAuthor &author, MergeCompletion completion)
{
    if (this->busy)
    {
        if (completion) completion({}, tr("Another clone, push, fetch or merge is in progress."));
        return;
    }
    if (!DvmdbIdentity::isUuidV7(project_id) || !DvmdbIdentity::isUuidV7(branch_id)
        || !DvmdbIdentity::isUuidV7(expected_head) || !DvmdbIdentity::isUuidV7(source_revision)
        || branch_name.isEmpty() || !DvmdbIdentity::isUuidV7(author.id) || author.name.isEmpty())
    {
        if (completion) completion({}, tr("The branch or revision to merge has no DVMDB identity."));
        return;
    }
    Endpoint endpoint;
    QString error;
    if (!resolve(personal, &endpoint, &error))
    {
        if (completion) completion({}, error);
        return;
    }
    this->busy = true;
    this->cancelled = false;
    this->wrote = false;
    this->merging = true;
    this->pushing = false;
    this->fetching = false;
    this->merge_completion = std::move(completion);
    this->target = endpoint;
    this->project_id = project_id;
    MergeRequest request;
    request.branch_id = branch_id;
    request.branch_name = branch_name;
    request.expected_head = expected_head;
    request.source_revision = source_revision;
    request.choices = choices;
    request.preview = preview;
    request.author = author;
    readMergeDrafts(request, {}, false);
}

void ProjectCloneTransfer::readMergeDrafts(const MergeRequest &request, const QString &after, bool dirty)
{
    // A merge moves the branch HEAD; saved working changes on it would then
    // rest on an older HEAD. They are committed or discarded first.
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("projectId"), this->project_id);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("1000"));
    if (!after.isEmpty()) query.addQueryItem(QStringLiteral("after"), after);
    send(this->target, "GET", QStringLiteral("/working-copies?") + query.toString(QUrl::FullyEncoded), {}, {},
         false, json_timeout_ms, json_reply_limit, [this, request, dirty](const Response &response)
    {
        if (response.status != 200)
        {
            finishMerge({}, failure(tr("Reading the working copies of branch '%1' failed").arg(request.branch_name),
                                    response));
            return;
        }
        const QJsonObject page = response.json();
        bool changed = dirty;
        for (const QJsonValue &value : page.value(QStringLiteral("workingCopies")).toArray())
        {
            const QJsonObject draft = value.toObject();
            if (draft.value(QStringLiteral("branchId")).toString() == request.branch_id
                && draft.value(QStringLiteral("dirty")).toBool())
                changed = true;
        }
        const QString next = page.value(QStringLiteral("nextCursor")).toString();
        if (!next.isEmpty() && next != QStringLiteral("null"))
        {
            readMergeDrafts(request, next, changed);
            return;
        }
        sendMerge(request, changed);
    });
}

void ProjectCloneTransfer::sendMerge(const MergeRequest &request, bool dirty)
{
    if (dirty && !request.preview)
    {
        finishMerge({}, tr("Branch '%1' has uncommitted working changes. Commit or discard them first, "
                           "then merge.").arg(request.branch_name));
        return;
    }
    QJsonArray objects;
    for (QHash<QString, bool>::const_iterator choice = request.choices.cbegin(); choice != request.choices.cend(); ++choice)
        objects.append(QJsonObject{{QStringLiteral("entityUuid"), choice.key()},
                                   {QStringLiteral("side"), choice.value() ? QStringLiteral("source")
                                                                          : QStringLiteral("target")}});
    QJsonObject body{{QStringLiteral("target"), request.branch_name},
                     {QStringLiteral("sourceRevision"), request.source_revision},
                     {QStringLiteral("expectedTargetHead"), request.expected_head},
                     {QStringLiteral("author"), QJsonObject{
                         {QStringLiteral("id"), request.author.id},
                         {QStringLiteral("name"), request.author.name}}},
                     {QStringLiteral("dryRun"), request.preview}};
    if (!objects.isEmpty()) body.insert(QStringLiteral("objectChoices"), objects);
    send(this->target, "POST", projectPath() + QStringLiteral("/hydraulic-merges"),
         QJsonDocument(body).toJson(QJsonDocument::Compact), "application/json", true, json_timeout_ms,
         json_reply_limit, [this, request, dirty](const Response &response)
    {
        const QJsonObject answer = response.json();
        const QString status = answer.value(QStringLiteral("status")).toString();
        if (!(response.status == 200 || (response.status == 409 && status == QStringLiteral("conflicts"))))
        {
            finishMerge({}, failure(request.preview
                ? tr("Previewing the merge into branch '%1' failed").arg(request.branch_name)
                : tr("Merging into branch '%1' failed").arg(request.branch_name), response));
            return;
        }
        MergeReport report;
        report.status = status;
        report.head = nullableId(answer.value(QStringLiteral("head")));
        report.uncommitted_changes = dirty;
        for (const QJsonValue &value : answer.value(QStringLiteral("entities")).toArray())
        {
            const QJsonObject item = value.toObject();
            MergeEntity entity;
            entity.uuid = item.value(QStringLiteral("uuid")).toString();
            entity.type = item.value(QStringLiteral("type")).toString();
            entity.target = item.value(QStringLiteral("target")).toString();
            entity.source = item.value(QStringLiteral("source")).toString();
            for (const QJsonValue &field : item.value(QStringLiteral("targetFields")).toArray())
                entity.target_fields.append(field.toString());
            for (const QJsonValue &field : item.value(QStringLiteral("sourceFields")).toArray())
                entity.source_fields.append(field.toString());
            for (const QJsonValue &field : item.value(QStringLiteral("conflictingFields")).toArray())
                entity.conflicting_fields.append(field.toString());
            entity.conflict = item.value(QStringLiteral("conflict")).toString();
            report.entities.append(entity);
        }
        for (const QJsonValue &value : answer.value(QStringLiteral("conflicts")).toArray())
        {
            const QJsonObject conflict = value.toObject();
            const QString uuid = conflict.value(QStringLiteral("uuid")).toString();
            const QString reason = conflict.value(QStringLiteral("reason")).toString();
            // A conflict of the whole network (no record) has the nil UUID;
            // no object choice resolves it.
            if (uuid.isEmpty() || uuid == QStringLiteral("00000000-0000-0000-0000-000000000000"))
                report.other_conflicts.append(reason);
            else
                report.conflict_uuids.append(uuid);
        }
        if (!request.preview && response.status == 200) this->wrote = true;
        finishMerge(report, {});
    });
}

void ProjectCloneTransfer::finishMerge(const MergeReport &report, const QString &error)
{
    if (!this->busy) return;
    this->busy = false;
    this->cancelled = false;
    this->merging = false;
    const MergeCompletion done = std::move(this->merge_completion);
    this->merge_completion = {};
    if (done) done(report, error);
}

void ProjectCloneTransfer::finish(const QString &error)
{
    if (!this->busy) return;
    if (this->merging)
    {
        finishMerge({}, error);
        return;
    }
    this->busy = false;
    this->cancelled = false;
    const Completion done = std::move(this->completion);
    this->completion = {};
    this->progress = {};
    const QStringList reported = this->warnings;
    if (done) done(error, reported);
}
