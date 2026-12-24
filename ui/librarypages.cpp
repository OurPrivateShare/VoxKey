#include "mainwindow.h"
#include "store.h"
#include "src/languagepolicy.h"
#include <QtWidgets>
#include <QJsonObject>
#include <QDateTime>
#include <QMediaPlayer>
#include <QMediaContent>

namespace{
void tableStyle(QTableWidget *table){
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);table->setShowGrid(false);table->verticalHeader()->hide();
    table->setWordWrap(false);table->verticalHeader()->setDefaultSectionSize(34);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    table->horizontalHeader()->setHighlightSections(false);table->setMinimumHeight(125);
}
QTableWidgetItem *item(const QString &text){auto *i=new QTableWidgetItem(text);i->setToolTip(Qt::convertFromPlainText(text.left(300)));return i;}
QPushButton *button(QLayout *l,const QString &s){auto *b=new QPushButton(s);l->addWidget(b);return b;}
}
QWidget *MainWindow::generalPage(){
    QWidget *p;
    auto *body=pageBody(p);
    auto *keys=formGroup(body,t("听写工作台","Dictation"),
        t("在其他程序中按听写快捷键，结果会写回原光标位置。","Use the dictation shortcut in another app to insert the result at your cursor."));
    auto *controls=settingLine(keys);
    auto *voice=new QLabel;
    voice->setPixmap(voxIcon("voice",QColor("#DD6397")).pixmap(22));
    controls->addWidget(voice);
    activity=new QLabel;
    activity->setObjectName("stateTitle");
    controls->addWidget(activity,1);
    dictate=button(controls,t("开始听写","Start dictation"));
    dictate->setObjectName("primary");
    dictate->setIcon(voxIcon("mic",QColor("#301C27")));
    postDictate=button(controls,t("听写并后处理","Dictate with AI"));
    stop=button(controls,t("取消","Cancel"));
    connect(dictate,&QPushButton::clicked,this,[this]{emit dictationRequested(false);});
    connect(postDictate,&QPushButton::clicked,this,[this]{emit dictationRequested(true);});
    connect(stop,&QPushButton::clicked,this,&MainWindow::cancelRequested);

    cardHint=new QLabel;
    cardHint->setObjectName("muted");
    cardHint->setTextFormat(Qt::PlainText);
    cardHint->setWordWrap(true);
    cardHint->setContentsMargins(14,2,14,8);
    keys->addWidget(cardHint);
    meter=new QProgressBar;
    meter->setRange(0,100);
    meter->setTextVisible(false);
    meter->setAccessibleName(t("录音电平","Microphone level"));
    keys->addWidget(meter);
    workProgress=new QProgressBar;
    workProgress->setTextVisible(false);
    workProgress->setAccessibleName(t("工作进度","Processing progress"));
    keys->addWidget(workProgress);
    shortcutRow(keys,"transcribe",t("听写快捷键","Dictation shortcut"));
    choice(keys,"shortcut_activation",t("触发方式","Activation"),{{"hold_or_toggle",t("短按切换 / 长按说话","Tap to toggle / hold to talk")},{"toggle",t("按一次开始，再按一次结束","Press to start / stop")},{"push_to_talk",t("按住说话","Hold to talk")}},"hold_or_toggle");

    auto *output=group(body,t("最近的识别结果","Latest transcript"),{},&resultGroup);
    resultGroup->setVisible(!lastResult.isEmpty());
    result=new QPlainTextEdit;
    result->setObjectName("latestText");
    result->setReadOnly(true);
    result->setAcceptDrops(false);
    result->setFixedHeight(68);
    result->setPlainText(lastResult);
    output->addWidget(result);
    auto *outActions=new QHBoxLayout;
    outActions->addStretch();
    auto *history=button(outActions,t("查看历史","View history"));
    copy=button(outActions,t("复制文字","Copy text"));
    copy->setProperty("glyph","copy");
    copy->setIcon(voxIcon("copy",QColor(dark?"#F2F1F4":"#25252B")));
    output->addLayout(outActions);
    connect(copy,&QPushButton::clicked,this,[this]{copyText(lastResult);});
    connect(history,&QPushButton::clicked,this,[this]{navigate(1);});

    auto *work=group(body,t("文件转录","Transcribe files"));
    auto *files=new QHBoxLayout;
    auto *drop=new QLabel(t("拖入音视频文件，支持多选","Drop audio or video files here"));
    drop->setWordWrap(true);
    files->addWidget(drop,1);
    auto *choose=button(files,t("选择文件…","Choose files…"));
    choose->setProperty("glyph","folder");
    choose->setIcon(voxIcon("folder",QColor(dark?"#F2F1F4":"#25252B")));
    work->addLayout(files);
    connect(choose,&QPushButton::clicked,this,&MainWindow::chooseFiles);
    taskTable=new QTableWidget(0,3);taskTable->setObjectName("fileQueue");tableStyle(taskTable);taskTable->setMinimumHeight(108);taskTable->setMaximumHeight(192);taskTable->setVisible(false);
    taskTable->setHorizontalHeaderLabels({t("文件队列","File queue"),t("状态","Status"),t("进度","Progress")});taskTable->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    taskTable->setColumnWidth(1,92);taskTable->setColumnWidth(2,70);work->addWidget(taskTable);
    auto *queueButtons=new QHBoxLayout;taskCancel=button(queueButtons,t("取消所选任务","Cancel selected"));taskRetry=button(queueButtons,t("重试","Retry"));queueButtons->addStretch();work->addLayout(queueButtons);
    connect(taskTable,&QTableWidget::itemSelectionChanged,this,&MainWindow::updateTaskActions);
    auto chooseTask=[this](const QString &op){int i=taskTable->currentRow();if(i>=0&&taskTable->item(i,0))emit fileTaskRequested(op,taskTable->item(i,0)->data(Qt::UserRole).toString());};
    connect(taskCancel,&QPushButton::clicked,this,[chooseTask]{chooseTask("cancel");});connect(taskRetry,&QPushButton::clicked,this,[chooseTask]{chooseTask("retry");});updateTaskActions();
    commonSettings(body);
    renderModels();refreshActions();return p;
}
void MainWindow::setFileTask(const QString &id,const QString &displayName,const QString &state,int percent,const QString &detail){
    if(!taskTable||id.isEmpty())return;int n=taskRows.value(id,-1);if(n<0){n=taskTable->rowCount();taskTable->insertRow(n);taskRows.insert(id,n);}
    QString label=state=="queued"?t("排队中","Queued"):state=="running"?t("转录中","Running"):state=="done"?t("已完成","Done"):state=="failed"?t("失败","Failed"):state=="cancelled"?t("已取消","Cancelled"):state;
    auto *name=item(displayName);name->setData(Qt::UserRole,id);name->setData(Qt::UserRole+1,state);if(!detail.isEmpty())name->setToolTip(detail);taskTable->setItem(n,0,name);
    auto *s=item(label);if(!detail.isEmpty())s->setToolTip(detail);taskTable->setItem(n,1,s);taskTable->setItem(n,2,item(percent>=0?QString::number(qBound(0,percent,100))+"%":QString::fromUtf8("—")));
    taskTable->show();if(taskTable->currentRow()<0)taskTable->selectRow(n);
    // Bound the session display without dropping live, failed or retryable tasks.
    if(taskTable->rowCount()>250){for(int i=0;i<taskTable->rowCount();++i){auto *old=taskTable->item(i,0);if(old&&old->data(Qt::UserRole+1)=="done"){taskRows.remove(old->data(Qt::UserRole).toString());taskTable->removeRow(i);for(auto it=taskRows.begin();it!=taskRows.end();++it)if(it.value()>i)--it.value();break;}}}
    updateTaskActions();
}
void MainWindow::updateTaskActions(){
    if(!taskTable||!taskCancel||!taskRetry)return;auto *i=taskTable->item(taskTable->currentRow(),0);const auto state=i?i->data(Qt::UserRole+1).toString():QString();
    taskCancel->setVisible(taskTable->rowCount()>0);taskRetry->setVisible(taskTable->rowCount()>0);
    taskCancel->setEnabled(state=="queued"||state=="running");taskRetry->setEnabled(state=="cancelled"||state=="failed");
}
QWidget *MainWindow::historyPage(){
    auto *p=new QWidget;auto *body=new QVBoxLayout(p);body->setContentsMargins(0,0,2,12);body->setSpacing(10);
    auto *top=new QHBoxLayout;historyFilter=combo();for(auto pair:QList<QPair<QString,QString>>{{"all",t("全部记录","All entries")},{"favorite",t("已收藏","Favorites")},{"file",t("文件转录","Files")},{"dictation",t("普通听写","Dictations")}})historyFilter->addItem(pair.second,pair.first);
    historyFilter->setAccessibleName(t("记录类型","Entry type"));top->addWidget(historyFilter);counter=new QLabel;counter->setObjectName("muted");top->addWidget(counter);top->addStretch();
    auto *folder=button(top,t("录音目录","Recordings folder"));auto *add=button(top,t("添加文件…","Add files…"));connect(add,&QPushButton::clicked,this,&MainWindow::chooseFiles);
    connect(folder,&QPushButton::clicked,this,[this]{openFolder(dataPath("recordings"));});body->addLayout(top);
    auto *split=new QSplitter(Qt::Vertical);historyTable=new QTableWidget(0,3);historyTable->setObjectName("historyTable");tableStyle(historyTable);
    historyTable->setHorizontalHeaderLabels({t("时间","Date"),t("转录摘要","Transcript"),t("来源","Source")});historyTable->setColumnWidth(0,158);historyTable->setColumnWidth(2,62);historyTable->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
    split->addWidget(historyTable);auto *previewPane=new QWidget;auto *previewLayout=new QVBoxLayout(previewPane);previewLayout->setContentsMargins(0,3,0,0);previewLayout->setSpacing(5);
    historyMetadata=new QLabel;historyMetadata->setObjectName("historyMetadata");historyMetadata->setTextFormat(Qt::PlainText);historyMetadata->setWordWrap(true);historyMetadata->hide();previewLayout->addWidget(historyMetadata);
    historyDetailTools=new QWidget;auto *previewTools=new QHBoxLayout(historyDetailTools);previewTools->setContentsMargins(0,0,0,0);auto *detailLabel=new QLabel(t("转录内容","Transcript"));detailLabel->setObjectName("sectionTitle");previewTools->addWidget(detailLabel);previewTools->addStretch();historyDetailTools->hide();
    historyView=combo();historyView->setObjectName("historyView");historyView->hide();previewTools->addWidget(historyView);historyPrompt=new QPushButton(t("查看本次提示词","View prompt"));historyPrompt->setObjectName("historyPrompt");historyPrompt->hide();previewTools->addWidget(historyPrompt);previewLayout->addWidget(historyDetailTools);
    historyBody=new QPlainTextEdit;historyBody->setObjectName("historyBody");historyBody->setReadOnly(true);historyBody->setAcceptDrops(false);historyBody->setPlaceholderText(t("选择一条记录，查看完整文字。","Select an entry to read its transcript."));previewLayout->addWidget(historyBody,1);split->addWidget(previewPane);
    connect(historyView,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this](int){const auto v=historyView->currentData().toString();historyBody->setPlainText(v=="raw"?historyRaw:v=="processed"?historyProcessed:historyFinal);});
    connect(historyPrompt,&QPushButton::clicked,this,[this]{QDialog dlg(this);dlg.setWindowTitle(t("本次转录使用的提示词","Prompt used for this transcript"));dlg.resize(580,360);auto *l=new QVBoxLayout(&dlg);auto *e=new QPlainTextEdit(historyPromptText);e->setReadOnly(true);l->addWidget(e,1);auto *close=new QDialogButtonBox(QDialogButtonBox::Close);l->addWidget(close);connect(close,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);dlg.exec();});split->setStretchFactor(0,3);split->setStretchFactor(1,2);body->addWidget(split,1);
    auto *controls=new QGridLayout;more=new QPushButton(t("加载更多","Load more"));copyHistory=new QPushButton(t("复制","Copy"));star=new QPushButton(t("收藏","Favorite"));play=new QPushButton(t("播放","Play"));
    retranscribe=new QPushButton(t("重新转录","Transcribe again"));removeHistory=new QPushButton(t("删除","Delete"));
    int c=0;for(auto *b:{more,copyHistory,star,play,retranscribe,removeHistory})controls->addWidget(b,0,c++);body->addLayout(controls);
    auto selected=[this]{int r=historyTable->currentRow();return r<0?nullptr:historyTable->item(r,0);};
    connect(historyFilter,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{refreshHistory();});
    connect(more,&QPushButton::clicked,this,[this]{loadHistory(false);});
    auto state=[this,selected]{
        auto *c=selected();if(!playingPath.isEmpty()&&(!c||c->data(Qt::UserRole+2).toString()!=playingPath))stopPlayback();updateHistoryDetail(c?c->data(Qt::UserRole).toLongLong():0);
        for(auto *b:{copyHistory,star,removeHistory})b->setEnabled(c!=nullptr);
        const bool exists=c&&!c->data(Qt::UserRole+2).toString().isEmpty()&&QFileInfo(c->data(Qt::UserRole+2).toString()).isFile();play->setEnabled(exists);retranscribe->setEnabled(exists);
        star->setText(c&&c->data(Qt::UserRole+3).toBool()?t("取消收藏","Unfavorite"):t("收藏","Favorite"));
    };
    connect(historyTable,&QTableWidget::itemSelectionChanged,this,state);state();
    connect(copyHistory,&QPushButton::clicked,this,[this]{copyText(historyBody->toPlainText());});
    connect(star,&QPushButton::clicked,this,[this,selected]{if(auto *i=selected()){if(!db->setFavorite(i->data(Qt::UserRole).toLongLong(),!i->data(Qt::UserRole+3).toBool()))showError(db->lastError());refreshHistory();}});
    connect(play,&QPushButton::clicked,this,[this,selected]{if(auto *i=selected())playRecording(i->data(Qt::UserRole+2).toString());});
    connect(retranscribe,&QPushButton::clicked,this,[this,selected]{if(auto *i=selected())emit retranscribeRequested(i->data(Qt::UserRole).toLongLong(),i->data(Qt::UserRole+2).toString());});
    connect(removeHistory,&QPushButton::clicked,this,[this,selected]{auto *i=selected();if(!i)return;auto id=i->data(Qt::UserRole).toLongLong();
      if(QMessageBox::question(this,t("删除历史记录","Delete entry"),t("删除该记录及其受管录音？不会删除导入时的原文件。","Delete this entry and its managed recording? Imported originals are not affected."),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
      stopPlayback();if(!db->removeHistory(id))showError(db->lastError());else if(!db->cleanupWarning().isEmpty())notice(db->cleanupWarning());refreshHistory();});
    return p;
}
void MainWindow::updateHistoryDetail(qint64 id){
    if(!historyView||!historyBody)return;
    const auto r=id>0?db->historyEntry(id):HistoryEntry();
    historyFinal=r.text;historyRaw=r.rawText;historyProcessed=r.processedText;historyPromptText=r.postPrompt;
    const bool hasRaw=!historyRaw.isEmpty()&&historyRaw!=historyFinal;
    const bool hasProcessed=!historyProcessed.isEmpty();
    QSignalBlocker guard(historyView);historyView->clear();historyView->addItem(t("最终结果","Final result"),"final");
    if(hasRaw||hasProcessed)historyView->addItem(t("识别原文","Recognized text"),"raw");if(hasProcessed)historyView->addItem(t("AI 处理结果","AI output"),"processed");
    // Never fabricate raw recognition text for pre-existing or failed details.
    if(historyRaw.isEmpty()){int ix=historyView->findData("raw");if(ix>=0)historyView->removeItem(ix);}
    historyView->setVisible(historyView->count()>1);historyView->setCurrentIndex(0);historyPrompt->setVisible(!historyPromptText.isEmpty());historyDetailTools->setVisible(historyView->count()>1||!historyPromptText.isEmpty());
    QStringList info;if(!r.sourceName.isEmpty())info<<t("来源：%1","Source: %1").arg(r.sourceName);if(!r.model.isEmpty())info<<t("模型：%1","Model: %1").arg(r.model);
    if(!r.language.isEmpty()){QString tag=r.language;auto loc=QLocale(tag);if(loc.language()!=QLocale::C)tag+=" ("+loc.nativeLanguageName()+")";auto mode=r.languageSource=="detected"?t("自动检测","Detected"):r.languageSource=="selected"?t("指定","Selected"):r.languageSource=="single"?t("单语模型","Single-language model"):r.languageSource=="model"?t("识别引擎","Reported by engine"):QString();info<<t("语音语言：%1","Spoken language: %1").arg(tag+(mode.isEmpty()?QString():" · "+mode));}if(r.translated)info<<t("输出为英文翻译","Output translated to English");
    if(r.postStatus=="applied")info<<t("已后处理","AI processed");else if(r.postStatus=="failed")info<<t("AI 后处理未成功，保留转录","AI processing unsuccessful; transcript retained");else if(r.postRequested&&r.postStatus!="none")info<<t("曾请求 AI 后处理","AI processing requested");
    historyMetadata->setText(info.join("  ·  "));historyMetadata->setVisible(!info.isEmpty());historyBody->setPlainText(historyFinal);
}
void MainWindow::playRecording(const QString &path){
    if(!QFileInfo(path).isFile()){showError(t("录音文件已不存在。","Recording no longer exists."));return;}
    if(!playingPath.isEmpty()&&playingPath==path){stopPlayback();return;}
    stopPlayback();
    if(!historyPlayer){
        // Construct the player only after a deliberate Play action. Listing history never opens a sound device.
        historyPlayer=new QMediaPlayer(this);
        connect(historyPlayer,QOverload<QMediaPlayer::Error>::of(&QMediaPlayer::error),this,[this](QMediaPlayer::Error e){if(e!=QMediaPlayer::NoError&&!playingPath.isEmpty()){QString problem=historyPlayer->errorString();stopPlayback();showError(t("无法播放本地录音：","Cannot play this recording: ")+problem);}});
        connect(historyPlayer,&QMediaPlayer::mediaStatusChanged,this,[this](QMediaPlayer::MediaStatus state){if(state==QMediaPlayer::EndOfMedia)stopPlayback();});
    }
    playingPath=path;play->setText(t("停止播放","Stop playback"));historyPlayer->setMedia(QMediaContent(QUrl::fromLocalFile(path)));if(!playingPath.isEmpty())historyPlayer->play();
}
void MainWindow::stopPlayback(){
    playingPath.clear();if(historyPlayer){historyPlayer->stop();historyPlayer->setMedia(QMediaContent());}if(play)play->setText(t("播放","Play"));
}
void MainWindow::refreshHistory(){if(historyTable)loadHistory(true);}
void MainWindow::renderHistory(){refreshHistory();}
void MainWindow::loadHistory(bool reset){
    if(!db||!historyTable)return;
    qint64 keep=-1;if(reset&&historyTable->currentRow()>=0){if(auto *old=historyTable->item(historyTable->currentRow(),0))keep=old->data(Qt::UserRole).toLongLong();}
    if(reset){historyTable->setRowCount(0);historyCount=0;updateHistoryDetail(0); }
    const auto rows=db->history(51,historyCount,historyFilter->currentData().toString());
    bool extra=rows.size()>50;
    for(int j=0;j<qMin(50,int(rows.size()));++j){
        const auto &r=rows[j];int n=historyTable->rowCount();historyTable->insertRow(n);
        auto *date=item(QDateTime::fromMSecsSinceEpoch(r.createdAt).toLocalTime().toString("yyyy-MM-dd HH:mm"));
        date->setData(Qt::UserRole,r.id);date->setData(Qt::UserRole+2,r.audioPath);date->setData(Qt::UserRole+3,r.favorite);
        historyTable->setItem(n,0,date);historyTable->setItem(n,1,item((r.favorite?QString::fromUtf8("★  "):QString())+r.text.simplified().left(200)));
        historyTable->setItem(n,2,item(r.isFile?t("文件","File"):t("听写","Voice")));if(keep==r.id)historyTable->selectRow(n);++historyCount;
    }
    if(reset&&historyCount>0&&historyTable->currentRow()<0) historyTable->selectRow(0);
    more->setVisible(extra);counter->setText(t("已显示 %1 条","%1 shown").arg(historyCount));
}
QWidget *MainWindow::modelsPage(){
    auto *p=new QWidget;auto *body=new QVBoxLayout(p);body->setContentsMargins(0,0,2,12);body->setSpacing(10);
    auto *tools=new QHBoxLayout;modelSearch=new QLineEdit;modelSearch->setPlaceholderText(t("搜索名称、系列或语言…","Search name, family or language…"));modelSearch->setClearButtonEnabled(true);tools->addWidget(modelSearch,1);
    modelSearch->setObjectName("modelSearch");
    modelFilter=combo();
    modelFilter->setObjectName("modelFilter");
    modelFilter->addItem(t("听写模型","Speech models"),"asr");
    modelFilter->addItem(t("已安装","Installed"),"installed");
    modelFilter->addItem(t("推荐","Recommended"),"recommended");
    modelFilter->addItem(t("辅助模型","Auxiliary"),"auxiliary");
    modelFilter->addItem(t("全部模型","All models"),"all");
    modelFilter->setAccessibleName(t("模型分类","Model category"));
    tools->addWidget(modelFilter);
    modelLanguageFilter=combo();
    modelLanguageFilter->setObjectName("modelLanguageFilter");
    modelLanguageFilter->setAccessibleName(t("按语言筛选","Filter by language"));
    modelLanguageFilter->setFixedWidth(english?148:128);
    connect(modelLanguageFilter,&QComboBox::currentTextChanged,modelLanguageFilter,&QWidget::setToolTip);
    tools->addWidget(modelLanguageFilter);
    refreshLanguages();
    auto *scan=button(tools,t("重新扫描","Rescan"));body->addLayout(tools);
    modelSummary=new QLabel;
    modelSummary->setObjectName("modelSummary");
    modelSummary->setTextFormat(Qt::PlainText);
    body->addWidget(modelSummary);
    modelTable=new QTableWidget(0,4);modelTable->setObjectName("modelTable");tableStyle(modelTable);modelTable->setHorizontalHeaderLabels({t("模型","Model"),t("支持语言","Languages"),t("大小","Size"),t("状态","Status")});
    modelTable->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    modelTable->setColumnWidth(1,english?124:116);modelTable->setColumnWidth(2,96);modelTable->setColumnWidth(3,english?122:100);body->addWidget(modelTable,1);
    auto *desc=new QLabel;desc->setObjectName("muted");desc->setTextFormat(Qt::PlainText);desc->setWordWrap(true);body->addWidget(desc);
    auto *specs=new QHBoxLayout;auto *tag=new QLabel(t("量化规格","Quantization"));auto *quant=combo();quant->setObjectName("modelQuantization");tag->setBuddy(quant);specs->addWidget(tag);specs->addWidget(quant);specs->addSpacing(12);body->addLayout(specs);
    auto *buttons=new QHBoxLayout;auto *main=button(buttons,t("下载","Download"));main->setObjectName("primary");auto *unload=button(buttons,t("卸载模型","Unload"));auto *del=button(buttons,t("删除","Remove"));buttons->addStretch();
    auto *import=button(buttons,t("导入文件…","Import…"));auto *open=button(buttons,t("模型目录","Models folder"));body->addLayout(buttons);
    auto selected=[this]{int n=modelTable->currentRow();if(n>=0){auto *c=modelTable->item(n,0);if(c)return c->data(Qt::UserRole).toJsonObject();}return QJsonObject();};
    auto state=[this,selected,main,unload,del,desc,quant,tag]{const auto obj=selected();{QSignalBlocker b(quant);const auto variants=obj["files"].toObject().keys();const QString stamp=variants.join(QChar(0));if(quant->property("variants").toString()!=stamp){quant->clear();quant->addItems(variants);quant->setProperty("variants",stamp);}quant->setCurrentText(obj["quant"].toString());quant->setVisible(!variants.isEmpty());tag->setVisible(!variants.isEmpty());quant->setEnabled(variants.size()>1&&!obj["downloading"].toBool());}const bool installed=obj["installed"].toBool(),active=obj["active"].toBool(),aux=obj["role"].toString("asr")!="asr";
        const int dl=obj["downloadProgress"].toInt(-1);const bool downloading=obj["downloading"].toBool()||(dl>=0&&dl<100);
        main->setText(downloading?t("取消下载","Cancel download"):obj["outdated"].toBool()?t("校验并更新","Verify and update"):active?t("正在使用","In use"):installed?t("使用模型","Use model"):t("下载","Download"));
        main->setEnabled(!obj.isEmpty()&&(!installed||(!active&&!aux)||downloading||obj["outdated"].toBool())&&obj["available"].toBool(true));
        unload->setEnabled(!obj.isEmpty()&&active);del->setEnabled(!obj.isEmpty()&&installed&&!downloading);
        QStringList bits;
        if(obj["capabilities"].toObject()["streaming"].toBool())bits<<t("实时转录","Streaming");
        if(obj["capabilities"].toObject()["translate"].toBool())bits<<t("可翻译为英文","English translation");
        if(!obj["retiredFiles"].toArray().isEmpty())bits<<obj["description"].toString();
        if(aux||obj["localFile"].isString())bits<<obj["name"].toString();
        QStringList badges;for(auto v:obj["badges"].toArray()){auto tag=v.toString();if(tag=="best")badges<<t("综合首选","Best overall");else if(tag=="fast")badges<<t("速度优先","Fast");else if(tag=="accurate")badges<<t("准确优先","Accurate");}if(!badges.isEmpty())bits.prepend(badges.join(" / "));double secs=obj["estimatedSeconds"].toDouble(-1);if(secs>=0)bits<<t("30 秒音频预计 %1 秒（基准估算）","Estimated %1 s for 30 s of audio (benchmark estimate)").arg(QString::number(secs,'f',1));
        const auto support=obj["recommendationStatus"].toString();if(support=="experimental")bits<<t("实验性模型","Experimental");else if(support=="unsupported")bits<<t("不适用当前推荐条件","Outside this recommendation");else if(support=="unbenchmarked")bits<<t("缺少性能基准","No benchmark");
        if(bits.isEmpty())bits<<(obj.isEmpty()?t("没有匹配的模型，请调整筛选条件。","No matching models. Try another filter."):obj["name"].toString());
        desc->setText(bits.join("  ·  ").left(500));
        // Preserve the full model identifier and revision outside the main reading line.
        QStringList details;
        for(auto key:{"name","family","description","license","revision"}){
            const auto value=obj[key].toString();
            if(!value.isEmpty())details<<value;
        }
        desc->setToolTip(details.join("\n"));
    };
    specs->addStretch();
    auto *mirrorLabel=new QLabel(t("下载镜像","Download mirror"));
    auto *mirror=new QLineEdit(get("model_download_base_url").toString());
    mirror->setPlaceholderText("https://huggingface.co");
    mirrorLabel->setBuddy(mirror);
    specs->addWidget(mirrorLabel);
    specs->addWidget(mirror,2);
    connect(mirror,&QLineEdit::editingFinished,this,[this,mirror]{QString raw=mirror->text().trimmed();const auto old=get("model_download_base_url").toString();if(raw==old)return;QUrl u(raw);if(!raw.isEmpty()&&(u.scheme()!="https"||u.host().isEmpty()||!u.userInfo().isEmpty()||u.hasQuery()||u.hasFragment())){showError(t("请输入不带凭据、参数或片段的 HTTPS 镜像地址。","Use an HTTPS mirror URL without credentials, query or fragment."));mirror->setText(old);return;}if(!save("model_download_base_url",raw))mirror->setText(old);});
    connect(quant,QOverload<int>::of(&QComboBox::activated),this,[this,quant,selected](int n){auto obj=selected();const auto v=quant->itemText(n);if(!obj.isEmpty()&&obj["files"].toObject().contains(v))emit modelActionRequested("quant/"+v,obj["id"].toString());});
    connect(scan,&QPushButton::clicked,this,[this]{emit modelActionRequested("refresh",{});});connect(open,&QPushButton::clicked,this,[this]{openFolder(dataPath("models"));});
    connect(import,&QPushButton::clicked,this,[this]{const auto path=QFileDialog::getOpenFileName(this,t("导入本地模型","Import local model"),{},"Models (*.bin *.gguf)");if(!path.isEmpty())emit modelActionRequested("import",path);});
    connect(main,&QPushButton::clicked,this,[this,selected]{auto o=selected();if(o.isEmpty())return;int n=o["downloadProgress"].toInt(-1);emit modelActionRequested(o["downloading"].toBool()||(n>=0&&n<100)?"cancel":o["outdated"].toBool()?"update":o["installed"].toBool()?"select":"download",o["id"].toString());});
    connect(unload,&QPushButton::clicked,this,[this,selected]{auto o=selected();if(!o.isEmpty())emit modelActionRequested("unload",o["id"].toString());});
    connect(del,&QPushButton::clicked,this,[this,selected]{auto o=selected();if(o.isEmpty())return;if(QMessageBox::question(this,t("删除本地模型","Remove local model"),t("删除模型文件“%1”？此操作不会删除历史记录。","Delete model files for “%1”? This does not affect history.").arg(o["name"].toString()),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)==QMessageBox::Yes)emit modelActionRequested("remove",o["id"].toString());});
    connect(modelLanguageFilter,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{renderModels();});
    connect(modelFilter,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{renderModels();});
    connect(modelSearch,&QLineEdit::textChanged,this,[this]{renderModels();});connect(modelTable,&QTableWidget::itemSelectionChanged,this,state);syncModelActions=state;state();return p;
}
void MainWindow::setModelCatalog(const QJsonArray &models){catalog=models;refreshLanguages();renderModels();}
void MainWindow::renderModels(){
    QString active;bool translate=false;
    for(auto c:catalog){auto o=c.toObject();if(o["active"].toBool()){active=o["name"].toString();translate=o["capabilities"].toObject()["translate"].toBool();break;}}
    auto *translation=qobject_cast<QCheckBox*>(settingsWidgets.value("translate_to_english"));if(translation)translation->setEnabled(translate);
    // A saved toggle from the previously active model must not break ordinary dictation.
    // Do not erase the preference while the catalog is empty or a new selection is pending.
    if(!active.isEmpty()&&!translate&&get("translate_to_english",false).toBool()){
        if(save("translate_to_english",false)){if(translation){QSignalBlocker blocked(translation);translation->setChecked(false);}notice(t("当前模型未声明英文翻译能力，已关闭翻译，普通听写仍可用。","Translation was turned off because this model does not declare translation support. Dictation remains available."));}
    }
    if(modelBadge){const QString value=active.isEmpty()?t("选择模型","Choose a model"):active;modelBadge->setText(modelBadge->fontMetrics().elidedText(value,Qt::ElideRight,300).replace("&","&&")+"   ›");
        modelBadge->setIcon(voxIcon("dot",QColor(active.isEmpty()?"#94949B":"#36A376")));
        modelBadge->setToolTip(t("管理模型","Models")+" · "+value);}
    if(!modelTable)return;QString keep;
    if(modelTable->currentRow()>=0){auto *v=modelTable->item(modelTable->currentRow(),0);if(v)keep=v->data(Qt::UserRole).toJsonObject()["id"].toString();}
    const auto filter=modelFilter->currentData().toString();
    const auto wanted=modelLanguageFilter->currentData().toString();
    const auto needle=modelSearch->text().trimmed();
    const auto preferred=voxlang::preferences(get("spoken_languages").toStringList(),
                                             get("selected_language","auto").toString());
    const bool auxiliary=filter=="auxiliary";
    modelLanguageFilter->setEnabled(!auxiliary&&modelLanguageFilter->count()>1);
    QHash<QString,bool> languageMatches;
    int target=-1,shown=0,activeIndex=-1;
    QSignalBlocker guard(modelTable);
    for(const auto &c:catalog){
        const auto o=c.toObject();
        const auto id=o["id"].toString(),role=o["role"].toString("asr");
        const bool installed=o["installed"].toBool(),selected=o["active"].toBool();
        const auto badges=o["badges"].toArray();
        if((filter=="installed"&&!installed)||(filter=="recommended"&&badges.isEmpty())||
           (filter=="asr"&&role!="asr")||(auxiliary&&role!="langid"&&role!="vad"))continue;
        const auto langs=voxlang::codes(o);
        if(!auxiliary&&!wanted.isEmpty()&&voxlang::match(langs,wanted).isEmpty())continue;
        auto name=o["name"].toString(id);
        if(!needle.isEmpty()){
            bool matches=(name+" "+id+" "+o["family"].toString()).contains(needle,Qt::CaseInsensitive);
            if(!matches)for(const auto &code:langs){
                if(!languageMatches.contains(code))
                    languageMatches.insert(code,languageKeywords(code).contains(needle,Qt::CaseInsensitive));
                if(languageMatches.value(code)){matches=true;break;}
            }
            if(!matches)continue;
        }
        const int n=shown++;
        if(id==keep)target=n;
        if(selected)activeIndex=n;
        auto *before=modelTable->item(n,0);
        if(before&&before->data(Qt::UserRole).toJsonObject()==o)continue;
        if(n>=modelTable->rowCount())modelTable->insertRow(n);
        if(badges.contains("best"))name+="  ·  "+t("首选","Best");
        else if(badges.contains("fast"))name+="  ·  "+t("快速","Fast");
        else if(badges.contains("accurate"))name+="  ·  "+t("准确","Accurate");
        auto *label=item(name);
        label->setData(Qt::UserRole,o);
        modelTable->setItem(n,0,label);
        QStringList names;
        for(const auto &code:langs)names<<languageName(code);
        QString summary=names.size()>2?t("%1 种语言","%1 languages").arg(names.size()):names.join(" / ");
        if(role=="vad")summary=t("静音检测","Silence filter");
        if(role=="langid")summary=t("语种检测","Language ID");
        auto *languages=item(summary.isEmpty()?QStringLiteral("—"):summary);
        languages->setToolTip(names.join(", "));
        modelTable->setItem(n,1,languages);
        auto size=o["size"].toString();
        const auto bytes=o["bytes"].toDouble();
        if(size.isEmpty()&&bytes>0)size=QLocale().formattedDataSize(qint64(bytes));
        modelTable->setItem(n,2,item(size.isEmpty()?QStringLiteral("—"):size));
        const int dl=o["downloadProgress"].toInt(-1);
        const bool downloading=o["downloading"].toBool()||(dl>=0&&dl<100);
        auto status=downloading?(dl>=0?QString::number(dl)+"%":t("下载中","Downloading")):
            o["outdated"].toBool()?t("需校验更新","Update needed"):selected?t("使用中","In use"):
            installed?t("已安装","Installed"):t("未安装","Not installed");
        if(o["available"].isBool()&&!o["available"].toBool()&&!installed)status=t("不可用","Unavailable");
        modelTable->setItem(n,3,item(status));
    }
    QStringList names;
    for(const auto &code:preferred)names<<languageName(code);
    const auto summary=t("%1 个模型","%1 models").arg(shown)+
        (auxiliary?QString():t("    ·    按 %1 推荐","    ·    Picks for %1").arg(names.join(" / ")));
    modelSummary->setToolTip(summary);
    modelSummary->setText(modelSummary->fontMetrics().elidedText(summary,Qt::ElideRight,450));
    if(target<0)target=activeIndex;
    modelTable->setRowCount(shown);if(shown>0){const int selected=target>=0?target:0;if(modelTable->currentRow()!=selected)modelTable->selectRow(selected);}if(syncModelActions)syncModelActions();
}
