#requires -Version 7.4
# 只为本机私网 IPv4 配置 Gsync 测试证书。以管理员权限运行，不改系统根信任、防火墙或其他服务的绑定。
[CmdletBinding(SupportsShouldProcess)]
param(
    [Parameter(Mandatory)][string]$Address,
    [ValidateRange(1, 65535)][int]$Port = 49178
)

$ErrorActionPreference = 'Stop'
$ip = [System.Net.IPAddress]::Parse($Address)
if ($ip.ToString() -cne $Address -or $Address -notmatch '^(10\.|172\.(1[6-9]|2[0-9]|3[01])\.|192\.168\.)' -or
    -not (Get-NetIPAddress -AddressFamily IPv4 -IPAddress $Address -ErrorAction SilentlyContinue)) {
    throw '请填写当前电脑的局域网 IPv4 地址。'
}

$endpoint = "${Address}:$Port"
$appId = '{5a92eb0e-7995-4ba6-b4ad-7795428cc1cd}'
# 依赖 HTTP.sys 的结构化查询，查询失败或已有通配绑定时停止。创建时仅用 add，避免检查后发生并发覆盖。
$raw = & netsh.exe http show sslcert json=enable
if ($LASTEXITCODE -ne 0) { throw '无法查询 HTTP.sys，请使用管理员 PowerShell 并确认系统支持 JSON 输出。' }
$state = ($raw -join "`n") | ConvertFrom-Json
if ($state.status -ne 0) { throw 'HTTP.sys 未返回有效的证书绑定列表。' }
$all = $state.SslCertificateBindings
if ($all.IpPort -contains "0.0.0.0:$Port" -or $all.IpPort -contains "[::]:$Port") {
    throw '该端口已有通配证书绑定，未作更改。'
}
$binding = $all | Where-Object IpPort -eq $endpoint
if ($binding) {
    # 重建调试包时可复用已绑定的本机证书。即使同名，也不能采纳其他应用绑定的证书。
    if ($binding.GuidString -ne $appId -or $binding.SslCertStoreName -ne 'MY') {
        throw '此地址已绑定其他证书，未作更改。'
    }
    $hash = [Convert]::ToHexString([Convert]::FromBase64String($binding.SslHash))
    $cert = Get-Item -LiteralPath "Cert:\LocalMachine\My\$hash"
    $now = Get-Date
    if (-not $cert.HasPrivateKey -or $cert.NotBefore -gt $now -or $cert.NotAfter -le $now -or
        -not $cert.MatchesHostname($Address, $false, $false)) {
        throw '已绑定的测试证书无效、已过期或与 IP 不匹配，请核对后再更换。'
    }
    if (-not $PSCmdlet.ShouldProcess($endpoint, '复用已有测试证书并生成 Android 调试资源')) { return }
} else {
    if (-not $PSCmdlet.ShouldProcess($endpoint, '生成 30 天自签名证书、绑定 HTTP.sys 并生成 Android 调试资源')) { return }
    $cert = New-SelfSignedCertificate -Type SSLServerAuthentication -Subject "CN=$Address" `
        -TextExtension @("2.5.29.17={text}IPAddress=$Address") -CertStoreLocation Cert:\LocalMachine\My `
        -FriendlyName "Gsync WebDAV test $endpoint" -KeyExportPolicy NonExportable `
        -KeyAlgorithm RSA -KeyLength 2048 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddDays(30)
    & netsh.exe http add sslcert "ipport=$endpoint" "certhash=$($cert.Thumbprint)" "appid=$appId" "certstorename=MY"
    if ($LASTEXITCODE -ne 0) { throw "绑定失败，未覆盖已有配置。新证书保留在计算机个人存储中，指纹 $($cert.Thumbprint)" }
}

# 仅导出公钥证书到忽略的构建目录。调试包按 IP 附加信任，其他地址继续使用系统证书策略。
$res = Join-Path $PSScriptRoot '../build/portable/https-test/res'
$null = New-Item -ItemType Directory -Force -Path "$res/raw", "$res/xml"
[System.IO.File]::WriteAllBytes("$res/raw/gsync_test.cer", $cert.RawData)
@"
<!-- 仅用于本机调试包。此证书只对测试 IP 有效，其他地址使用 Android 原有证书策略。 -->
<network-security-config>
    <base-config cleartextTrafficPermitted="true" />
    <domain-config cleartextTrafficPermitted="true">
        <domain includeSubdomains="false">$Address</domain>
        <trust-anchors>
            <certificates src="system" />
            <certificates src="@raw/gsync_test" />
        </trust-anchors>
    </domain-config>
</network-security-config>
"@ | Set-Content -LiteralPath "$res/xml/local_tls_network.xml" -Encoding utf8NoBOM
[PSCustomObject]@{
    Endpoint = $endpoint
    Expires = $cert.NotAfter
    SHA256 = $cert.GetCertHashString([System.Security.Cryptography.HashAlgorithmName]::SHA256)
}
