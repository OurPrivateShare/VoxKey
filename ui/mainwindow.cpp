#include "mainwindow.h"
#include "store.h"
#include <QtWidgets>
#include <QDir>
#include <QLocale>
#include <QTimer>
#include <QLibraryInfo>
#include <QTranslator>
#include "locale_zh_tw.h"
#include <cmath>

namespace {
const char* namesZh[]={"听写工作台","历史记录","本地模型","高级设置","AI 后处理","诊断日志","关于"};
const char* namesEn[]={"Dictation","History","Models","Preferences","AI processing","Diagnostics","About"};
}
MainWindow::MainWindow(Store *store,QWidget *parent):QMainWindow(parent),db(store){
    language=get("app_language","system").toString();
    english=language=="en"||(language=="system"&&QLocale::system().language()!=QLocale::Chinese);
    traditionalTaiwan=language=="zh-TW"||(language=="system"&&QLocale::system().language()==QLocale::Chinese&&QLocale::system().script()==QLocale::TraditionalHanScript);
    // Use the same chosen locale for Qt-standard dialog captions; the native
    // operating-system file picker can still use its own locale.
    if(!english){qtLocale=new QTranslator(this);const QString file=traditionalTaiwan?"qt_zh_TW":"qt_zh_CN";if(qtLocale->load(file,QDir(QCoreApplication::applicationDirPath()).filePath("translations"))||qtLocale->load(file,QLibraryInfo::location(QLibraryInfo::TranslationsPath)))qApp->installTranslator(qtLocale);}
#ifdef Q_OS_WIN
    // Qt resolves this to the installed CJK UI family, falling back on older Windows.
    QFont uiFont=font();uiFont.setFamily("Microsoft YaHei UI");QApplication::setFont(uiFont);setFont(uiFont);
#endif
    setWindowTitle("VoxKey");setWindowIcon(voxIcon("voice",QColor("#DE588E")));
    setAcceptDrops(true); resize(840,660);setMinimumSize(740,490);
    buildShell();applyTheme();buildTray();navigate(0);
    QTimer::singleShot(0,this,[this]{emit modelActionRequested("refresh",{});});
}
MainWindow::~MainWindow(){delete overlay;if(qtLocale)qApp->removeTranslator(qtLocale);}
QString MainWindow::t(const char *zh,const char *en) const{
    if(english)return QString::fromUtf8(en);
    if(!traditionalTaiwan)return QString::fromUtf8(zh);
    static const QHash<QString,QString> translations=[](){QHash<QString,QString> map;for(const auto &p:voxTraditionalTaiwan)map.insert(QString::fromUtf8(p.source),QString::fromUtf8(p.translated));return map;}();
    const auto source=QString::fromUtf8(zh);return translations.value(source,source);
}
QVariant MainWindow::get(const QString &key,const QVariant &fallback) const{return db?db->value(key,fallback):fallback;}
bool MainWindow::save(const QString &key,const QVariant &value){
    if(!db || !db->setValue(key,value)){showError(db?db->lastError():t("无法写入设置。","Cannot save preferences."));return false;}
    emit settingsChanged();if(key=="selected_language"||key=="language_detection")refreshLanguages();if((key=="history_limit"||key=="recording_retention_period")&&!db->cleanupWarning().isEmpty())notice(db->cleanupWarning());return db->value(key,value)==value;
}
QString MainWindow::dataPath(const QString &child) const{return db?QDir(db->dataDir()).absoluteFilePath(child):QString();}
void MainWindow::openFolder(const QString &path){
    if(path.isEmpty()||!QFileInfo(path).exists()||!QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        showError(t("无法打开：","Could not open: ")+QDir::toNativeSeparators(path));
}
void MainWindow::copyText(const QString &text){
    if(text.isEmpty())return;
    if(auto *cb=QApplication::clipboard()){cb->setText(text);notice(t("文字已复制。","Text copied."));}
}
void MainWindow::notice(const QString &message){
    if(!banner)return;banner->setText(message);banner->setVisible(!message.isEmpty());
    if(!message.isEmpty()) QTimer::singleShot(7000,this,[this,message]{if(banner->text()==message)banner->hide();});
}
void MainWindow::buildShell(){
    auto *surface=new QWidget;
    surface->setObjectName("surface");
    auto *root=new QVBoxLayout(surface);
    root->setContentsMargins(0,0,0,0);
    root->setSpacing(0);
    auto *main=new QHBoxLayout;
    main->setSpacing(0);
    root->addLayout(main,1);

    auto *rail=new QFrame;
    rail->setObjectName("rail");
    rail->setFixedWidth(english?176:154);
    auto *v=new QVBoxLayout(rail);
    v->setContentsMargins(8,0,8,8);
    v->setSpacing(7);
    auto *brand=new QFrame;
    brand->setObjectName("brand");
    brand->setFixedHeight(68);
    auto *logo=new QHBoxLayout(brand);
    logo->setContentsMargins(0,0,0,0);
    logo->setSpacing(7);
    auto *mark=new QLabel;
    mark->setPixmap(voxIcon("brand",QColor("#32212B")).pixmap(32));
    auto *wordmark=new QLabel("VoxKey");
    wordmark->setObjectName("wordmark");
    logo->addStretch();logo->addWidget(mark);logo->addWidget(wordmark);logo->addStretch();
    v->addWidget(brand);

    navigation=new QListWidget;
    navigation->setObjectName("nav");
    navigation->setIconSize(QSize(20,20));
    navigation->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navigation->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    navigation->setAccessibleName(t("功能导航","Navigation"));
    const char *icons[]={"mic","history","models","sliders","spark","debug","about"};
    for(int i=0;i<7;i++){
        auto *item=new QListWidgetItem(t(namesZh[i],namesEn[i]),navigation);
        item->setData(Qt::UserRole,i);
        item->setData(Qt::UserRole+1,icons[i]);
    }
    v->addWidget(navigation,1);
    main->addWidget(rail);
    auto *column=new QVBoxLayout;
    column->setContentsMargins(16,14,14,0);
    column->setSpacing(8);
    banner=new QLabel;
    banner->setObjectName("notice");
    banner->setWordWrap(true);
    banner->setTextFormat(Qt::PlainText);
    banner->hide();
    column->addWidget(banner);
    pages=new QStackedWidget;
    column->addWidget(pages,1);
    main->addLayout(column,1);

    auto *footer=new QFrame;
    footer->setObjectName("footer");
    auto *bar=new QHBoxLayout(footer);
    bar->setContentsMargins(10,3,16,3);
    bar->setSpacing(14);
    modelBadge=new QPushButton;
    modelBadge->setObjectName("activeModel");
    modelBadge->setAccessibleName(t("管理模型","Models"));
    modelBadge->setCursor(Qt::PointingHandCursor);
    modelBadge->setIconSize(QSize(10,10));
    bar->addWidget(modelBadge);
    bar->addStretch();
    sideStatus=new QLabel;
    sideStatus->setObjectName("status");
    bar->addWidget(sideStatus);
    auto *version=new QLabel("v"+QCoreApplication::applicationVersion());
    version->setObjectName("version");
    bar->addWidget(version);
    root->addWidget(footer);
    setCentralWidget(surface);
    connect(modelBadge,&QPushButton::clicked,this,[this]{navigate(2);});
    connect(navigation,&QListWidget::currentRowChanged,this,[this](int i){if(i>=0)navigate(i);});
    updateNav();
}
void MainWindow::updateNav(){
    if(!navigation)return;
    navigation->item(4)->setHidden(!get("post_process_enabled",false).toBool());
    navigation->item(5)->setHidden(!qApp->property("voxkeyDebug").toBool()&&!get("debug_mode",false).toBool());
    if(navigation->item(current)->isHidden())navigate(0);
    if(postDictate)postDictate->setVisible(!navigation->item(4)->isHidden());
}
QWidget *MainWindow::page(int i){
    switch(i){case 0:return generalPage();case 1:return historyPage();case 2:return modelsPage();case 3:return advancedPage();
    case 4:return postPage();case 5:return debugPage();default:return aboutPage();}
}
void MainWindow::navigate(int i){
    if(i<0||i>=7||navigation->item(i)->isHidden())return;
    if(i!=1&&!playingPath.isEmpty())stopPlayback();current=i;if(!screens.contains(i)){auto *p=page(i);screens.insert(i,p);pages->addWidget(p);}
    {QSignalBlocker b(navigation);navigation->setCurrentRow(i);}
    pages->setCurrentWidget(screens[i]);
    pages->setAccessibleName(navigation->item(i)->text());
    if(i==1)refreshHistory();if(i==2)renderModels();refreshActions();
}
bool MainWindow::isBusy()const{return phase!="idle"&&phase!="error"&&phase!="done";}
void MainWindow::setActivity(const QString &state,const QString &description,int percent){
    if(state=="recording"&&!playingPath.isEmpty())stopPlayback();if(state!=phase||state=="idle")overlayText.clear();phase=state;detail=description;progress=percent;refreshActions();updateOverlay();
}
void MainWindow::setPreview(const QString &text){
    overlayText=text.left(1000);
    if(isBusy()&&cardHint){
        cardHint->setText(text.isEmpty()?detail:text.right(240));
        cardHint->setVisible(!cardHint->text().isEmpty());
    }
    updateOverlay();
}
void MainWindow::setLevel(float v){if(meter)meter->setValue(qBound(0,int(std::isfinite(v)?v*100:0),100));}
void MainWindow::refreshActions(){
    const bool busy=isBusy(),recording=phase=="recording";
    QString s=phase=="recording"?t("正在聆听","Listening"):phase=="transcribing"?t("正在识别","Transcribing"):
      phase=="postprocessing"?t("正在处理文字","Processing text"):phase=="error"?t("需要留意","Attention needed"):
      busy?t("正在处理","Working"):t("准备就绪","Ready");
    if(sideStatus){sideStatus->setText(s);sideStatus->setVisible(current!=0);}
    if(activity)activity->setText(s);
    if(cardHint){
        const auto message=busy&&!overlayText.isEmpty()?overlayText.right(240):detail;
        cardHint->setText(message);
        cardHint->setVisible(!message.isEmpty());
    }
    if(meter){meter->setVisible(recording);if(!recording)meter->setValue(0);}
    if(workProgress){workProgress->setVisible(busy&&!recording);workProgress->setRange(0,progress<0?0:100);if(progress>=0)workProgress->setValue(qBound(0,progress,100));}
    if(dictate){
        if(dictate->property("recording").toBool()!=recording){
            dictate->setProperty("recording",recording);
            dictate->setIcon(voxIcon(recording?"stop":"mic",QColor("#301C27")));
        }
        dictate->setText(recording?t("结束并转录","Finish dictation"):t("开始听写","Start dictation"));
        dictate->setEnabled(!busy||recording);
    }
    if(postDictate){postDictate->setEnabled(!busy);postDictate->setVisible(get("post_process_enabled",false).toBool());}
    if(stop)stop->setVisible(busy); if(copy)copy->setEnabled(!lastResult.isEmpty());
}
void MainWindow::setResult(const QString &text){
    if(text.trimmed().isEmpty())return;lastResult=text;if(result)result->setPlainText(text);
    if(copy)copy->setEnabled(true);if(resultGroup)resultGroup->show();refreshHistory();
}
void MainWindow::showError(const QString &message){notice(message);if(!isVisible()&&tray&&tray->isVisible()&&QSystemTrayIcon::supportsMessages())tray->showMessage("VoxKey",message,QSystemTrayIcon::Warning,5000);}
void MainWindow::appendLog(const QString &line){
    // The controller must send sanitized diagnostics, never transcript content or secrets.
    QString safe=line.left(2000);
    safe.replace(QRegularExpression("(Bearer\\s+)[^\\s,;]+",QRegularExpression::CaseInsensitiveOption),"\\1[redacted]");
    safe.replace(QRegularExpression("((?:api[_-]?key|token|secret|authorization)\\s*[:=]\\s*)[^\\s,;]+",QRegularExpression::CaseInsensitiveOption),"\\1[redacted]");
    logBuffer.append(safe);if(logBuffer.size()>500)logBuffer.removeFirst();if(log)log->appendPlainText(safe);
}
QString MainWindow::overlayStyle() const{
#ifdef Q_OS_LINUX
    return get("overlay_style","none").toString();
#else
    return get("overlay_style","live").toString();
#endif
}
void MainWindow::updateOverlay(){
    const auto style=overlayStyle();
    if(style=="none" || (phase=="idle"||phase=="done")){if(overlay)overlay->hide();return;}
    if(!overlay){
        overlay=new QFrame(nullptr,Qt::ToolTip|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::WindowDoesNotAcceptFocus);
        overlay->setObjectName("dictationOverlay");overlay->setAttribute(Qt::WA_ShowWithoutActivating);
        overlay->setAttribute(Qt::WA_TransparentForMouseEvents);overlay->setFocusPolicy(Qt::NoFocus);
        overlay->setStyleSheet("#dictationOverlay{background:#252429;border:1px solid #57545B;border-radius:8px;} QLabel{color:#FAF9FA;font-size:14px;}");
        auto *l=new QHBoxLayout(overlay);l->setContentsMargins(14,8,14,8);overlayLabel=new QLabel;overlayLabel->setTextFormat(Qt::PlainText);l->addWidget(overlayLabel);
    }
    const QString state=activity?activity->text():phase;
    const auto plain=(overlayText.isEmpty()?detail:overlayText).simplified().left(220);
    auto *screen=QGuiApplication::screenAt(QCursor::pos());if(!screen)screen=QGuiApplication::primaryScreen();if(!screen)return;
    auto g=screen->availableGeometry();QString line="VoxKey  •  "+state;
    if(style=="live"&&!plain.isEmpty())line+="   "+plain;
    overlayLabel->setText(overlayLabel->fontMetrics().elidedText(line,Qt::ElideRight,qMax(120,qMin(g.width()-60,620))));
    overlay->adjustSize();overlay->move(g.center().x()-overlay->width()/2,get("overlay_position","bottom").toString()=="top"?g.top()+18:g.bottom()-overlay->height()-18);
    overlay->show();if(phase=="error")QTimer::singleShot(4000,overlay,[this]{if(overlay&&phase=="error")overlay->hide();});
}
void MainWindow::buildTray(){
    if(qApp->property("voxkeyNoTray").toBool()||!QSystemTrayIcon::isSystemTrayAvailable())return;
    tray=new QSystemTrayIcon(windowIcon(),this);tray->setToolTip("VoxKey");trayMenu=new QMenu(this);tray->setContextMenu(trayMenu);
    auto showMain=[this]{showNormal();raise();activateWindow();};
    connect(tray,&QSystemTrayIcon::activated,this,[showMain](QSystemTrayIcon::ActivationReason r){if(r==QSystemTrayIcon::Trigger||r==QSystemTrayIcon::DoubleClick)showMain();});
    connect(trayMenu,&QMenu::aboutToShow,this,[this,showMain]{
        trayMenu->clear();trayMenu->addAction(t("打开 VoxKey","Open VoxKey"),this,showMain);trayMenu->addSeparator();
        auto *copyLast=trayMenu->addAction(t("复制上次结果","Copy last result"),this,[this]{copyText(lastResult);});copyLast->setEnabled(!lastResult.isEmpty());
        auto *cancel=trayMenu->addAction(t("取消当前任务","Cancel current task"),this,[this]{emit cancelRequested();});cancel->setEnabled(isBusy());
        auto *m=trayMenu->addMenu(t("识别模型","Recognition model"));int n=0;
        for(auto v:catalog){auto obj=v.toObject();if(!obj["installed"].toBool()||obj["role"].toString("asr")!="asr")continue;
          auto a=m->addAction(obj["name"].toString(),this,[this,obj]{emit modelActionRequested("select",obj["id"].toString());});a->setCheckable(true);a->setChecked(obj["active"].toBool());++n;}
        m->setEnabled(n>0);auto *langs=trayMenu->addMenu(t("识别语言","Recognition language"));
        auto *choice=qobject_cast<QComboBox*>(settingsWidgets.value("selected_language"));
        langs->setEnabled(choice&&!choice->parentWidget()->isHidden()&&choice->isEnabled());
        if(choice)for(int i=0;i<choice->count();++i){
            auto *action=langs->addAction(choice->itemText(i));
            action->setCheckable(true);
            action->setChecked(i==choice->currentIndex());
            const auto code=choice->itemData(i);
            connect(action,&QAction::triggered,this,[this,code]{
                save("selected_language",code);
            });
        }
        trayMenu->addSeparator();trayMenu->addAction(t("退出 VoxKey","Quit VoxKey"),this,[this]{appClosing=true;emit quitRequested();});
    });
    tray->setVisible(get("show_tray_icon",true).toBool());
}
bool MainWindow::canHideToTray()const{return tray&&tray->isVisible()&&QSystemTrayIcon::isSystemTrayAvailable();}
void MainWindow::closeEvent(QCloseEvent *e){if(!playingPath.isEmpty())stopPlayback();if(!appClosing&&canHideToTray()){hide();e->ignore();return;}e->accept();if(!appClosing){appClosing=true;emit quitRequested();}}
void MainWindow::chooseFiles(){
    const auto list=QFileDialog::getOpenFileNames(this,t("选择要转录的文件","Select files to transcribe"),{},t("音视频文件 (*.wav *.flac *.mp3 *.m4a *.mp4 *.m4v *.ogg *.oga *.opus *.webm *.mkv *.aac *.aif *.aiff *.mov);;所有文件 (*)","Media (*.wav *.flac *.mp3 *.m4a *.mp4 *.m4v *.ogg *.oga *.opus *.webm *.mkv *.aac *.aif *.aiff *.mov);;All files (*)"));
    if(!list.isEmpty())emit filesRequested(list);
}
void MainWindow::dragEnterEvent(QDragEnterEvent *ev){if(ev->mimeData()->hasUrls())for(auto &u:ev->mimeData()->urls())if(u.isLocalFile()&&QFileInfo(u.toLocalFile()).isFile()){ev->acceptProposedAction();return;}}
void MainWindow::dropEvent(QDropEvent *ev){QStringList paths;for(auto &u:ev->mimeData()->urls())if(u.isLocalFile()&&QFileInfo(u.toLocalFile()).isFile())paths.append(QFileInfo(u.toLocalFile()).absoluteFilePath());paths.removeDuplicates();if(!paths.isEmpty()){ev->acceptProposedAction();emit filesRequested(paths);}}
void MainWindow::applyPreferences(){updateNav();applyTheme();if(tray)tray->setVisible(get("show_tray_icon",true).toBool());updateOverlay();refreshActions();}
void MainWindow::setLanguage(const QString &){notice(t("界面语言将在下次打开 VoxKey 时生效。","The interface language changes next time VoxKey opens."));}
