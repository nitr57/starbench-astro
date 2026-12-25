// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogue_transport.h"

#include "file_io.h"

#include <QByteArray>
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace starbench::app {

namespace {

/// How often a waiting request looks at the cancel flag.
constexpr std::chrono::milliseconds cancel_interval{50};

class QtNetworkTransport final : public HttpTransport {
  public:
    explicit QtNetworkTransport(std::chrono::milliseconds time_limit) : time_limit_(time_limit) {}

    HttpResponse post(const HttpRequest& request, const std::atomic<bool>* cancel) override {
        return post_reporting(request, cancel, {});
    }

    HttpResponse
    post_reporting(const HttpRequest& request, const std::atomic<bool>* cancel,
                   const std::function<void(const TransferProgress&)>& received) override {
        if (cancel != nullptr && cancel->load()) {
            throw CatalogueCancelled();
        }
        // A manager of this thread: the transport may be used from any thread, and a manager
        // works on the thread it was made on.
        QNetworkAccessManager manager;
        QNetworkRequest message = request_for(request.url);
        message.setHeader(QNetworkRequest::ContentTypeHeader, to_qstring(request.content_type));
        QNetworkReply* reply = manager.post(
            message, QByteArray(request.body.data(), static_cast<qsizetype>(request.body.size())));
        HttpPartResponse answer = transfer(
            reply, request.url, {request.connect_limit, request.silence_limit, request.time_limit},
            cancel, received, 0);
        return {answer.status, std::move(answer.content_type), std::move(answer.body)};
    }

    HttpResponse get(const HttpRequest& request, const std::atomic<bool>* cancel) override {
        if (cancel != nullptr && cancel->load()) {
            throw CatalogueCancelled();
        }
        QNetworkAccessManager manager;
        QNetworkReply* reply = manager.get(request_for(request.url));
        HttpPartResponse answer = transfer(
            reply, request.url, {request.connect_limit, request.silence_limit, request.time_limit},
            cancel, {}, 0);
        return {answer.status, std::move(answer.content_type), std::move(answer.body)};
    }

    [[nodiscard]] bool fetches_files() const override { return true; }

    HttpPartResponse
    get_part(const HttpPartRequest& request, const std::atomic<bool>* cancel,
             const std::function<void(const TransferProgress&)>& received) override {
        if (cancel != nullptr && cancel->load()) {
            throw CatalogueCancelled();
        }
        QNetworkAccessManager manager;
        QNetworkRequest message = request_for(request.url);
        const std::uint64_t length = std::max<std::uint64_t>(request.length, 1);
        message.setRawHeader(
            "Range", QByteArray("bytes=") +
                         QByteArray::number(static_cast<qulonglong>(request.first)) + '-' +
                         QByteArray::number(static_cast<qulonglong>(request.first + length - 1)));
        // The file as it is: no compression of the transfer on top of the file's own.
        message.setRawHeader("Accept-Encoding", "identity");
        QNetworkReply* reply = manager.get(message);
        return transfer(reply, request.url,
                        {request.connect_limit, request.silence_limit, request.time_limit}, cancel,
                        received, length);
    }

  private:
    struct Limits {
        std::chrono::milliseconds connect;
        std::chrono::milliseconds silence;
        std::chrono::milliseconds whole;
    };

    static QNetworkRequest request_for(const std::string& url) {
        QNetworkRequest message(QUrl(to_qstring(url)));
        message.setHeader(QNetworkRequest::UserAgentHeader, to_qstring(catalogue_user_agent()));
        // Qt would otherwise send the languages of the system.
        message.setRawHeader("Accept-Language", "en");
        message.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::SameOriginRedirectPolicy);
        // No cookies are kept or sent.
        message.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        message.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        return message;
    }

    /// Waits for the reply within the limits; at most most bytes of body (0 for any), which an
    /// answer longer than that is stopped at.
    HttpPartResponse transfer(QNetworkReply* reply, const std::string& url, const Limits& limits,
                              const std::atomic<bool>* cancel,
                              const std::function<void(const TransferProgress&)>& received,
                              std::uint64_t most) {
        HttpRequest request;
        request.connect_limit = limits.connect;
        request.silence_limit = limits.silence;
        request.time_limit = limits.whole;
        QEventLoop loop;
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        if (received) {
            // Qt gives -1 for the total when the answer does not announce its length, as an
            // answer that the archive produces while it sends it does not.
            QObject::connect(reply, &QNetworkReply::downloadProgress, &loop,
                             [&received](qint64 bytes, qint64 total) {
                                 TransferProgress arrived;
                                 arrived.received =
                                     static_cast<std::uint64_t>(std::max<qint64>(0, bytes));
                                 if (total >= 0) {
                                     arrived.total = static_cast<std::uint64_t>(total);
                                 }
                                 received(arrived);
                             });
        }
        // The transport's own time limit is for silence, not for the whole transfer: a timer of
        // our own that every sign of life of the transfer starts again, so that a long answer
        // that keeps coming is never cut off. (Qt's own transfer timeout does not start again
        // with the data of every kind of connection.) A request may set a shorter silence, a
        // limit for the connection and one for the whole request.
        enum class Expired { none, connection, silence, whole };
        Expired expired = Expired::none;
        const std::chrono::milliseconds silence_limit =
            request.silence_limit.count() > 0 ? request.silence_limit : time_limit_;
        QTimer silence;
        silence.setSingleShot(true);
        silence.setInterval(silence_limit);
        QObject::connect(&silence, &QTimer::timeout, &loop, [&] {
            expired = Expired::silence;
            reply->abort();
        });
        QTimer connection;
        connection.setSingleShot(true);
        connection.setInterval(request.connect_limit);
        QObject::connect(&connection, &QTimer::timeout, &loop, [&] {
            expired = Expired::connection;
            reply->abort();
        });
        QTimer whole;
        whole.setSingleShot(true);
        whole.setInterval(request.time_limit);
        QObject::connect(&whole, &QTimer::timeout, &loop, [&] {
            expired = Expired::whole;
            reply->abort();
        });
        const auto alive = [&silence, &connection] {
            connection.stop();
            silence.start();
        };
        QObject::connect(reply, &QNetworkReply::requestSent, &connection, &QTimer::stop);
        QObject::connect(reply, &QNetworkReply::downloadProgress, &silence, alive);
        QObject::connect(reply, &QNetworkReply::uploadProgress, &silence, alive);
        QObject::connect(reply, &QNetworkReply::readyRead, &silence, alive);
        QObject::connect(reply, &QNetworkReply::metaDataChanged, &silence, alive);
        bool too_long = false;
        if (most > 0) {
            QObject::connect(reply, &QNetworkReply::downloadProgress, &loop,
                             [&too_long, reply, most](qint64 bytes, qint64 total) {
                                 if (static_cast<std::uint64_t>(std::max<qint64>(bytes, total)) >
                                     most) {
                                     too_long = true;
                                     reply->abort();
                                 }
                             });
        }
        bool cancelled = false;
        QTimer watch;
        watch.setInterval(cancel_interval);
        QObject::connect(&watch, &QTimer::timeout, &loop, [&] {
            if (cancel != nullptr && cancel->load()) {
                cancelled = true;
                reply->abort();
            }
        });
        if (!reply->isFinished()) {
            watch.start();
            silence.start();
            if (request.connect_limit.count() > 0) {
                connection.start();
            }
            if (request.time_limit.count() > 0) {
                whole.start();
            }
            loop.exec();
        }
        watch.stop();
        silence.stop();
        connection.stop();
        whole.stop();
        reply->deleteLater();
        if (cancelled) {
            throw CatalogueCancelled();
        }

        HttpPartResponse response;
        response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const std::string host = QUrl(to_qstring(url)).host().toStdString();
        if (too_long) {
            throw CatalogueError(host + " sent more than the part of the file asked for");
        }
        const auto within = [](std::chrono::milliseconds limit) {
            const auto seconds = std::max<long long>(1, (limit.count() + 999) / 1000);
            return "within " + std::to_string(seconds) + (seconds == 1 ? " second" : " seconds");
        };
        if (expired == Expired::connection) {
            throw CatalogueTimeout("cannot reach " + host + ": no connection " +
                                   within(request.connect_limit));
        }
        if (expired == Expired::whole) {
            throw CatalogueTimeout("the answer of " + host + " did not come " +
                                   within(request.time_limit));
        }
        const bool timed_out =
            expired == Expired::silence || reply->error() == QNetworkReply::TimeoutError;
        const std::string no_answer = "no answer " + within(silence_limit);
        if (response.status == 0) {
            // No HTTP answer at all: the network, the name, TLS or the time limit.
            if (timed_out) {
                throw CatalogueTimeout("cannot reach " + host + ": " + no_answer);
            }
            throw CatalogueError("cannot reach " + host + ": " +
                                 reply->errorString().toStdString());
        }
        if (timed_out) {
            // The answer began and then nothing more came for the whole time limit: what came
            // is not all of it.
            throw CatalogueTimeout("the answer of " + host + " stopped coming: " + no_answer);
        }
        response.content_type =
            reply->header(QNetworkRequest::ContentTypeHeader).toString().toStdString();
        const QByteArray body = reply->readAll();
        response.body.assign(body.constData(), static_cast<std::size_t>(body.size()));
        // "bytes 0-99/1234": the length of the whole file after the slash.
        const QByteArray range = reply->rawHeader("Content-Range");
        if (const qsizetype slash = range.lastIndexOf('/'); slash >= 0) {
            bool valid = false;
            const qulonglong size = range.mid(slash + 1).trimmed().toULongLong(&valid);
            if (valid) {
                response.file_size = size;
            }
        }
        return response;
    }

    std::chrono::milliseconds time_limit_;
};

} // namespace

std::shared_ptr<HttpTransport> catalogue_transport(std::chrono::milliseconds time_limit) {
    return std::make_shared<QtNetworkTransport>(time_limit);
}

} // namespace starbench::app
