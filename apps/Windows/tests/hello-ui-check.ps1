# 在交互桌面用两份合成库驱动成品客户端。只观察系统验证窗口，不读取或代输 Windows 凭据。
param([Parameter(Mandatory)][string]$Executable, [Parameter(Mandatory)][string]$Fixture, [switch]$VerifyEnrollment)
$ErrorActionPreference = 'Stop'
$source = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'ui-check.ps1'))
$type = ($source -split "Add-Type -TypeDefinition @'\r?\n", 2)[1] -split "\r?\n'@", 2
$extra = @'
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    public static bool HelloInFront() {
        var top = GetForegroundWindow();
        var name = new StringBuilder(128);
        GetClassName(top, name, name.Capacity);
        if (name.ToString() == "Credential Dialog Xaml Host") return true;
        int pid;
        GetWindowThreadProcessId(top, out pid);
        if (pid == 0) return false;
        try { using (var p = System.Diagnostics.Process.GetProcessById(pid)) {
            return String.Equals(p.ProcessName, "CredentialUIBroker", StringComparison.OrdinalIgnoreCase);
        } } catch (ArgumentException) { return false; }
    }
    public static void LockTestSession(IntPtr owner) {
        SendMessage(owner, 0x02b1, new IntPtr(7), IntPtr.Zero);
    }
'@
Add-Type -TypeDefinition $type[0].Insert($type[0].LastIndexOf('}'), $extra)

function Wait-State([string]$Label, [scriptblock]$Condition, [int]$Seconds=12) {
    $until = [DateTime]::UtcNow.AddSeconds($Seconds)
    while ([DateTime]::UtcNow -lt $until) {
        if ($app.HasExited) { throw "PBsync exited during $Label ($($app.ExitCode))" }
        if (& $Condition) { return }
        Start-Sleep -Milliseconds 50
    }
    throw "Timed out: $Label"
}

function Submit-Master([int]$Button, [string]$Master) {
    [PBsyncUi]::Command($window, $Button)
    Wait-State 'password form' { [PBsyncUi]::Find($app.Id, 'PBsyncForm') -ne [IntPtr]::Zero }
    $form = [PBsyncUi]::Find($app.Id, 'PBsyncForm')
    if ([PBsyncUi]::GetDlgItem($window, 741) -ne [IntPtr]::Zero -or [PBsyncUi]::IsWindowEnabled($window)) {
        throw 'Password form must keep its owner undimmed and block background edits'
    }
    [PBsyncUi]::SetText($form, 500, $Master)
    [PBsyncUi]::Command($form, 1)
    Wait-State 'password form closing' { [PBsyncUi]::Find($app.Id, 'PBsyncForm') -eq [IntPtr]::Zero }
}

$temp = [IO.Path]::GetTempPath()
$profile = Join-Path $temp ('PBsync-Hello-' + [guid]::NewGuid().ToString('N'))
$oldLocal = $env:LOCALAPPDATA
$app = $null
try {
    $vaults = New-Item -Path (Join-Path $profile 'PBsync') -ItemType Directory -Force
    foreach ($kind in 'bookmarks', 'vault') {
        Copy-Item -LiteralPath (Join-Path $Fixture "$kind/space.pbsync") -Destination (Join-Path $vaults.FullName "$kind.pbsync")
    }
    $env:LOCALAPPDATA = $profile
    $app = Start-Process -FilePath (Resolve-Path $Executable).Path -PassThru -WindowStyle Hidden
    Wait-State 'isolated client window' { [PBsyncUi]::Find($app.Id, 'PBsyncMainWindow') -ne [IntPtr]::Zero }
    $window = [PBsyncUi]::Find($app.Id, 'PBsyncMainWindow')
    [void][PBsyncUi]::ShowWindow($window, 5)
    foreach ($kind in 'bookmarks', 'vault') {
        $books = $kind -eq 'bookmarks'
        $page = if ($books) { 100 } else { 101 }
        $keyFile = if ($books) { 'bookmark-master' } else { 'vault-master' }
        $master = [IO.File]::ReadAllText((Join-Path $Fixture $keyFile)).Trim()
        [PBsyncUi]::Command($window, $page)
        Submit-Master 106 $master
        $hello = [PBsyncUi]::GetDlgItem($window, 125)
        Wait-State 'unlocked space' { [PBsyncUi]::IsWindowVisible($hello) -and [PBsyncUi]::IsWindowEnabled($hello) }
        Submit-Master 125 $master
        # 正确主密码走实际系统接口。无设备时允许正常返回，若显示安全窗口则仅取消本次测试请求。
        $until = [DateTime]::UtcNow.AddSeconds(3)
        do {
            if ($app.HasExited) { throw "PBsync exited during $kind verification ($($app.ExitCode))" }
            $observed = [PBsyncUi]::HelloInFront()
            $pending = -not [PBsyncUi]::IsWindowEnabled($hello)
            if ($observed -or -not $pending) { break }
            Start-Sleep -Milliseconds 50
        } while ([DateTime]::UtcNow -lt $until)
        $verified = $false
        if ($VerifyEnrollment -and $books) {
            # 安全桌面的窗口可能无法从普通桌面枚举，以应用收到 Verified 并提供锁后入口作为成功条件。
            Write-Information 'Awaiting Windows Hello verification on the test desktop' -InformationAction Continue
            Wait-State 'participant verification' { [PBsyncUi]::IsWindowEnabled($hello) } 95
            if ([PBsyncUi]::GetText($window, 125) -ne '关闭 Windows Hello') { throw 'Enrollment was not verified' }
            [PBsyncUi]::Command($window, 107)
            Wait-State 'Hello unlock available' { [PBsyncUi]::GetText($window, 125) -eq '用 Windows Hello 解锁' -and [PBsyncUi]::IsWindowVisible($hello) }
            $verified = $true
            Submit-Master 106 $master
        } elseif ($observed -or $pending) {
            # 安全桌面不可见时仍可定向取消本客户端请求，回执区分看到系统窗口和仅观察到等待。
            [PBsyncUi]::LockTestSession($window)
            Wait-State 'test vault locking' { -not [PBsyncUi]::IsWindowVisible([PBsyncUi]::GetDlgItem($window, 105)) }
            Wait-State 'verification cancellation' { [PBsyncUi]::IsWindowEnabled([PBsyncUi]::GetDlgItem($window, 106)) }
            if ([PBsyncUi]::IsWindowVisible($hello)) { throw 'Cancelled request granted a Hello unlock key' }
            Submit-Master 106 $master
        }
        Wait-State 'client responsive after verification' {
            [PBsyncUi]::IsWindowEnabled($hello) -and [PBsyncUi]::Count($window, 105) -gt 0
        }
        [pscustomobject]@{space=$kind; systemPromptObserved=$observed; requestPending=$pending; enrollmentVerified=$verified; alive=(-not $app.HasExited); rows=[PBsyncUi]::Count($window, 105)}
    }
} finally {
    $env:LOCALAPPDATA = $oldLocal
    if ($app -and -not $app.HasExited) {
        [void]$app.CloseMainWindow()
        if (-not $app.WaitForExit(5000)) { $app.Kill(); $app.WaitForExit() }
    }
    # 仅清理本次生成的临时目录，测试失败也保留原始合成样本与用户配置。
    $resolved = [IO.Path]::GetFullPath($profile)
    if ([IO.Path]::GetDirectoryName($resolved) -eq $temp.TrimEnd('\') -and
        [IO.Path]::GetFileName($resolved) -match '^PBsync-Hello-[a-f0-9]{32}$' -and (Test-Path -LiteralPath $resolved)) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
