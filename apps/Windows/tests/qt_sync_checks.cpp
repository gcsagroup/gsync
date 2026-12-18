// 真实本地文件、Qt 工作区和回环服务共同验收。只在测试进程的临时目录中创建合成登录条目。
#include <winsock2.h>
#include "qt_dialog_checks.hpp"
#include "qt_ui_checks.hpp"
#include "session.hpp"
#include "service.hpp"
#include "sql_vault.hpp"
#include "remote_vault.hpp"
#include <QDir>
#include <QUrl>

namespace qtCheck {
namespace {
// 第二个本地文件使用不同的文件密码。它必须独立授权，并通过同一远端库与首个文件交换变更。
void checkSecondFile(const QString &url, const QString &folder, const std::shared_ptr<pb::SqlVault> &local,
                     const std::string &id, WebDavSync &first) {
    const auto file = folder + "/second.gsync";
    const pb::Path profile(folder.toStdWString());
    pb::SqlVault::backup(*local, file.toStdWString(), "second-password", false);
    auto copy = pb::SqlVault::open(file.toStdWString(), "second-password");
    auto logins = pb::Vault::view(copy, profile, false);
    WebDavSync second;
    second.attach(profile, logins, file);
    require(!second.linked(), "copy inherited upload permission");
    QSignalSpy inspected(&second, &WebDavSync::inspected);
    second.inspect(url, "test-user", "test-server");
    waitFor([&] { return !second.busy(); }, "second file probe timed out");
    require(inspected.size() == 1 && inspected.first().first().toBool(), "matching remote not recognized");
    second.confirm("wrong-master");
    waitFor([&] { return !second.busy(); }, "remote unlock timed out");
    require(!second.linked() && !second.error().isEmpty(), "wrong remote master granted sync");
    second.confirm("created-only");
    waitFor([&] { return !second.busy(); }, "second file link timed out");
    require(second.linked() && second.error().isEmpty(), qPrintable(second.error()));
    const pb::Bytes data(270000, 0x45);
    logins->attach(id, "", "sample.bin", data);
    second.synchronize();
    waitFor([&] { return !second.busy(); }, "second file upload timed out");
    require(second.error().isEmpty(), qPrintable(second.error()));
    first.synchronize();
    waitFor([&] { return !first.busy(); }, "first file download timed out");
    auto original = pb::Vault::view(local, profile, false);
    const auto part = logins->attachments(id).back().at("id").get<std::string>();
    require(original->attachment(id,part)==data, "multi-block attachment lost between files");
    original->remove(id);
    first.synchronize();
    waitFor([&] { return !first.busy(); }, "first file deletion timed out");
    second.synchronize();
    waitFor([&] { return !second.busy(); }, "second file deletion timed out");
    require(logins->entries(true).size()==1, "local deletion was not shared");
    logins->recover(id);
    second.synchronize();
    waitFor([&] { return !second.busy(); }, "second file recovery timed out");
    first.synchronize();
    waitFor([&] { return !first.busy(); }, "first file recovery timed out");
    require(original->entries(false).size()==1 && original->attachment(id,part)==data, "restore lost attached data");
    second.unlink();
    require(first.linked() && !second.linked(), "unlinked a different file");
}
}

void exerciseLocalSync(QQuickWindow *window, Session &vault, DavService &server, const QString &folder,
                       const QString &previews) {
    auto sync = vault.webDavSync();
    const auto file = folder + "/created.gsync";
    auto open = [&] {
        vault.openLocal(file, "created-only", false);
        waitFor([&] { return vault.opened() && !vault.busy() && !sync->busy(); }, "sync fixture unlock failed");
        click(window, "nav2");
        visibleItem(window, "syncLocation");
    };
    auto shot = [&](const QString &name) {
        QTest::qWait(200);
        if (!previews.isEmpty())
            require(window->grabWindow().save(previews + "/" + name + ".png"), "sync screenshot failed");
    };
    open();
    require(vault.save({{"kind","login"},{"title","Mail"},{"username","demo"},{"password","test-only"}}),
            "local sync fixture not saved");
    const auto id = vault.entries(false,false,"","").first().toMap()["id"].toString();
    const auto different = server.routes().last().toMap()["url"].toString();
    require(server.directory("sync-test", true), "sync target not added");
    const auto url = server.routes().last().toMap()["url"].toString();
    const auto destination = QDir(server.root()).filePath("sync-test");
    // 启用地址时服务端已持有目录锁，只读探测不能在此基线上增加清单或数据对象。
    const auto files = [&] { return QDir(destination).entryList(QDir::Files | QDir::Hidden); };
    const auto baseline = files();
    require(!baseline.contains("manifest.pbv"), "test directory is not empty");
    const auto untouched = [&] { return files()==baseline; };
    const auto field = [&](const char *name, const QString &text) { visibleItem(window, name)->setProperty("text", text); };
    const auto submit = [&] {
        click(window,"submitLocalSync");
        // 本地校验未通过时不会进入等待。网络操作期间沿用首页的紧凑尺寸和按钮中线。
        if (sync->busy()) {
            auto *button = visibleItem(window, "submitLocalSync");
            auto *spinner = item(button, "syncSpinner");
            require(spinner && spinner->size() == QSizeF(18, 18)
                    && (spinner->mapToItem(button, spinner->boundingRect().center()) - button->boundingRect().center()).manhattanLength() < 1,
                    "sync spinner oversized or misplaced");
        }
        waitFor([&] { return !sync->busy(); }, "local sync operation timed out");
    };
    const auto close = [&] {
        click(window,"dialogClose");
        waitFor([&] { return !item(window->contentItem(),"submitLocalSync"); }, "local connect dialog did not close");
    };
    const auto configure = [&](const QString &target) {
        click(window,"connectWebDav");
        checkFormRow(window, {"syncUser","syncServerPassword"});
        require(visibleItem(window,"submitLocalSync")->property("text") == QStringLiteral("连接") &&
                visibleItem(window,"syncServerPassword")->property("text").toString().isEmpty() &&
                !item(window->contentItem(),"davUrl") && window->property("route") == "workspace",
                "local connect reused home or retained a password");
        field("syncUrl",target);
        field("syncUser","test-user");
        field("syncServerPassword","test-server");
        QTest::qWait(190);
    };

    // 表单以服务器地址引导用户，空地址在本地提示，不进入网络探测。
    configure({});
    submit();
    require(visibleItem(window,"syncWarning")->property("text") == QStringLiteral("请输入服务器地址")
            && !sync->linked() && untouched(), "empty server address did not stay on the connection form");
    close();
    // 只读探测和取消不能建库。连接其他库时在请求其主密码前即应拦截。
    configure(different);
    submit();
    require(!sync->linked() && !item(window->contentItem(),"syncMaster") &&
            sync->error().contains(QStringLiteral("其他保险库")), "unrelated vault accepted");
    close();
    // 确认之前，其他设备可能抢先建库。再次核验目标，不能替换其清单。
    require(server.directory("race", true), "race route failed");
    const auto race = server.routes().last().toMap()["url"].toString();
    configure(race);
    submit();
    field("syncMaster","created-only");
    auto other = pb::vaultWebDAV(race.toStdWString(),L"test-user",L"test-server");
    auto otherStore = pb::openRemoteVault(other,"other-only",true);
    const auto manifest = other->fetch("manifest.pbv").data;
    submit();
    require(!sync->linked() && !sync->error().isEmpty() && other->fetch("manifest.pbv").data==manifest,
            "competing initialization replaced a manifest");
    close();
    require(server.directory("race", false), "race route cleanup failed");
    configure(url);
    shot("sync-local");
    field("syncServerPassword","wrong");
    submit();
    require(!sync->error().isEmpty() && !item(window->contentItem(),"syncMaster"), "invalid login treated as empty");
    field("syncServerPassword","test-server");
    submit();
    // 服务器探测通过后才能进入确认步骤，提交按钮和目标必须同时切换。
    require(visibleItem(window,"syncTarget")->property("text")==url &&
            visibleItem(window,"submitLocalSync")->property("text")==QStringLiteral("确认"),
            "sync confirmation missing target or action");
    require(untouched(), "probe wrote a remote object");
    shot("sync-confirm");
    close();
    require(!sync->linked() && sync->address().isEmpty() && untouched(), "cancelling published data");

    configure(url);
    submit();
    field("syncMaster","wrong");
    submit();
    require(!sync->error().isEmpty() && untouched(), "wrong master initialized remote data");
    field("syncMaster","created-only");
    submit();
    require(sync->linked() && sync->error().isEmpty() && vault.location()==file && vault.opened(),
            qPrintable(QString("local sync did not keep local session: %1").arg(sync->error())));
    visibleItem(window,"localSyncStatus");
    shot("sync-linked");
    const pb::Path profile(folder.toStdWString());
    auto peer = pb::openRemoteVault(pb::vaultWebDAV(url.toStdWString(),L"test-user",L"test-server"),"created-only",false);
    auto remote = pb::Vault::view(peer,profile,false);
    auto local = pb::SqlVault::open(file.toStdWString(),"created-only");
    auto login = pb::Vault::view(local,profile,false);
    require(remote->detail(id.toStdString()).password=="test-only" && peer->identity()==local->identity(),
            "first upload lost login or created unrelated vault");

    // 本地编辑触发自动上传；另一个直连客户端修改密码、附件、收藏后无需点击即可拉回。
    auto draft = vault.detail(false,id);
    draft["username"]="new-local";
    require(vault.save(draft), "local update failed");
    waitFor([&] { return !sync->busy() && remote->detail(id.toStdString()).username=="new-local"; },
            "local edit was not automatically uploaded");
    auto row = remote->detail(id.toStdString());
    row.password="new-remote";
    remote->save(row);
    const pb::Bytes bytes{'o','k'};
    remote->attach(row.id, "", "test.txt", bytes);
    pb::Entry bookmark;
    bookmark.kind="bookmark";
    bookmark.title="Remote bookmark";
    bookmark.url="https://example.test";
    const auto bookmarkId=pb::Vault::view(peer,profile,true)->save(bookmark);
    require(QTest::qWaitFor([&] { return !sync->busy() && login->detail(row.id).password=="new-remote"; }, 32000),
            "idle polling did not import a direct WebDAV edit");
    auto now = [&] {
        click(window,"synchronizeNow");
        waitFor([&] { return !sync->busy(); }, "manual sync timed out");
        require(sync->error().isEmpty(), qPrintable(sync->error()));
    };
    require(login->detail(row.id).password=="new-remote" && local->revision(true,bookmarkId).at("item").at("title")==bookmark.title,
            "remote changes were not imported");
    auto part = login->attachments(row.id).at(0).at("id").get<std::string>();
    require(login->attachment(row.id,part)==bytes, "remote attachment lost");

    // 同一条目离线分叉要保留两条修订，重复同步既不产生重复历史也不推进清单。
    auto localEdit = login->detail(row.id), otherEdit = remote->detail(row.id);
    localEdit.notes="local change";
    otherEdit.notes="remote change";
    login->save(localEdit);
    remote->save(otherEdit);
    const auto count = local->itemHistory(row.id).size();
    now();
    require(local->itemHistory(row.id).size()==count+1 && login->detail(row.id).revision==remote->detail(row.id).revision,
            "concurrent edit lost a branch");
    const auto generation = peer->generation();
    now();
    require(peer->generation()==generation && local->itemHistory(row.id).size()==count+1, "unchanged sync rewrote revisions");
    checkSecondFile(url, folder, local, row.id, *sync);

    // 停止真实回环服务，断网期间允许编辑。重新监听同一目录后只靠重试计时器补传。
    server.stop();
    waitFor([&] { return !server.running(); }, "test service did not go offline");
    draft = vault.detail(false,id);
    draft["username"]="saved-offline";
    require(vault.save(draft), "offline edit refused");
    waitFor([&] { return !sync->busy() && !sync->error().isEmpty(); }, "offline state not reported");
    require(sync->linked() && login->detail(row.id).username=="saved-offline", "local data lost while offline");
    server.start(false,"127.0.0.1",QUrl(url).port(),"test-user","test-server");
    require(server.running(), qPrintable(server.error()));
    require(QTest::qWaitFor([&] { return !sync->busy() && sync->error().isEmpty(); }, 42000),
            "network recovery did not trigger automatic retry");
    require(remote->detail(row.id).username=="saved-offline", "offline edit was not retried");

    // 锁定时暂停。重新解锁由绑定自动拉取，断开后再次打开则保持独立，不删除任一端数据。
    vault.lock();
    require(!sync->linked() && sync->address().isEmpty(), "lock retained active sync");
    remote->remove(row.id);
    open();
    require(sync->linked() && sync->address()==url && vault.location()==file && login->entries(true).size()==1,
            "unlock did not resume or pull deletion");
    click(window,"disconnectWebDav");
    QTest::qWait(200);
    require(visibleItem(window,"confirmUnlink")->property("text")==QStringLiteral("确认"),
            "unlink did not use the standard confirmation action");
    click(window,"confirmUnlink");
    waitFor([&] { return !sync->linked(); }, "unlink failed");
    vault.lock();
    open();
    require(!sync->linked() && login->entries(true).size()==1 && remote->entries(true).size()==1,
            "unlink deleted data or left auto sync active");
    vault.lock();
    require(server.directory("sync-test",false), "could not remove temporary sync route");
}
}
