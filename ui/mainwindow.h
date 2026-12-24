#pragma once
#include <QMainWindow>
#include <QJsonArray>
#include <QVariant>
#include <QStringList>
#include <QHash>
#include <QIcon>
#include <functional>
class Store;
struct HistoryEntry;
class QMediaPlayer; class QTranslator;
class QLabel; class QListWidget; class QStackedWidget; class QPushButton; class QPlainTextEdit;
class QTableWidget; class QComboBox; class QLineEdit; class QProgressBar; class QVBoxLayout; class QHBoxLayout;
class QSystemTrayIcon; class QMenu; class QFrame; class QCheckBox; class QSpinBox;
class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(Store *store, QWidget *parent=nullptr);
    ~MainWindow() override;
    bool canHideToTray() const;
signals:
    void dictationRequested(bool postprocess);
    void fileTaskRequested(const QString &action,const QString &id);
    void cancelRequested();
    void filesRequested(const QStringList &files);
    void retranscribeRequested(qint64 id,const QString &path);
    void modelActionRequested(const QString &action,const QString &modelId);
    void settingsChanged();
    void aiModelsRequested();
    void quitRequested();
public slots:
    void setActivity(const QString &phase,const QString &detail,int progress=-1);
    void setResult(const QString &text);
    void setPreview(const QString &text);
    void setFileTask(const QString &id,const QString &displayName,const QString &state,int progress,const QString &detail);
    void setLevel(float value);
    void setModelCatalog(const QJsonArray &models);
    void setDevices(const QStringList &inputs,const QStringList &outputs={});
    void refreshHistory();
    void setAiModels(const QStringList &models);
    void setTypingTools(const QStringList &tools);
    void setComputeDevices(const QJsonArray &devices);
    void appendLog(const QString &line);
    void showError(const QString &message);
protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
private:
    QString t(const char *zh,const char *en) const;
    QVariant get(const QString &key,const QVariant &fallback={}) const;
    bool save(const QString &key,const QVariant &value);
    void buildShell();
    QWidget *page(int index);
    void navigate(int index);
    void updateNav();
    void applyTheme();
    static QComboBox *combo();
    QHBoxLayout *settingLine(QVBoxLayout *form);
    QVBoxLayout *formGroup(QVBoxLayout *page,const QString &title,const QString &hint={});
    void shortcutRow(QVBoxLayout *form,const QString &key,const QString &label);
    void commonSettings(QVBoxLayout *body);
    void refreshLanguages();
    void editLanguages();
    QString languageName(const QString &code) const;
    QString languageKeywords(const QString &code) const;
    QStringList availableLanguages;
    QPushButton *preferredButton=nullptr;
    QComboBox *modelLanguageFilter=nullptr;
    QLabel *modelSummary=nullptr;
    void buildTray();
    void updateOverlay();
    void chooseFiles();
    void copyText(const QString &text);
    void openFolder(const QString &path);
    QString dataPath(const QString &child={}) const;
    QString overlayStyle() const;
    QWidget *generalPage();
    QWidget *historyPage();
    QWidget *modelsPage();
    QWidget *advancedPage();
    QWidget *postPage();
    QWidget *debugPage();
    QWidget *aboutPage();
    void renderModels();
    void renderHistory();
    void loadHistory(bool reset);
    void refreshActions();
    void refreshDevices();
    void notice(const QString &s);
    QVBoxLayout *group(QVBoxLayout *page,const QString &title,const QString &hint={},QWidget **sectionWidget=nullptr);
    QVBoxLayout *pageBody(QWidget *&page);
    QComboBox *choice(QVBoxLayout *form,const QString &key,const QString &title,const QList<QPair<QString,QString>> &options,const QString &fallback);
    QCheckBox *toggle(QVBoxLayout *form,const QString &key,const QString &title,bool fallback);
    QSpinBox *number(QVBoxLayout *form,const QString &key,const QString &title,int minimum,int maximum,int fallback,const QString &suffix={});
    QLineEdit *entry(QVBoxLayout *form,const QString &key,const QString &title,const QString &placeholder={},bool secret=false,const QString &defaultValue={});
    void row(QVBoxLayout *form,const QString &title,QWidget *editor);
    void setLanguage(const QString &value);
    void applyPreferences();
    bool isBusy() const;
    Store *db;
    QString language,phase="idle",detail,lastResult;
    int progress=-1,current=0,historyCount=0;
    bool dark=false,changingTheme=false,english=false,traditionalTaiwan=false,appClosing=false;
    QTranslator *qtLocale=nullptr;
    QStringList inputs,outputs; QMediaPlayer *historyPlayer=nullptr; QString playingPath;
    void playRecording(const QString &path); void stopPlayback();
    QJsonArray catalog;
    QTableWidget *taskTable=nullptr; QPushButton *taskCancel=nullptr,*taskRetry=nullptr; QHash<QString,int> taskRows;
    void updateTaskActions();
    QListWidget *navigation=nullptr;
    QStackedWidget *pages=nullptr;
    QLabel *banner=nullptr,*sideStatus=nullptr;
    QHash<int,QWidget*> screens;
    QLabel *activity=nullptr,*cardHint=nullptr,*counter=nullptr,*overlayLabel=nullptr;
    QPushButton *modelBadge=nullptr;
    QWidget *resultGroup=nullptr;
    QFrame *overlay=nullptr;
    QProgressBar *meter=nullptr,*workProgress=nullptr;
    QPushButton *dictate=nullptr,*postDictate=nullptr,*stop=nullptr,*copy=nullptr;
    QPlainTextEdit *result=nullptr,*historyBody=nullptr,*log=nullptr;
    QComboBox *historyView=nullptr; QLabel *historyMetadata=nullptr; QPushButton *historyPrompt=nullptr; QWidget *historyDetailTools=nullptr;
    QString historyRaw,historyProcessed,historyFinal,historyPromptText;
    void updateHistoryDetail(qint64 id);
    QTableWidget *historyTable=nullptr,*modelTable=nullptr;
    QComboBox *historyFilter=nullptr,*modelFilter=nullptr,*inputBox=nullptr,*outputBox=nullptr;
    QLineEdit *modelSearch=nullptr;
    QComboBox *aiBox=nullptr,*computeBox=nullptr,*typingBox=nullptr; QStringList aiModels,typingTools; QJsonArray computeDevices;
    int historyVisible=0; QString overlayText;
    QHash<QString,QWidget*> settingsWidgets;
    QPushButton *more=nullptr,*star=nullptr,*play=nullptr,*retranscribe=nullptr,*removeHistory=nullptr,*copyHistory=nullptr;
    QSystemTrayIcon *tray=nullptr; QMenu *trayMenu=nullptr;
    QStringList logBuffer;
    std::function<void()> syncModelActions;
};
QIcon voxIcon(const QString &name,const QColor &color);
