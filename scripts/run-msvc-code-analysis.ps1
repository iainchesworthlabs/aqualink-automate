<#
.SYNOPSIS
    Run MSVC C++ Code Analysis (cl.exe /analyze) over every translation unit of a
    CMake build tree and merge the per-file SARIF logs into one SARIF file.

.DESCRIPTION
    First-party replacement for the third-party microsoft/msvc-code-analysis-action
    (last released 2023-07, declares a Node 16 runtime, uses the deprecated
    ::set-output command). It does the same job directly:

      1. reads <BuildDir>/compile_commands.json (CMAKE_EXPORT_COMPILE_COMMANDS is ON
         in the root CMakeLists.txt, and the Ninja generator the presets use emits it)
      2. skips translation units under -IgnoredPaths
      3. re-runs each remaining cl.exe command line with `/analyze:only` plus a
         ruleset, writing one SARIF log per translation unit (nothing is compiled
         to an object file, so the build tree is left untouched)
      4. merges the per-file logs into a single SARIF document, de-duplicating
         identical results (a header finding is otherwise reported once per
         translation unit that includes it)

    Header findings: include directories under -IgnoredPaths are demoted to
    `/external:I` and system headers are excluded (`/external:W0`,
    `/analyze:external-`, CAExcludePath), so third-party code is not analysed. This
    matches the behaviour of the action it replaces.

    Must run from a Visual Studio developer environment (INCLUDE/LIB set), the same
    requirement the build step already has. Works on Windows PowerShell 5.1 AND
    PowerShell 7: the self-hosted Windows runner image ships only 5.1, so keep this
    file free of 7-only syntax (no ForEach-Object -Parallel, ??, ternary, &&) and
    ASCII-only (5.1 reads a BOM-less script as ANSI).

    When running under GitHub Actions the path of the merged SARIF is written to the
    step output `sarif` (via $GITHUB_OUTPUT), which the later upload steps consume.

.PARAMETER BuildDir
    Configured CMake build directory containing compile_commands.json.

.PARAMETER SourceRoot
    Repository root; -IgnoredPaths and a repo-relative -Ruleset resolve against it.
    Defaults to the parent of this script's directory.

.PARAMETER Ruleset
    Ruleset to apply. A path (absolute or SourceRoot-relative) wins; otherwise the
    name is looked up in the "Rule Sets" directory shipped with the Visual Studio
    that owns the compiler. Default: NativeRecommendedRules.ruleset.

.PARAMETER IgnoredPaths
    Directories (absolute or SourceRoot-relative) whose translation units are not
    analysed and whose headers are treated as external. ';' or ',' separated
    strings are accepted as well as arrays.

.PARAMETER OutputPath
    Where to write the merged SARIF. Default: <BuildDir>/results.sarif.

.PARAMETER Parallelism
    Concurrent cl.exe processes. 0 (default) = min(CPUs/2, RAM-GB/4), at least 1.

.PARAMETER TimeoutSeconds
    Per-translation-unit timeout; a TU that exceeds it is killed and counts as failed.

.PARAMETER Include
    Only analyse translation units whose SourceRoot-relative path matches one of
    these wildcard patterns (for example 'src/jandy/devices/*'). For local runs.

.PARAMETER Limit
    Stop after this many translation units (0 = all). For local runs.

.PARAMETER KeepTemp
    Keep the per-translation-unit SARIF/log directory instead of deleting it.

.EXAMPLE
    # From a VS developer shell, after configuring + building the Release preset:
    ./scripts/run-msvc-code-analysis.ps1 -BuildDir build/config-windows-msvc `
        -IgnoredPaths deps, src/version, test

.EXAMPLE
    # Quick local subset
    ./scripts/run-msvc-code-analysis.ps1 -BuildDir build/config-windows-msvc `
        -IgnoredPaths deps, test -Include 'src/jandy/devices/lights_device.cpp'
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$BuildDir,

    [string]$SourceRoot,

    [string]$Ruleset = 'NativeRecommendedRules.ruleset',

    [string[]]$IgnoredPaths = @(),

    [string]$OutputPath,

    [int]$Parallelism = 0,

    [int]$TimeoutSeconds = 1800,

    [string[]]$Include = @(),

    [int]$Limit = 0,

    [switch]$KeepTemp
)

