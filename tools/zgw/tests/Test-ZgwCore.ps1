#requires -Version 5.1
# Tests for ZGW-Core.ps1. Everything runs in a temporary folder with fake game
# and fake TKMM export folders; your real TotK Recomp install is never touched.
#
#   powershell -ExecutionPolicy Bypass -File .\tests\Test-ZgwCore.ps1
#   pwsh -File .\tests\Test-ZgwCore.ps1

param(
    [string]$CorePath = (Join-Path (Split-Path -Parent $PSScriptRoot) 'ZGW-Core.ps1')
)

$ErrorActionPreference = 'Stop'
. $CorePath

$script:passed = 0
$script:failed = 0
$script:testLog = New-Object System.Collections.Generic.List[object]
$script:testLogSink = { param($Message) $script:testLog.Add($Message) }

function Assert-True {
    param($Condition, [string]$Message = 'expected true')
    if (-not $Condition) { throw $Message }
}

function Assert-Equal {
    param($Expected, $Actual, [string]$What = 'value')
    if ($Expected -ne $Actual) {
        throw ($What + ': expected [' + $Expected + '], got [' + $Actual + ']')
    }
}

function Assert-Contains {
    param([string]$Haystack, [string]$Needle)
    if (-not $Haystack.Contains($Needle)) {
        throw ('expected text containing [' + $Needle + '], got [' + $Haystack + ']')
    }
}

function Assert-Throws {
    param([scriptblock]$Body, [string]$ExpectedText = '')
    $threw = $false
    $message = ''
    try { & $Body } catch { $threw = $true; $message = $_.Exception.Message }
    if (-not $threw) { throw 'expected an error, but nothing was thrown' }
    if ($ExpectedText -and -not $message.Contains($ExpectedText)) {
        throw ('expected an error containing [' + $ExpectedText + '], got [' + $message + ']')
    }
}

function Test-ZgwCase {
    param([string]$Name, [scriptblock]$Body)
    try {
        & $Body
        $script:passed++
        Write-Host ('  PASS  ' + $Name) -ForegroundColor Green
    } catch {
        $script:failed++
        Write-Host ('  FAIL  ' + $Name + ' - ' + $_.Exception.Message) -ForegroundColor Red
    }
}

function Set-TestFile {
    param([string]$Path, [string]$Text)
    $folder = Split-Path -Parent $Path
    if ($folder -and -not (Test-Path -LiteralPath $folder)) {
        New-Item -ItemType Directory -Force -Path $folder | Out-Null
    }
    Set-Content -LiteralPath $Path -Value $Text -NoNewline -Encoding ASCII
}

function Get-TestFile {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $null }
    return (Get-Content -LiteralPath $Path -Raw)
}

