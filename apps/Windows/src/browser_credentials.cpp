// 只向同一协议、主机与端口披露所选凭据；查询返回列表摘要，明文密码仅在单条填充时读取。
#include "browser_credentials.hpp"
#include <windows.h>
#include <winhttp.h>

namespace pb {
std::string credentialOrigin(std::string_view url) {
    if (url.empty() || url.size()>32768 || url.find_first_of("\\\r\n\t ")!=url.npos || url.find('\0')!=url.npos) return {};
    auto full=wide(url);
    URL_COMPONENTS c{};
    c.dwStructSize=sizeof(c);
    c.dwSchemeLength=c.dwHostNameLength=c.dwUserNameLength=c.dwPasswordLength=DWORD(-1);
    if (!WinHttpCrackUrl(full.c_str(),static_cast<DWORD>(full.size()),0,&c) || c.nScheme!=INTERNET_SCHEME_HTTPS ||
        !c.dwHostNameLength || c.dwUserNameLength || c.dwPasswordLength || !c.nPort) return {};
    auto host=utf8(std::wstring_view(c.lpszHostName,c.dwHostNameLength));
    for (auto& ch : host) {
        if (ch>='A' && ch<='Z') ch+=32;
        if (!(ch>='a' && ch<='z') && !(ch>='0' && ch<='9') && ch!='.' && ch!='-' && ch!=':' && ch!='[' && ch!=']') return {};
    }
    if (host.find(':')!=host.npos && !host.starts_with('[')) host="["+host+"]";
    return "https://"+host+(c.nPort==443 ? "" : ":"+std::to_string(c.nPort));
}
std::vector<Entry> Vault::site(std::string_view origin) const {
    if (store_) return store_->site(origin);
    // 旧格式没有站点索引，在展开条目前排除空来源，避免匹配所有无网址的记录。
    if (origin.empty() || credentialOrigin(origin) != origin) return {};
    auto rows = entries();
    std::erase_if(rows,[&](const Entry& row) { return row.kind!="login" || credentialOrigin(row.url)!=origin; });
    return rows;
}
Json browserCredential(Vault& vault,const Json& request,const std::string& origin) {
    const auto command=request.at("command").get<std::string>();
    if (origin.empty() || credentialOrigin(request.at("url").get<std::string>())!=origin) throw Fault("网站来源无效。");
    if (command=="credential.list") {
        auto items=Json::array();
        for (const auto& row : vault.site(origin)) items.push_back({{"id",row.id},{"title",row.title},{"username",row.username}});
        return items;
    }
    auto id=request.value("itemID",std::string{});
    Entry row{};
    if (!id.empty()) {
        row=vault.detail(id);
        if (row.deleted || row.kind!="login" || credentialOrigin(row.url)!=origin) throw Fault("该凭据不属于当前网站。");
    }
    if (command=="credential.fill" && !id.empty()) return {{"username",row.username},{"password",row.password}};
    if (command!="credential.save") throw Fault("未知密码操作。");
    row.kind="login"; row.url=origin+"/";
    if (row.title.empty()) row.title=origin.substr(8);
    row.username=request.at("username").get<std::string>(); row.password=request.at("password").get<std::string>();
    if (row.password.empty() || row.password.size()>16384 || row.username.size()>8192) throw Fault("凭据输入无效。");
    return {{"id",vault.save(row)}};
}
}
