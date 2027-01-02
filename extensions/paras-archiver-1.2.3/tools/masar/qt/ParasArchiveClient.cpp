// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasArchiveClient.cpp
 * @brief ParasArchiveClient (Qt).
 *
 * See ParasArchiveClient.h.
 */
#include "ParasArchiveClient.h"

#include "ArchiveRpcClient.h"
#include "Restore.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>

#include <chrono>
#include <mutex>
#include <thread>

using paras::archiver::QueryArgs;

/** @brief A client of `service` with `timeoutSeconds` per call. */
ParasArchiveClient::ParasArchiveClient(const QString& service, double timeoutSeconds, QObject* parent)
    : QObject(parent), context_(new paras::client::Context()),
      rpc_(new paras::archiver::ArchiveRpcClient(*context_, service.toStdString(), timeoutSeconds)),
      timeout_(timeoutSeconds)
{
}

/** @brief Closes the client. */
ParasArchiveClient::~ParasArchiveClient()
{
    rpc_.reset();
    context_->close();
}

/**
 * @brief Call `function` with `args`.
 *
 * @return false with lastError() on failure
 */
bool ParasArchiveClient::call(const QString& function, const QVariantMap& args, QVariantMap& result)
{
    QueryArgs a;
    for(auto it = args.constBegin(); it != args.constEnd(); ++it)
        if(!it.value().toString().isEmpty())
            a[it.key().toStdString()] = it.value().toString().toStdString();
    std::string json, err;
    if(!rpc_->callJson(function.toStdString(), a, json, err))
    {
        lastError_ = QString::fromStdString(err);
        emit error(lastError_);
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(json), &parseError);
    if(!doc.isObject())
    {
        lastError_ = QStringLiteral("archive service: unreadable reply: ") + parseError.errorString();
        emit error(lastError_);
        return false;
    }
    lastError_.clear();
    result = doc.object().toVariantMap();
    return true;
}

/** @brief The archived PVs matching `pattern`. */
QStringList ParasArchiveClient::listPVs(const QString& pattern)
{
    QVariantMap r;
    return call(QStringLiteral("listPVs"), {{QStringLiteral("pattern"), pattern}}, r)
               ? r.value(QStringLiteral("names")).toStringList() : QStringList();
}

/** @brief The configured groups and their PVs. */
QVariantMap ParasArchiveClient::listGroups()
{
    QVariantMap r;
    return call(QStringLiteral("listGroups"), QVariantMap(), r) ? r.value(QStringLiteral("groups")).toMap() : QVariantMap();
}

QVariantList ParasArchiveClient::history(const QString& pv, const QString& start, const QString& end, int limit,
                                         bool valuesOnly)
{
    QVariantMap r;
    const QVariantMap args{{QStringLiteral("pv"), pv}, {QStringLiteral("start"), start}, {QStringLiteral("end"), end},
                           {QStringLiteral("limit"), QString::number(limit)},
                           {QStringLiteral("values"), valuesOnly ? QStringLiteral("true") : QString()}};
    return call(QStringLiteral("history"), args, r) ? r.value(QStringLiteral("samples")).toList() : QVariantList();
}

/**
 * @brief The samples of a result plus a "missing" row for each PV with no
 *        value.
 */
static QVariantList withMissing(const QVariantMap& r)
{
    QVariantList rows = r.value(QStringLiteral("samples")).toList();
    const QStringList missing = r.value(QStringLiteral("missing")).toStringList();
    for(const QString& pv : missing)
        rows.append(QVariantMap{{QStringLiteral("pv"), pv}, {QStringLiteral("event"), QStringLiteral("missing")},
                                {QStringLiteral("kind"), QStringLiteral("none")}});
    return rows;
}

/** @brief The values of `pvs` (or group `group`) at a time. */
QVariantList ParasArchiveClient::valuesAt(const QString& group, const QStringList& pvs, const QString& at)
{
    QVariantMap r;
    const QVariantMap args{{QStringLiteral("group"), group}, {QStringLiteral("pvs"), pvs.join(QLatin1Char(','))},
                           {QStringLiteral("at"), at}};
    return call(QStringLiteral("valuesAt"), args, r) ? withMissing(r) : QVariantList();
}

/**
 * @brief Save a snapshot.
 *
 * @return its id, or "" on failure
 */
QString ParasArchiveClient::saveSnapshot(const QString& group, const QStringList& pvs, const QString& at,
                                         const QString& comment, const QString& author, const QString& name)
{
    QVariantMap r;
    const QVariantMap args{{QStringLiteral("group"), group}, {QStringLiteral("pvs"), pvs.join(QLatin1Char(','))},
                           {QStringLiteral("at"), at}, {QStringLiteral("comment"), comment},
                           {QStringLiteral("author"), author.isEmpty() ? qEnvironmentVariable("USER") : author},
                           {QStringLiteral("name"), name}};
    return call(QStringLiteral("saveSnapshot"), args, r) ? r.value(QStringLiteral("id")).toString() : QString();
}

QVariantList ParasArchiveClient::listSnapshots(const QString& name, const QString& comment, const QString& author,
                                               const QString& start, const QString& end)
{
    QVariantMap r;
    const QVariantMap args{{QStringLiteral("name"), name}, {QStringLiteral("comment"), comment},
                           {QStringLiteral("author"), author}, {QStringLiteral("start"), start},
                           {QStringLiteral("end"), end}};
    return call(QStringLiteral("listSnapshots"), args, r) ? r.value(QStringLiteral("snapshots")).toList()
                                                          : QVariantList();
}

