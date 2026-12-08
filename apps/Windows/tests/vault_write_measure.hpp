#pragma once
// 用正式 SQLCipher 和保存入口生成可重复的规模样本。进程 I/O 增量包括回滚日志与主文件写入。
#include "sql_vault.hpp"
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
    auto revision=store->revision(false,seed);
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
        store->commit(false,store->generation(),batch);
    }
    // 先释放创建连接，再用普通用户的解锁、站点查询和编辑路径采样。准备样本不计入写入量。
    passwords.reset(); store.reset();
    using Clock=std::chrono::steady_clock;
    std::vector<double> openTimes, queryTimes, saveTimes;
    std::vector<ULONGLONG> writes;
    auto millis=[](Clock::time_point start) {
        return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    };
    const auto size=std::filesystem::file_size(file);
    for(unsigned i=0;i<21;++i) {
        auto start=Clock::now();
        auto view=Vault::view(SqlVault::open(file,"measure-fixture"),directory,false);
        openTimes.push_back(millis(start));
        start=Clock::now();
        auto matches=view->site(origin);
        queryTimes.push_back(millis(start));
        if(matches.size()!=1) throw Fault("站点索引返回了错误账号");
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
        {"site_ms",stats(queryTimes)},{"save_ms",stats(saveTimes)},{"write_bytes",stats(writes)}}.dump() << '\n';
}
}
