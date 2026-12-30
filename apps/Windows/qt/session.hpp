#pragma once
// 当前解锁代次独占两个业务视图。后台任务仅使用捕获的快照，完成时须回到原代次才能发布结果。
#include <QFutureWatcher>
#include <QThreadPool>
#include <QObject>
#include <QVariantMap>
#include <QWindow>
#include "vault.hpp"
#include "site_icons.hpp"
#include "dav_credentials.hpp"
#include "windows_hello.hpp"
#include "browser_setup.hpp"
#include "browser_bridge.hpp"
#include "browser_extension_picker.hpp"
#include "webdav_sync.hpp"

class Session final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool opened READ opened NOTIFY changed)
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool hello READ hello NOTIFY changed)
    Q_PROPERTY(QString location READ location NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
  public:
    Q_PROPERTY(SiteIcons *siteIcons READ siteIcons CONSTANT)
    Q_PROPERTY(WebDavSync *webDavSync READ webDavSync CONSTANT)
    // 本地双向同步与首页直连分别持有凭据和探测结果。
    WebDavSync *webDavSync() { return &webDavSync_; }
    // 站点图标共享当前会话的内存缓存。
    SiteIcons *siteIcons() { return &icons_; }
    explicit Session(pb::Path profile);
    ~Session();
    bool opened() const { return bool(books_); }
    bool pending() const { return pending_.has_value(); }
    bool busy() const { return busy_; }
    bool hello() const { return hello_; }
    QString location() const { return location_; }
    // 文件选择框只在用户请求时定位本地目录。
    Q_INVOKABLE QString vaultPickerDirectory(const QString &selectedFile) const;
    QString error() const { return error_; }
    // 把浏览器消息接收窗与 Qt 顶层窗绑定，注册只在当前客户端生命周期内有效。
    void attach(QWindow *owner, HWND receiver);
    void receiveBrowser();
    Q_INVOKABLE void clearError();
    // 锁定会话会撤销自动填充授权、销毁编辑器并丢弃此前后台任务的界面回调。
    Q_INVOKABLE void lock();
    // 新建只接受新文件；解锁可使用主密码或现有恢复密钥。
    Q_INVOKABLE void openLocal(const QString &file, const QString &pass, bool create);
    // 服务器认证成功后按清单区分新建与解锁，探测本身不写入目录。
    Q_INVOKABLE void inspect(const QString &address, const QString &user, const QString &pass);
    // 使用已探测目录和内存中的服务器凭据，另行验证保险库密钥。
    Q_INVOKABLE void openRemote(const QString &secret, bool create);
    Q_INVOKABLE void leaveConnection();
    // 只在最近一次成功连接的同一地址使用旧版已获授权保存的 Windows 凭据。
    Q_INVOKABLE bool resumeRemote();
    // 空输入仅检查系统能力。启用须复验当前本地库的主密码，并在系统窗口完成验证。
    Q_INVOKABLE void setupWindowsHello(const QString &password);
    // 关闭弹窗或离开当前库即撤销未完成的请求，已启用的解锁材料须显式关闭。
    Q_INVOKABLE void cancelHelloSetup();
    // 只撤销当前已打开的本地库，不影响其他同名库或本机其他账号。
    Q_INVOKABLE void disableWindowsHello();
    // 解锁页切换文件时重新查询授权，不能把未解锁的选择写入最近记录。
    Q_INVOKABLE void selectHelloFile(const QString &file);
    // 使用所选库独立的 Windows Hello 密钥，每次解锁都须系统验证。
    Q_INVOKABLE void unlockWithWindowsHello();
    Q_INVOKABLE void recovery(const QString &password);
    // 完整备份和恢复到新文件共用加密快照，恢复后切换到新库。
    Q_INVOKABLE void backup(const QString &file, const QString &password, bool restore);
    // 列表与搜索返回条目摘要，明文密码限于选定条目的详情。
    Q_INVOKABLE QVariantList entries(bool bookmarks, bool trash, const QString &folder, const QString &query);
    // 目录游标仅限当前目录与存储代次，排序键以字符串往返 QML，避免整数精度损失。
    Q_INVOKABLE QVariantMap directory(const QString &folder, const QVariantMap &cursor);
    Q_INVOKABLE QVariantList folders();
    Q_INVOKABLE QVariantMap detail(bool bookmarks, const QString &id);
    // 带原始修订号保存草稿；回执丢失时再次保存仅核对同一次提交。
    Q_INVOKABLE bool save(const QVariantMap &draft);
    Q_INVOKABLE void discardDraft();
    Q_INVOKABLE void itemAction(bool bookmarks, const QString &id, const QString &action);
    // 按松开鼠标时的目标提交一次移动，列表刷新只通知发起操作的解锁会话。
    Q_INVOKABLE void placeBookmark(QString item, QString oldParent, QString folder, QString anchor, bool after);
    // Windows 界面仅管理密码库条目的附件，路径由文件选择器提供。
    // 空草稿直接提交附件操作，有草稿则将字段及附件一起保存；过期界面不能写入另一条记录。
    Q_INVOKABLE void saveAttachments(QString id, QString revision, QVariantList changes, QVariantMap draft);
    // 下载必须对应用户选定文件名时看到的修订，失效时不触碰目标文件。
    Q_INVOKABLE void exportAttachment(QString id, QString revision, QString part, QString file);
    // 已保存的图片按库内身份读取，草稿路径只来自本次文件选择。请求号供卡片丢弃旧缩略图。
    Q_INVOKABLE uint requestAttachmentPreview(QString owner, QString revision, QString part, QString name, QString draftPath);
    // 仅处理用户在当前库选中的网址。锁定、取消及任务结束后清空进度。
    Q_INVOKABLE QVariantList bookmarkPages(bool byEntry = false);
    // 各协议按库分别保存在本机。获取模型也须先验证已存密钥与服务地址的绑定。
    Q_INVOKABLE QVariantMap aiProfile(QString provider);
    Q_INVOKABLE bool saveAIProfile(QVariantMap profile);
    // 模型候选只属于当前展开的菜单，不占用保险库的全局任务状态。关闭菜单即撤销请求。
    Q_INVOKABLE void fetchAIModels(QVariantMap profile);
    Q_INVOKABLE void cancelAIModels();
    // 只发送当前会话的近期消息和用户已选的阅读摘要，回答不触发库操作。
    Q_INVOKABLE void askAI(QString question, QVariantList history, QString reading, bool afterReading);
    // 仅复用当前库中已核验的摘要。用户选择重读时绕过缓存，分类移动仍须另行确认。
    Q_INVOKABLE void readBookmarksAI(QString scope, QString folder, QVariantMap revisions, bool refresh = false);
    Q_INVOKABLE void applyBookmarkMoves(QVariantList choices);
    Q_INVOKABLE void cancelAI();
    Q_INVOKABLE void exportBookmarks(const QString &folder, const QString &format, const QStringList &urls);
    Q_INVOKABLE void cancelExport();
    Q_PROPERTY(int exportProgress READ exportProgress NOTIFY changed)
    int exportProgress() const { return exportProgress_; }
    // 每次配对由用户为某一浏览器发起，向导取消和锁定应撤销未领取的邀请。
    Q_INVOKABLE void pairBrowser(int index);
    Q_INVOKABLE void guideAction(const QString &action);
    // 按宿主通道顺序返回名称、图标、状态和可操作性。能否配对与能否读取图标无关。
    Q_INVOKABLE QVariantList browserStates() const;
  Q_SIGNALS:
    void changed();
    void contentsChanged();
    // 带附件的草稿提交成功后，详情才退出编辑；文件读取或版本冲突时保留输入。
    void loginDraftSaved(QString id);
    void attachmentPreviewReady(uint request, QString image, bool thumbnail);
    void locked();
    // 仅发给本次设置弹窗。空错误表示预检可用或已启用，以 hello 属性区分。
    void helloSetupFinished(QString error, bool showSettings);
    void connected(bool exists, QString address);
    void libraryOpened();
    void browserChanged();
    void guideStep(int index, QString step, QString path);
    void notice(QString text);
    // 仅在发起任务的解锁会话发布逐页结果，目录为空表示本次只检测网址。
    void webTaskFinished(QVariantList results, QString directory, bool cancelled);
    // 仅最新一次查询会回传。失败只在下拉列表提示，不覆盖聊天的错误消息。
    void aiModelsLoaded(QStringList models, QString error);
    void aiAnswered(QString answer);
    // organize 只选择分类答复样式，仍需用户在本地确认范围后才能读取。
    void aiBookmarksRequested(QStringList keywords, bool organize);
    void aiReportReady(QVariantMap report);
    // 写入成功后才返回本次实际确认的选择，供对话显示手动改动及部分应用结果。
    void aiMovesApplied(QVariantList choices);

  private:
    using Done = std::function<void()>;
    void run(std::function<Done()> task);
    void openStore(const std::shared_ptr<pb::RevisionStore> &store, const QString &location, bool created);
    void showRecovery();
    void fail(const QString &error);
    std::shared_ptr<pb::Vault> view(bool bookmarks) const;
    SiteIcons icons_;
    WebDavSync webDavSync_;
    pb::Path profile_;
    QWindow *owner_{};
    std::shared_ptr<pb::Vault> books_, logins_;
    bool hello_{};
    QString helloFile_;
    std::shared_ptr<std::atomic_bool> helloRequest_;
    std::shared_ptr<pb::DavCredentials> access_;
    QString location_, address_, error_;
    bool busy_{}, prompting_{};
    unsigned generation_{}, taskGeneration_{};
    int exportProgress_ = -1;
    std::atomic_bool cancelled_{};
    QFutureWatcher<Done> watcher_;
    QThreadPool previewPool_;
    QThreadPool modelListPool_;
    std::shared_ptr<std::atomic_bool> modelListRequest_;
    uint previewRequest_{};
    std::unique_ptr<pb::BrowserBridge> bridge_;
    std::unique_ptr<pb::BrowserSetup> setup_;
    int guideIndex_ = -1;
    pb::BrowserInstallation install_;
    std::unique_ptr<pb::install_guide::ExtensionPicker> picker_;
    std::set<std::pair<std::string, std::string>> grants_;
    std::optional<pb::UnconfirmedCommit> pending_;
};
