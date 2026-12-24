#include "mainwindow.h"
#include "store.h"
#include <QtWidgets>
#include <QTemporaryDir>
#include <cstdio>

// Test-only install root, separate from any working profile.
struct StoreTestAccess{
    static std::unique_ptr<Store> isolated(const QString &dir){return std::unique_ptr<Store>(new Store(dir));}
};
#define CHECK(c) do { if(!(c)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c);return 1;} }while(false)
int main(int argc,char **argv){
    qputenv("QT_QPA_PLATFORM","offscreen");
#ifdef Q_OS_WIN
    // The generic offscreen plugin does not discover Windows fonts on its own.
    if(qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR"))qputenv("QT_QPA_FONTDIR",QDir(QString::fromLocal8Bit(qgetenv("WINDIR"))).filePath("Fonts").toLocal8Bit());
#endif
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc,argv);app.setApplicationName("VoxKey UI test");app.setApplicationVersion(VOXKEY_VERSION);
    QTemporaryDir scratch(QDir(QCoreApplication::applicationDirPath()).filePath("ui-test-XXXXXX"));
    CHECK(scratch.isValid());auto store=StoreTestAccess::isolated(scratch.path());QString err;CHECK(store->open(&err));
    CHECK(store->setValue("app_language","zh-CN"));CHECK(store->setValue("show_tray_icon",false));CHECK(store->setValue("theme","light"));CHECK(store->setValue("overlay_style","none"));
    CHECK(store->addHistory("界面测试记录，仅用于验证详情与分页。")>0);CHECK(store->addHistory("Test fixture 02.")>0);
    HistoryDetails metadata;metadata.rawText="Uncorrected input";metadata.processedText="Processed output";metadata.postPrompt="Synthetic private prompt";metadata.sourceName="fixture.wav";metadata.language="zh";metadata.languageSource="model";metadata.postStatus="applied";metadata.postRequested=true;metadata.translated=true;
    auto richId=store->addDetailedHistory("Final fixture",{},true,"fixture-model",metadata);CHECK(richId>0);
    CHECK(store->setValue("post_process_base_url","https://example.invalid/v1"));CHECK(store->setValue("post_process_api_key","fixture-migrate-key"));CHECK(store->setValue("post_process_model","fixture-migrate-model"));
    MainWindow win(store.get());win.show();app.processEvents();auto *nav=win.findChild<QListWidget*>("nav");CHECK(nav&&nav->count()==7);CHECK(nav->item(4)->isHidden()&&nav->item(5)->isHidden());
    // Screenshot generation is opt-in and writes only to the test executable's own directory.
    const bool capture=app.arguments().contains("--capture");
    if(capture){QImage glyphs(180,44,QImage::Format_RGB32);glyphs.fill(Qt::white);{QPainter raster(&glyphs);raster.setFont(win.font());raster.setPen(Qt::black);raster.drawText(3,30,QString::fromUtf8("VoxKey 字体"));}int ink=0;for(int y=0;y<glyphs.height();++y)for(int x=0;x<glyphs.width();++x)ink+=(qGray(glyphs.pixel(x,y))<128);CHECK(ink>30);}
    auto capturePage=[&](const QString &tag){if(!capture)return true;auto folder=QDir(QCoreApplication::applicationDirPath()).filePath("ui-evidence");if(!QDir().mkpath(folder))return false;return win.grab().save(QDir(folder).filePath(tag+".png"));};
    win.resize(758,695);
    auto *mic=win.findChild<QComboBox*>("input_device");
    auto *keyEdit=win.findChild<QKeySequenceEdit*>("transcribe");
    auto *language=win.findChild<QComboBox*>("selected_language");
    auto *mute=win.findChild<QCheckBox*>("mute_while_recording");
    auto *modelLink=win.findChild<QPushButton*>("activeModel");
    CHECK(keyEdit&&mic&&language&&mute&&modelLink);
    CHECK(keyEdit->isVisible()&&mic->isVisible()&&mute->isVisible());
    auto *scroll=win.findChild<QScrollArea*>();
    CHECK(scroll);
    CHECK(!language->isVisible());
    QJsonObject chinese{{"id","SenseVoiceSmall"},{"name","SenseVoice Small"},{"role","asr"},
        {"active",true},{"installed",true},{"languages",QJsonArray{"zh","yue","en","ja","ko"}},
        {"capabilities",QJsonObject{{"languageDetection",true}}},{"badges",QJsonArray{"best"}}};
    QJsonObject mono{{"id","mono"},{"name","English only"},{"role","asr"},
        {"active",true},{"installed",true},{"languages",QJsonArray{"en-US"}}};
    win.setModelCatalog({chinese});
    auto *picker=win.findChild<QPushButton*>("spoken_languages");
    CHECK(picker&&language->findData("yue")>=0&&language->findData("de")==-1);
    bool chose=false;
    QTimer::singleShot(0,&win,[&]{
        auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if(!dialog)return;
        auto *items=dialog->findChild<QListWidget*>("preferredLanguageList");
        auto *search=dialog->findChild<QLineEdit*>("languageSearch");
        if(!items||!search){dialog->reject();return;}
        search->setText("粤语");
        for(int i=0;i<items->count();++i){
            auto *item=items->item(i);
            const auto code=item->data(Qt::UserRole).toString();
            if(code=="yue"&&!item->isHidden())chose=true;
            if(code=="zh"||code=="en")item->setCheckState(Qt::Checked);
        }
        dialog->accept();
    });
    picker->click();
    CHECK(chose&&store->value("spoken_languages").toStringList().size()==2);
    const int cantonese=language->findData("yue");
    language->setCurrentIndex(cantonese);
    CHECK(QMetaObject::invokeMethod(language,"activated",Q_ARG(int,cantonese)));
    win.setModelCatalog({mono});
    CHECK(language->currentData()=="en-US"&&!language->isEnabled());
    CHECK(store->value("selected_language").toString()=="yue");
    win.setModelCatalog({chinese});
    CHECK(language->currentData()=="yue"&&language->isEnabled());
    language->setCurrentIndex(0);
    CHECK(QMetaObject::invokeMethod(language,"activated",Q_ARG(int,0)));
    win.setDevices({QString(160,'M')});
    app.processEvents();
    CHECK(scroll->horizontalScrollBar()->maximum()==0);
    CHECK(mic->mapTo(&win,QPoint()).x()==language->mapTo(&win,QPoint()).x());
    CHECK(capturePage("00-home"));
    win.resize(758,600);
    mute->click();CHECK(store->value("mute_while_recording").toBool());mute->click();
    win.setActivity("recording",{},-1);win.setPreview("测试实时文字");app.processEvents();
    CHECK(capturePage("09-recording"));
    win.resize(840,660);
    auto *latest=win.findChild<QPlainTextEdit*>("latestText");CHECK(latest);win.setResult("Synthetic UI result.");CHECK(latest->toPlainText()=="Synthetic UI result.");win.showError("test error");CHECK(latest->toPlainText()=="Synthetic UI result.");
    CHECK(latest->isVisible());
    win.setActivity("idle",{},-1);win.setResult("这是一段示例转录，仅用于检查离屏界面的排版与可读性。");auto *banner=win.findChild<QLabel*>("notice");if(banner)banner->hide();app.processEvents();CHECK(capturePage("01-workspace-light"));

    auto *queue=win.findChild<QTableWidget*>("fileQueue");CHECK(queue);win.setFileTask("ui-task","example.wav","queued",-1,{});CHECK(queue->rowCount()==1);win.setFileTask("ui-task","example.wav","failed",4,"Synthetic fixture.");CHECK(queue->rowCount()==1);
    win.setFileTask("ui-task","example.wav","done",100,{});CHECK(queue->item(0,2)->text()=="100%");
    nav->setCurrentRow(1);app.processEvents();auto *history=win.findChild<QTableWidget*>("historyTable");CHECK(history&&history->rowCount()==3);
    int rich=-1,plain=-1;for(int i=0;i<history->rowCount();++i){if(history->item(i,0)->data(Qt::UserRole).toLongLong()==richId)rich=i;else plain=i;}CHECK(rich>=0&&plain>=0);
    auto *historyView=win.findChild<QComboBox*>("historyView");auto *historyText=win.findChild<QPlainTextEdit*>("historyBody");auto *historyPrompt=win.findChild<QPushButton*>("historyPrompt");auto *historyMeta=win.findChild<QLabel*>("historyMetadata");CHECK(historyView&&historyText&&historyPrompt&&historyMeta);
    history->selectRow(rich);CHECK(historyText->toPlainText()=="Final fixture");CHECK(historyPrompt->isVisible()&&historyView->count()==3&&historyMeta->text().contains("fixture.wav")&&historyMeta->text().contains("zh"));CHECK(!historyText->toPlainText().contains(metadata.postPrompt));
    historyView->setCurrentIndex(historyView->findData("raw"));CHECK(historyText->toPlainText()==metadata.rawText);historyView->setCurrentIndex(historyView->findData("processed"));CHECK(historyText->toPlainText()==metadata.processedText);
    history->selectRow(plain);CHECK(historyView->isHidden()&&historyPrompt->isHidden());history->selectRow(rich);CHECK(historyView->currentData()=="final");app.processEvents();CHECK(capturePage("04-history-details"));
    modelLink->click();CHECK(nav->currentRow()==2);auto *models=win.findChild<QTableWidget*>("modelTable");CHECK(models);
    QJsonArray f{QJsonObject{{"id","fixture"},{"name","Test model"},{"role","asr"},{"installed",true},{"active",true},{"family","QA"},{"curated",true},{"quant","Q8_0"},{"files",QJsonObject{{"Q8_0",QJsonObject()},{"Q4_K",QJsonObject()}}},{"capabilities",QJsonObject{{"translate",true}}}}};
    win.setModelCatalog(f);CHECK(models->rowCount()==1);auto *q=win.findChild<QComboBox*>("modelQuantization");CHECK(q&&q->count()==2&&q->currentText()=="Q8_0");QString action,id;QObject::connect(&win,&MainWindow::modelActionRequested,[&](const QString &a,const QString &m){action=a;id=m;});CHECK(QMetaObject::invokeMethod(q,"activated",Q_ARG(int,q->findText("Q4_K"))));CHECK(action=="quant/Q4_K"&&id=="fixture");
    auto display=f[0].toObject();
    display["description"]="Synthetic model metadata for checking the responsive layout.";
    display["revision"]=QString(40,'f');display["license"]="test";
    display["bytes"]=740000000;
    display["languages"]=QJsonArray{"en","de"};
    auto *byLanguage=win.findChild<QComboBox*>("modelLanguageFilter");
    auto *search=win.findChild<QLineEdit*>("modelSearch");
    CHECK(byLanguage&&search);
    display["active"]=false;
    win.setModelCatalog({chinese,display});
    byLanguage->setCurrentIndex(byLanguage->findData("zh"));
    CHECK(models->rowCount()==1&&models->item(0,0)->text().contains("SenseVoice"));
    search->setText("德语");
    CHECK(models->rowCount()==0);
    auto *download=models->parentWidget()->findChild<QPushButton*>("primary");
    CHECK(download&&!download->isEnabled());
    byLanguage->setCurrentIndex(0);
    CHECK(models->rowCount()==1&&models->item(0,0)->text().contains("Test model"));
    search->clear();
    CHECK(models->rowCount()==2&&download->isEnabled());
    app.processEvents();CHECK(capturePage("06-models"));win.setModelCatalog(f);
    nav->setCurrentRow(3);app.processEvents();CHECK(capturePage("07-settings-light"));auto *post=win.findChild<QCheckBox*>("post_process_enabled");auto *debug=win.findChild<QCheckBox*>("debug_mode");auto *trans=win.findChild<QCheckBox*>("translate_to_english");CHECK(post&&debug&&trans&&trans->isEnabled());auto *idle=win.findChild<QComboBox*>("model_unload_timeout");auto *filler=win.findChild<QCheckBox*>("filler_word_removal_enabled");auto *threshold=win.findChild<QDoubleSpinBox*>("word_correction_threshold");CHECK(idle&&idle->currentData()=="min5"&&filler&&filler->isChecked()&&threshold&&qAbs(threshold->value()-.18)<.00001);
    trans->click();CHECK(store->value("translate_to_english").toBool());win.setModelCatalog({});CHECK(!trans->isEnabled()&&store->value("translate_to_english").toBool());auto incapable=f[0].toObject();incapable["capabilities"]=QJsonObject{{"translate",false}};win.setModelCatalog({incapable});CHECK(!trans->isEnabled()&&!trans->isChecked()&&!store->value("translate_to_english").toBool());post->click();debug->click();CHECK(!nav->item(4)->isHidden()&&!nav->item(5)->isHidden());
    CHECK(win.findChildren<QComboBox*>("selected_language").size()==1);
    CHECK(win.findChildren<QKeySequenceEdit*>("transcribe").size()==1);
    banner->hide();
    auto *tabs=win.findChild<QTabWidget*>("settingsTabs");
    CHECK(tabs&&tabs->count()==4);
    for(int tab=0;tab<tabs->count();++tab){
        tabs->setCurrentIndex(tab);
        app.processEvents();
        auto *advanced=qobject_cast<QScrollArea*>(tabs->currentWidget());
        CHECK(advanced&&advanced->horizontalScrollBar()->maximum()==0);
        CHECK(capturePage("settings-"+QString::number(tab)));
    }
    auto *external=win.findChild<QLineEdit*>("external_script_path");
    auto *method=win.findChild<QComboBox*>("paste_method");
    CHECK(external&&method&&!external->isVisible());
    int previous=method->currentIndex();
    method->setCurrentIndex(method->findData("external_script"));
    CHECK(external->isVisible());
    method->setCurrentIndex(previous);
    tabs->setCurrentIndex(0);
    nav->setCurrentRow(4);app.processEvents();auto *provider=win.findChild<QComboBox*>("aiProvider");auto *providerName=win.findChild<QLineEdit*>("aiProviderName");auto *base=win.findChild<QLineEdit*>("post_process_base_url");auto *key=win.findChild<QLineEdit*>("post_process_api_key");auto *model=win.findChild<QComboBox*>("post_process_model");auto *format=win.findChild<QComboBox*>("post_process_format");auto *add=win.findChild<QPushButton*>("addAiProvider");auto *commit=win.findChild<QPushButton*>("saveAiProvider");
    CHECK(provider&&providerName&&base&&key&&model&&format&&add&&commit&&provider->count()==1);CHECK(base->text()=="https://example.invalid/v1"&&key->text()=="fixture-migrate-key"&&model->currentText()=="fixture-migrate-model"&&key->echoMode()==QLineEdit::Password);
    const auto first=provider->currentData().toString();int outbound=0;QObject::connect(&win,&MainWindow::aiModelsRequested,[&]{++outbound;});
    auto *promptName=win.findChild<QComboBox*>("promptName");auto *promptText=win.findChild<QPlainTextEdit*>("post_process_prompt");CHECK(promptName&&promptText);promptName->setEditText("First fixture prompt");promptText->setPlainText("First {{text}}");commit->click();CHECK(store->value("post_process_prompt").toString()=="First {{text}}");
    win.setAiModels({"synthetic-a","synthetic-b"});add->click();CHECK(provider->count()==2&&provider->currentData()!=first&&base->text().isEmpty()&&key->text().isEmpty()&&model->currentText().isEmpty());
    const auto second=provider->currentData().toString();providerName->setText("Fixture provider 2");base->setText("https://other.invalid/v1");key->setText("fixture-second-key");model->setEditText("fixture-second-model");format->setCurrentIndex(format->findData("anthropic"));promptName->setEditText("Second fixture prompt");promptText->setPlainText("Second {{text}}");commit->click();
    CHECK(store->value("post_process_provider").toString()==second&&store->value("post_process_api_key").toString()=="fixture-second-key"&&store->value("post_process_format").toString()=="anthropic");
    bool unexpectedDialog=false;QTimer modalGuard;modalGuard.setInterval(80);QObject::connect(&modalGuard,&QTimer::timeout,[&]{if(auto *modal=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){unexpectedDialog=true;modal->done(QMessageBox::Cancel);}});modalGuard.start();
    auto switchTo=[&](const QString &id){int n=provider->findData(id);provider->setCurrentIndex(n);return QMetaObject::invokeMethod(provider,"activated",Q_ARG(int,n));};
    CHECK(switchTo(first)&&!unexpectedDialog&&key->text()=="fixture-migrate-key"&&promptText->toPlainText()=="First {{text}}"&&model->currentText()=="fixture-migrate-model");
    CHECK(store->value("post_process_api_key").toString()=="fixture-migrate-key"&&store->value("post_process_prompt").toString()=="First {{text}}");CHECK(switchTo(second)&&!unexpectedDialog&&promptText->toPlainText()=="Second {{text}}"&&format->currentData()=="anthropic");modalGuard.stop();
    CHECK(outbound==0);base->setText("http://untrusted.invalid/v1");commit->click();CHECK(store->value("post_process_base_url").toString()=="https://other.invalid/v1");base->setText("https://other.invalid/v1");if(banner)banner->hide();app.processEvents();CHECK(capturePage("05-ai-providers"));
    nav->setCurrentRow(5);win.appendLog("token=unit-secret");auto logs=win.findChildren<QPlainTextEdit*>();bool masked=false;for(auto *l:logs)if(l->toPlainText().contains("token=[redacted]"))masked=true;CHECK(masked);app.processEvents();CHECK(capturePage("11-diagnostics"));
    nav->setCurrentRow(6);app.processEvents();
    const auto paths=win.findChildren<QLineEdit*>("portablePath");
    CHECK(paths.size()==6);
    int left=-1;
    for(auto *path:paths){
        CHECK(path->isReadOnly()&&QDir::fromNativeSeparators(path->text()).startsWith("./Data"));
        auto *label=path->parentWidget()->findChild<QLabel*>();
        CHECK(label&&path->x()-label->geometry().right()<20);
        if(left<0)left=path->x();
        CHECK(left==path->x());
    }
    CHECK(QDir::fromNativeSeparators(paths.at(1)->text())=="./Data/models");
    CHECK(capturePage("02-portable-paths"));
    auto *theme=win.findChild<QComboBox*>("theme");CHECK(theme);int dark=theme->findData("dark");CHECK(dark>=0);theme->setCurrentIndex(dark);CHECK(QMetaObject::invokeMethod(theme,"activated",Q_ARG(int,dark)));
    nav->setCurrentRow(3);win.resize(820,560);app.processEvents();CHECK(capturePage("03-settings-dark"));
    for(int round=0;round<2;++round)for(int i=0;i<7;++i){nav->setCurrentRow(i);app.processEvents();}
    nav->setCurrentRow(0);app.processEvents();CHECK(capturePage("08-home-dark"));
    CHECK(store->setValue("app_language","en"));{MainWindow english(store.get());english.resize(740,490);english.show();app.processEvents();auto *menu=english.findChild<QListWidget*>("nav");CHECK(menu&&menu->item(0)->text()=="Dictation"&&menu->item(4)->text()=="AI processing");for(int i=0;i<7;i++){
            menu->setCurrentRow(i);app.processEvents();
            auto *active=english.findChild<QStackedWidget*>()->currentWidget();
            for(auto *area:english.findChildren<QScrollArea*>()){
                if(area->isVisible())CHECK(area->horizontalScrollBar()->maximum()==0);
            }
            CHECK(active->isVisible());
            if(capture)CHECK(english.grab().save(QDir(QCoreApplication::applicationDirPath()).filePath(QString("ui-evidence/en-%1.png").arg(i))));
        }
        menu->setCurrentRow(4);app.processEvents();CHECK(english.findChild<QPushButton*>("saveAiProvider")->text()=="Save and activate profile");}
    CHECK(store->setValue("app_language","zh-TW"));{MainWindow tw(store.get());tw.show();app.processEvents();auto *menu=tw.findChild<QListWidget*>("nav");CHECK(menu&&menu->item(0)->text()==QString::fromUtf8("聽寫工作台")&&menu->item(1)->text()==QString::fromUtf8("歷史紀錄")&&menu->item(3)->text()==QString::fromUtf8("進階設定")&&menu->item(5)->text()==QString::fromUtf8("偵錯紀錄"));
        for(int i=0;i<7;++i){menu->setCurrentRow(i);app.processEvents();}auto *locale=tw.findChild<QComboBox*>("app_language");CHECK(locale&&locale->currentData()=="zh-TW");CHECK(tw.findChild<QPushButton*>("saveAiProvider")->text()==QString::fromUtf8("儲存並使用目前設定"));
        auto *status=tw.findChild<QStackedWidget*>();CHECK(status&&status->accessibleName()==QString::fromUtf8("關於"));
        menu->setCurrentRow(0);app.processEvents();auto *twDialogButtons=new QDialogButtonBox(QDialogButtonBox::Cancel,&tw);CHECK(twDialogButtons->button(QDialogButtonBox::Cancel));std::printf("Qt cancel caption under zh-TW: %s\\n",twDialogButtons->button(QDialogButtonBox::Cancel)->text().toUtf8().constData());delete twDialogButtons;
    }
    std::puts("PASS: native navigation, preferences, theme, result/error, queue, history details, model settings, profile isolation and diagnostics.");return 0;
}
