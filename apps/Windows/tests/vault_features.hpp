#pragma once
// 对两个正式后端运行同一验收：跨页同序项、站点迁移、局部替换、历史附件与备份恢复。
#include "vault.hpp"
#include "sql_vault.hpp"
#include "attachment_blocks.hpp"
namespace pb::featureTest {
inline void expect(bool valid,const char* message){if(!valid) throw Fault(message);}
inline std::string fixture(unsigned first,unsigned n) {
    char out[37];
    std::snprintf(out,sizeof(out),"%02x000000-0000-4000-8000-%012x",first,n);
    return out;
}
inline size_t history(const RevisionStore& store) {
    size_t count=0; store.visitHistory([&](bool,bool,const Json&){++count;}); return count;
}
inline void verify(std::shared_ptr<RevisionStore> store,const Path& profile,const Path& backup) {
    auto books=Vault::view(store,profile,true),accounts=Vault::view(store,profile,false);
    Entry folder; folder.kind="folder"; folder.title="Paged folder";
    auto parent=books->save(folder);
    // 同一测试覆盖本地文件和 WebDAV。待补读只保存原因，完整摘要可按预览修订移动。
    Entry article;
    article.kind = "bookmark"; article.title = "合成观测报告"; article.url = "https://example.test/article";
    const auto articleID = books->save(article);
    std::vector<Entry> selected;
    books->bookmarkURLs(&selected);
    const auto read = std::find_if(selected.begin(), selected.end(), [&](const auto& row) { return row.id == articleID; });
    expect(read != selected.end() && read->urls == std::vector{article.url} && !read->revision.empty(),
           "整理列表缺少网址或修订。");
    std::vector<AIChange> changes{{articleID, read->revision, {{"status", "pending"}, {"urls", read->urls}, {"reason", "正文不完整"}}}};
    books->applyAI(changes);
    auto fresh = Vault::view(store, profile, true);
    auto detail = fresh->detail(articleID);
    expect(detail.analysis.at("status") == "pending" && detail.parent != parent, "待补读无法从统一库回读。");
    changes.front().move = true;
    changes.front().folderID = parent;
    changes.front().folderRevision = fresh->detail(parent).revision;
    bool pendingBlocked = false;
    try { books->applyAI(changes); } catch (const Fault&) { pendingBlocked = true; }
    expect(pendingBlocked && fresh->detail(articleID).revision == detail.revision, "待补读的收藏被移动。");
    changes.front().analysis = {{"status", "complete"}, {"urls", read->urls}, {"evidenceVersion", 2},
        {"summary", "测量时水温比上午低。"}, {"summaryQuotes", {"下午的水温低于上午。"}}, {"points", Json::array()}, {"pointQuotes", Json::array()}};
    books->applyAI(changes);
    detail = fresh->detail(articleID);
    expect(detail.parent == parent && detail.analysis == changes.front().analysis, "确认后的目录或原文依据丢失。");
    books->remove(articleID);
    auto seed=store->revision(true,parent); std::vector<Json> rows;
    for(unsigned i=0;i<103;i++) {
        auto row=seed; row["id"]=fixture(i%251,i+1); auto& item=row.at("item");
        item["id"]=fixture(i%251,1000+i); item["kind"]="bookmark"; item["title"]="paged";
        item["order"]=i/3; item["parentID"]=parent; rows.push_back(std::move(row));
    }
    store->commit(true,store->generation(),rows);
    std::set<std::string> ids; PageAfter after;
    for(;;) {
        auto page=store->directory(parent,after,17);
        for(const auto& row:page) {
            expect(std::tie(after.order,after.id)<std::tie(row.order,row.id) && ids.insert(row.id).second,"目录排序错误或重复。");
            after={row.order,row.id};
        }
        if(page.size()<17) break;
    }
    expect(ids.size()==103,"目录跨页缺项。");
    Entry account; account.kind="login"; account.title="attachment sample"; account.url="https://initial.example.test/";
    auto id=accounts->save(account);
    expect(store->site("https://initial.example.test").size()==1,"站点查询遗漏账号。");
    auto edit=accounts->detail(id); edit.url="https://moved.example.test:8443/login"; accounts->save(edit);
    expect(store->site("https://initial.example.test").empty() && store->site("https://moved.example.test").empty() &&
           store->site("https://moved.example.test:8443").size()==1,"移动网址后站点范围错误。");
    Bytes original(2*attachmentBlocks::width+13,0x51);
    std::fill(original.begin()+attachmentBlocks::width,original.end(),0x64);
    accounts->attach(id,"","three-blocks.bin",original);
    auto before=accounts->attachments(id).at(0);
    const auto openedVersion=accounts->detail(id).revision;
    auto attachment=before.at("id").get<std::string>();
    auto changed=original; changed[attachmentBlocks::width+5]^=7;
    accounts->attach(id,attachment,"three-blocks.bin",changed);
    auto parts=accounts->attachments(id).at(0).at("chunks");
    for(int i=0;i<3;i++) expect((parts.at(i).at("ref")==before.at("chunks").at(i).at("ref"))==(i!=1),"替换附件错误重写了块。");
    expect(accounts->attachment(id,attachment)==changed,"分块回读与原件不符。");
    // 同一 ID 的替换不应被旧缩略图或下载请求读取。
    bool staleRejected=false;
    try { (void)accounts->attachment(id,attachment,openedVersion); } catch(const Fault&) { staleRejected=true; }
    expect(staleRejected,"旧附件请求读到了新版本。");
    accounts->attach(id,"","empty.bin",{});
    accounts->remove(id);
    // 详情切入回收站后仍可显式下载。未指定版本的活动条目读取不能跨过删除。
    bool deletedRejected=false;
    try { (void)accounts->attachment(id,attachment); } catch(const Fault&) { deletedRejected=true; }
    expect(deletedRejected && accounts->attachment(id,attachment,accounts->detail(id).revision)==changed,
           "回收站附件读取未核对版本。");
    expect(store->site("https://moved.example.test:8443").empty(),"删除后站点索引未清理。");
    SqlVault::backup(*store,backup,"backup-test",false);
    auto restored=SqlVault::open(backup,"backup-test");
    expect(restored->identity()==store->identity() && history(*restored)==history(*store),"备份身份或历史数量不符。");
    expect(restored->revision(false,id).at("deleted")==true && attachmentBlocks::read(*restored,before)==original,"恢复后旧版本附件不符。");
    auto checked=Vault::view(restored,profile,false); checked->recover(id);
    expect(checked->attachment(id,attachment)==changed && restored->directory(parent,{},256).size()==103,"恢复后的内容不完整。");
    const auto saved=readFile(backup); bool refused=false;
    try { SqlVault::backup(*store,backup,"different",false); } catch(const Fault&){refused=true;}
    expect(refused && readFile(backup)==saved,"恢复目标冲突时改变了原文件。");
    accounts->recover(id);
    expect(store->site("https://moved.example.test:8443").size()==1,"恢复后站点索引缺失。");
}
}
