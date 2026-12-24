#include "portable_network.h"
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <QHostAddress>
#include <QMutex>
#include <QNetworkReply>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>
#include <atomic>
#include <cstring>
#include <memory>

namespace {
using Headers = QList<QPair<QByteArray,QByteArray>>;
constexpr qint64 backlogLimit = 512 * 1024;
constexpr int maxUnread = 8 * 1024 * 1024;

struct Channel {
    std::atomic<bool> stopped{false};
    QMutex lock;
    QWaitCondition space;
    qint64 queued = 0;
    void stop() { QMutexLocker g(&lock); stopped.store(true); space.wakeAll(); }
    bool reserve(int count) {
        QMutexLocker g(&lock);
        while (!stopped && queued + count > backlogLimit) space.wait(&lock);
        if (stopped) return false;
        queued += count;
        return true;
    }
    void delivered(int count) { QMutexLocker g(&lock); queued -= count; space.wakeAll(); }
};
struct Handle {
    HINTERNET value;
    explicit Handle(HINTERNET v) : value(v) {}
    ~Handle() { if (value) WinHttpCloseHandle(value); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    operator HINTERNET() const { return value; }
};
bool validUrl(const QUrl &url) {
    const bool local = url.host().compare("localhost", Qt::CaseInsensitive)==0 || QHostAddress(url.host()).isLoopback();
    return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty()
        && (url.scheme()=="https" || (url.scheme()=="http" && local));
}
int effectivePort(const QUrl &url) { return url.port(url.scheme()=="https" ? 443 : 80); }
bool noProxy(const QUrl &u) {
    const QString host=u.host().toLower();
    QHostAddress ip(host);
    if (host=="localhost" || ip.isLoopback())return true;
    QByteArray value=qgetenv("no_proxy");if(value.isEmpty())value=qgetenv("NO_PROXY");
    for (auto bytes:value.split(',')) {
        QString rule=QString::fromLatin1(bytes.trimmed()).toLower();
        if(rule=="*")return true;
        if(rule.isEmpty())continue;
        if(rule.contains('/')) {
            const auto subnet=QHostAddress::parseSubnet(rule);
            if(!ip.isNull()&&!subnet.first.isNull()&&ip.isInSubnet(subnet))return true;
            continue;
        }
        // URL parsing preserves bracketed IPv6 and optional port; a bare IPv6
        // literal is an exact address, never a wildcard.
        if(rule.startsWith("*."))rule.remove(0,2);
        while(rule.startsWith('.'))rule.remove(0,1);
        QHostAddress literal(rule);
        if(!literal.isNull()){if(ip==literal)return true;continue;}
        auto r=QUrl::fromEncoded(("http://"+rule).toLatin1(),QUrl::StrictMode);
        if(!r.isValid()||r.host().isEmpty()||!r.userInfo().isEmpty())continue;
        if(r.port(-1)>=0 && r.port()!=effectivePort(u))continue;
        if(host==r.host()||host.endsWith("."+r.host()))return true;
    }
    return false;
}
bool applyProxy(HINTERNET request,const QUrl &u,QString &problem) {
    if(noProxy(u)) {
        WINHTTP_PROXY_INFO direct{WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS};
        if(!WinHttpSetOption(request,WINHTTP_OPTION_PROXY,&direct,sizeof(direct))){problem="Unable to set direct route.";return false;}
        return true;
    }
    auto setting=u.scheme()=="https"?qgetenv("https_proxy"):qgetenv("http_proxy");
    if(setting.isEmpty())setting=u.scheme()=="https"?qgetenv("HTTPS_PROXY"):qgetenv("HTTP_PROXY");
    if(setting.isEmpty())setting=qgetenv("all_proxy");
    if(setting.isEmpty())setting=qgetenv("ALL_PROXY");
    if(setting.isEmpty())return true; // inherit the OS proxy selected by WinHTTP
    if(!setting.contains("://"))setting.prepend("http://");
    const QUrl proxy=QUrl::fromEncoded(setting,QUrl::StrictMode);
    if(proxy.scheme()!="http"||!proxy.isValid()||proxy.host().isEmpty()||!proxy.userInfo().isEmpty()
       ||proxy.hasQuery()||proxy.hasFragment()||(!proxy.path().isEmpty()&&proxy.path()!="/")||proxy.port(80)<1||proxy.port(80)>65535) {
        problem="Unsupported environment proxy. Use an unauthenticated HTTP proxy or configure the operating system proxy.";
        return false; // never bypass an explicitly configured proxy on failure
    }
    QString host=proxy.host();if(host.contains(':'))host="["+host+"]";
    auto address=(host+":"+QString::number(proxy.port(80))).toStdWString();
    WINHTTP_PROXY_INFO routed{WINHTTP_ACCESS_TYPE_NAMED_PROXY,&address[0],WINHTTP_NO_PROXY_BYPASS};
    if(!WinHttpSetOption(request,WINHTTP_OPTION_PROXY,&routed,sizeof(routed))){problem="Unable to use the configured proxy.";return false;}
    return true;
}

bool sameOrigin(const QUrl &a,const QUrl &b) {
    return a.scheme()==b.scheme() && a.host().compare(b.host(),Qt::CaseInsensitive)==0 && effectivePort(a)==effectivePort(b);
}
bool publicHeader(const QByteArray &name) {
    const auto n=name.toLower();
    return n=="range" || n=="if-range" || n=="accept" || n=="user-agent";
}
bool excluded(const QByteArray &name) {
    const auto n=name.toLower();
    return n=="host" || n=="connection" || n=="proxy-connection" || n=="content-length" ||
           n=="transfer-encoding" || n=="proxy-authorization" || n=="cookie";
}
QNetworkReply::NetworkError netError(DWORD e) {
    switch(e) {
    case ERROR_WINHTTP_TIMEOUT:return QNetworkReply::TimeoutError;
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:return QNetworkReply::HostNotFoundError;
    case ERROR_WINHTTP_CANNOT_CONNECT:return QNetworkReply::ConnectionRefusedError;
    case ERROR_WINHTTP_CONNECTION_ERROR:return QNetworkReply::RemoteHostClosedError;
    case ERROR_WINHTTP_SECURE_FAILURE:return QNetworkReply::SslHandshakeFailedError;
    default:return QNetworkReply::UnknownNetworkError;
    }
}
class Transfer final : public QThread {
    Q_OBJECT
public:
    std::shared_ptr<Channel> channel;
    QUrl url;
    QByteArray method, body;
    Headers headers;
    bool allowRedirects = true;
    QString invalid;
signals:
    void metadata(const QUrl &url, int code, const QByteArray &raw);
    void chunk(const QByteArray &data);
    void complete(int error, const QString &message);
private:
    void fail(const char *phase,DWORD e) {
        // Never log a URL, header, payload, or credential.
        emit complete(netError(e),QString::fromLatin1("WinHTTP %1 (%2)").arg(QString::fromLatin1(phase)).arg(e));
    }
    void run() override {
        if(!invalid.isEmpty()) { emit complete(QNetworkReply::ProtocolInvalidOperationError,invalid); return; }
        if(!validUrl(url)) { emit complete(QNetworkReply::ProtocolInvalidOperationError,QStringLiteral("HTTPS required (except loopback).")); return; }
        Handle session(WinHttpOpen(L"VoxKey",WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
        if(!session) { fail("open",GetLastError());return; }
        if(!WinHttpSetTimeouts(session,10000,12000,20000,20000)) {fail("timeouts",GetLastError());return;}
        DWORD tls=WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
        DWORD modern=tls | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
        if (!WinHttpSetOption(session,WINHTTP_OPTION_SECURE_PROTOCOLS,&modern,sizeof(modern)))
#endif
        if (!WinHttpSetOption(session,WINHTTP_OPTION_SECURE_PROTOCOLS,&tls,sizeof(tls))) {fail("TLS protocols",GetLastError());return;}
        bool stripped=false;
        for(int hop=0;hop<=6&&!channel->stopped;++hop) {
            const auto host=QString::fromLatin1(QUrl::toAce(url.host())).toStdWString();
            // QUrl::toAce is for DNS names; bracketless IPv6 literals need the raw host.
            const auto server=host.empty()?url.host().toStdWString():host;
            Handle conn(WinHttpConnect(session,server.c_str(),static_cast<INTERNET_PORT>(effectivePort(url)),0));
            if(!conn) {fail("connect",GetLastError());return;}
            QString target=url.path(QUrl::FullyEncoded);if(target.isEmpty()) target="/";
            if(url.hasQuery()) target+="?"+url.query(QUrl::FullyEncoded);
            const auto path=target.toStdWString();const auto verb=QString::fromLatin1(method).toStdWString();
            DWORD flags=WINHTTP_FLAG_ESCAPE_DISABLE | (url.scheme()=="https" ? WINHTTP_FLAG_SECURE : 0);
            Handle request(WinHttpOpenRequest(conn,verb.c_str(),path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,flags));
            if(!request) {fail("request",GetLastError());return;}
            QString proxyProblem;
            if(!applyProxy(request,url,proxyProblem)){emit complete(QNetworkReply::ProxyConnectionRefusedError,proxyProblem);return;}
            DWORD disabled=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
            if (!WinHttpSetOption(request,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled))) {fail("redirect policy",GetLastError());return;}
            QStringList lines;
            for(const auto &h:headers) {
                if(excluded(h.first)||(stripped&&!publicHeader(h.first)))continue;
                if(method=="GET" && h.first.toLower()=="content-type")continue;
                if(h.first.contains('\r')||h.first.contains('\n')||h.second.contains('\r')||h.second.contains('\n')||h.first.contains('\0')||h.second.contains('\0')) {
                    emit complete(QNetworkReply::ProtocolInvalidOperationError,QStringLiteral("Invalid HTTP header."));return;
                }
                lines<<QString::fromLatin1(h.first+": "+h.second);
            }
            const auto reqHeaders=lines.join("\r\n").toStdWString();
            const DWORD bodySize=static_cast<DWORD>(body.size());
            if(!WinHttpSendRequest(request,reqHeaders.empty()?WINHTTP_NO_ADDITIONAL_HEADERS:reqHeaders.c_str(),
                  static_cast<DWORD>(reqHeaders.size()),body.isEmpty()?WINHTTP_NO_REQUEST_DATA:body.data(),bodySize,bodySize,0)
                  ||!WinHttpReceiveResponse(request,nullptr)) {fail("response",GetLastError());return;}
            DWORD status=0,ss=sizeof(status);
            if(!WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&ss,WINHTTP_NO_HEADER_INDEX)) {fail("status",GetLastError());return;}
            DWORD sz=0;WinHttpQueryHeaders(request,WINHTTP_QUERY_RAW_HEADERS_CRLF,WINHTTP_HEADER_NAME_BY_INDEX,nullptr,&sz,WINHTTP_NO_HEADER_INDEX);
            if(sz==0||sz>256*1024) {emit complete(QNetworkReply::ProtocolFailure,QStringLiteral("Invalid HTTP response header size."));return;}
            QVector<wchar_t> raw(static_cast<int>(sz/sizeof(wchar_t)+1),0);
            if(!WinHttpQueryHeaders(request,WINHTTP_QUERY_RAW_HEADERS_CRLF,WINHTTP_HEADER_NAME_BY_INDEX,raw.data(),&sz,WINHTTP_NO_HEADER_INDEX)) {fail("headers",GetLastError());return;}
            const auto headerText=QString::fromWCharArray(raw.constData()).toLatin1();
            if(status==301||status==302||status==303||status==307||status==308) {
                QByteArray location;
                for(const auto &ln:headerText.split('\n')) if(ln.toLower().startsWith("location:")){location=ln.mid(9).trimmed();break;}
                const QUrl next=url.resolved(QUrl::fromEncoded(location,QUrl::StrictMode));
                const bool changed=!sameOrigin(url,next);
                if(!allowRedirects||hop==6||location.isEmpty()||!validUrl(next)||(url.scheme()=="https"&&next.scheme()!="https")
                   ||(changed && method!="GET" && method!="HEAD")) {
                    emit metadata(url,int(status),headerText);
                    emit complete(QNetworkReply::ProtocolFailure,QStringLiteral("Redirect blocked by the request policy."));return;
                }
                if(changed)stripped=true;
                if(status==303 || ((status==301||status==302)&&method=="POST")) {if(method!="HEAD") method="GET";body.clear();}
                url=next; continue;
            }
            emit metadata(url,int(status),headerText);
            char buffer[64*1024]; DWORD received=0;
            while(!channel->stopped) {
                if(!WinHttpReadData(request,buffer,sizeof(buffer),&received)) {fail("read",GetLastError());return;}
                if(received==0)break;
                if(!channel->reserve(int(received)))return;
                emit chunk(QByteArray(buffer,int(received)));
            }
            if(channel->stopped)return;
            QNetworkReply::NetworkError err=QNetworkReply::NoError;
            if(status==401||status==403)err=QNetworkReply::ContentAccessDenied;
            else if(status==404)err=QNetworkReply::ContentNotFoundError;
            else if(status>=500)err=QNetworkReply::InternalServerError;
            else if(status>=400)err=QNetworkReply::ProtocolInvalidOperationError;
            emit complete(err,err==QNetworkReply::NoError?QString():QString("HTTP %1").arg(status));return;
        }
    }
};

class Reply final : public QNetworkReply {
    QByteArray unread;
    qint64 progress=0, expected=-1;
    std::shared_ptr<Channel> channel=std::make_shared<Channel>();
    void finish(NetworkError e,const QString &why) {
        if(isFinished())return;
        if(e==NoError && expected>=0 && operation()!=QNetworkAccessManager::HeadOperation && progress!=expected)
            {e=RemoteHostClosedError;setError(e,QStringLiteral("Incomplete HTTP response."));}
        else if(e!=NoError)setError(e,why);
        setFinished(true);
        if(e!=NoError)emit errorOccurred(e);
        emit finished();
    }
public:
    Reply(QNetworkAccessManager::Operation op,const QNetworkRequest &req,QIODevice *data,QObject *parent):QNetworkReply(parent) {
        setRequest(req);setUrl(req.url());setOperation(op);open(QIODevice::ReadOnly|QIODevice::Unbuffered);
        auto *w=new Transfer;
        w->channel=channel;w->url=req.url();
        switch(op) {case QNetworkAccessManager::GetOperation:w->method="GET";break;
        case QNetworkAccessManager::PostOperation:w->method="POST";break;
        case QNetworkAccessManager::HeadOperation:w->method="HEAD";break;
        default:w->invalid=QStringLiteral("HTTP method not supported.");}
        if(data) {
            constexpr int maxBody=16*1024*1024;
            w->body=data->read(maxBody+1);
            if(!data->atEnd() || w->body.size()>maxBody) w->invalid=QStringLiteral("Request body exceeds limit.");
        }
        auto policy=req.attribute(QNetworkRequest::RedirectPolicyAttribute);
        w->allowRedirects=!policy.isValid() || policy.toInt()==QNetworkRequest::NoLessSafeRedirectPolicy;
        for(const auto &name:req.rawHeaderList())w->headers.append(qMakePair(name,req.rawHeader(name)));
        connect(w,&Transfer::metadata,this,[this](const QUrl &u,int code,const QByteArray &raw){
            if(isFinished())return;
            setUrl(u);setAttribute(QNetworkRequest::HttpStatusCodeAttribute,code);
            for(const auto &l:raw.split('\n')) {
                const int sep=l.indexOf(':');if(sep<=0||l.startsWith("HTTP/"))continue;
                const auto key=l.left(sep).trimmed(),val=l.mid(sep+1).trimmed();setRawHeader(key,val);
            }
            bool ok=false;const auto length=rawHeader("Content-Length").toLongLong(&ok);
            expected=ok&&length>=0?length:-1;emit metaDataChanged();
        },Qt::QueuedConnection);
        connect(w,&Transfer::chunk,this,[this](const QByteArray &bytes){
            channel->delivered(bytes.size());if(isFinished())return;
            if(unread.size()>maxUnread-bytes.size()){channel->stop();finish(ContentAccessDenied,QStringLiteral("Unconsumed response exceeds limit."));return;}
            unread.append(bytes);progress+=bytes.size();emit readyRead();if(!isFinished())emit downloadProgress(progress,expected);
        },Qt::QueuedConnection);
        connect(w,&Transfer::complete,this,[this](int e,const QString &why){finish(static_cast<NetworkError>(e),why);},Qt::QueuedConnection);
        connect(w,&QThread::finished,w,&QObject::deleteLater);
        w->start();
    }
    ~Reply() override {channel->stop();}
    void abort() override {if(isFinished())return;channel->stop();unread.clear();finish(OperationCanceledError,QStringLiteral("Cancelled."));}
    qint64 bytesAvailable() const override {return unread.size()+QIODevice::bytesAvailable();}
    bool isSequential() const override {return true;}
    qint64 readData(char *dest,qint64 max) override {
        const auto n=qMin(qint64(unread.size()),max);
        if(n<=0)return isFinished()?-1:0;
        std::memcpy(dest,unread.constData(),static_cast<size_t>(n));unread.remove(0,int(n));return n;
    }
};
}
QNetworkReply *VoxNetworkAccessManager::createRequest(Operation op,const QNetworkRequest &req,QIODevice *data) {
    return new Reply(op,req,data,this);
}
#include "portable_network.moc"
#endif
