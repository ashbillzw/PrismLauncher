# SPDX-License-Identifier: GPL-3.0-only
# Run from a fresh .niijima-update-* directory inside the installation.
param([int]$ParentId, [string]$Archive, [string]$DataDir, [string]$Version, [string]$Digest)
$ErrorActionPreference = 'Stop'
$work = $PSScriptRoot
$root = Split-Path -Parent $work
$exe = Join-Path $root 'niijima-launcher.exe'
$stage = Join-Path $work 'new'
$backup = Join-Path $work 'old'
$files = [Collections.Generic.List[string]]::new()
$changed = [Collections.Generic.List[string]]::new()
$cleanup = $false
$lock = $null
$logPath = Join-Path $DataDir 'logs\niijima-update.log'

function Write-UpdateLog($message) {
    try { [IO.File]::AppendAllText($logPath, "$(Get-Date -Format o) $message" + [Environment]::NewLine) } catch {}
}

function Start-UpdatedLauncher([string]$state) {
    $info = [Diagnostics.ProcessStartInfo]::new()
    $info.FileName = $exe
    $info.WorkingDirectory = $root
    $info.UseShellExecute = $false
    $info.Arguments = '--dir "' + $DataDir.Replace('\','/') + '"'
    $info.EnvironmentVariables['NIIJIMA_UPDATE_STATE'] = $state
    return [Diagnostics.Process]::Start($info)
}

function Expand-Update {
    Add-Type -AssemblyName System.IO.Compression
    $stream = [IO.File]::OpenRead($Archive)
    try {
        if ($Digest) {
            $hash = [Security.Cryptography.SHA256]::Create()
            try { $actual = [BitConverter]::ToString($hash.ComputeHash($stream)).Replace('-','') }
            finally { $hash.Dispose() }
            if ($actual -ne $Digest) { throw 'Archive changed after download' }
            $stream.Position = 0
        }
        $zip = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Read)
        try {
            $size = 0L
            foreach ($item in $zip.Entries) {
                $name = $item.FullName
                if ($name -notmatch '\A(?:niijima-launcher(?:_filelink)?\.exe|[a-z0-9_.-]+\.dll|jars/[a-z0-9_.-]+\.jar|(?:iconengines|imageformats|platforms|styles|tls)/[a-z0-9_.-]+\.dll|translations/[a-z0-9_.-]+\.qm)\z' -or
                    $name -match '(?:^|/)(?:con|prn|aux|nul|com[0-9]|lpt[0-9])\.' -or $files -contains $name) {
                    throw "Unexpected runtime file: $name"
                }
                $size += $item.Length
                if ($size -gt 1GB -or $files.Count -ge 4096) { throw 'Runtime too large' }
                $target = Join-Path $root $name
                foreach ($path in @((Split-Path -Parent $target), $target)) {
                    if ((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                        throw "Linked destination: $path"
                    }
                }
                $path = Join-Path $stage $name
                [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path))
                $output = [IO.File]::Open($path, 'CreateNew', 'Write')
                try {
                    $inputStream = $item.Open()
                    try { $inputStream.CopyTo($output) } finally { $inputStream.Dispose() }
                    if ($output.Length -ne $item.Length) { throw "Truncated file: $name" }
                } finally { $output.Dispose() }
                $files.Add($name)
            }
        } finally { $zip.Dispose() }
    } finally { $stream.Dispose() }
    if ($files -notcontains 'niijima-launcher.exe') { throw 'Missing launcher executable' }
}

try {
    $parent = [Diagnostics.Process]::GetProcessById($ParentId)
    $lock = [IO.File]::Open((Join-Path $root '.niijima-update.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
    Expand-Update
    [IO.File]::WriteAllText((Join-Path $work 'prepared'), '1')
    if (!$parent.WaitForExit(120000) -or !(Test-Path -LiteralPath (Join-Path $work 'apply'))) { return }
    try {
        foreach ($name in $files) {
            $dest = Join-Path $root $name
            $old = Join-Path $backup $name
            $new = Join-Path $stage $name
            [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dest))
            if ([IO.File]::Exists($dest)) {
                [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($old))
                [IO.File]::Replace($new, $dest, $old)
            } else {
                [IO.File]::Move($new, $dest)
            }
            $changed.Add($name)
        }
        $child = Start-UpdatedLauncher (Split-Path -Leaf $work)
        $ready = Join-Path $work 'ready'
        $timeout = [Diagnostics.Stopwatch]::StartNew()
        while (!$child.HasExited -and $timeout.Elapsed.TotalSeconds -lt 90) {
            if ([IO.File]::Exists($ready)) {
                if ([IO.File]::ReadAllText($ready) -eq $Version) {
                    Write-UpdateLog "Started launcher $Version"
                    $cleanup = $true
                    return
                }
                break
            }
            Start-Sleep -Milliseconds 150
        }
        if (!$child.HasExited) {
            $child.Kill()
            $child.WaitForExit()
        }
        throw 'Launcher startup was not confirmed'
    } catch {
        Write-UpdateLog "Rolling back: $_"
        $changed.Reverse()
        foreach ($name in $changed) {
            $dest = Join-Path $root $name
            $old = Join-Path $backup $name
            if ([IO.File]::Exists($old)) { [IO.File]::Copy($old, $dest, $true) }
            else { [IO.File]::Delete($dest) }
        }
        [void](Start-UpdatedLauncher 'rollback')
        $cleanup = $true
    }
} catch {
    Write-UpdateLog "Update failed: $_. Work directory: $work"
    [IO.File]::WriteAllText((Join-Path $work 'failed'), '1')
    exit 1
} finally {
    if ($lock) { $lock.Dispose() }
    if ($cleanup -and (Split-Path -Leaf $work) -match '^\.niijima-update-[a-zA-Z0-9]{6}$') {
        [IO.Directory]::Delete($work, $true)
    }
}
