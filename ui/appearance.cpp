#include "mainwindow.h"
#include <QtWidgets>
#include <cmath>

QIcon voxIcon(const QString &name,const QColor &ink){
    QIcon icon;
    for(int size: {16,20,24,32,48,64}){
        QPixmap pic(size,size); pic.fill(Qt::transparent);
        QPainter p(&pic); p.setRenderHint(QPainter::Antialiasing);
        p.scale(size/24.0,size/24.0);
        p.setPen(QPen(ink,1.7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin)); p.setBrush(Qt::NoBrush);
        auto line=[&](int x,int y,int x2,int y2){p.drawLine(x,y,x2,y2);};
        if(name=="brand"||name=="voice") {
            if(name=="brand"){
                p.setPen(Qt::NoPen);p.setBrush(QColor("#FAB5D3"));
                p.drawRoundedRect(QRectF(0,0,24,24),7,7);
                p.setPen(QPen(ink,1.8,Qt::SolidLine,Qt::RoundCap));
            }
            for(int i=0;i<5;i++){int h=(i==2?15:(i%2?9:5));p.drawLine(QPointF(4+i*4,12-h*.5),QPointF(4+i*4,12+h*.5));}}
        else if(name=="mic"){p.drawRoundedRect(QRectF(9,2,6,13),3,3);p.drawArc(QRectF(5,4,14,15),180*16,180*16);line(12,19,12,22);line(9,22,15,22);}
        else if(name=="dot"){p.setBrush(ink);p.drawEllipse(QRectF(4,4,16,16));}
        else if(name=="reset"){p.drawArc(QRectF(4,4,16,16),35*16,290*16);line(19,3,19,8);line(19,8,14,8);}
        else if(name=="history"){p.drawEllipse(QRectF(3.5,3.5,17,17));line(12,7,12,12);line(12,12,16,14);}
        else if(name=="models"){p.drawRoundedRect(QRectF(5,5,14,14),3,3);p.drawRect(QRectF(9,9,6,6));for(int i:{9,15}){line(i,2,i,5);line(i,19,i,22);line(2,i,5,i);line(19,i,22,i);}}
        else if(name=="sliders"){for(int i:{5,12,19}){int y=i==12?15:9;line(i,3,i,y-2);line(i,y+2,i,21);p.drawEllipse(QPointF(i,y),2,2);}}
        else if(name=="spark"){QPolygonF s; s<<QPointF(11,3)<<QPointF(13.5,9.5)<<QPointF(20,12)<<QPointF(13.5,14.5)<<QPointF(11,21)<<QPointF(8.5,14.5)<<QPointF(2,12)<<QPointF(8.5,9.5);p.drawPolygon(s);line(20,2,20,6);line(18,4,22,4);}
        else if(name=="debug"){p.drawRoundedRect(QRectF(3,5,18,14),2,2); line(6,9,9,12);line(9,12,6,15);line(12,15,16,15);}
        else if(name=="about"){p.drawEllipse(QRectF(3,3,18,18));line(12,11,12,17);p.drawPoint(12,7);}
        else if(name=="folder"){QPolygonF f; f<<QPointF(2.5,6)<<QPointF(9,6)<<QPointF(11,8)<<QPointF(21,8)<<QPointF(21,18.5)<<QPointF(2.5,18.5);p.drawPolygon(f);}
        else if(name=="copy"){p.drawRoundedRect(QRectF(8,8,12,13),2,2);line(4,15,4,4);line(4,4,15,4);}
        else if(name=="stop"){p.setBrush(ink);p.drawRoundedRect(QRectF(6,6,12,12),2,2);}
        else{line(5,12,18,12);line(14,7,19,12);line(14,17,19,12);}
        p.end();icon.addPixmap(pic);
    }
    return icon;
}
namespace {
// Keep the platform popup and native keyboard behaviour. Draw the chevron
// ourselves so it stays legible on both themes without a QtSvg dependency.
class ChoiceBox final : public QComboBox {
    void paintEvent(QPaintEvent *event) override {
        QComboBox::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(palette().color(QPalette::Text),1.35,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.translate(width()-15,height()/2.);
        p.drawPolyline(QPolygonF() << QPointF(-4,-2) << QPointF(0,2) << QPointF(4,-2));
    }
};

// QCheckBox retains the accessible name, checked state, focus and Space key.
// The full label is clickable and can wrap on smaller windows.
class Switch final : public QCheckBox {
public:
    explicit Switch(const QString &label):QCheckBox(label) {
        setCursor(Qt::PointingHandCursor);
        QSizePolicy policy(QSizePolicy::Expanding,QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }
    QSize sizeHint() const override {return {240,30};}
    QSize minimumSizeHint() const override {return {96,26};}
    int heightForWidth(int w) const override {
        return qMax(30,fontMetrics().boundingRect(0,0,qMax(w-56,40),200,Qt::TextWordWrap,text()).height()+4);
    }
protected:
    bool hitButton(const QPoint &pos) const override {return rect().contains(pos);}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor ink=palette().color(QPalette::WindowText);
        const bool dark=palette().color(QPalette::Active,QPalette::WindowText).lightness()>140;
        p.setPen(ink);
        p.drawText(rect().adjusted(0,0,-56,0),Qt::AlignVCenter|Qt::TextWordWrap,text());
        QRectF track(width()-42,(height()-22)/2.,40,22);
        if(!isEnabled())p.setOpacity(.52);
        if(hasFocus()){
            p.setPen(QPen(dark?QColor("#FAC4DB"):QColor("#B63970"),1.4));
            p.drawRoundedRect(track.adjusted(-2,-2,2,2),13,13);
        }
        p.setPen(Qt::NoPen);
        QColor base=isChecked()?QColor(dark?"#DF72A2":"#E6639B"):QColor(dark?"#55555D":"#DDDEE2");
        if(underMouse()&&isEnabled())base=base.darker(108);
        p.setBrush(base);
        p.drawRoundedRect(track,11,11);
        p.setPen(QPen(QColor(0,0,0,48),1));
        p.setBrush(Qt::white);
        p.drawEllipse(track.topLeft()+QPointF(isChecked()?29:11,11),8.8,8.8);
    }
};
}

QComboBox *MainWindow::combo(){
    auto *box=new ChoiceBox;
    box->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    return box;
}

void MainWindow::applyTheme(){
    if(changingTheme)return;
    const QString mode=get("theme","system").toString();
    const bool useDark=mode=="dark"||(mode=="system"&&QApplication::palette().color(QPalette::Window).lightness()<118);
    if(!styleSheet().isEmpty()&&dark==useDark)return;
    changingTheme=true;
    dark=useDark;
    const QString bg=dark?"#1D1D21":"#FAFAFB",card=dark?"#252529":"#FFFFFF",ink=dark?"#F2F1F4":"#25252B",
      muted=dark?"#B6B4BC":"#717178",edge=dark?"#414147":"#E0E0E4",accent=dark?"#F2A1C5":"#BE437A",
      control=dark?"#303036":"#F6F6F7",wash=dark?"#57384A":"#FDE9F2",focus=dark?"#EC92B8":"#C94882";
    QString css=R"CSS(
QMainWindow,#surface,QScrollArea,#scrollBody,QStackedWidget{background:%1;}
QWidget{color:%3;font-size:14px;selection-color:%3;selection-background-color:%8;}
QLabel{background:transparent;}
QTabWidget::pane{border:none;background:%1;}
QTabBar::tab{color:%4;border:0;border-bottom:2px solid %5;padding:7px 13px;margin-bottom:10px;}
QTabBar::tab:selected{color:%3;border-bottom:2px solid %6;}
QTabBar::tab:hover{background:%8;color:%3;}
QListWidget#preferredLanguageList{background:%2;border:1px solid %5;border-radius:6px;}
QListWidget#preferredLanguageList::item{padding:5px;}
QListWidget#preferredLanguageList::item:hover{background:%8;}
QFrame#rail{background:%1;border:0;border-right:1px solid %5;}
QFrame#brand{border:0;border-bottom:1px solid %5;}
QLabel#wordmark{font-size:22px;font-weight:700;letter-spacing:-1px;}
QListWidget#nav{border:none;background:transparent;outline:0;padding:0;}
QListWidget#nav::item{color:%3;padding:9px 8px;margin:1px 0;border-radius:7px;}
QListWidget#nav::item:hover{background:%8;}
QListWidget#nav::item:selected{color:#301C27;background:#FAB5D3;}
QListWidget#nav::item:selected:focus{border:1px solid #E58DB5;padding:8px 7px;}
QFrame#footer{background:%1;border:0;border-top:1px solid %5;}
QLabel#status,QLabel#version,QPushButton#activeModel{font-size:12px;color:%4;}
QLabel#muted,QLabel#modelSummary,QLabel#historyMetadata{color:%4;font-size:13px;}
QLabel#sectionTitle{font-size:12px;color:%4;}
QFrame#card{background:%2;border:1px solid %5;border-radius:8px;}
QFrame#settingLine{background:transparent;border:0;}
QFrame#settingLine[divider="true"]{border-top:1px solid %5;}
QLabel#stateTitle{font-size:14px;}
QLabel#notice{background:%8;color:%3;padding:7px 10px;border-radius:6px;}
QPushButton,QToolButton{background:%7;border:1px solid %5;border-radius:6px;padding:4px 11px;min-height:20px;}
QPushButton:hover,QToolButton:hover{border-color:%6;background:%8;}
QPushButton:pressed,QToolButton:pressed{background:%5;}
QPushButton#primary,QPushButton[class="primary"]{color:#301C27;background:#FAB5D3;border-color:#FAB5D3;padding:4px 15px;}
QPushButton#primary:hover,QPushButton[class="primary"]:hover{background:#F89EC4;border-color:#F89EC4;}
QPushButton#primary:pressed,QPushButton[class="primary"]:pressed{background:#F186B4;}
QPushButton#activeModel,QPushButton#reset,QToolButton#info{background:transparent;border:1px solid transparent;padding:2px 5px;}
QToolButton#info{padding:0;min-height:0;}
QPushButton#activeModel:hover,QPushButton#reset:hover,QToolButton#info:hover{background:%8;color:%3;}
QPushButton:disabled,QToolButton:disabled,QLabel:disabled,QCheckBox:disabled,QComboBox:disabled,QAbstractSpinBox:disabled,QLineEdit:disabled{color:%4;}
QPushButton:disabled,QPushButton#primary:disabled,QToolButton:disabled,QComboBox:disabled,QAbstractSpinBox:disabled{background:%1;border-color:%5;color:%4;}
QLineEdit,QAbstractSpinBox,QComboBox,QPlainTextEdit{background:%7;color:%3;border:1px solid %10;border-radius:5px;padding:4px 8px;min-height:20px;}
QLineEdit,QPlainTextEdit{background:%2;}
QComboBox{padding-right:4px;}
QComboBox::drop-down{border:none;width:26px;background:transparent;}
QComboBox::down-arrow{image:none;width:0;height:0;}
QComboBox QLineEdit{background:transparent;border:none;padding:0;min-height:0;}
QKeySequenceEdit QLineEdit{background:%7;}
QAbstractSpinBox::up-button,QAbstractSpinBox::down-button{width:26px;border:0;background:transparent;}
QAbstractSpinBox::up-button:hover,QAbstractSpinBox::down-button:hover{background:%8;}
QAbstractSpinBox::up-arrow,QAbstractSpinBox::down-arrow{image:none;width:0;height:0;}
QPlainTextEdit#latestText{background:transparent;border:none;padding:0;}
QPlainTextEdit#latestText:focus{border:1px solid %9;}
QComboBox QAbstractItemView,QMenu,QTableView{background:%2;color:%3;selection-background-color:%8;selection-color:%3;}
QMenu::item:selected{background:%8;color:%3;}
QTableView{border:1px solid %5;gridline-color:%5;outline:0;}
QTableView::item{padding:0 6px;border-bottom:1px solid %5;}
QTableView::item:selected{background:%8;color:%3;}
QTableView::item:hover:!selected{background:%7;}
QHeaderView::section{background:%7;color:%4;font-size:13px;border:0;border-bottom:1px solid %5;padding:7px;}
QProgressBar{border:none;border-radius:3px;background:%5;min-height:5px;max-height:5px;}
QProgressBar::chunk{background:%6;border-radius:3px;}
QScrollArea{border:none;}
QScrollBar:vertical{background:transparent;width:10px;border:0;margin:0;}
QScrollBar:horizontal{background:transparent;height:10px;border:0;margin:0;}
QScrollBar::handle{background:%10;border:2px solid %1;border-radius:5px;min-height:30px;min-width:30px;}
QScrollBar::handle:hover{background:%4;}
QScrollBar::add-line,QScrollBar::sub-line{width:0;height:0;border:0;background:transparent;}
QScrollBar::add-page,QScrollBar::sub-page{background:transparent;}
QPushButton:focus,QPushButton#primary:focus,QPushButton#activeModel:focus,QPushButton#reset:focus,QToolButton:focus,QComboBox:focus,QLineEdit:focus,QAbstractSpinBox:focus,QPlainTextEdit:focus,QTableView:focus{border:1px solid %9;}
QToolTip{color:%3;background:%2;border:1px solid %5;padding:4px;}
)CSS";
    css=css.arg(bg,card,ink,muted,edge,accent,control,wash,focus).arg(dark?"#5B5B64":"#C7C7CD");
    setStyleSheet(css);
    for(int i=0;i<navigation->count();++i){
        auto *item=navigation->item(i);
        const auto name=item->data(Qt::UserRole+1).toString();
        QIcon icon=voxIcon(name,QColor(ink));
        auto selected=voxIcon(name,QColor("#301C27"));
        for(const auto &size:selected.availableSizes())
            icon.addPixmap(selected.pixmap(size),QIcon::Selected);
        item->setIcon(icon);
    }
    for(auto *btn:findChildren<QAbstractButton*>()){
        auto glyph=btn->property("glyph").toString();
        if(!glyph.isEmpty())btn->setIcon(voxIcon(glyph,QColor(glyph=="about"?muted:ink)));
    }
    changingTheme=false;
}
void MainWindow::changeEvent(QEvent *ev){
    QMainWindow::changeEvent(ev);
    if(ev->type()==QEvent::ApplicationPaletteChange&&!changingTheme) applyTheme();
}

