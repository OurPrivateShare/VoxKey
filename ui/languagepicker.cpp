#include "mainwindow.h"
#include "src/languagepolicy.h"
#include <QtWidgets>

namespace {
// Codes come from the installed model or catalog. Unknown codes remain selectable.
const QHash<QString,const char *> chineseNames = {
    {"zh","中文"},{"yue","粤语"},{"en","英语"},{"ja","日语"},{"ko","韩语"},
    {"fr","法语"},{"de","德语"},{"es","西班牙语"},{"pt","葡萄牙语"},{"it","意大利语"},
    {"ru","俄语"},{"ar","阿拉伯语"},{"vi","越南语"},{"th","泰语"},{"hi","印地语"},
    {"af","南非荷兰语"},{"am","阿姆哈拉语"},{"as","阿萨姆语"},{"az","阿塞拜疆语"},
    {"ba","巴什基尔语"},{"be","白俄罗斯语"},{"bg","保加利亚语"},{"bn","孟加拉语"},
    {"bo","藏语"},{"br","布列塔尼语"},{"bs","波斯尼亚语"},{"ca","加泰罗尼亚语"},
    {"cs","捷克语"},{"cy","威尔士语"},{"da","丹麦语"},{"el","希腊语"},
    {"et","爱沙尼亚语"},{"eu","巴斯克语"},{"fa","波斯语"},{"fi","芬兰语"},
    {"fil","菲律宾语"},{"fo","法罗语"},{"ga","爱尔兰语"},{"gl","加利西亚语"},
    {"gu","古吉拉特语"},{"ha","豪萨语"},{"haw","夏威夷语"},{"he","希伯来语"},
    {"hr","克罗地亚语"},{"ht","海地克里奥尔语"},{"hu","匈牙利语"},{"hy","亚美尼亚语"},
    {"id","印尼语"},{"is","冰岛语"},{"jv","爪哇语"},{"ka","格鲁吉亚语"},
    {"kk","哈萨克语"},{"km","高棉语"},{"kn","卡纳达语"},{"ky","吉尔吉斯语"},
    {"la","拉丁语"},{"lb","卢森堡语"},{"ln","林加拉语"},{"lo","老挝语"},
    {"lt","立陶宛语"},{"lv","拉脱维亚语"},{"mg","马达加斯加语"},{"mi","毛利语"},
    {"mk","马其顿语"},{"ml","马拉雅拉姆语"},{"mn","蒙古语"},{"mr","马拉地语"},
    {"ms","马来语"},{"mt","马耳他语"},{"my","缅甸语"},{"nb","挪威语"},
    {"ne","尼泊尔语"},{"nl","荷兰语"},{"nn","新挪威语"},{"oc","奥克语"},
    {"pa","旁遮普语"},{"pl","波兰语"},{"ps","普什图语"},{"ro","罗马尼亚语"},
    {"sa","梵语"},{"sd","信德语"},{"si","僧伽罗语"},{"sk","斯洛伐克语"},
    {"sl","斯洛文尼亚语"},{"sn","绍纳语"},{"so","索马里语"},{"sq","阿尔巴尼亚语"},
    {"sr","塞尔维亚语"},{"su","巽他语"},{"sv","瑞典语"},{"sw","斯瓦希里语"},
    {"ta","泰米尔语"},{"te","泰卢固语"},{"tg","塔吉克语"},{"tk","土库曼语"},
    {"tr","土耳其语"},{"tt","鞑靼语"},{"uk","乌克兰语"},{"ur","乌尔都语"},
    {"uz","乌兹别克语"},{"yi","意第绪语"},{"yo","约鲁巴语"}
};

QString englishName(const QString &code) {
    const auto base=voxlang::base(code);
    if(base=="yue")return "Cantonese";
    const QLocale locale(base);
    return locale.language()==QLocale::C ? base : QLocale::languageToString(locale.language());
}
}

QString MainWindow::languageName(const QString &code) const {
    const auto base=voxlang::base(code);
    const auto *zh=chineseNames.value(base,nullptr);
    QString name=(!english&&zh)?t(zh,""):englishName(base);
    if(code.contains('-')) name+=" ("+code+")";
    return name;
}

QString MainWindow::languageKeywords(const QString &code) const {
    const auto key=voxlang::base(code);
    return QStringList{code,key,languageName(code),englishName(code),
                       QString::fromUtf8(chineseNames.value(key,"")),QLocale(key).nativeLanguageName()}.join(' ');
}

