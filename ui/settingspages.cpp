#include "mainwindow.h"
#include "store.h"
#include <QtWidgets>
#include <QJsonObject>
using Options=QList<QPair<QString,QString>>;

namespace {
// Style sheets hide native step arrows on some Qt 5 platforms. Paint only the
// glyphs, using Qt's actual hit rectangles for the two buttons.
template<class Base>
class StepField final : public Base {
    void paintEvent(QPaintEvent *event) override {
        Base::paintEvent(event);
        QStyleOptionSpinBox option;
        this->initStyleOption(&option);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        for(auto control:{QStyle::SC_SpinBoxUp,QStyle::SC_SpinBoxDown}){
            const auto button=this->style()->subControlRect(QStyle::CC_SpinBox,&option,control,this);
            const bool up=control==QStyle::SC_SpinBoxUp;
            const auto step=up?QAbstractSpinBox::StepUpEnabled:QAbstractSpinBox::StepDownEnabled;
            painter.save();
            painter.setOpacity(option.stepEnabled.testFlag(step)?1.:.4);
            painter.setPen(QPen(this->palette().color(QPalette::Text),1.25,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            painter.translate(QRectF(button).center());
            const qreal dy=up?1.5:-1.5;
            painter.drawPolyline(QPolygonF()<<QPointF(-3,dy)<<QPointF(0,-dy)<<QPointF(3,dy));
            painter.restore();
        }
    }
};
}


QComboBox *MainWindow::choice(QVBoxLayout *form,const QString &key,const QString &title,const Options &opts,const QString &fallback){
    auto *box=combo();settingsWidgets.insert(key,box);box->setObjectName(key);
    for(const auto &opt:opts)box->addItem(opt.second,opt.first);
    int n=box->findData(get(key,fallback).toString());box->setCurrentIndex(n<0?box->findData(fallback):n);
    row(form,title,box);connect(box,QOverload<int>::of(&QComboBox::activated),this,[this,key,box,fallback](int n){
        auto old=get(key,fallback);if(!save(key,box->itemData(n))){QSignalBlocker b(box);box->setCurrentIndex(box->findData(old));return;}
        if(key=="app_language")setLanguage(box->currentData().toString());if(key=="theme"||key.startsWith("overlay_"))applyPreferences();
    });return box;
}
QSpinBox *MainWindow::number(QVBoxLayout *form,const QString &key,const QString &title,int lo,int hi,int fallback,const QString &suffix){
    auto *box=new StepField<QSpinBox>;box->setObjectName(key);settingsWidgets.insert(key,box);box->setRange(lo,hi);box->setSuffix(suffix);box->setValue(get(key,fallback).toInt());row(form,title,box);
    // Commit only once editing is complete; intermediate values must not erase history.
    box->setKeyboardTracking(false);connect(box,&QSpinBox::editingFinished,this,[this,key,box,fallback]{
        int old=get(key,fallback).toInt(),now=box->value();if(old==now)return;
        if(key=="history_limit"&&now==0&&old!=0&&QMessageBox::question(this,t("停用普通听写历史","Stop saving dictations"),
          t("这会删除现有未收藏的普通听写及其录音。收藏和文件转录会保留。继续吗？","This removes existing non-favorite dictations and their recordings. Favorites and file entries stay. Continue?"),
          QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes){box->setValue(old);return;}
        if(!save(key,now))box->setValue(old);if(key=="history_limit")refreshHistory();
    });return box;
}
QLineEdit *MainWindow::entry(QVBoxLayout *form,const QString &key,const QString &title,const QString &placeholder,bool secret,const QString &fallback){
    auto *field=new QLineEdit;field->setObjectName(key);settingsWidgets.insert(key,field);if(secret)field->setEchoMode(QLineEdit::Password);
    field->setText(get(key,fallback).toString());field->setPlaceholderText(placeholder);row(form,title,field);
    connect(field,&QLineEdit::editingFinished,this,[this,key,field,fallback]{auto old=get(key,fallback).toString();if(old!=field->text()&&!save(key,field->text()))field->setText(old);});return field;
}
void MainWindow::setDevices(const QStringList &in,const QStringList &out){inputs=in;outputs=out;refreshDevices();}
void MainWindow::refreshDevices(){
    auto fill=[this](QComboBox *box,const QStringList &items,const QString &key){if(!box)return;QSignalBlocker guard(box);QString saved=get(key).toString();box->clear();box->addItem(t("系统默认设备","System default"),QString());for(const auto &s:items)if(!s.isEmpty()&&box->findData(s)<0)box->addItem(s,s);int n=box->findData(saved);if(n<0){box->addItem(t("当前不可用：","Unavailable: ")+saved,saved);n=box->count()-1;}box->setCurrentIndex(n);};
    fill(inputBox,inputs,"input_device");fill(outputBox,outputs,"selected_output_device");
}
void MainWindow::setTypingTools(const QStringList &tools){
    typingTools=tools;
    if(auto *methods=qobject_cast<QComboBox*>(settingsWidgets.value("paste_method"))){
#ifndef Q_OS_WIN
        QSignalBlocker mb(methods);const auto wanted=get("paste_method","shift_insert").toString();int old=methods->findData("direct");
        if(old>=0)methods->removeItem(old);
        if(tools.contains("xdotool"))methods->insertItem(methods->count()-2,t("直接输入（需 xdotool）","Direct typing (requires xdotool)"),"direct");
        else if(wanted=="direct")methods->insertItem(methods->count()-2,t("直接输入（当前不可用）","Direct typing (unavailable)"),"direct");
        int at=methods->findData(wanted);if(at>=0)methods->setCurrentIndex(at);
#endif
    }
    if(!typingBox)return;
    QSignalBlocker b(typingBox);typingBox->clear();typingBox->addItem(t("系统原生（自动）","Native (automatic)"),"auto");
    if(tools.contains("xdotool"))typingBox->addItem("xdotool","xdotool");
    const QString wanted=get("typing_tool","auto").toString();int n=typingBox->findData(wanted);
    if(n<0){typingBox->addItem(t("当前不可用：","Unavailable: ")+wanted,wanted);n=typingBox->count()-1;}typingBox->setCurrentIndex(n);typingBox->setEnabled(typingBox->count()>1);
}
void MainWindow::setComputeDevices(const QJsonArray &items){
    computeDevices=items;if(!computeBox)return;QSignalBlocker block(computeBox);
    const int saved=get("transcribe_device_index",-1).toInt();computeBox->clear();computeBox->addItem(t("自动分配","Automatic"),-1);
    for(const auto &v:items){auto o=v.toObject();int i=o["index"].toInt(-1);if(i<0)continue;QString s=o["name"].toString();if(!o["type"].toString().isEmpty())s+=" · "+o["type"].toString();computeBox->addItem(s.trimmed(),i);computeBox->setItemData(computeBox->count()-1,o["description"].toString(),Qt::ToolTipRole);}
    int at=computeBox->findData(saved);if(at<0){computeBox->addItem(t("当前不可用：设备 %1","Unavailable: device %1").arg(saved),saved);at=computeBox->count()-1;}computeBox->setCurrentIndex(at);
}
void MainWindow::shortcutRow(QVBoxLayout *keys,const QString &key,const QString &title){
#ifdef Q_OS_WIN
    const QString voiceKey="Ctrl+Space", aiKey="Ctrl+Shift+Space";
#else
    const QString voiceKey="Ctrl+Alt+Space", aiKey="Ctrl+Alt+Shift+Space";
#endif
    const QMap<QString,QString> defaults={{"transcribe",voiceKey},{"transcribe_with_post_process",aiKey},{"cancel","Esc"}};
    auto *holder=new QWidget;auto *bar=new QHBoxLayout(holder);bar->setContentsMargins(0,0,0,0);auto *edit=new QKeySequenceEdit;edit->setObjectName(key);settingsWidgets.insert(key,edit);bar->addWidget(edit,1);
    if(auto *field=edit->findChild<QLineEdit*>())field->setAlignment(Qt::AlignCenter);
    auto *reset=new QPushButton;
    reset->setObjectName("reset");
    reset->setProperty("glyph","reset");
    reset->setIcon(voxIcon("reset",QColor(dark?"#F2F1F4":"#25252B")));
    reset->setAccessibleName(t("重置","Reset")+QString(" ")+title);
    reset->setToolTip(reset->accessibleName());
    reset->setFixedSize(30,30);
    bar->setSpacing(5);
    bar->addWidget(reset);const auto fallback=defaults[key];
    edit->setKeySequence(QKeySequence::fromString(get(key,fallback).toString(),QKeySequence::PortableText));row(keys,title,holder);
    auto write=[this,key,edit,defaults,fallback](QKeySequence seq){
        QString val=seq.toString(QKeySequence::PortableText);bool good=!seq.isEmpty()&&seq.count()==1;
        for(auto it=defaults.cbegin();it!=defaults.cend();++it){if(it.key()!=key&&seq==QKeySequence::fromString(get(it.key(),it.value()).toString(),QKeySequence::PortableText))good=false;}
        if(!good)showError(t("快捷键为空、重复或包含多段按键，已保留原设置。","The shortcut is empty, duplicated or contains multiple strokes. No changes saved."));
        if(!good||!save(key,val))edit->setKeySequence(QKeySequence::fromString(get(key,fallback).toString(),QKeySequence::PortableText));else edit->setKeySequence(seq);
    };
    connect(edit,&QKeySequenceEdit::editingFinished,this,[write,edit]{write(edit->keySequence());});connect(reset,&QPushButton::clicked,this,[write,fallback]{write(QKeySequence::fromString(fallback,QKeySequence::PortableText));});
}

void MainWindow::commonSettings(QVBoxLayout *body){
    auto *devices=formGroup(body,t("语言","Language"));
    preferredButton=new QPushButton;
    preferredButton->setObjectName("spoken_languages");
    row(devices,t("常用语言","Preferred languages"),preferredButton);
    connect(preferredButton,&QPushButton::clicked,this,&MainWindow::editLanguages);
    choice(devices,"selected_language",t("识别语言","Recognition language"),{},"auto");
    const QLocale local=QLocale::system();QString script="as_transcribed";if(local.language()==QLocale::Chinese){if(local.country()==QLocale::HongKong||local.country()==QLocale::Macau)script="traditional_hk";else if(local.country()==QLocale::Taiwan)script="traditional_tw";else if(local.country()==QLocale::China||local.country()==QLocale::Singapore||local.script()==QLocale::SimplifiedHanScript)script="simplified";}
    choice(devices,"chinese_script",t("简繁转换","Chinese script"),{{"as_transcribed",t("保留识别原文","As transcribed")},{"simplified",t("简体中文","Simplified")},{"traditional_tw",t("台湾繁体","Traditional (Taiwan)")},{"traditional_hk",t("香港繁体","Traditional (Hong Kong)")}},script);
    toggle(devices,"translate_to_english",t("翻译为英文","Translate to English"),false);
    refreshLanguages();
    devices=formGroup(body,t("声音","Audio"));
    inputBox=combo();inputBox->setObjectName("input_device");row(devices,t("麦克风","Microphone"),inputBox);refreshDevices();
    connect(inputBox,QOverload<int>::of(&QComboBox::activated),this,[this](int i){if(!save("input_device",inputBox->itemData(i)))refreshDevices();});
    auto *channel=number(devices,"selected_channel",t("输入声道","Capture channel"),-1,31,-1);channel->setSpecialValueText(t("混合全部声道","Mix all channels"));channel->setToolTip(t("从 0 开始编号；设备必须实际提供选中的声道。","Channels are numbered from 0. The device must expose the selected channel."));
    toggle(devices,"mute_while_recording",t("录音时静音系统声音","Temporarily mute system output while recording"),false);
}

QWidget *MainWindow::advancedPage(){
    auto *p=new QTabWidget;
    p->setObjectName("settingsTabs");
    auto tab=[this,p](const QString &title){
        QWidget *page;
        auto *layout=pageBody(page);
        p->addTab(page,title);
        return layout;
    };
    auto *body=tab(t("通用","General"));
    auto *presentation=formGroup(body,t("外观与工作区","Appearance and workspace"));
    choice(presentation,"theme",t("主题","Theme"),{{"system",t("跟随系统","System")},{"light",t("浅色","Light")},{"dark",t("深色","Dark")}},"system");
    choice(presentation,"app_language",t("界面语言","Interface language"),{{"system",t("跟随系统","System")},{"zh-CN","简体中文"},{"zh-TW","繁體中文（台灣）"},{"en","English"}},"system");
    auto *trayChoice=toggle(presentation,"show_tray_icon",t("显示系统托盘图标","Show system tray icon"),true);trayChoice->setEnabled(!qApp->property("voxkeyNoTray").toBool()&&QSystemTrayIcon::isSystemTrayAvailable());
    auto *hidden=toggle(presentation,"start_hidden",t("启动时隐藏到托盘","Start in tray"),false);hidden->setEnabled(trayChoice->isEnabled());
    toggle(presentation,"autostart",t("登录系统时启动 VoxKey","Start VoxKey on login"),false);
#ifdef Q_OS_WIN
    const QString defaultOverlay="live",paste="ctrl_v";const int restore=60;
#else
    const QString defaultOverlay="none",paste="shift_insert";const int restore=500;
#endif
    choice(presentation,"overlay_style",t("听写悬浮窗","Dictation overlay"),{{"none",t("隐藏","Hidden")},{"compact",t("精简状态","Compact")},{"live",t("实时文字","Live text")}},defaultOverlay);
    choice(presentation,"overlay_position",t("悬浮窗位置","Overlay position"),{{"top",t("屏幕顶部","Top")},{"bottom",t("屏幕底部","Bottom")}},"bottom");
    auto *keys=formGroup(body,t("全局快捷键","Global shortcuts"),t("点选快捷键后按下组合键；不支持多段按键序列。若桌面环境不支持全局按键，可使用命令行启动听写。","Focus a shortcut and press one key combination. Systems without global shortcut access can use the command line."));
    choice(keys,"keyboard_implementation",t("全局按键来源","Global shortcut control"),{{"native",t("由 VoxKey 注册快捷键","Register keys in VoxKey")},{"none",t("由桌面或命令行控制","External desktop binding / CLI")}},"native");
    number(keys,"hold_threshold_ms",t("长按阈值","Hold threshold"),50,3000,300," ms");
    shortcutRow(keys,"transcribe_with_post_process",t("听写并后处理","Dictation with AI"));
    shortcutRow(keys,"cancel",t("取消任务","Cancel task"));
    auto *extra=formGroup(body,t("可选功能","Optional features"));
    toggle(extra,"post_process_enabled",t("启用 AI 后处理并显示设置页","Enable AI processing and show its settings"),false);
    toggle(extra,"debug_mode",t("显示诊断日志页","Show diagnostics page"),false);
    body=tab(t("录音与识别","Speech"));
    auto *devices=formGroup(body,t("麦克风","Microphone"));
    auto *extraBuffer=number(devices,"extra_recording_buffer_ms",t("松开后保留录音","Recording tail after stop"),0,1500,0," ms");extraBuffer->setSingleStep(50);extraBuffer->setToolTip(t("在结束前额外采集少量语音，避免切掉尾音；等待期间仍可取消。","Keep recording briefly after stop to avoid clipping final syllables; cancellation remains available."));
    toggle(devices,"always_on_microphone",t("保持麦克风就绪（可能持续占用设备）","Keep microphone ready (may keep device open)"),false);
    toggle(devices,"lazy_stream_close",t("停止后延迟 30 秒释放设备","Release microphone 30 seconds after stopping"),false);
    devices=formGroup(body,t("提示音","Sound feedback"));
    auto *feedback=toggle(devices,"audio_feedback",t("使用开始和结束提示音","Play start and stop sounds"),false);
    outputBox=combo();outputBox->setObjectName("selected_output_device");row(devices,t("提示音输出设备","Sound output"),outputBox);refreshDevices();
    connect(outputBox,QOverload<int>::of(&QComboBox::activated),this,[this](int n){if(!save("selected_output_device",outputBox->itemData(n)))refreshDevices();});
    auto *themeBox=choice(devices,"sound_theme",t("提示音","Sound theme"),{{"marimba",t("马林巴","Marimba")},{"pop",t("轻响","Pop")},{"custom",t("自定义","Custom")}},"marimba");
    auto *customGuide=new QLabel(t("自定义提示音：在提示音目录放入 custom_start.wav 和 custom_stop.wav。","For custom sounds, place custom_start.wav and custom_stop.wav in the sounds folder."));customGuide->setWordWrap(true);customGuide->setObjectName("muted");
    auto *openSounds=new QPushButton(t("打开提示音目录","Open sounds folder"));auto *customLine=settingLine(devices);customLine->addWidget(customGuide,1);customLine->addWidget(openSounds);connect(openSounds,&QPushButton::clicked,this,[this]{openFolder(dataPath("sounds"));});
    auto customVisible=[feedback,themeBox,customLine]{const bool visible=feedback->isChecked()&&themeBox->currentData()=="custom";customLine->parentWidget()->setVisible(visible);};
    connect(feedback,&QCheckBox::toggled,this,customVisible);connect(themeBox,QOverload<int>::of(&QComboBox::currentIndexChanged),this,customVisible);customVisible();
    auto *volume=new StepField<QSpinBox>;volume->setRange(0,100);volume->setSuffix("%");volume->setValue(qRound(get("audio_feedback_volume",1.0).toDouble()*100));row(devices,t("提示音音量","Feedback volume"),volume);
    connect(volume,&QSpinBox::editingFinished,this,[this,volume]{if(!save("audio_feedback_volume",volume->value()/100.0))volume->setValue(qRound(get("audio_feedback_volume",1.0).toDouble()*100));});
    auto feedbackState=[this,feedback,themeBox,volume]{
        for(auto *box:{static_cast<QWidget*>(outputBox),static_cast<QWidget*>(themeBox),static_cast<QWidget*>(volume)})
            box->parentWidget()->setVisible(feedback->isChecked());
    };
    feedbackState();
    connect(feedback,&QCheckBox::toggled,this,feedbackState);
    devices=formGroup(body,t("语音识别","Speech recognition"));
    toggle(devices,"vad_enabled",t("用本地语音活动检测过滤静音","Filter silence with local voice activity detection"),true);
    choice(devices,"vad_backend",t("语音活动检测器","Voice activity detector"),{{"silero","Silero"},{"earshot",t("Earshot（实验性）","Earshot (experimental)")}},"silero");
    choice(devices,"language_detection",t("运行辅助语言检测","Auxiliary language detection"),{{"when_needed",t("仅在需要时","When needed")},{"always",t("始终检测","Always detect")}},"when_needed");
    number(devices,"language_detection_window_secs",t("语言检测采样时长","Language detection window"),2,30,5," s");
    devices=formGroup(body,t("推理与性能","Performance"));
    choice(devices,"transcribe_backend",t("推理设备","Inference device"),{{"auto",t("自动选择","Automatic")},{"cpu","CPU"},{"gpu","GPU"}},"auto");
    computeBox=combo();computeBox->setObjectName("transcribe_device_index");row(devices,t("计算设备编号","Compute device"),computeBox);setComputeDevices(computeDevices);
    connect(computeBox,QOverload<int>::of(&QComboBox::activated),this,[this](int i){if(!save("transcribe_device_index",computeBox->itemData(i)))setComputeDevices(computeDevices);});
    choice(devices,"model_unload_timeout",t("整段转录模型空闲保留","Batch model idle timeout"),{{"immediately",t("立即卸载","Unload immediately")},{"sec15",t("15 秒","15 seconds")},{"min2",t("2 分钟","2 minutes")},{"min5",t("5 分钟","5 minutes")},{"min10",t("10 分钟","10 minutes")},{"min15",t("15 分钟","15 minutes")},{"hour1",t("1 小时","1 hour")},{"never",t("保持驻留","Keep loaded")}},"min5");
    number(devices,"transcribe_threads",t("CPU 线程数（0 为自动）","CPU threads (0 = automatic)"),0,64,0);
    body=tab(t("文字整理","Text"));
    devices=formGroup(body,t("词表与纠错","Vocabulary"));
    auto *words=new QPlainTextEdit;words->setPlaceholderText(t("每行输入一个词","One word per line"));words->setPlainText(get("custom_words").toStringList().join("\n"));words->setMaximumHeight(86);row(devices,t("自定义词","Custom words"),words);
    auto *saveWords=new QPushButton(t("保存词表","Save vocabulary"));auto *wordActions=settingLine(devices);wordActions->addStretch();wordActions->addWidget(saveWords);
    connect(saveWords,&QPushButton::clicked,this,[this,words]{QStringList list;for(const auto &s:words->toPlainText().split('\n'))if(!s.trimmed().isEmpty())list<<s.trimmed();list.removeDuplicates();if(save("custom_words",list))notice(t("词表已保存。","Vocabulary saved."));});
    auto *cleanup=formGroup(body,t("文字整理","Transcript cleanup"));
    auto *filter=toggle(cleanup,"filler_word_removal_enabled",t("移除填充词","Remove filler words"),true);
    auto *filler=new QPlainTextEdit;filler->setObjectName("custom_filler_words");filler->setPlaceholderText(t("每行一个；留空使用内置词表","One per line; leave empty to use built-ins"));filler->setPlainText(get("custom_filler_words").toStringList().join("\n"));filler->setMaximumHeight(75);row(cleanup,t("自定义填充词","Custom filler words"),filler);
    auto *saveFill=new QPushButton(t("保存填充词","Save filler words"));auto *fillActions=settingLine(cleanup);fillActions->addStretch();fillActions->addWidget(saveFill);
    auto filterState=[filler,saveFill](bool on){filler->setEnabled(on);saveFill->setEnabled(on);};filterState(filter->isChecked());connect(filter,&QCheckBox::toggled,this,filterState);
    connect(saveFill,&QPushButton::clicked,this,[this,filler]{QStringList terms;for(const auto &s:filler->toPlainText().split('\n'))if(!s.trimmed().isEmpty())terms<<s.trimmed();terms.removeDuplicates();if(save("custom_filler_words",terms))notice(t("填充词已保存。","Filler words saved."));});
    auto *tol=new StepField<QDoubleSpinBox>;tol->setObjectName("word_correction_threshold");tol->setDecimals(2);tol->setRange(0.0,1.0);tol->setSingleStep(.01);tol->setValue(get("word_correction_threshold",.18).toDouble());tol->setToolTip(t("英文词表模糊纠错的容差；其他语言仍可使用模型自定义词提示。","Fuzzy correction tolerance for ASCII vocabulary; other languages still use native prompt hints."));row(devices,t("词表纠错容差","Vocabulary correction tolerance"),tol);
    connect(tol,&QDoubleSpinBox::editingFinished,this,[this,tol]{if(!save("word_correction_threshold",tol->value()))tol->setValue(get("word_correction_threshold",.18).toDouble());});
    body=tab(t("输出与历史","Output && history"));
    auto *out=formGroup(body,t("文字输出","Text output"));
    Options methods={{"ctrl_v","Ctrl+V"},{"shift_insert","Shift+Insert"},{"ctrl_shift_v","Ctrl+Shift+V"},
#ifdef Q_OS_WIN
    {"direct",t("直接输入","Type directly")},
#endif
    {"none",t("不自动粘贴","Do not paste")},{"external_script",t("外部粘贴脚本","External paste program")}};
    choice(out,"paste_method",t("输出方式","Output method"),methods,paste);
#ifndef Q_OS_WIN
    typingBox=combo();typingBox->setObjectName("typing_tool");row(out,t("直接输入工具","Direct typing tool"),typingBox);setTypingTools(typingTools);
    connect(typingBox,QOverload<int>::of(&QComboBox::activated),this,[this](int i){if(!save("typing_tool",typingBox->itemData(i)))setTypingTools(typingTools);});
#endif
    choice(out,"clipboard_handling",t("剪贴板","Clipboard"),{{"dont_modify",t("保留原剪贴板","Restore original clipboard")},{"copy_to_clipboard",t("复制识别结果","Keep transcript on clipboard")}},"dont_modify");
    number(out,"paste_delay_ms",t("粘贴前等待","Delay before paste"),0,5000,60," ms");number(out,"paste_delay_after_ms",t("恢复剪贴板前等待","Clipboard restore delay"),0,5000,restore," ms");
    toggle(out,"append_trailing_space",t("在文字末尾添加空格","Append a space"),false);toggle(out,"auto_submit",t("输出后自动提交","Submit after insertion"),false);
    choice(out,"auto_submit_key",t("提交按键","Submit shortcut"),{{"enter","Enter"},{"ctrl_enter","Ctrl+Enter"},{"cmd_enter","Super+Enter"}},"enter");
    entry(out,"external_script_path",t("外部粘贴程序","External paste executable"),t("仅在选择外部粘贴时执行","Used only in external paste mode"));
    auto *retention=formGroup(body,t("历史保留规则","History retention"),t("上限为 0 时，普通听写不留文字和录音。收藏记录和导入文件的记录保留。","Zero disables ordinary dictation history and recordings. Favorites and file transcripts are retained."));
    number(retention,"history_limit",t("普通听写上限","Dictation history limit"),0,100000,5);
    choice(retention,"recording_retention_period",t("录音保留期限","Recording retention"),{{"preserve_limit",t("跟随历史上限","Follow count limit")},{"never",t("不自动删除","Never expire")},{"days3",t("3 天","3 days")},{"weeks2",t("2 周","2 weeks")},{"months3",t("3 个月","3 months")}},"preserve_limit");
    // Subordinate controls stay in their own group and retain values while hidden.
    auto dependent=[this](const QString &key,const QString &value,const QString &child,bool invert=false){
        auto *control=qobject_cast<QComboBox*>(settingsWidgets.value(key));
        auto *line=settingsWidgets.value(child)->parentWidget();
        auto update=[control,value,line,invert]{line->setVisible((control->currentData().toString()==value)!=invert);};
        connect(control,QOverload<int>::of(&QComboBox::currentIndexChanged),line,update);
        update();
    };
    dependent("overlay_style","none","overlay_position",true);
    dependent("shortcut_activation","hold_or_toggle","hold_threshold_ms");
    dependent("paste_method","external_script","external_script_path");
    dependent("clipboard_handling","dont_modify","paste_delay_after_ms");
    auto showWith=[this](const QString &key,const QString &child){
        auto *control=qobject_cast<QCheckBox*>(settingsWidgets.value(key));
        auto *line=settingsWidgets.value(child)->parentWidget();
        if(line->objectName()!="settingLine")line=line->parentWidget();
        line->setVisible(control->isChecked());
        connect(control,&QCheckBox::toggled,line,[control,line]{line->setVisible(control->isChecked());});
    };
    showWith("auto_submit","auto_submit_key");
    showWith("vad_enabled","vad_backend");
    showWith("post_process_enabled","transcribe_with_post_process");
    return p;
}
QWidget *MainWindow::debugPage(){
    auto *p=new QWidget;auto *v=new QVBoxLayout(p);v->setContentsMargins(0,0,0,0);auto *diagnostics=formGroup(v,t("诊断日志","Diagnostics"));auto *hint=new QLabel(t("仅显示最近 500 条运行事件。不会显示 API 密钥。","Shows up to 500 recent events; API keys are not displayed."));hint->setObjectName("muted");hint->setWordWrap(true);v->addWidget(hint);
    toggle(diagnostics,"long_form_chunking",t("长录音按停顿分段（关闭仍遵守模型长度和内存限制）","Segment long recordings at pauses (model length and memory limits still apply)"),true);
    auto *level=choice(diagnostics,"log_level",t("日志级别","Log level"),{{"debug","Debug"},{"info","Info"},{"warning","Warning"},{"error","Error"},{"off",t("关闭","Off")}},"info");
    if(qApp->property("voxkeyDebug").toBool()){level->setCurrentIndex(level->findData("debug"));level->setEnabled(false);level->setToolTip(t("本次启动使用了 --debug","Overridden by --debug for this session"));}
#ifdef Q_OS_WIN
    toggle(diagnostics,"reliable_paste",t("等目标读取剪贴板后再还原（不确定时不自动提交）","Wait for clipboard consumption before restoring (no auto-submit if uncertain)"),false);
#endif
    auto *test=new QKeySequenceEdit;test->setObjectName("focusedKeyDiagnostic");row(diagnostics,t("测试快捷键（仅当此框有焦点）","Test shortcut (focused field only)"),test);
    log=new QPlainTextEdit;log->setReadOnly(true);log->setAcceptDrops(false);log->setMaximumBlockCount(500);log->setPlainText(logBuffer.join("\n"));v->addWidget(log,1);
    auto *bar=new QHBoxLayout;auto *copyLogs=new QPushButton(t("复制日志","Copy log"));copyLogs->setObjectName("copyLogs");auto *clear=new QPushButton(t("清空当前视图","Clear view"));auto *folder=new QPushButton(t("打开日志目录","Open log folder"));bar->addWidget(copyLogs);bar->addWidget(clear);bar->addWidget(folder);bar->addStretch();v->addLayout(bar);
    connect(copyLogs,&QPushButton::clicked,this,[this]{const auto selected=log->textCursor().selectedText();copyText(selected.isEmpty()?log->toPlainText():selected);});
    connect(clear,&QPushButton::clicked,this,[this]{logBuffer.clear();log->clear();});connect(folder,&QPushButton::clicked,this,[this]{openFolder(dataPath("logs"));});return p;
}
QWidget *MainWindow::aboutPage(){
    QWidget *p;
    auto *body=pageBody(p);
    auto *meta=group(body,"VoxKey");
    auto *version=new QLabel(t("版本 %1   ·   Qt %2","Version %1   ·   Qt %2")
                             .arg(QCoreApplication::applicationVersion(),qVersion()));
    meta->addWidget(version);
    auto *paths=formGroup(body,t("便携目录","Portable storage"),t("所有受管文件都在程序旁的 Data 目录。迁移时请退出程序，然后复制整个文件夹。","All managed files live in Data next to the executable. Quit VoxKey before copying its folder to another location."));
    const Options folders={{"",t("应用数据","Application data")},{"models",t("模型","Models")},
        {"recordings",t("录音","Recordings")},{"hooks",t("处理脚本","Transcription hooks")},
        {"sounds",t("提示音","Sounds")},{"logs",t("日志","Logs")}};
    int width=0;
    QList<QLabel*> labels;
    for(const auto &folder:folders){
        auto *line=settingLine(paths);
        auto *label=new QLabel(folder.second);
        label->ensurePolished();
        width=qMax(width,label->sizeHint().width());
        labels<<label;
        line->addWidget(label);
        const auto relative=folder.first.isEmpty()?QStringLiteral("./Data"):"./Data/"+folder.first;
        auto *location=new QLineEdit(QDir::toNativeSeparators(relative));
        location->setObjectName("portablePath");
        location->setAccessibleName(folder.second);
        location->setReadOnly(true);
        location->setCursorPosition(0);
        line->addWidget(location,1);
        auto *open=new QPushButton(t("打开","Open"));
        line->addWidget(open);
        connect(open,&QPushButton::clicked,this,[this,folder]{openFolder(dataPath(folder.first));});
    }
    for(auto *label:labels)label->setFixedWidth(width+4);
    auto *credits=group(body,t("开源致谢","Acknowledgements"));auto *text=new QLabel(t("VoxKey 参考 Handy 的操作方式，界面采用 Qt Widgets，配置与记录由 SQLite 管理。模型和引擎遵循各自的许可。","VoxKey follows Handy’s dictation workflow. The interface uses Qt Widgets, with SQLite for storage. Engines and models retain their respective licenses."));
    text->setWordWrap(true);credits->addWidget(text);auto *links=new QHBoxLayout;credits->addLayout(links);const QString licensePath=QDir(QCoreApplication::applicationDirPath()).filePath("licenses");if(QFileInfo(licensePath).isDir()){auto *licenses=new QPushButton(t("查看随包许可文件","View license files"));links->addWidget(licenses);connect(licenses,&QPushButton::clicked,this,[this,licensePath]{openFolder(licensePath);});}auto *qt=new QPushButton(t("关于 Qt","About Qt"));links->addWidget(qt);links->addStretch();connect(qt,&QPushButton::clicked,this,[this]{QMessageBox::aboutQt(this);});return p;
}