$ErrorActionPreference = 'Stop'

$IsGitHubActions = ($env:GITHUB_ACTIONS -eq 'true')

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

function Write-Annotation([string]$Level, [string]$Message) {
    if ($IsGitHubActions) {
        # Workflow commands are single-line; escape the three characters that matter.
        $m = $Message.Replace('%', '%25').Replace("`r", '%0D').Replace("`n", '%0A')
        Write-Host "::${Level}::$m"
    }
    else {
        Write-Host "${Level}: $Message"
    }
}

function Get-FullPath([string]$Path, [string]$Base) {
    if (-not [System.IO.Path]::IsPathRooted($Path)) {
        $Path = Join-Path $Base $Path
    }
    return [System.IO.Path]::GetFullPath($Path).TrimEnd('\', '/')
}

function Test-UnderPath([string]$Path, [string[]]$Roots) {
    foreach ($root in $Roots) {
        if ($Path.Equals($root, [System.StringComparison]::OrdinalIgnoreCase) -or
            $Path.StartsWith($root + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
            return $true
        }
    }
    return $false
}

# Split a Windows command line into arguments using the CommandLineToArgvW rules
# (the same rules cl.exe's own CRT applies), so quoted include paths / defines that
# contain spaces or embedded quotes survive the round trip.
function ConvertTo-ArgumentList([string]$CommandLine) {
    $list = New-Object System.Collections.Generic.List[string]
    $sb = New-Object System.Text.StringBuilder
    $inQuotes = $false
    $started = $false
    $n = $CommandLine.Length
    $i = 0
    while ($i -lt $n) {
        $c = $CommandLine[$i]
        if ($c -eq '\') {
            $slashes = 0
            while ($i -lt $n -and $CommandLine[$i] -eq '\') { $slashes++; $i++ }
            if ($i -lt $n -and $CommandLine[$i] -eq '"') {
                [void]$sb.Append([char]'\', [int][Math]::Floor($slashes / 2))
                if ($slashes % 2 -eq 1) {
                    [void]$sb.Append('"')
                    $i++
                }
            }
            else {
                [void]$sb.Append([char]'\', $slashes)
            }
            $started = $true
            continue
        }
        if ($c -eq '"') {
            $inQuotes = -not $inQuotes
            $started = $true
            $i++
            continue
        }
        if ((-not $inQuotes) -and [char]::IsWhiteSpace($c)) {
            if ($started) {
                $list.Add($sb.ToString())
                [void]$sb.Clear()
                $started = $false
            }
            $i++
            continue
        }
        [void]$sb.Append($c)
        $started = $true
        $i++
    }
    if ($started) { $list.Add($sb.ToString()) }
    return , $list.ToArray()
}

# Inverse of the above for ONE argument: quote it so that CommandLineToArgvW (and
# therefore cl.exe) reads back exactly the original string.
function ConvertTo-QuotedArgument([string]$Argument) {
    if ($Argument.Length -gt 0 -and $Argument.IndexOfAny([char[]]@(' ', "`t", '"')) -lt 0) {
        return $Argument
    }
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append('"')
    $slashes = 0
    foreach ($c in $Argument.ToCharArray()) {
        if ($c -eq '\') {
            $slashes++
        }
        elseif ($c -eq '"') {
            [void]$sb.Append([char]'\', $slashes * 2 + 1)
            [void]$sb.Append('"')
            $slashes = 0
        }
        else {
            if ($slashes -gt 0) { [void]$sb.Append([char]'\', $slashes) }
            $slashes = 0
            [void]$sb.Append($c)
        }
    }
    if ($slashes -gt 0) { [void]$sb.Append([char]'\', $slashes * 2) }
    [void]$sb.Append('"')
    return $sb.ToString()
}

# ---------------------------------------------------------------------------
# Inputs
# ---------------------------------------------------------------------------

if ([string]::IsNullOrWhiteSpace($SourceRoot)) {
    $SourceRoot = Split-Path -Parent $PSScriptRoot
}
$SourceRoot = Get-FullPath $SourceRoot (Get-Location).Path
$BuildDir = Get-FullPath $BuildDir (Get-Location).Path

$compileCommandsPath = Join-Path $BuildDir 'compile_commands.json'
if (-not (Test-Path -LiteralPath $compileCommandsPath)) {
    throw "compile_commands.json not found in '$BuildDir'. Configure the project first (Ninja generator; CMAKE_EXPORT_COMPILE_COMMANDS is ON in the root CMakeLists.txt)."
}

if ([string]::IsNullOrWhiteSpace($env:INCLUDE)) {
    throw "INCLUDE is not set. Run from a Visual Studio developer environment (Launch-VsDevShell.ps1, or the setup-msvc-env action in CI)."
}

if ([string]::IsNullOrWhiteSpace($OutputPath)) {
    $OutputPath = Join-Path $BuildDir 'results.sarif'
}
$OutputPath = Get-FullPath $OutputPath (Get-Location).Path
$outputDir = Split-Path -Parent $OutputPath
if (-not (Test-Path -LiteralPath $outputDir)) {
    New-Item -ItemType Directory -Force -Path $outputDir | Out-Null
}

# Accept both arrays and ';'/','-joined strings (the latter is what a plain
# `-File script.ps1 -IgnoredPaths a,b` invocation delivers).
$ignoredRoots = @()
foreach ($entry in $IgnoredPaths) {
    foreach ($part in ($entry -split '[;,]')) {
        if (-not [string]::IsNullOrWhiteSpace($part)) {
            $ignoredRoots += (Get-FullPath $part.Trim() $SourceRoot)
        }
    }
}

if ($Parallelism -le 0) {
    $cpus = [Environment]::ProcessorCount
    $ramGb = 8
    try {
        $ramGb = [Math]::Floor((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB)
    }
    catch {
        Write-Verbose "Could not read physical memory ($($_.Exception.Message)); assuming $ramGb GB."
    }
    # /analyze is memory-hungry (a heavy Boost.Asio/Beast TU can need a few GB), and
    # the big Windows runner is a single shared machine, so leave headroom.
    $Parallelism = [int][Math]::Max(1, [Math]::Min([Math]::Floor($cpus / 2), [Math]::Floor($ramGb / 4)))
}

# ---------------------------------------------------------------------------
# Collect translation units
# ---------------------------------------------------------------------------

Write-Host "Reading $compileCommandsPath"
$compileCommands = Get-Content -LiteralPath $compileCommandsPath -Raw | ConvertFrom-Json

$sourceExtensions = @('.c', '.cc', '.cpp', '.cxx')
$units = New-Object System.Collections.Generic.List[object]
$seen = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)
$skippedIgnored = 0
$skippedOther = 0

foreach ($entry in $compileCommands) {
    $commandLine = $entry.command
    if ([string]::IsNullOrEmpty($commandLine) -and $entry.arguments) {
        $commandLine = (@($entry.arguments) | ForEach-Object { ConvertTo-QuotedArgument $_ }) -join ' '
    }
    if ([string]::IsNullOrEmpty($commandLine)) { $skippedOther++; continue }

    $tokens = ConvertTo-ArgumentList $commandLine
    $compiler = $tokens[0]
    # compile_commands.json also lists rc.exe / assembler steps; only cl.exe is analysed.
    if (-not ([System.IO.Path]::GetFileName($compiler)).Equals('cl.exe', [System.StringComparison]::OrdinalIgnoreCase)) {
        $skippedOther++
        continue
    }

    $workDir = $entry.directory
    if ([string]::IsNullOrWhiteSpace($workDir)) { $workDir = $BuildDir }
    $source = Get-FullPath $entry.file $workDir
    if ($sourceExtensions -notcontains ([System.IO.Path]::GetExtension($source).ToLowerInvariant())) {
        $skippedOther++
        continue
    }
    if (Test-UnderPath $source $ignoredRoots) {
        $skippedIgnored++
        continue
    }

    if (Test-UnderPath $source @($SourceRoot)) {
        $display = $source.Substring($SourceRoot.Length + 1).Replace('\', '/')
    }
    else {
        $display = $source.Replace('\', '/')
    }

    if ($Include.Count -gt 0) {
        $matched = $false
        foreach ($pattern in $Include) {
            if ($display -like $pattern) { $matched = $true; break }
        }
        if (-not $matched) { $skippedOther++; continue }
    }

    # The same file+command can be listed twice (e.g. a source shared by two targets
    # with identical flags); analysing it twice only costs time.
    if (-not $seen.Add($source + '|' + $commandLine)) { $skippedOther++; continue }

    $units.Add([pscustomobject]@{
            Source   = $source
            Display  = $display
            Compiler = $compiler
            WorkDir  = $workDir
            Tokens   = $tokens
        })
    if ($Limit -gt 0 -and $units.Count -ge $Limit) { break }
}

Write-Host ("Translation units: {0} to analyse, {1} under ignored paths, {2} other entries skipped." -f $units.Count, $skippedIgnored, $skippedOther)
if ($units.Count -eq 0) {
    throw "No C/C++ translation units left to analyse in '$compileCommandsPath'."
}

# ---------------------------------------------------------------------------
# Locate the analysis engine and ruleset (relative to cl.exe, like the VS layout)
# ---------------------------------------------------------------------------
# <VS>\VC\Tools\MSVC\<ver>\bin\Host<arch>\<target>\cl.exe
#   engine : <...>\bin\Host<arch>\<host arch>\EspXEngine.dll
#   rulesets: <VS>\Team Tools\Static Analysis Tools\Rule Sets

$cl = $units[0].Compiler
$clDir = Split-Path -Parent $cl
$hostDir = Split-Path -Parent $clDir
$hostArch = (Split-Path -Leaf $hostDir) -replace '^(?i)Host', ''
$espXEngine = Join-Path (Join-Path $hostDir $hostArch) 'EspXEngine.dll'
if (-not (Test-Path -LiteralPath $espXEngine)) {
    Write-Annotation 'warning' "EspXEngine.dll not found at '$espXEngine'; relying on the compiler's default analysis plugin."
    $espXEngine = $null
}

$vsRoot = $cl
for ($up = 0; $up -lt 8; $up++) { $vsRoot = Split-Path -Parent $vsRoot }
$rulesetDir = Join-Path $vsRoot 'Team Tools\Static Analysis Tools\Rule Sets'
if (-not (Test-Path -LiteralPath $rulesetDir) -and $env:VSINSTALLDIR) {
    $rulesetDir = Join-Path $env:VSINSTALLDIR 'Team Tools\Static Analysis Tools\Rule Sets'
}
if (-not (Test-Path -LiteralPath $rulesetDir)) {
    Write-Annotation 'warning' "Visual Studio rule set directory not found (looked at '$rulesetDir')."
    $rulesetDir = $null
}

$rulesetPath = $null
if (-not [string]::IsNullOrWhiteSpace($Ruleset)) {
    $candidate = Get-FullPath $Ruleset $SourceRoot
    if (Test-Path -LiteralPath $candidate -PathType Leaf) {
        $rulesetPath = $candidate
    }
    elseif ($rulesetDir -and (Test-Path -LiteralPath (Join-Path $rulesetDir $Ruleset) -PathType Leaf)) {
        $rulesetPath = Join-Path $rulesetDir $Ruleset
    }
    else {
        throw "Ruleset '$Ruleset' not found under '$SourceRoot' or in the Visual Studio rule set directory '$rulesetDir'."
    }
    Write-Host "Ruleset: $rulesetPath"
}
else {
    Write-Annotation 'warning' 'No ruleset given; every analysis warning is enabled.'
}

Write-Host "Compiler: $cl"
Write-Host "Parallelism: $Parallelism"

# Environment shared by every cl.exe child (Start-Process inherits it).
#   CAEmitSarifLog : SARIF compatibility mode (GitHub rejects some SARIF 2.1.0 options)
#   CAExcludePath  : never report on the toolchain / Windows SDK headers
$env:CAEmitSarifLog = '1'
$excludePaths = @()
if ($env:CAExcludePath) { $excludePaths += $env:CAExcludePath }
$excludePaths += $env:INCLUDE
$env:CAExcludePath = $excludePaths -join ';'

# ---------------------------------------------------------------------------
# Build each analysis command line
# ---------------------------------------------------------------------------

$commonArgs = @('/analyze:only', '/analyze:quiet', '/analyze:log:format:sarif', '/nologo', '/external:W0', '/analyze:external-')
if ($espXEngine) { $commonArgs += "/analyze:plugin$espXEngine" }
if ($rulesetPath) {
    $commonArgs += "/analyze:ruleset$rulesetPath"
    if ($rulesetDir) { $commonArgs += "/analyze:rulesetdirectory$rulesetDir" }
}

# Flags that only matter when actually producing object code / PDBs / dependency
# info; /analyze:only generates none of it, and a shared /Fd PDB would be contended.
$dropPattern = '^[/-](c|FS|WX|MP\d*|showIncludes(:user)?|Fo.*|Fd.*|Fe.*)$'

$sarifDir = Join-Path ([System.IO.Path]::GetTempPath()) ('msvc-code-analysis-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $sarifDir | Out-Null

$index = 0
foreach ($unit in $units) {
    $index++
    $tokens = $unit.Tokens
    $filtered = New-Object System.Collections.Generic.List[string]
    for ($t = 1; $t -lt $tokens.Count; $t++) {
        $tok = $tokens[$t]
        if ($tok -match $dropPattern) { continue }

        # The translation unit itself is re-added last.
        if (-not $tok.StartsWith('/') -and -not $tok.StartsWith('-')) {
            if ((Get-FullPath $tok $unit.WorkDir).Equals($unit.Source, [System.StringComparison]::OrdinalIgnoreCase)) { continue }
        }

        # Include directories under an ignored path become external includes
        # (warnings from them are suppressed, and /analyze:external- skips them).
        if ($tok -match '^[/-]I(.*)$') {
            $incPath = $Matches[1]
            if ($incPath.Length -eq 0 -and ($t + 1) -lt $tokens.Count) {
                $t++
                $incPath = $tokens[$t]
            }
            if ($incPath.Length -gt 0 -and (Test-UnderPath (Get-FullPath $incPath $unit.WorkDir) $ignoredRoots)) {
                $filtered.Add("/external:I$incPath")
            }
            else {
                $filtered.Add("/I$incPath")
            }
            continue
        }

        $filtered.Add($tok)
    }

    $sarifPath = Join-Path $sarifDir ('{0:D5}.sarif' -f $index)
    $unitArgs = New-Object System.Collections.Generic.List[string]
    $unitArgs.AddRange($filtered)
    $unitArgs.AddRange([string[]]$commonArgs)
    $unitArgs.Add("/analyze:log$sarifPath")
    $unitArgs.Add($unit.Source)

    $unit | Add-Member -NotePropertyName ArgumentString -NotePropertyValue (($unitArgs | ForEach-Object { ConvertTo-QuotedArgument $_ }) -join ' ')
    $unit | Add-Member -NotePropertyName SarifPath -NotePropertyValue $sarifPath
    $unit | Add-Member -NotePropertyName StdoutPath -NotePropertyValue (Join-Path $sarifDir ('{0:D5}.out' -f $index))
    $unit | Add-Member -NotePropertyName StderrPath -NotePropertyValue (Join-Path $sarifDir ('{0:D5}.err' -f $index))
}

# ---------------------------------------------------------------------------
# Run the analysis (bounded process pool)
# ---------------------------------------------------------------------------

$failures = New-Object System.Collections.Generic.List[string]
$running = New-Object System.Collections.Generic.List[object]
$next = 0
$done = 0
$total = $units.Count
$clock = [System.Diagnostics.Stopwatch]::StartNew()

try {
    while ($next -lt $total -or $running.Count -gt 0) {
        while ($next -lt $total -and $running.Count -lt $Parallelism) {
            $unit = $units[$next]
            $next++
            $proc = Start-Process -FilePath $unit.Compiler `
                -ArgumentList $unit.ArgumentString `
                -WorkingDirectory $unit.WorkDir `
                -RedirectStandardOutput $unit.StdoutPath `
                -RedirectStandardError $unit.StderrPath `
                -NoNewWindow -PassThru
            # Windows PowerShell 5.1 only retains ExitCode if the handle is touched early.
            [void]$proc.Handle
            $running.Add([pscustomobject]@{ Unit = $unit; Process = $proc; Started = [DateTime]::UtcNow })
        }

        Start-Sleep -Milliseconds 200

        for ($r = $running.Count - 1; $r -ge 0; $r--) {
            $job = $running[$r]
            $proc = $job.Process
            $elapsed = ([DateTime]::UtcNow - $job.Started).TotalSeconds
            $timedOut = $false
            if (-not $proc.HasExited -and $elapsed -gt $TimeoutSeconds) {
                try { $proc.Kill() } catch { Write-Verbose "Kill failed: $($_.Exception.Message)" }
                [void]$proc.WaitForExit(10000)
                $timedOut = $true
            }
            if (-not $proc.HasExited) { continue }

            [void]$running.RemoveAt($r)
            $done++
            $unit = $job.Unit
            $exitCode = $proc.ExitCode
            if ($timedOut -or $exitCode -ne 0) {
                $reason = if ($timedOut) { "timed out after $TimeoutSeconds s" } else { "cl.exe exit code $exitCode" }
                $failures.Add($unit.Display)
                Write-Host ("[{0}/{1}] FAILED {2} ({3})" -f $done, $total, $unit.Display, $reason)
                $text = ''
                foreach ($log in @($unit.StdoutPath, $unit.StderrPath)) {
                    if (Test-Path -LiteralPath $log) { $text += [System.IO.File]::ReadAllText($log) }
                }
                if ($text.Trim().Length -gt 0) { Write-Host $text.TrimEnd() }
                Write-Annotation 'error' "MSVC code analysis failed to process $($unit.Display) ($reason)"
            }
            else {
                Write-Host ("[{0}/{1}] ok {2} ({3:N1}s)" -f $done, $total, $unit.Display, $elapsed)
            }
        }
    }
}
finally {
    # Aborted run (Ctrl+C / job cancel): do not leave analysis processes behind.
    foreach ($job in $running) {
        try { if (-not $job.Process.HasExited) { $job.Process.Kill() } } catch { Write-Verbose "Cleanup kill failed: $($_.Exception.Message)" }
    }
}
Write-Host ("Analysis finished in {0:N0}s." -f $clock.Elapsed.TotalSeconds)

# ---------------------------------------------------------------------------
# Merge
# ---------------------------------------------------------------------------

try {
    if ($failures.Count -gt 0) {
        # A partial analysis presented as complete is a false-negative factory; fail
        # (as the action did) rather than upload it.
        Write-Annotation 'error' ("MSVC code analysis failed on {0} of {1} translation units: {2}" -f $failures.Count, $total, (($failures | Select-Object -First 20) -join ', '))
        exit 1
    }

    $tool = $null
    $ruleDefinitions = New-Object System.Collections.Generic.List[object]
    $ruleIds = New-Object 'System.Collections.Generic.HashSet[string]'
    $results = New-Object System.Collections.Generic.List[object]
    $resultKeys = New-Object 'System.Collections.Generic.HashSet[string]'
    $missingLogs = New-Object System.Collections.Generic.List[string]
    $rawResults = 0

    foreach ($unit in $units) {
        $text = $null
        if (Test-Path -LiteralPath $unit.SarifPath) {
            $text = [System.IO.File]::ReadAllText($unit.SarifPath)
        }
        if ([string]::IsNullOrWhiteSpace($text)) {
            $missingLogs.Add($unit.Display)
            continue
        }
        $log = $text | ConvertFrom-Json
        foreach ($run in @($log.runs)) {
            if ($null -eq $tool) { $tool = $run.tool }
            foreach ($rule in @($run.tool.driver.rules)) {
                if ($rule -and $rule.id -and $ruleIds.Add([string]$rule.id)) { $ruleDefinitions.Add($rule) }
            }
            foreach ($result in @($run.results)) {
                if ($null -eq $result) { continue }
                $rawResults++
                $location = @($result.locations)[0]
                $physical = $null
                if ($location) { $physical = $location.physicalLocation }
                $uri = ''
                $line = ''
                $column = ''
                if ($physical) {
                    if ($physical.artifactLocation) { $uri = $physical.artifactLocation.uri }
                    if ($physical.region) { $line = $physical.region.startLine; $column = $physical.region.startColumn }
                }
                $key = '{0}|{1}|{2}|{3}|{4}' -f $result.ruleId, $uri, $line, $column, $result.message.text
                if ($resultKeys.Add($key)) {
                    # Per-file ruleIndex values are meaningless once rules are merged;
                    # GitHub resolves results by ruleId.
                    if ($result.PSObject.Properties['ruleIndex']) { $result.PSObject.Properties.Remove('ruleIndex') }
                    $results.Add($result)
                }
            }
        }
    }

    if ($missingLogs.Count -gt 0) {
        Write-Host ("{0} translation unit(s) produced no SARIF log (nothing to report): {1}" -f $missingLogs.Count, (($missingLogs | Select-Object -First 10) -join ', '))
    }
    if ($missingLogs.Count -eq $total) {
        throw "cl.exe succeeded for all $total translation units but none produced a SARIF log - is /analyze:log being honoured?"
    }

    if ($null -eq $tool) {
        $tool = [pscustomobject]@{ driver = [pscustomobject]@{ name = 'PREfast'; fullName = 'MSVC Code Analysis'; informationUri = 'https://aka.ms/cpp/ca' } }
    }
    if ($ruleDefinitions.Count -gt 0) {
        $tool.driver | Add-Member -NotePropertyName rules -NotePropertyValue $ruleDefinitions.ToArray() -Force
    }

    $merged = [ordered]@{
        version  = '2.1.0'
        '$schema' = 'https://schemastore.azurewebsites.net/schemas/json/sarif-2.1.0-rtm.5.json'
        runs     = @([ordered]@{ tool = $tool; results = $results.ToArray() })
    }
    $json = ConvertTo-Json -InputObject $merged -Depth 100 -Compress
    [System.IO.File]::WriteAllText($OutputPath, $json, (New-Object System.Text.UTF8Encoding $false))

    Write-Host ("Merged SARIF: {0} result(s) ({1} before de-duplication) -> {2}" -f $results.Count, $rawResults, $OutputPath)
    foreach ($group in ($results | Group-Object -Property ruleId | Sort-Object -Property Count -Descending)) {
        Write-Host ("  {0,-8} x{1}" -f $group.Name, $group.Count)
    }

    if ($env:GITHUB_OUTPUT) {
        [System.IO.File]::AppendAllText($env:GITHUB_OUTPUT, "sarif=$OutputPath`n", (New-Object System.Text.UTF8Encoding $false))
    }
    if ($env:GITHUB_STEP_SUMMARY) {
        $summary = "### MSVC code analysis`n`n- Translation units analysed: $total`n- Results (de-duplicated): $($results.Count)`n- Ruleset: $(if ($rulesetPath) { Split-Path -Leaf $rulesetPath } else { 'none' })`n"
        [System.IO.File]::AppendAllText($env:GITHUB_STEP_SUMMARY, $summary, (New-Object System.Text.UTF8Encoding $false))
    }
}
finally {
    if ($KeepTemp) {
        Write-Host "Per-file logs kept in $sarifDir"
    }
    else {
        Remove-Item -LiteralPath $sarifDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
