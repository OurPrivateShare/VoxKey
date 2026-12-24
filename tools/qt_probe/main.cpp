#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPluginLoader>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QWidget>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QTranslator>
#include <cstdio>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstring>
#include <string>
#include <vector>
#include <QFile>
#include <QFileInfo>

namespace {
std::wstring objectName(HANDLE object) {
    DWORD need=0;
    GetUserObjectInformationW(object,UOI_NAME,nullptr,0,&need);
    if(!need||need>32768)return {};
    std::vector<wchar_t> buffer(need/sizeof(wchar_t)+1);
    if(!GetUserObjectInformationW(object,UOI_NAME,buffer.data(),need,&need))return {};
    return buffer.data();
}
// Never switch the input desktop, create global shortcuts, play audio or read
// the clipboard. A private desktop is released when its last handle closes.
int runPrivateProbe() {
    wchar_t module[32768];
    DWORD len=GetModuleFileNameW(nullptr,module,32768);
    if(!len||len>=32768)return 40;
    auto token=L"VoxKeyPackageProbe_"+std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(GetTickCount64());
    auto station=objectName(GetProcessWindowStation());
    if(station.empty())return 41;
    HDESK desktop=CreateDesktopW(token.c_str(),nullptr,nullptr,0,DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS|DESKTOP_CREATEWINDOW|DESKTOP_CREATEMENU|DESKTOP_ENUMERATE,nullptr);
    if(!desktop){std::fprintf(stderr,"Private desktop unavailable (%lu)\n",GetLastError());return 42;}
    auto desk=station+L"\\"+token;
    std::wstring cmd=L"\""+std::wstring(module)+L"\" --private-native-child "+token;
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.lpDesktop=&desk[0];
    PROCESS_INFORMATION child{};
    BOOL created=CreateProcessW(module,&cmd[0],nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child);
    if(!created){CloseDesktop(desktop);return 43;}
    CloseHandle(child.hThread);
    DWORD result=44;
    if(WaitForSingleObject(child.hProcess,30000)==WAIT_OBJECT_0)GetExitCodeProcess(child.hProcess,&result);
    else {TerminateProcess(child.hProcess,44);WaitForSingleObject(child.hProcess,3000);}
    CloseHandle(child.hProcess);CloseDesktop(desktop);
    if(result)return int(result);
    auto path=QFileInfo(QString::fromWCharArray(module)).absoluteDir().filePath(QString::fromStdWString(token)+".json");
    QFile file(path);if(!file.open(QIODevice::ReadOnly))return 45;
    const auto bytes=file.readAll();file.close();file.remove();
    std::puts(bytes.constData());return 0;
}
}
#endif

int main(int argc,char **argv){
    bool native=false;
    QString nativeToken;
#ifdef Q_OS_WIN
    if(argc==2&&std::strcmp(argv[1],"--private-native-parent")==0)return runPrivateProbe();
    if(argc==3&&std::strcmp(argv[1],"--private-native-child")==0){
        nativeToken=QString::fromLatin1(argv[2]);
        auto actual=objectName(GetThreadDesktop(GetCurrentThreadId()));
        if(!nativeToken.startsWith("VoxKeyPackageProbe_")||actual!=nativeToken.toStdWString())return 46;
        qputenv("QT_QPA_PLATFORM","windows");native=true;
    }
#endif
    QApplication app(argc,argv);
    const QDir root(QCoreApplication::applicationDirPath());
    QStringList files={"platforms/qwindows.dll","platforms/qoffscreen.dll","sqldrivers/qsqlite.dll",
                       "audio/qtaudio_windows.dll","mediaservice/dsengine.dll","mediaservice/wmfengine.dll"};
    bool ok=QGuiApplication::platformName()==(native?"windows":"offscreen");
    QJsonArray out;
    for(const auto &name:files){
        QPluginLoader plugin(root.filePath("plugins/"+name));
        const bool loaded=plugin.load();ok=ok&&loaded;
        out.append(QJsonObject{{"plugin",name},{"loaded",loaded},{"keys",plugin.metaData().value("MetaData").toObject().value("Keys")}});
        if(loaded)plugin.unload();
    }
    QSqlDatabase db=QSqlDatabase::addDatabase("QSQLITE");db.setDatabaseName(":memory:");
    bool sql=db.open();
    QSqlQuery q(db);sql=sql&&q.exec("SELECT 23")&&q.next()&&q.value(0).toInt()==23;
    QWidget widget;widget.resize(24,24);QImage raster(widget.size(),QImage::Format_ARGB32);widget.render(&raster);
    QTranslator cn;
    bool loaded=cn.load(root.filePath("translations/qt_zh_CN.qm")) || cn.load(root.filePath("translations/qtbase_zh_CN.qm"));
    auto cancel=cn.translate("QDialogButtonBox","Cancel");
    if(cancel.isEmpty())cancel=cn.translate("QPlatformTheme","Cancel");
    const bool translated=loaded&&!cancel.isEmpty()&&cancel!="Cancel";
    QTranslator tw;
    const bool twLoaded=tw.load(QStringLiteral("qt_zh_TW.qm"),root.filePath("translations"));
    auto twCancel=tw.translate("QPlatformTheme","Cancel");
    if(twCancel.isEmpty())twCancel=tw.translate("QDialogButtonBox","Cancel");
    const bool twTranslated=twLoaded&&!twCancel.isEmpty()&&twCancel!="Cancel";
    QTranslator twBase;
    const bool twBaseLoaded=twBase.load(root.filePath("translations/qtbase_zh_TW.qm"));
    if(twBaseLoaded)QCoreApplication::installTranslator(&twBase);
    QCoreApplication::installTranslator(&tw);
    QDialogButtonBox twButtons(QDialogButtonBox::Cancel);
    const auto actualTwButton=twButtons.button(QDialogButtonBox::Cancel)->text();
    QCoreApplication::removeTranslator(&tw);
    if(twBaseLoaded)QCoreApplication::removeTranslator(&twBase);
    ok=ok&&translated&&twTranslated&&!actualTwButton.isEmpty()&&actualTwButton!="Cancel";
    QJsonObject result{{"zhTwCatalog",twTranslated},{"zhTwCancel",twCancel},{"nativeTwCancelButton",actualTwButton},{"zhCatalog",translated},{"qt",qVersion()},{"platform",QGuiApplication::platformName()},{"sqlite",sql},
                       {"widgetRaster",!raster.isNull()},{"plugins",out}};
#ifdef Q_OS_WIN
    result["privateDesktop"]=native;
    if(native) {
        const bool hwnd=IsWindow(reinterpret_cast<HWND>(widget.winId()));
        ok=ok&&hwnd;result["nativeWindowHandle"]=hwnd;
        QFile output(root.filePath(nativeToken+".json"));
        if(!output.open(QIODevice::WriteOnly|QIODevice::NewOnly))return 47;
        output.write(QJsonDocument(result).toJson(QJsonDocument::Compact));output.close();
    } else
#endif
    std::puts(QJsonDocument(result).toJson(QJsonDocument::Compact).constData());
    return ok&&sql&&!raster.isNull()?0:1;
}