void MainWindow::editLanguages(){
    QDialog dialog(this);
    dialog.setWindowTitle(t("常用语言","Preferred languages"));
    dialog.resize(390,460);
    auto *layout=new QVBoxLayout(&dialog);
    auto *hint=new QLabel(t("选择你常说的语言，用于推荐模型和辅助语种检测。留空时按系统语言推荐模型。",
        "Choose the languages you speak for recommendations and assisted detection. Leave empty to use the system language for recommendations."));
    hint->setWordWrap(true);
    hint->setObjectName("muted");
    layout->addWidget(hint);
    auto *search=new QLineEdit;
    search->setObjectName("languageSearch");
    search->setPlaceholderText(t("搜索语言名称或代码","Search language or code"));
    search->setClearButtonEnabled(true);
    layout->addWidget(search);
    auto *list=new QListWidget;
    list->setObjectName("preferredLanguageList");
    list->setSelectionMode(QAbstractItemView::NoSelection);
    layout->addWidget(list,1);
    const auto saved=get("spoken_languages").toStringList();
    auto choices=saved;
    for(const auto &code:availableLanguages)
        if(voxlang::match(choices,code).isEmpty())choices<<code;
    for(const auto &code:choices){
        auto *item=new QListWidgetItem(languageName(code)+"    "+code,list);
        item->setData(Qt::UserRole,code);
        item->setData(Qt::UserRole+1,languageKeywords(code));
        item->setCheckState(saved.contains(code)?Qt::Checked:Qt::Unchecked);
    }
    connect(search,&QLineEdit::textChanged,list,[list](const QString &text){
        for(int i=0;i<list->count();++i){
            auto *item=list->item(i);
            item->setHidden(!item->data(Qt::UserRole+1).toString().contains(text.trimmed(),Qt::CaseInsensitive));
        }
    });
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted)return;
    QStringList chosen;
    for(int i=0;i<list->count();++i)
        if(list->item(i)->checkState()==Qt::Checked)chosen<<list->item(i)->data(Qt::UserRole).toString();
    if(chosen!=saved&&save("spoken_languages",chosen))refreshLanguages();
}

void MainWindow::refreshLanguages(){
    if(!preferredButton)return;
    const auto spoken=get("spoken_languages").toStringList();
    QJsonObject active;
    QStringList detector;
    QSet<QString> available;
    for(const auto &value:catalog){
        const auto model=value.toObject();
        if(model["role"]=="langid"&&model["installed"].toBool())detector=voxlang::codes(model);
        if(model["role"].toString("asr")!="asr")continue;
        if(model["active"].toBool())active=model;
        for(const auto &code:voxlang::codes(model))available.insert(voxlang::base(code));
    }
    availableLanguages=available.values();
    availableLanguages.sort();
    for(const auto &priority:QStringList{"ko","ja","yue","en","zh"})
        if(availableLanguages.removeOne(priority))availableLanguages.prepend(priority);
    QStringList names;
    for(const auto &code:spoken)names<<languageName(code);
    auto caption=names.isEmpty()?t("选择语言…","Choose languages…"):names.mid(0,2).join("  ·  ");
    if(names.size()>2)caption+="  +"+QString::number(names.size()-2);
    preferredButton->setText(preferredButton->fontMetrics().elidedText(caption,Qt::ElideRight,preferredButton->width()-32));
    preferredButton->setToolTip(names.join(", "));
    preferredButton->setEnabled(!availableLanguages.isEmpty()||!spoken.isEmpty());

    const auto supported=voxlang::codes(active);
    const auto intent=get("selected_language","auto").toString();
    const auto choice=voxlang::resolve(active,intent,spoken,detector,
        get("language_detection","when_needed").toString()=="always",
        active.value("capabilities").toObject()["streaming"].toBool());
    auto *box=qobject_cast<QComboBox*>(settingsWidgets.value("selected_language"));
    if(!box)return;
    QSignalBlocker guard(box);
    auto options=supported.isEmpty()?availableLanguages:supported;
    if(supported.isEmpty()&&!options.contains(intent)&&intent!="auto")options<<intent;
    if(choice.automatic)options.prepend("auto");
    // A download progress update must not reset a language popup the user has open.
    if(box->property("options").toStringList()!=options){
        box->clear();
        for(const auto &code:options)
            box->addItem(code=="auto"?t("自动检测","Auto detect"):languageName(code),code);
        box->setProperty("options",options);
    }
    box->setCurrentIndex(box->findData(choice.language));
    box->setEnabled(box->count()>1);
    box->parentWidget()->setVisible(active.value("active").toBool());
    box->setToolTip(active["name"].toString()+" · "+box->currentText());
    settingsWidgets["translate_to_english"]->parentWidget()->setVisible(
        active["capabilities"].toObject()["translate"].toBool());
    const bool chinese=supported.isEmpty() || !voxlang::match(supported,"zh").isEmpty() ||
                       !voxlang::match(supported,"yue").isEmpty();
    settingsWidgets["chinese_script"]->parentWidget()->setVisible(chinese);
    if(modelLanguageFilter&&(!modelLanguageFilter->count()||modelLanguageFilter->property("available").toStringList()!=availableLanguages)){
        QSignalBlocker filterGuard(modelLanguageFilter);
        const auto previous=modelLanguageFilter->currentData();
        modelLanguageFilter->clear();
        modelLanguageFilter->addItem(t("全部语言","All languages"),"");
        for(const auto &code:availableLanguages)modelLanguageFilter->addItem(languageName(code),code);
        modelLanguageFilter->setCurrentIndex(qMax(0,modelLanguageFilter->findData(previous)));
        modelLanguageFilter->setToolTip(modelLanguageFilter->currentText());
        modelLanguageFilter->setProperty("available",availableLanguages);
    }
}
