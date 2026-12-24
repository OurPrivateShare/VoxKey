#include "portable_network.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QNetworkReply>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <cstdio>

class Fixture {
public:
 QTcpServer server; QByteArray last; quint16 other=0; int requests=0;
 Fixture() {
  QObject::connect(&server,&QTcpServer::newConnection,&server,[this]{
   auto *s=server.nextPendingConnection();s->setParent(&server);
   QObject::connect(s,&QTcpSocket::readyRead,s,[this,s]{
    QByteArray req=s->property("request").toByteArray()+s->readAll();s->setProperty("request",req);
    if(req.indexOf("\r\n\r\n")<0 || s->property("sent").toBool())return;
    s->setProperty("sent",true);++requests;last=req;
    QByteArray path=req.split(' ').value(1),body="voice fixture";
    QByteArray head="HTTP/1.1 200 OK\r\n";
    if(path=="/cross" || path=="/private"){
      head="HTTP/1.1 307 Temporary Redirect\r\nLocation: http://127.0.0.1:"+QByteArray::number(other)+"/ok\r\n";body.clear();
    } else if(path=="/range"){head="HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 3-7/8\r\n";body="defgh";}
    else if(path=="/many"){body=QByteArray(3*1024*1024,'x');}
    else if(path=="/slow"){return;}
    else if(path=="/short"){s->write("HTTP/1.1 200 OK\r\nContent-Length: 10\r\nConnection: close\r\n\r\n12");s->disconnectFromHost();return;}
    s->write(head+"Content-Length: "+QByteArray::number(body.size())+"\r\nConnection: close\r\n\r\n"+body);s->disconnectFromHost();
   });
  });
 }
 QUrl url(const char *path){return QUrl(QString("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path));}
};
int main(int argc,char **argv) {
 QCoreApplication app(argc,argv);VoxNetworkAccessManager net;bool timed=false;
 auto await=[&](QNetworkReply*r){QEventLoop e;QTimer t;t.setSingleShot(true);QObject::connect(&t,&QTimer::timeout,&e,[&]{timed=true;r->abort();e.quit();});
   QObject::connect(r,&QNetworkReply::finished,&e,&QEventLoop::quit);t.start(25000);if(!r->isFinished())e.exec();};
 if(app.arguments().contains("--reject-local-certificate")){
   bool valid=false;int port=app.arguments().value(2).toInt(&valid);if(!valid||port<1||port>65535)return 30;
   auto *r=net.head(QNetworkRequest(QUrl(QString("https://127.0.0.1:%1/").arg(port))));await(r);
   std::printf("untrusted loopback TLS: Qt error %d\n",int(r->error()));
   return r->error()==QNetworkReply::SslHandshakeFailedError && !timed?0:31;
 }
 if(app.arguments().contains("--public-range")){
   QNetworkRequest publicModel(QUrl("https://huggingface.co/handy-computer/silero-vad-v6.2-gguf/resolve/97bbd75179f535e4708bccdf61e9278b8b60dfc7/silero-vad-v6.2-F32.gguf"));
   publicModel.setRawHeader("Range","bytes=0-63");
   publicModel.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::NoLessSafeRedirectPolicy);
   auto *r=net.get(publicModel);await(r);auto bytes=r->readAll();auto cr=r->rawHeader("Content-Range");
   std::printf("public model range: HTTP %d, Qt error %d, bytes %d, GGUF=%s, range=%s\n",r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),int(r->error()),bytes.size(),bytes.startsWith("GGUF")?"yes":"no",cr.constData());
   return !timed && r->error()==QNetworkReply::NoError && bytes.size()==64 && bytes.startsWith("GGUF") && cr.startsWith("bytes 0-63/")?0:32;
 }
 if(app.arguments().contains("--public-head")){
   auto *r=net.head(QNetworkRequest(QUrl("https://download.qt.io/")));await(r);
   std::printf("public TLS HEAD: HTTP %d, Qt network error %d\n",r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),int(r->error()));
   return r->error()==QNetworkReply::NoError && !timed?0:1;
 }
 Fixture a,b;if(!a.server.listen(QHostAddress::LocalHost,0)||!b.server.listen(QHostAddress::LocalHost,0))return 10;
 a.other=b.server.serverPort();b.other=a.server.serverPort();
 auto req=QNetworkRequest(a.url("/cross"));req.setRawHeader("Authorization","Bearer fixture-only");req.setRawHeader("x-api-key","local-fixture");req.setRawHeader("Range","bytes=3-");req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::NoLessSafeRedirectPolicy);
 auto *r=net.get(req);await(r);
 if(r->readAll()!="voice fixture" || r->error() || !a.last.contains("local-fixture")||b.last.contains("local-fixture")||b.last.contains("fixture-only")||!b.last.toLower().contains("range: bytes=3-")) return 11;
 req.setUrl(a.url("/private"));int prev=b.requests;auto *p=net.post(req,"private-test-body");await(p);if(!p->error() || prev!=b.requests)return 12;
 req.setUrl(a.url("/range"));r=net.get(req);await(r);if(r->readAll()!="defgh"||r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()!=206||r->rawHeader("Content-Range")!="bytes 3-7/8")return 13;
 r=net.get(QNetworkRequest(a.url("/many")));qint64 read=0;int parts=0;QObject::connect(r,&QNetworkReply::readyRead,r,[r,&read,&parts]{read+=r->readAll().size();++parts;});await(r);if(read!=3*1024*1024||parts<2||r->error())return 14;
 r=net.get(QNetworkRequest(a.url("/short")));await(r);if(!r->error())return 15;
 r=net.get(QNetworkRequest(a.url("/slow")));int done=0;QObject::connect(r,&QNetworkReply::finished,r,[&done]{++done;});QTimer::singleShot(50,r,&QNetworkReply::abort);await(r);r->abort();if(r->error()!=QNetworkReply::OperationCanceledError || done!=1)return 16;
 std::puts("PASS: redirect credentials, private POST, byte ranges, bounded streaming, short response, cancellation");
 return timed?20:0;
}