function New-TestGame {
    param(
        [string]$Root,
        [string]$Version = '1.4.0',
        [string]$PluginContent = 'ORIGINAL-PLUGIN',
        [string]$PluginsContent = 'ORIGINAL-PLUGINS',
        [switch]$Blocked
    )
    Set-TestFile (Join-Path $Root 'totk.exe') 'stub'
    Set-TestFile (Join-Path $Root 'build-kit\VERSION') $Version
    Set-TestFile (Join-Path $Root 'build-kit\runtime\plugin_init.c') $PluginContent
    Set-TestFile (Join-Path $Root 'build-kit\tools\exefs_plugins.py') $PluginsContent
    Set-TestFile (Join-Path $Root 'build-kit\recomp\patches.py') 'ORIGINAL-PATCHES'
    Set-TestFile (Join-Path $Root 'build-kit\recomp\gen.py') 'ORIGINAL-GEN'
    Set-TestFile (Join-Path $Root 'build-cache\plugins.status') 'stale'
    # rebuild.skip is the port's "the last rebuild failed" marker: only the tests that check it ask for it.
    if ($Blocked) { Set-TestFile (Join-Path $Root 'build-cache\rebuild.skip') 'stale' }
    foreach ($name in @('main', 'main.npdm', 'rtld', 'sdk', 'subsdk0')) {
        Set-TestFile (Join-Path $Root ('exefs\' + $name)) ('BASE-' + $name)
    }
    Set-TestFile (Join-Path $Root 'mods\Cheats\keep.txt') 'KEEP'
    Set-TestFile (Join-Path $Root 'logs\totk.log') 'log'
    return $Root
}

function New-TestExport {
    param([string]$Root, [switch]$NoShader, [switch]$OnlyExefs)
    $title = Join-Path $Root 'atmosphere\contents\0100F2C0115B6000'
    if (-not $OnlyExefs) {
        Set-TestFile (Join-Path $title 'RomfsLiteEX\TKMM001\Data\a.bin') 'A1'
        Set-TestFile (Join-Path $title 'RomfsLiteEX\TKMM001\Data\same.bin') 'FIRST'
        Set-TestFile (Join-Path $title 'RomfsLiteEX\TKMM002\Data\b.bin') 'B2'
        Set-TestFile (Join-Path $title 'RomfsLiteEX\TKMM002\Data\same.bin') 'SECOND'
        if (-not $NoShader) {
            Set-TestFile (Join-Path $title 'RomfsLiteEX\TKMM003\Shader\material.Product.110.product.Nin_NX_NVN.bfsha.zs') 'SHADER'
        }
    }
    Set-TestFile (Join-Path $title 'exefs\subsdk1') 'this plugin mentions UltraCam only'
    Set-TestFile (Join-Path $title 'exefs\subsdk2') 'this one loads wxlm'
    Set-TestFile (Join-Path $title 'exefs\subsdk3') 'ZGW plugin that also mentions UltraCam'
    Set-TestFile (Join-Path $title 'exefs\main.npdm') 'NPDM'
    Set-TestFile (Join-Path $title 'exefs\9B4E43650501A4D4489B4BBFDB740F26AF3CF850.ips') 'IPS'
    Set-TestFile (Join-Path $title 'cheats\abc.txt') 'CHEAT'
    Set-TestFile (Join-Path $title 'updates or DLC\junk.bin') 'JUNK'
    return $title
}

function New-TestMod {
    param([string]$Game, [string]$Product = '110', [string]$BuildId = '9B4E43650501A4D4', [switch]$NoPlugin)
    $mod = Join-Path $Game 'mods\ZGW'
    Set-TestFile (Join-Path $mod ('romfs\Shader\material.Product.' + $Product + '.product.Nin_NX_NVN.bfsha.zs')) 'SHADER'
    Set-TestFile (Join-Path $mod 'romfs\Data\a.bin') 'A'
    if (-not $NoPlugin) { Set-TestFile (Join-Path $mod 'exefs\subsdk3') 'ZGW plugin' }
    Set-TestFile (Join-Path $mod 'exefs\main.npdm') 'NPDM'
    Set-TestFile (Join-Path $mod ('exefs\' + $BuildId + '489B4BBFDB740F26AF3CF850.ips')) 'IPS'
    return $mod
}

$scriptRoot = Split-Path -Parent $CorePath
$tempRoot = Join-Path ([IO.Path]::GetTempPath()) ('zgw-core-tests-' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force -Path $tempRoot | Out-Null

Write-Host ''
Write-Host 'ZGW-Core tests' -ForegroundColor Cyan
Write-Host ('Working in ' + $tempRoot)
Write-Host ''

try {
    $exportParent = Join-Path $tempRoot 'export'
    $titleRoot = New-TestExport -Root $exportParent
    $emptyFolder = Join-Path $tempRoot 'empty'
    New-Item -ItemType Directory -Force -Path $emptyFolder | Out-Null

    Test-ZgwCase 'title folder is found from the parent folder' {
        Assert-Equal $titleRoot (Get-ZgwTitleRoot -Path $exportParent) 'title root'
    }
    Test-ZgwCase 'title folder is found from the title folder itself' {
        Assert-Equal $titleRoot (Get-ZgwTitleRoot -Path $titleRoot) 'title root'
    }
    Test-ZgwCase 'title folder is found from a RomfsLiteEX part' {
        Assert-Equal $titleRoot (Get-ZgwTitleRoot -Path (Join-Path $titleRoot 'RomfsLiteEX\TKMM002')) 'title root'
    }
    Test-ZgwCase 'title folder is found from the exefs folder' {
        Assert-Equal $titleRoot (Get-ZgwTitleRoot -Path (Join-Path $titleRoot 'exefs')) 'title root'
    }
    Test-ZgwCase 'an empty folder has no title folder' {
        Assert-Equal $null (Get-ZgwTitleRoot -Path $emptyFolder) 'title root'
    }
    Test-ZgwCase 'ZGW is recognised before UltraCam (its plugin mentions both)' {
        Assert-Equal 'ZGW' (Get-ZgwPluginKind -Path (Join-Path $titleRoot 'exefs\subsdk3')) 'kind'
    }
    Test-ZgwCase 'the UltraCam-only plugin is recognised' {
        Assert-Equal 'UltraCam' (Get-ZgwPluginKind -Path (Join-Path $titleRoot 'exefs\subsdk1')) 'kind'
    }
    Test-ZgwCase 'the WiiXLaunch plugin is recognised' {
        Assert-Equal 'WiiXLaunch' (Get-ZgwPluginKind -Path (Join-Path $titleRoot 'exefs\subsdk2')) 'kind'
    }

    Test-ZgwCase 'inventory merges the parts and resolves conflicts' {
        $inv = Get-ZgwSourceInventory -Path $exportParent
        Assert-Equal 3 $inv.RomfsParts.Count 'parts'
        Assert-Equal 4 $inv.RomfsFiles.Count 'romfs files'
        Assert-Equal 1 $inv.ConflictingFiles.Count 'conflicts'
        Assert-Equal 'Data\same.bin' $inv.ConflictingFiles[0].Rel 'conflict file'
        Assert-Equal 'RomfsLiteEX\TKMM001' $inv.ConflictingFiles[0].KeptFrom 'kept from'
        Assert-Equal 8 $inv.TotalFiles 'total files'
        Assert-True $inv.HasZgwPlugin 'ZGW plugin flag'
        Assert-True $inv.ShaderPresent 'shader flag'
        Assert-True $inv.HasCheats 'cheats flag'
    }
    Test-ZgwCase 'inventory leaves out UltraCam and WiiXLaunch plugins' {
        $inv = Get-ZgwSourceInventory -Path $exportParent
        Assert-Equal 3 $inv.ExefsFiles.Count 'kept exefs files'
        Assert-Equal 2 $inv.ExefsSkipped.Count 'skipped exefs files'
        Assert-Equal 'subsdk1,subsdk2' ((($inv.ExefsSkipped | ForEach-Object { $_.Name }) | Sort-Object) -join ',') 'skipped names'
        $kept = @($inv.ExefsFiles | ForEach-Object { $_.Name })
        Assert-Equal 3 $kept.Count 'kept count'
        Assert-True ($kept -contains 'subsdk3') 'ZGW plugin kept'
        Assert-True ($kept -contains 'main.npdm') 'main.npdm kept'
        Assert-True ($kept -contains '9B4E43650501A4D4489B4BBFDB740F26AF3CF850.ips') 'ips kept'
    }
    Test-ZgwCase 'quick inventory skips the file walk but keeps the folders' {
        $quick = Get-ZgwSourceInventory -Path $exportParent -Quick
        Assert-Equal 3 $quick.RomfsParts.Count 'parts'
        Assert-Equal 0 $quick.RomfsFiles.Count 'romfs files are not listed'
        Assert-True $quick.HasZgwPlugin 'ZGW plugin flag'
        Assert-Equal 3 $quick.ExefsFiles.Count 'exefs files'
        Assert-True $quick.HasRomfs 'has romfs'
    }
    Test-ZgwCase 'a merge without the shader file warns instead of failing' {
        $noShaderExport = Join-Path $tempRoot 'export-noshader'
        New-TestExport -Root $noShaderExport -NoShader | Out-Null
        $inv = Get-ZgwSourceInventory -Path $noShaderExport
        Assert-Equal $false $inv.ShaderPresent 'shader flag'
        Assert-Contains (($inv.Warnings) -join ' ') 'Shader'
    }
    Test-ZgwCase 'a merge with only exefs warns about missing romfs' {
        $exefsOnly = Join-Path $tempRoot 'export-exefs-only'
        New-TestExport -Root $exefsOnly -OnlyExefs | Out-Null
        $inv = Get-ZgwSourceInventory -Path $exefsOnly
        Assert-Equal $false $inv.HasRomfs 'has romfs'
        Assert-Contains (($inv.Warnings) -join ' ') 'RomfsLiteEX'
    }
    Test-ZgwCase 'a folder without a merge result throws a helpful error' {
        Assert-Throws { Get-ZgwSourceInventory -Path $emptyFolder } 'No TKMM merge result'
    }

    Test-ZgwCase 'game folder check accepts a clean install' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-clean')
        $info = Test-ZgwGameFolder -Path $game
        Assert-True $info.Ok 'Ok'
        Assert-Equal '1.4.0' $info.Version 'version'
        Assert-True $info.VersionSupported 'version supported'
        Assert-Equal 0 $info.Blocking.Count 'blocking reasons'
    }
    Test-ZgwCase 'game folder check rejects mod files in the base exefs' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-strays')
        Set-TestFile (Join-Path $game 'exefs\subsdk7') 'stray plugin'
        $info = Test-ZgwGameFolder -Path $game
        Assert-Equal $false $info.Ok 'Ok'
        Assert-Contains (($info.Blocking) -join ' ') 'memory layout'
    }
    Test-ZgwCase 'game folder check rejects a folder that is not TotK Recomp' {
        $info = Test-ZgwGameFolder -Path $emptyFolder
        Assert-Equal $false $info.Ok 'Ok'
        Assert-Contains (($info.Blocking) -join ' ') 'totk.exe'
    }
    Test-ZgwCase 'legacy installs are refused before changing the mod or cache' {
        foreach ($v in '0.5.1+889da4e7', '1.3.6.4-custom+abcdef0') {
            $game = New-TestGame -Root (Join-Path $tempRoot $v) -Version $v -Blocked
            $keep = Join-Path $game 'mods\ZGW\romfs\keep'
            Set-TestFile $keep 'keep'
            $message = ''
            try { Invoke-ZgwInstall -Source $exportParent -Game $game | Out-Null } catch { $message = $_.Exception.Message }
            Assert-Contains $message '1.4 or newer'
            Assert-Equal 'keep' (Get-TestFile $keep)
            Assert-True (Test-Path (Join-Path $game 'build-cache\rebuild.skip'))
        }
    }

    Test-ZgwCase 'install builds mods\ZGW and clears the rebuild cache' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-install') -Blocked
        $oldMod = Join-Path $game 'mods\ZGW\romfs'
        New-Item -ItemType Directory -Force -Path $oldMod | Out-Null
        Set-TestFile (Join-Path $oldMod 'stale.txt') 'OLD'
        $script:testLog.Clear()
        $result = Invoke-ZgwInstall -Source $exportParent -Game $game -Log $script:testLogSink -ScriptRoot $scriptRoot
        $mod = Join-Path $game 'mods\ZGW'
        Assert-True $result.Ok 'Ok'
        Assert-Equal 8 $result.Files 'files copied'
        Assert-Equal 1 $result.Conflicts 'conflicts'
        Assert-Equal 'FIRST' (Get-TestFile (Join-Path $mod 'romfs\Data\same.bin')) 'conflict winner'
        Assert-Equal 'B2' (Get-TestFile (Join-Path $mod 'romfs\Data\b.bin')) 'second part file'
        Assert-Equal $null (Get-TestFile (Join-Path $mod 'romfs\stale.txt')) 'old file removed'
        Assert-True (Test-Path -LiteralPath (Join-Path $mod 'romfs\Shader\material.Product.110.product.Nin_NX_NVN.bfsha.zs')) 'shader copied'
        Assert-True (Test-Path -LiteralPath (Join-Path $mod 'exefs\subsdk3')) 'ZGW plugin copied'
        Assert-True (Test-Path -LiteralPath (Join-Path $mod 'exefs\main.npdm')) 'main.npdm copied'
        Assert-True (Test-Path -LiteralPath (Join-Path $mod 'exefs\9B4E43650501A4D4489B4BBFDB740F26AF3CF850.ips')) 'ips copied'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $mod 'exefs\subsdk1'))) 'UltraCam plugin left out'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $mod 'exefs\subsdk2'))) 'WiiXLaunch plugin left out'
        Assert-Equal 'CHEAT' (Get-TestFile (Join-Path $mod 'cheats\abc.txt')) 'cheats copied'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $mod 'updates or DLC'))) 'updates or DLC not copied'
        Assert-True (Test-Path -LiteralPath (Join-Path $game 'mods\Cheats\keep.txt')) 'other mods untouched'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $game 'build-cache\plugins.status'))) 'plugins.status cleared'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $game 'build-cache\rebuild.skip'))) 'rebuild.skip cleared'
        Assert-True ($script:testLog.Count -gt 0) 'log messages'
        Assert-Contains (($script:testLog | ForEach-Object { $_.Text }) -join ' ') 'Checking the TotK Recomp folder'
    }
    Test-ZgwCase 'install from the title folder directly works' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-install-title')
        $result = Invoke-ZgwInstall -Source $titleRoot -Game $game -Log $null -ScriptRoot $scriptRoot
        Assert-True $result.Ok 'Ok'
        Assert-True (Test-Path -LiteralPath (Join-Path $game 'mods\ZGW\exefs\subsdk3')) 'plugin copied'
    }
    Test-ZgwCase 'install refuses to replace an existing mod when asked not to' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-noreplace')
        New-Item -ItemType Directory -Force -Path (Join-Path $game 'mods\ZGW') | Out-Null
        Assert-Throws { Invoke-ZgwInstall -Source $exportParent -Game $game -Log $null -ScriptRoot $scriptRoot -ReplaceExisting $false } 'already exists'
    }
    Test-ZgwCase 'install refuses a source that is the game folder' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-same')
        Assert-Throws { Invoke-ZgwInstall -Source $game -Game $game -Log $null -ScriptRoot $scriptRoot } 'same'
    }
    Test-ZgwCase 'install refuses the existing mod folder as the source' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-selfsource')
        Invoke-ZgwInstall -Source $exportParent -Game $game -Log $null -ScriptRoot $scriptRoot | Out-Null
        Assert-Throws { Invoke-ZgwInstall -Source (Join-Path $game 'mods\ZGW') -Game $game -Log $null -ScriptRoot $scriptRoot } 'ZGW mod folder'
    }
    Test-ZgwCase 'install refuses a game with mod files in its base exefs' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-strays-install')
        Set-TestFile (Join-Path $game 'exefs\subsdk7') 'stray plugin'
        Assert-Throws { Invoke-ZgwInstall -Source $exportParent -Game $game -Log $null -ScriptRoot $scriptRoot } 'memory layout'
    }
    Test-ZgwCase 'a failed copy leaves the old mod and no half-built folder' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-atomic')
        $oldMod = Join-Path $game 'mods\ZGW\romfs'
        New-Item -ItemType Directory -Force -Path $oldMod | Out-Null
        Set-TestFile (Join-Path $oldMod 'keep.txt') 'KEEP'
        $lockedFile = Join-Path $titleRoot 'RomfsLiteEX\TKMM001\Data\a.bin'
        $lock = [IO.File]::Open($lockedFile, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::None)
        try {
            Assert-Throws { Invoke-ZgwInstall -Source $exportParent -Game $game -Log $null -ScriptRoot $scriptRoot } 'a.bin'
        } finally {
            $lock.Dispose()
        }
        Assert-Equal 'KEEP' (Get-TestFile (Join-Path $oldMod 'keep.txt')) 'old mod kept'
        $leftovers = @(Get-ChildItem -LiteralPath (Join-Path $game 'mods') -Directory -Force | Where-Object { $_.Name -like '.ZGW.*' })
        Assert-Equal 0 $leftovers.Count 'staging leftovers'
    }
    Test-ZgwCase 'a release from 1.4 on needs no patch, and its build files are never touched' {
        foreach ($v in @('1.3.6.4-custom+abcdef0', '0.5.2+abcdef0')) { Assert-Equal $false (Test-ZgwRelease $v) $v }
        foreach ($v in @('1.4', '1.10.0-custom+abcdef0', '2.0.3+8b96302', '10.0')) { Assert-Equal $true (Test-ZgwRelease $v) $v }
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-newer') -Version '2.0.3+8b96302'
        $result = Invoke-ZgwInstall -Source $exportParent -Game $game -Log $script:testLogSink -ScriptRoot $scriptRoot
        Assert-True (-not ($result.Warnings -match 'patch|supported'))
        $state = Get-ZgwInstallState -Game $game -ScriptRoot $scriptRoot
        Assert-Equal 0 @($state.Checks | Where-Object State -eq 'fail').Count 'failed checks'
        Assert-Equal 'ORIGINAL-GEN' (Get-TestFile (Join-Path $game 'build-kit\recomp\gen.py'))
        Assert-Equal 0 @(Get-ChildItem -LiteralPath (Join-Path $game 'build-kit') -Recurse -Filter '*.orig').Count
    }

    Test-ZgwCase 'a missing build file blocks installation and launch' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-missing')
        Remove-Item -LiteralPath (Resolve-Path (Join-Path $game 'build-kit\recomp\gen.py')).Path
        Assert-Equal $false (Test-ZgwGameFolder $game).Ok
        Assert-Contains (Get-ZgwInstallState -Game $game).NextStep 'recomp\gen.py'
    }

    Test-ZgwCase 'uninstall removes the mod and keeps other mods' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-uninstall')
        Invoke-ZgwInstall -Source $exportParent -Game $game -Log $null -ScriptRoot $scriptRoot | Out-Null
        Assert-True (Test-Path -LiteralPath (Join-Path $game 'mods\ZGW')) 'installed'
        $result = Invoke-ZgwUninstall -Game $game -Log $null -ScriptRoot $scriptRoot
        Assert-True $result.Ok 'Ok'
        Assert-True $result.ModRemoved 'removed'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $game 'mods\ZGW'))) 'mod folder gone'
        Assert-True (Test-Path -LiteralPath (Join-Path $game 'mods\Cheats\keep.txt')) 'other mods untouched'
    }
    Test-ZgwCase 'uninstall refuses to delete a folder that is not the mod' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-uninstall-odd')
        New-Item -ItemType Directory -Force -Path (Join-Path $game 'mods\ZGW') | Out-Null
        Set-TestFile (Join-Path $game 'mods\ZGW\notes.txt') 'not a mod'
        Assert-Throws { Invoke-ZgwUninstall -Game $game -Log $null -ScriptRoot $scriptRoot } 'does not look like'
        Assert-True (Test-Path -LiteralPath (Join-Path $game 'mods\ZGW\notes.txt')) 'folder kept'
    }
    Test-ZgwCase 'uninstall needs a game folder' {
        Assert-Throws { Invoke-ZgwUninstall -Game '' -Log $null -ScriptRoot $scriptRoot } 'Choose your TotK Recomp folder'
    }

    Test-ZgwCase 'settings survive a save and load' {
        $settingsPath = Join-Path $tempRoot 'settings\settings.json'
        Save-ZgwSettings -Path $settingsPath -Source 'S:\merge' -Game 'G:\TotK' -LaunchGame $true
        $settings = Get-ZgwSettings -Path $settingsPath
        Assert-Equal 'S:\merge' $settings.Source 'source'
        Assert-Equal 'G:\TotK' $settings.Game 'game'
        Assert-Equal $true $settings.LaunchGame 'launch'
    }
    Test-ZgwCase 'free space is reported for a real folder' {
        $free = Get-ZgwFreeSpace -Path $tempRoot
        Assert-True ($null -ne $free) 'free space object'
        Assert-True ($free.Free -gt 0) 'free bytes'
    }
    Test-ZgwCase 'sizes are formatted' {
        Assert-Contains (Format-ZgwSize 12345678) 'MB'
        Assert-Contains (Format-ZgwSize 1234567890) 'GB'
    }
    Test-ZgwCase 'the last TKMM merge folder is read from TKMM settings' {
        $savedLocalAppData = $env:LOCALAPPDATA
        try {
            $env:LOCALAPPDATA = $tempRoot
            $tkmmFolder = Join-Path $tempRoot 'tkmm2'
            New-Item -ItemType Directory -Force -Path $tkmmFolder | Out-Null
            $config = @{ MergeOutput = $exportParent } | ConvertTo-Json
            Set-Content -LiteralPath (Join-Path $tkmmFolder 'Config.json') -Value $config -Encoding UTF8
            Assert-Equal $titleRoot (Get-ZgwTkmmMergeOutput) 'merge output'
        } finally {
            $env:LOCALAPPDATA = $savedLocalAppData
        }
    }
    Test-ZgwCase 'install info reads the game version' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'game-info')
        $info = Get-ZgwInstallInfo -Path $game
        Assert-Equal '1.4.0' $info.Version 'version'
        Assert-True $info.VersionSupported 'supported'
        Assert-Equal $false $info.HasMod 'mod flag'
    }

    Test-ZgwCase 'the plugin verdict is read: accepted plugins, their hooks and the module names' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'verdict-ok')
        New-TestMod -Game $game | Out-Null
        Set-TestFile (Join-Path $game 'build-cache\plugins.status') ("8A5F7F9B`tBBBB2222`tplugin`t-`tplugin0, 142 hooks")
        $verdict = Get-ZgwPluginVerdict -Game $game
        Assert-True $verdict.Present 'present'
        Assert-Equal 'plugin' $verdict.Kind 'kind'
        Assert-Equal 142 $verdict.Hooks 'hooks'
        Assert-Equal 'plugin0' ($verdict.Modules -join ',') 'modules'
    }
    Test-ZgwCase 'the plugin verdict is read: a refused plugin keeps its reason' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'verdict-bad')
        New-TestMod -Game $game | Out-Null
        Set-TestFile (Join-Path $game 'build-cache\plugins.status') ("8A5F7F9B`tBBBB2222`tunsupported`t-`tthe code cave at main+2B19FD0 has a branch or pc-relative instruction")
        $verdict = Get-ZgwPluginVerdict -Game $game
        Assert-Equal 'unsupported' $verdict.Kind 'kind'
        Assert-Contains $verdict.Reason 'code cave' 
    }
    Test-ZgwCase 'other mods cannot supply or override the ZGW verdict' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'other-mod')
        New-TestMod -Game $game | Out-Null
        $status = Join-Path $game 'build-cache\plugins.status'
        $other = "AAAA1111`tBBBB2222`tunsupported`t-`tother plugin"
        Set-TestFile $status $other
        Assert-Equal $false (Get-ZgwPluginVerdict -Game $game).Present
        Set-TestFile (Join-Path $game 'build-cache\plugins.stale') $other
        Set-TestFile $status ("$other`n8A5F7F9B`tBBBB2222`tplugin`t-`tplugin0, 142 hooks")
        $verdict = Get-ZgwPluginVerdict -Game $game
        Assert-Equal 'plugin' $verdict.Kind
        Assert-Equal $false $verdict.Stale
    }
    Test-ZgwCase 'the plugin verdict is read: no file means no verdict' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'verdict-none')
        Remove-Item -LiteralPath (Join-Path $game 'build-cache\plugins.status') -Force
        $verdict = Get-ZgwPluginVerdict -Game $game
        Assert-Equal $false $verdict.Present 'present'
        Assert-Equal '' $verdict.Kind 'kind'
    }
    Test-ZgwCase 'the installed mod names its game update from the product number' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'mod-143')
        New-TestMod -Game $game -Product '140' -BuildId '277178B7DBA1B6D4' | Out-Null
        $mod = Get-ZgwModState -Game $game
        Assert-True $mod.Installed 'installed'
        Assert-Equal '1.4.3' $mod.Update 'game update'
        Assert-True $mod.HasPlugin 'has plugin'
        Assert-Equal 5 $mod.Files 'files'
    }
    Test-ZgwCase 'the installed mod names its game update without an ips file too' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'mod-121')
        $mod = New-TestMod -Game $game -Product '110'
        Remove-Item -LiteralPath (Join-Path $mod 'exefs\9B4E43650501A4D4489B4BBFDB740F26AF3CF850.ips') -Force
        $state = Get-ZgwModState -Game $game
        Assert-Equal '1.2.1' $state.Update 'game update'
        Assert-Contains $state.Evidence 'product number 110'
    }

    # --- the check report ---------------------------------------------------------------------------------

    Test-ZgwCase 'check: a healthy 1.4.3 install needs nothing' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'check-ok') -Version '1.5-custom+c27f65a'
        Set-TestFile (Join-Path $game 'totk-install.json') '{"version":"1.4.3","release":"1.2-custom+c27f65a"}'
        New-TestMod -Game $game -Product '140' -BuildId '277178B7DBA1B6D4' | Out-Null
        Set-TestFile (Join-Path $game 'build-cache\plugins.status') ("8A5F7F9B`tB5574096`tplugin`t-`tplugin0, 142 hooks")
        $state = Get-ZgwInstallState -Game $game -ScriptRoot $scriptRoot
        Assert-True $state.Ok 'Ok'
        Assert-Equal 'ok' $state.NextKind 'next kind'
        Assert-Equal '1.4.3' $state.GameUpdate 'game update'
        Assert-Equal '1.4.3' $state.Mod.Update 'mod update'
        Assert-Contains $state.NextStep 'accepted the ZGW plugin'
        $text = (@(Format-ZgwInstallState -State $state)) -join "`n"
        Assert-Contains $text 'accepted as plugin0, 142 hooks'
        Assert-Contains $text 'Next:'
    }
    Test-ZgwCase 'check: an install with no verdict yet says to start the game' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'check-todo') -Version '1.4-custom+3f00e4c'
        Set-TestFile (Join-Path $game 'totk-install.json') '{"version":"1.2.1"}'
        New-TestMod -Game $game -Product '110' | Out-Null
        Remove-Item -LiteralPath (Join-Path $game 'build-cache\plugins.status') -Force
        $state = Get-ZgwInstallState -Game $game -ScriptRoot $scriptRoot
        Assert-Equal $false $state.Ok 'Ok'
        Assert-Equal 'todo' $state.NextKind 'next kind'
        Assert-Contains $state.NextStep 'Start totk.exe'
    }
    Test-ZgwCase 'check: a mod made for another game update fails' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'check-mismatch')
        Set-TestFile (Join-Path $game 'totk-install.json') '{"version":"1.2.1"}'
        New-TestMod -Game $game -Product '140' -BuildId '277178B7DBA1B6D4' | Out-Null
        $state = Get-ZgwInstallState -Game $game -ScriptRoot $scriptRoot
        Assert-Equal 'fail' $state.NextKind 'next kind'
        Assert-Contains $state.NextStep 'made for game 1.4.3'
    }
    Test-ZgwCase 'check: an install without the mod says how to install it' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'check-nomod')
        $state = Get-ZgwInstallState -Game $game -ScriptRoot $scriptRoot
        Assert-Equal 'todo' $state.NextKind 'next kind'
        Assert-Contains $state.NextStep '1-Build-ZGW-Mod.ps1'
    }
    Test-ZgwCase 'check: content without the plugin is a failure, not a note' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'check-noplugin')
        New-TestMod -Game $game -NoPlugin | Out-Null
        $state = Get-ZgwInstallState -Game $game -ScriptRoot $scriptRoot
        Assert-Equal 'fail' $state.NextKind 'next kind'
        Assert-Contains $state.NextStep 'crashes'
    }
    Test-ZgwCase 'check: a refused plugin says so and offers no workaround' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'check-refused')
        Set-TestFile (Join-Path $game 'totk-install.json') '{"version":"1.2.1"}'
        New-TestMod -Game $game -Product '110' | Out-Null
        Set-TestFile (Join-Path $game 'build-cache\plugins.status') ("8A5F7F9B`tBBBB2222`tunsupported`t-`tthe code cave at main+2B19FD0 has a branch")
        $state = Get-ZgwInstallState -Game $game -ScriptRoot $scriptRoot
        Assert-Equal 'fail' $state.NextKind 'next kind'
        Assert-Contains $state.NextStep 'refused'
        Assert-Contains $state.NextStep 'crashes the game without its code'
    }
    Test-ZgwCase 'check: the rebuild gate is reported and cleared first' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'check-gate')
        New-TestMod -Game $game -Product '110' | Out-Null
        Set-TestFile (Join-Path $game 'build-cache\rebuild.skip') 'blocked'
        $state = Get-ZgwInstallState -Game $game -ScriptRoot $scriptRoot
        Assert-Equal 'todo' $state.NextKind 'next kind'
        Assert-Equal $false $state.CanLaunch
        Assert-Contains $state.NextStep 'rebuild.skip'
    }
    Test-ZgwCase 'check: an unsupported release fails before anything else' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'check-release') -Version '0.5.2+0123abc'
        $state = Get-ZgwInstallState -Game $game -ScriptRoot $scriptRoot
        Assert-Equal 'fail' $state.NextKind 'next kind'
        Assert-Contains $state.NextStep '1.4 or newer'
    }
    Test-ZgwCase 'check: a folder that is not an install fails with the reason' {
        $state = Get-ZgwInstallState -Game $emptyFolder -ScriptRoot $scriptRoot
        Assert-Equal 'fail' $state.NextKind 'next kind'
        Assert-Contains $state.NextStep 'totk.exe'
    }

    # --- what an install keeps and what it clears ---------------------------------------------------------

    Test-ZgwCase 'a romfs-only re-install keeps the plugin verdict' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'keep-verdict')
        Invoke-ZgwInstall -Source $exportParent -Game $game -Log $null -ScriptRoot $scriptRoot | Out-Null
        Set-TestFile (Join-Path $game 'build-cache\plugins.status') ("8A5F7F9B`tBBBB2222`tplugin`t-`tplugin0, 103 hooks")
        # A new merge with one more romfs file and the same code.
        $second = Join-Path $tempRoot 'export-more'
        New-TestExport -Root $second | Out-Null
        Set-TestFile (Join-Path (Join-Path $second 'atmosphere\contents\0100F2C0115B6000') 'RomfsLiteEX\TKMM001\Data\new.bin') 'NEW'
        $result = Invoke-ZgwInstall -Source $second -Game $game -Log $null -ScriptRoot $scriptRoot
        Assert-Equal $false $result.PluginsChanged 'plugins changed'
        Assert-Equal 'plugin0, 103 hooks' ((Get-Content -LiteralPath (Join-Path $game 'build-cache\plugins.status') -Raw).Split("`t")[4].Trim()) 'verdict kept'
        Assert-Contains $result.Message 'no rebuild'
    }
    Test-ZgwCase 'a new plugin clears the plugin verdict' {
        $game = New-TestGame -Root (Join-Path $tempRoot 'clear-verdict')
        Invoke-ZgwInstall -Source $exportParent -Game $game -Log $null -ScriptRoot $scriptRoot | Out-Null
        Set-TestFile (Join-Path $game 'build-cache\plugins.status') ("8A5F7F9B`tBBBB2222`tplugin`t-`tplugin0, 103 hooks")
        $second = Join-Path $tempRoot 'export-newcode'
        New-TestExport -Root $second | Out-Null
        Set-TestFile (Join-Path (Join-Path $second 'atmosphere\contents\0100F2C0115B6000') 'exefs\subsdk3') 'ZGW plugin, a newer build'
        $result = Invoke-ZgwInstall -Source $second -Game $game -Log $null -ScriptRoot $scriptRoot
        Assert-Equal $true $result.PluginsChanged 'plugins changed'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $game 'build-cache\plugins.status'))) 'verdict cleared'
    }

    # --- the command line -----------------------------------------------------------------------------------

    Test-ZgwCase 'the Check command exits 0 on a healthy install and 1 when work is left' {
        $powershellExe = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
        $build = Join-Path $scriptRoot '1-Build-ZGW-Mod.ps1'
        $healthy = New-TestGame -Root (Join-Path $tempRoot 'cli-ok') -Version '1.5-custom+c27f65a'
        Set-TestFile (Join-Path $healthy 'totk-install.json') '{"version":"1.4.3"}'
        New-TestMod -Game $healthy -Product '140' -BuildId '277178B7DBA1B6D4' | Out-Null
        Set-TestFile (Join-Path $healthy 'build-cache\plugins.status') ("8A5F7F9B`tB5574096`tplugin`t-`tplugin0, 142 hooks")
        $out = @(& $powershellExe -NoProfile -ExecutionPolicy Bypass -File $build -Check $healthy 2>&1 | ForEach-Object { [string]$_ })
        Assert-Equal 0 $LASTEXITCODE ('exit code for a healthy install: ' + ($out -join ' '))
        Assert-Contains ($out -join "`n") 'accepted as plugin0, 142 hooks'

        $todo = New-TestGame -Root (Join-Path $tempRoot 'cli-todo')
        New-TestMod -Game $todo -Product '110' | Out-Null
        Remove-Item -LiteralPath (Join-Path $todo 'build-cache\plugins.status') -Force
        $out = @(& $powershellExe -NoProfile -ExecutionPolicy Bypass -File $build -Check -Game $todo 2>&1 | ForEach-Object { [string]$_ })
        Assert-Equal 1 $LASTEXITCODE ('exit code when work is left: ' + ($out -join ' '))
        Assert-Contains ($out -join "`n") 'Next: Start totk.exe'
    }
    Test-ZgwCase 'the DetectOnly command names the game update and changes nothing' {
        $powershellExe = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
        $build = Join-Path $scriptRoot '1-Build-ZGW-Mod.ps1'
        $out = @(& $powershellExe -NoProfile -ExecutionPolicy Bypass -File $build -Source $exportParent -DetectOnly 2>&1 | ForEach-Object { [string]$_ })
        Assert-Equal 0 $LASTEXITCODE 'exit code'
        Assert-Contains ($out -join "`n") 'game update 1.2.1'
    }
} finally {
    if (Test-Path -LiteralPath $tempRoot) {
        try { Remove-Item -LiteralPath $tempRoot -Recurse -Force -ErrorAction Stop } catch { }
    }
}

Write-Host ''
if ($script:failed -eq 0) {
    Write-Host ('All ' + $script:passed + ' tests passed.') -ForegroundColor Green
    exit 0
}
Write-Host ($script:failed.ToString() + ' of ' + ($script:passed + $script:failed) + ' tests failed.') -ForegroundColor Red
exit 1