QVariantList ParasArchiveClient::listConfigs(const QString& system, const QString& pattern)
{
    QVariantMap r;
    const QVariantMap args{{QStringLiteral("system"), system}, {QStringLiteral("pattern"), pattern}};
    return call(QStringLiteral("listGroups"), args, r) ? r.value(QStringLiteral("configs")).toList() : QVariantList();
}

/** @brief The values of snapshot `id`. */
QVariantList ParasArchiveClient::retrieveSnapshot(const QString& id)
{
    QVariantMap r;
    return call(QStringLiteral("retrieveSnapshot"), {{QStringLiteral("id"), id}}, r) ? withMissing(r) : QVariantList();
}

QVariantList ParasArchiveClient::restore(const QVariantList& rows, bool dryRun, const QString& protocol)
{
    /* Rows -> samples through the same JSON form the service sends. */
    QJsonObject wrapper;
    wrapper.insert(QStringLiteral("function"), QStringLiteral("valuesAt"));
    QVariantList samples;
    for(const QVariant& row : rows)
        if(row.toMap().value(QStringLiteral("event")).toString() != QLatin1String("missing"))
            samples.append(row);
    wrapper.insert(QStringLiteral("samples"), QJsonValue::fromVariant(samples));
    wrapper.insert(QStringLiteral("missing"), QJsonValue::fromVariant(QVariantList()));
    paras::archiver::QueryResult parsed;
    std::string err;
    if(!paras::archiver::parseResultJson(QJsonDocument(wrapper).toJson(QJsonDocument::Compact).toStdString(), parsed, err))
    {
        lastError_ = QString::fromStdString(err);
        emit error(lastError_);
        return QVariantList();
    }
    paras::archiver::RestoreOptions options;
    options.dryRun = dryRun;
    options.protocol = protocol.toStdString();
    options.timeoutSeconds = timeout_;
    const std::vector<paras::archiver::RestoreResult> results =
        paras::archiver::restore(*context_, parsed.samples, options);
    QVariantList out;
    for(const paras::archiver::RestoreResult& r : results)
        out.append(QVariantMap{{QStringLiteral("pv"), QString::fromStdString(r.pv)},
                               {QStringLiteral("outcome"), QString::fromLatin1(paras::archiver::outcomeName(r.outcome))},
                               {QStringLiteral("message"), QString::fromStdString(r.message)}});
    return out;
}

/** @brief A client value as a QVariant. */
static QVariant toVariant(const paras::client::Value& v)
{
    switch(v.kind())
    {
    case paras::client::Value::NUMBER:
    {
        if(v.size() == 1)
            return v.numbers()[0];
        QVariantList list;
        for(double d : v.numbers())
            list.append(d);
        return list;
    }
    case paras::client::Value::STRING:
    {
        if(v.size() == 1)
            return QString::fromStdString(v.strings()[0]);
        QVariantList list;
        for(const std::string& t : v.strings())
            list.append(QString::fromStdString(t));
        return list;
    }
    case paras::client::Value::ENUM:
        return QVariantMap{{QStringLiteral("index"), v.index()}, {QStringLiteral("choice"), QString::fromStdString(v.toString())}};
    default:
        return QVariant();
    }
}

QVariantList ParasArchiveClient::liveValues(const QStringList& pvs, const QStringList& protocols)
{
    struct Reply
    {
        std::mutex m;
        bool done = false;
        paras::client::Status status;
        paras::client::Data data;
    };
    std::vector<std::shared_ptr<paras::client::Channel>> channels;
    std::vector<std::shared_ptr<Reply>> replies;
    for(int i = 0; i < pvs.size(); ++i)
    {
        const QString proto = i < protocols.size() && protocols[i] == QLatin1String("ca") ? QStringLiteral("ca")
                                                                                             : QStringLiteral("pva");
        channels.push_back(context_->channel((proto + QStringLiteral("://") + pvs[i]).toStdString()));
        replies.push_back(std::make_shared<Reply>());
    }
    using clock = std::chrono::steady_clock;
    const auto deadline = clock::now() + std::chrono::milliseconds(static_cast<int>(timeout_ * 1000));
    std::vector<bool> asked(channels.size(), false);
    bool waiting = true;
    while(waiting && clock::now() < deadline)
    {
        waiting = false;
        for(std::size_t i = 0; i < channels.size(); ++i)
        {
            if(!asked[i] && channels[i]->connected())
            {
                std::shared_ptr<Reply> r = replies[i];
                channels[i]->get([r](const paras::client::Status& s, const paras::client::Data& d) {
                    std::lock_guard<std::mutex> l(r->m);
                    r->status = s;
                    r->data = d;
                    r->done = true;
                });
                asked[i] = true;
            }
            std::lock_guard<std::mutex> l(replies[i]->m);
            if(!replies[i]->done)
                waiting = true;
        }
        if(waiting)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    QVariantList out;
    for(std::size_t i = 0; i < channels.size(); ++i)
    {
        QVariantMap m{{QStringLiteral("pv"), pvs[static_cast<int>(i)]}};
        std::lock_guard<std::mutex> l(replies[i]->m);
        const bool ok = replies[i]->done && replies[i]->status.ok;
        m.insert(QStringLiteral("connected"), ok);
        if(ok)
        {
            const paras::client::Data& d = replies[i]->data;
            m.insert(QStringLiteral("value"), toVariant(d.value));
            m.insert(QStringLiteral("severity"), d.alarm.severity);
            m.insert(QStringLiteral("time"),
                     QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(d.time.secondsPastEpoch) * 1000 +
                                                    d.time.nanoseconds / 1000000)
                         .toUTC()
                         .toString(Qt::ISODateWithMs));
        }
        out.append(m);
        channels[i]->close();
    }
    return out;
}
