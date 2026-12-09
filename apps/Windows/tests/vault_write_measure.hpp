#pragma once
// 用正式 SQLCipher 和保存入口生成可重复的规模样本。进程 I/O 增量包括回滚日志与主文件写入。
#include "vault.hpp"
#include "sql_vault.hpp"
#include "attachment_blocks.hpp"
#include "bookmark_roots.hpp"
#include <windows.h>
#include <chrono>
#include <cstdio>
#include <iostream>

namespace pb::measure {
inline std::string fixtureId(unsigned kind, unsigned i) {
    char result[37]{};
    std::snprintf(result,sizeof(result),"%08x-0000-4000-8000-%012x",kind,i);
    return result;
}
inline IO_COUNTERS counters() {
    IO_COUNTERS io{};
    if (!GetProcessIoCounters(GetCurrentProcess(),&io)) throw Fault("无法读取进程 I/O 计数器");
    return io;
}
inline void run(const Path& directory, unsigned total) {
    auto file=directory / (std::to_string(total)+".pbsync");
    auto store=SqlVault::create(file,"measure-fixture");
    const std::string origin="https://measurement.example.test";
    auto passwords=Vault::view(store,directory,false);
    Entry synthetic{};
    synthetic.kind="login"; synthetic.title="large fixture"; synthetic.password="synthetic";
    auto seed=passwords->save(synthetic);
    // 样本包含独立 8 MiB 附件和保留其旧块的修订，以及排序值相同的书签。
    Bytes large(8*1024*1024);
    for(size_t i=0;i<large.size();++i) large[i]=static_cast<unsigned char>((i/attachmentBlocks::width)*7+i);
    passwords->attach(seed,"","fixture.bin",large);
    auto attachment=passwords->attachments(seed).at(0).at("id").get<std::string>();
    large[attachmentBlocks::width]^=1; passwords->attach(seed,attachment,"fixture.bin",large);
    auto revision=store->revision(false,seed);
    revision["parents"]=Json::array(); revision["item"]["attachments"]=Json::array();
    const unsigned bookCount=total/2;
    for(unsigned begin=0;begin<total;begin+=500) {
        std::vector<Json> batch;
        for(unsigned n=begin;n<std::min(begin+500,total);++n) {
            auto r=revision;
            r["id"]=fixtureId(1,n);
            auto& item=r.at("item");
            item["id"]=fixtureId(2,n); item["order"]=n+2;
            item["urls"]=Json::array({n==0 ? origin+"/" : "https://unrelated.example.test/"});
            batch.push_back(std::move(r));
        }
        const bool books=begin>=bookCount;
        if(books) for(auto& r:batch) {
            r["item"]["kind"]="bookmark"; r["item"]["parentID"]=bookmarkToolbar;
            r["item"]["fields"]=Json::object();
        }
        store->commit(books,store->generation(),batch);
    }
    // 先释放创建连接，再用普通用户的解锁、站点查询和编辑路径采样。准备样本不计入写入量。
    passwords.reset(); store.reset();
    using Clock=std::chrono::steady_clock;
    std::vector<double> openTimes, queryTimes, directoryTimes, saveTimes;
    std::vector<ULONGLONG> writes;
    auto millis=[](Clock::time_point start) {
        return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    };
    const auto size=std::filesystem::file_size(file);
    for(unsigned i=0;i<21;++i) {
        auto start=Clock::now();
        auto opened=SqlVault::open(file,"measure-fixture");
        auto view=Vault::view(opened,directory,false);
        openTimes.push_back(millis(start));
        start=Clock::now();
        auto matches=view->site(origin);
        queryTimes.push_back(millis(start));
        if(matches.size()!=1) throw Fault("站点索引返回了错误账号");
        start=Clock::now();
        auto page=opened->directory(bookmarkToolbar,{static_cast<int64_t>(bookCount+64),""},64);
        directoryTimes.push_back(millis(start));
        if(page.size()!=64) throw Fault("实际目录分页行数错误");
        auto edit=view->detail(matches.front().id);
        edit.title="edit "+std::to_string(i);
        auto before=counters();
        start=Clock::now();
        view->save(edit);
        saveTimes.push_back(millis(start));
        auto bytes=counters().WriteTransferCount-before.WriteTransferCount;
        if(bytes==0 || bytes>=size) throw Fault("单条编辑写入量不符合预期");
        writes.push_back(bytes);
    }
    auto stats=[](auto values) {
        std::sort(values.begin(),values.end());
        return Json::array({values[10],values[19]});
    };
    std::cout << Json{{"entries",total+3},{"samples",21},{"file_bytes",size},{"unlock_ms",stats(openTimes)},
        {"site_ms",stats(queryTimes)},{"page_ms",stats(directoryTimes)},{"save_ms",stats(saveTimes)},{"write_bytes",stats(writes)}}.dump() << '\n';
}
}
