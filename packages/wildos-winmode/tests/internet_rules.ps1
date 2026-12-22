# Runs guest/internet.ps1 against stand-ins for Windows' firewall cmdlets and
# prints what it did, as JSON lines, for test_reach.py. $Case picks what
# Windows is like.
param([string]$Script, [string]$Case)

$global:store = @{}
$global:profileOn = 'True'
$global:Case = $Case
$global:calls = 0
function global:Get-NetFirewallRule($PolicyStore, $Group, $Name) {
    if ($PolicyStore -eq 'ActiveStore' -and $global:Case -eq 'policy') { return }
    $global:store.Values | Where-Object { -not $Group -or $_.Group -eq $Group } | ForEach-Object { [pscustomobject]$_ }
}
function global:Get-NetFirewallApplicationFilter {
    param([Parameter(ValueFromPipeline)]$Rule)
    process { [pscustomobject]@{ Program = $Rule.Program; Package = $Rule.Package } }
}
function global:New-NetFirewallRule($Name, $DisplayName, $Group, $Direction, $Action, $Profile, $Enabled, $Program = 'Any', $Package) {
    if ($global:Case -eq 'refuse') { throw 'Access is denied' }
    if ($global:store.ContainsKey($Name)) { throw 'already exists' }
    $global:calls++
    $global:store[$Name] = @{ Name = $Name; Group = $Group; Direction = $Direction; Action = $Action; Profile = $Profile
        Enabled = $Enabled; Program = $Program; Package = $Package }
}
function global:Remove-NetFirewallRule($Name) { $global:store.Remove($Name) }
function global:Get-NetFirewallProfile($PolicyStore) { 1..3 | ForEach-Object { [pscustomobject]@{ Enabled = $global:profileOn } } }
function global:Get-Service($Name) { [pscustomobject]@{ Status = 'Running' } }
function global:Get-AppxPackage([switch]$AllUsers, $Name) {
    if ($env:PACKAGE_FOLDER) {
        [pscustomobject]@{ PackageFamilyName = "${Name}_8wekyb3d8bbwe"; InstallLocation = $env:PACKAGE_FOLDER }
        [pscustomobject]@{ PackageFamilyName = "${Name}_aaaaaaaaaaaaa"; InstallLocation = '/' }
    }
}
# A rule of someone else's, which must be left alone.
$global:store['Mine'] = @{ Name = 'Mine'; Group = 'Mine'; Program = '/x.exe'; Direction = 'Outbound'; Action = 'Block'; Profile = 'Any'; Enabled = 'True' }
if ($Case -eq 'stale') {
    $global:store['WildOS-Internet-old'] = @{ Name = 'WildOS-Internet-old'; Group = 'Wild OS internet access'; Program = '/old.exe'; Direction = 'Outbound'; Action = 'Block'; Profile = 'Any'; Enabled = 'True' }
}
if ($Case -eq 'off') { $global:profileOn = 'False' }
& $Script 3>$null
if ($Case -eq 'disabled') { foreach ($r in $global:store.Values) { $r.Enabled = 'False' } }
$first = $global:calls
& $Script 3>$null
@{ first = $first; second = $global:calls - $first; rules = @($global:store.Values) } | ConvertTo-Json -Compress -Depth 4
