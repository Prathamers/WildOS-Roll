# Wild OS Windows mode: keeps the apps in internet.json off the internet with
# Windows' own firewall, then reads the rules in force back (reach.py).
#
# internet.json is {"apps": [{key, target, folder, family, sid}]}. Every rule
# is in one group, named after hashes, so nothing here touches a rule someone
# else made. The last line of output is the answer, in ASCII:
#   {"v":1, "firewall":bool, "left":n, "error":"",
#    "apps":{key: {"ok":bool, "found":bool, "programs":n, "reason":""}}}

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$group = 'Wild OS internet access'
$prefix = 'WildOS-Internet-'
$most = 1000
$answer = @{ v = 1; firewall = $false; left = 0; error = ''; apps = @{} }

function Get-Hash([string]$text) {
    $sha = [Security.Cryptography.SHA256]::Create()
    $bytes = $sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($text))
    return ([BitConverter]::ToString($bytes, 0, 8) -replace '-', '').ToLowerInvariant()
}

function Get-Programs([string]$folder) {
    if (-not [IO.Directory]::Exists($folder)) { return }
    Get-ChildItem -LiteralPath $folder -Filter '*.exe' -Recurse -File -Force -ErrorAction SilentlyContinue |
        ForEach-Object { $_.FullName }
}

# The names of the wanted rules that are in force as they should be.
function Get-Confirmed($want) {
    $good = @{}
    foreach ($rule in @(Get-NetFirewallRule -PolicyStore ActiveStore -Group $group -ErrorAction SilentlyContinue)) {
        $w = $want[[string]$rule.Name]
        if (-not $w) { continue }
        if ([string]$rule.Enabled -ne 'True' -or [string]$rule.Direction -ne 'Outbound' -or [string]$rule.Action -ne 'Block' -or
            [string]$rule.Profile -ne 'Any') { continue }
        $filter = $rule | Get-NetFirewallApplicationFilter
        if ($w.package) {
            if ([string]$filter.Package -eq $w.package) { $good[[string]$rule.Name] = $true }
        } elseif ([Environment]::ExpandEnvironmentVariables([string]$filter.Program) -eq $w.program) {
            $good[[string]$rule.Name] = $true
        }
    }
    return $good
}

try {
    $list = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'internet.json')) | ConvertFrom-Json
    $want = @{}
    foreach ($app in @($list.apps)) {
        if (-not $app) { continue }
        $key = [string]$app.key
        if ($key -notmatch '^[0-9a-f]{16}$') { throw 'the list is damaged' }
        $programs = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
        $result = @{ ok = $false; found = $false; programs = 0; reason = '' }
        if ($app.target) {
            [void]$programs.Add([string]$app.target)
            $result.found = [IO.File]::Exists([string]$app.target)
        }
        if ($app.folder) {
            foreach ($p in @(Get-Programs ([string]$app.folder))) { [void]$programs.Add($p) }
        }
        if ($app.family) {
            # Its folder has the version in its name and changes with updates.
            $name = ([string]$app.family) -replace '_[^_]*$', ''
            foreach ($package in @(Get-AppxPackage -AllUsers -Name $name)) {
                if (-not $package -or [string]$package.PackageFamilyName -ne [string]$app.family -or -not $package.InstallLocation) { continue }
                $result.found = $true
                foreach ($p in @(Get-Programs ([string]$package.InstallLocation))) { [void]$programs.Add($p) }
            }
            $want["$prefix$key-package"] = @{ app = $key; package = [string]$app.sid }
        }
        if ($programs.Count -gt $most) {
            $result.reason = 'too-many'
            $programs.Clear()
            if ($app.target) { [void]$programs.Add([string]$app.target) }
        }
        foreach ($p in $programs) {
            # The firewall would read a % as the start of a variable.
            if ($p.Contains('%')) { $result.reason = 'refused'; continue }
            $want["$prefix$key-$(Get-Hash $p.ToLowerInvariant())"] = @{ app = $key; program = $p }
        }
        $result.programs = $programs.Count
        $answer.apps[$key] = $result
    }

    $good = Get-Confirmed $want
    $made = $false
    foreach ($name in @($want.Keys)) {
        if ($good[$name]) { continue }
        $w = $want[$name]
        $made = $true
        try {
            Remove-NetFirewallRule -Name $name -ErrorAction SilentlyContinue
            $what = if ($w.package) { @{ Package = $w.package } } else { @{ Program = $w.program } }
            New-NetFirewallRule -Name $name -DisplayName 'Wild OS: no internet for this app' -Group $group `
                -Direction Outbound -Action Block -Profile Any -Enabled True @what | Out-Null
        } catch {
            $answer.error = 'refused'
            Write-Warning ([string]$_)
        }
    }
    if ($made) { $good = Get-Confirmed $want }

    # Apps allowed again, and programs an update took away.
    foreach ($rule in @(Get-NetFirewallRule -Group $group -ErrorAction SilentlyContinue)) {
        if (-not $want.ContainsKey([string]$rule.Name)) { Remove-NetFirewallRule -Name ([string]$rule.Name) -ErrorAction SilentlyContinue }
    }
    $answer.left = @(Get-NetFirewallRule -Group $group -ErrorAction SilentlyContinue |
        Where-Object { -not $want.ContainsKey([string]$_.Name) }).Count

    foreach ($key in @($answer.apps.Keys)) {
        $missing = @($want.Keys | Where-Object { $want[$_].app -eq $key -and -not $good[$_] }).Count
        $answer.apps[$key].ok = ($missing -eq 0 -and -not $answer.apps[$key].reason)
        if ($missing -gt 0 -and -not $answer.apps[$key].reason) { $answer.apps[$key].reason = 'refused' }
    }

    # Rules do nothing while the firewall is off, as another security program
    # may leave it.
    $off = @(Get-NetFirewallProfile -PolicyStore ActiveStore | Where-Object { [string]$_.Enabled -ne 'True' }).Count
    $answer.firewall = ($off -eq 0 -and [string](Get-Service -Name 'MpsSvc').Status -eq 'Running')
} catch {
    $answer.error = 'failed'
    $answer.apps = @{}
    Write-Warning ([string]$_)
}
$answer | ConvertTo-Json -Compress -Depth 4
