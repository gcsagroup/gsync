# 兼容原有自动化命令。实际服务由 C++ EXE 运行；只把专用测试凭据写入子进程的匿名输入管道。
[CmdletBinding(DefaultParameterSetName='Loopback')]
param(
    [Parameter(Mandatory=$true)][string]$Seed,
    [ValidateRange(1,65535)][int]$Port = 49176,
    [Parameter(Mandatory=$true,ParameterSetName='LanHttps')][string]$HttpsCredentialFile,
    [Parameter(Mandatory=$true,ParameterSetName='VmHttp')][string]$VmHttpCredentialFile
)
$ErrorActionPreference = 'Stop'
$mode = 0
$user = 'qa'
$password = 'SYNTHETIC-webdav-secret'
if ($PSCmdlet.ParameterSetName -ne 'Loopback') {
    $mode = 1
    $file = $HttpsCredentialFile
    if ($PSCmdlet.ParameterSetName -eq 'VmHttp') {
        # 省略端口时使用局域网 HTTP 的默认值，显式指定时与窗体使用同一校验。
        if (-not $PSBoundParameters.ContainsKey('Port')) { $Port = 49178 }
        $mode = 2
        $file = $VmHttpCredentialFile
    }
    $credential = Import-Clixml -LiteralPath $file
    if ($credential -isnot [pscredential]) { throw 'Invalid WebDAV test credential file.' }
    $user = $credential.UserName
    $password = $credential.GetNetworkCredential().Password
}
$exe = Join-Path $PSScriptRoot 'PBsync-WebDAV.exe'
if (!(Test-Path -LiteralPath $exe)) { $exe = Join-Path $PSScriptRoot '../../../build/windows/PBsync-WebDAV.exe' }
$info = [Diagnostics.ProcessStartInfo]::new((Resolve-Path -LiteralPath $exe).Path, '--fixture')
$info.UseShellExecute = $false
$info.CreateNoWindow = $true
$info.RedirectStandardInput = $true
$process = [Diagnostics.Process]::Start($info)
try {
    $root = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Seed)
    $config = @{mode=$mode; port=$Port; root=$root; user=$user; password=$password} | ConvertTo-Json -Compress
    $process.StandardInput.WriteLine([Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($config)))
    $process.StandardInput.Flush()
    # 短时等待允许 Ctrl+C 进入 finally；父进程意外退出也会自动关闭管道。
    while (!$process.WaitForExit(250)) {}
    if ($process.ExitCode -eq 183) { throw 'A WebDAV instance is already running in this Windows session.' }
    if ($process.ExitCode -ne 0) { throw 'Native WebDAV service failed. Check the directory, port, and HTTP.sys permissions.' }
} finally {
    $process.StandardInput.Close()
    $process.Dispose()
}