QVBoxLayout *MainWindow::pageBody(QWidget *&page){
    auto *scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setAlignment(Qt::AlignTop|Qt::AlignHCenter);
    auto *body=new QWidget;
    body->setObjectName("scrollBody");
    body->setMaximumWidth(880);
    auto *lay=new QVBoxLayout(body);
    lay->setContentsMargins(0,0,6,16);
    lay->setSpacing(16);
    lay->setAlignment(Qt::AlignTop);
    scroll->setWidget(body);
    page=scroll;
    return lay;
}
QVBoxLayout *MainWindow::group(QVBoxLayout *body,const QString &title,const QString &hint,QWidget **sectionWidget){
    auto *section=new QWidget;
    if(sectionWidget)*sectionWidget=section;
    auto *wrapper=new QVBoxLayout(section);
    wrapper->setContentsMargins(0,0,0,0);
    wrapper->setSpacing(5);
    auto *caption=new QHBoxLayout;
    caption->setContentsMargins(14,0,0,0);
    caption->setSpacing(4);
    auto *label=new QLabel(title);
    label->setObjectName("sectionTitle");
    label->setTextFormat(Qt::PlainText);
    caption->addWidget(label);
    if(!hint.isEmpty()){
        auto *help=new QToolButton;
        help->setObjectName("info");
        help->setProperty("glyph","about");
        help->setIcon(voxIcon("about",QColor(dark?"#B6B4BC":"#717178")));
        help->setIconSize(QSize(15,15));
        help->setFixedSize(20,20);
        help->setToolTip(hint);
        help->setAccessibleName(title);
        help->setAccessibleDescription(hint);
        connect(help,&QToolButton::clicked,help,[help]{
            QToolTip::showText(help->mapToGlobal(QPoint(0,help->height())),help->toolTip(),help);
        });
        caption->addWidget(help);
    }
    caption->addStretch();
    wrapper->addLayout(caption);
    auto *card=new QFrame;
    card->setObjectName("card");
    card->setAccessibleName(title);
    auto *lay=new QVBoxLayout(card);
    lay->setContentsMargins(14,10,14,10);
    lay->setSpacing(9);
    wrapper->addWidget(card);
    body->addWidget(section);
    return lay;
}
QVBoxLayout *MainWindow::formGroup(QVBoxLayout *body,const QString &title,const QString &hint){
    auto *form=group(body,title,hint);
    form->setProperty("settingRows",true);
    form->setContentsMargins(0,0,0,0);
    form->setSpacing(0);
    return form;
}
QHBoxLayout *MainWindow::settingLine(QVBoxLayout *form){
    auto *line=new QFrame;
    line->setObjectName("settingLine");
    const bool compact=form->property("settingRows").toBool();
    line->setProperty("divider",compact&&form->count()>0);
    auto *r=new QHBoxLayout(line);
    if(compact){
        line->setMinimumHeight(46);
        r->setContentsMargins(14,7,14,7);
    }else{
        r->setContentsMargins(0,0,0,0);
    }
    r->setSpacing(10);
    form->addWidget(line);
    return r;
}
void MainWindow::row(QVBoxLayout *form,const QString &title,QWidget *editor){
    auto *r=settingLine(form);
    auto *label=new QLabel(title);
    label->setWordWrap(true);
    label->setBuddy(editor);
    if(auto *box=qobject_cast<QComboBox*>(editor)){
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(6);
        connect(box,&QComboBox::currentTextChanged,box,[box](const QString &s){box->setToolTip(s);});
        box->setToolTip(box->currentText());
    }
    if(form->property("settingRows").toBool()){
        const int width=english?246:216;
        const bool wide=qobject_cast<QLineEdit*>(editor)||qobject_cast<QPlainTextEdit*>(editor);
        if(wide){
            r->addWidget(label,1);
            r->addWidget(editor,2);
        }else{
            editor->setFixedWidth(width);
            r->addWidget(label,1);
            r->addWidget(editor);
        }
    }else{
        r->addWidget(label,1);
        r->addWidget(editor,3);
    }
}
QCheckBox *MainWindow::toggle(QVBoxLayout *form,const QString &key,const QString &title,bool fallback){
    auto *box=new Switch(title);
    box->setObjectName(key);
    settingsWidgets.insert(key,box);
    box->setChecked(get(key,fallback).toBool());
    settingLine(form)->addWidget(box);
    connect(box,&QCheckBox::toggled,this,[this,key,box](bool val){
        if(!save(key,val)){QSignalBlocker guard(box);box->setChecked(!val);return;}
        applyPreferences();
    });
    return box;
}
