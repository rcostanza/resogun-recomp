<#
.SYNOPSIS
Builds the same artifacts .github/workflows/build.yml builds, on Windows or Linux: a quick build
then the release, debug and symbols packages (tools/package.py --zip). -Test also runs the tests.

.DESCRIPTION
One script for both platforms (Windows PowerShell or pwsh on Windows, pwsh on Linux), so a local
run produces the files CI uploads: out\<release>.zip, out\<release>-debug.zip and
out\<release>-symbols.zip on Windows; out\<release>-linux.tar.gz, out\<release>-linux-debug.tar.gz
and out\<release>-linux-symbols.tar.gz on Linux. dist\ and dist-debug\ hold the unpacked releases.
The workflow's uploads, release notes and publish steps are CI's, not this script's.

With no options it is just a build and both packages, minus the workflow's throwaway runner:

  * git submodule update --init --recursive --depth 1 --jobs 4, only when the submodules are
    missing (as build.sh itself does);
  * bash build.sh;
  * tools/package.py --zip and --zip --debug --out dist-debug. Windows first downloads the pinned
    embeddable Python (SHA-256 checked, cached under the temp folder) and ships it with --python.

-Test makes it the workflow job for this platform: build.sh --test (the runtime C tests and every
gpu *-test target) and cd tests && python -m unittest discover -p "test_*.py". A crashing test
would wait on a Windows Error Reporting dialog, so with -Test DontShowUI is set, as in the
workflow, and restored after. On Linux clang-18 is used when present (the CI compiler, Ubuntu
24.04's), and with -Test SDL_AUDIO_DRIVER=dummy is set, as the workflow's linux job does.

Options combine. -InstallDeps is off by default because a developer's toolchain is normally already
installed (docs/building.md), and the Linux installer needs apt/sudo and rebuilds SDL3 every run:

  .\build.ps1                        quick build and both packages on Windows
  pwsh ./build.ps1                   quick build and both packages on Linux
  .\build.ps1 -Clean                 remove out\ first (a full rebuild)
  .\build.ps1 -Test                  run the tests first (build.sh --test, the Python tests), as CI does
  .\build.ps1 -SkipPackage           build only: out\resogun[.exe] is the artifact
  .\build.ps1 -Linux                 the Linux artifact, from Windows: the workflow's linux job
                                     on Ubuntu 24.04 in WSL (default distro, as root) or Docker
                                     (-LinuxBackend Auto|Docker|Wsl; Auto prefers WSL); the guest
                                     always installs deps (ci-deps.sh), and -Clean/-Test/
                                     -SkipPackage apply to the guest build
  .\build.ps1 -InstallDeps           install the toolchain first: on Windows the CLANG64 packages
                                     into the existing MSYS2 (winget install MSYS2.MSYS2 if there
                                     is none); on Linux .github/scripts/ci-deps.sh (Ubuntu 24.04)
  .\build.ps1 -PythonEmbed ZIP|DIR   Windows: ship this embeddable Python instead of downloading it
  .\build.ps1 -SkipPythonEmbed       Windows: package without one (players then need Python 3.10+)
  -PythonEmbedUrl/-PythonEmbedSha256 override the pinned download (defaults: build.yml's env)

Needs, unless -InstallDeps provides them: MSYS2 CLANG64 and Python 3.10+ on Windows (docs/building.md;
found on PATH, else via the py launcher, else MSYS2's Python), or clang, python3 and the libraries
ci-deps.sh installs on Linux. Unlike build_windows.ps1 /
build_linux.sh there is no boot check: CI has no game dump either.
#>
param(
    [switch]$Clean,
    [switch]$Test,
    [switch]$SkipPackage,
    [switch]$Linux,
    [ValidateSet('Auto', 'Docker', 'Wsl')][string]$LinuxBackend = 'Auto',
    [switch]$InstallDeps,
    [string]$PythonEmbed,
    [switch]$SkipPythonEmbed,
    # python.org "Windows embeddable package (64-bit)"; keep in step with build.yml's env.
    [string]$PythonEmbedUrl = 'https://www.python.org/ftp/python/3.15.1/python-3.15.1-embed-amd64.zip',
    [string]$PythonEmbedSha256 = '352e232f25b5120508f11a6dfc1bd9076d3e70c30977d552a63338838c2ae8fb'
)
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot

# Windows PowerShell 5.1 has no $IsWindows/$IsLinux and only runs on Windows.
$onWindows = if ($PSVersionTable.PSVersion.Major -ge 6) { $IsWindows } else { $true }
$onLinux = if ($PSVersionTable.PSVersion.Major -ge 6) { $IsLinux } else { $false }
if (-not $onWindows -and -not $onLinux) { throw 'Windows or Linux only (like build.sh), with pwsh on Linux.' }
if ($PythonEmbed -and $SkipPythonEmbed) { throw 'Give -PythonEmbed or -SkipPythonEmbed, not both.' }
if ($onLinux -and $PythonEmbed) { throw '-PythonEmbed is Windows-only: on Linux the setup runs the system python3.' }
if ($Linux -and -not $onWindows) { throw '-Linux builds the Linux artifact from Windows; on Linux run pwsh ./build.ps1 without it.' }
if ($Linux -and ($PythonEmbed -or $SkipPythonEmbed)) { throw '-PythonEmbed/-SkipPythonEmbed are for the Windows artifact; the Linux packages ship no embeddable Python.' }

function Invoke-Checked([string]$what, [scriptblock]$block) {
    & $block
    if ($LASTEXITCODE -ne 0) { throw "$what failed (exit code $LASTEXITCODE)." }
}

function Resolve-Python([string]$name) {
    # PATH first (CI's setup-python lands there), skipping the WindowsApps alias stubs, which only
    # open the Store (the Store's own Python, in a WindowsApps subfolder, is real and kept). Then,
    # following build_windows.ps1's order, the py launcher (-3) and MSYS2's Python: a machine whose
    # PATH has only the stub still builds. Each candidate must run --version and be 3.10+.
    $candidates = @(
        Get-Command $name -All -ErrorAction SilentlyContinue |
            Where-Object { $_.Source -notlike '*\WindowsApps\python.exe' -and $_.Source -notlike '*\WindowsApps\python3.exe' } |
            ForEach-Object { @{ Exe = $_.Source; Prefix = @() } }
    )
    if ($onWindows) {
        if ($py = Get-Command py -ErrorAction SilentlyContinue) { $candidates += @{ Exe = $py.Source; Prefix = @('-3') } }
        $msysPython = "$msys2\clang64\bin\python.exe"
        if ($msys2 -and (Test-Path -LiteralPath $msysPython)) { $candidates += @{ Exe = $msysPython; Prefix = @() } }
    }
    foreach ($cand in $candidates) {
        $prefix = $cand.Prefix
        # The exit code before any pipeline: piping a native command through Select-Object loses it.
        $raw = & $cand.Exe @prefix --version 2>&1
        $exitCode = $LASTEXITCODE
        $version = [string]($raw | Select-Object -First 1)
        if ($exitCode -ne 0 -or $version -notmatch '^Python (\d+)\.(\d+)') { continue }
        if ([int]$Matches[1] -lt 3 -or ([int]$Matches[1] -eq 3 -and [int]$Matches[2] -lt 10)) { continue }
        return $cand
    }
    throw "Need $name (3.10 or newer) on PATH, via the py launcher, or in MSYS2 (docs/building.md)."
}

function Install-WindowsDeps {
    $msysBash = "$msys2\usr\bin\bash.exe"
    if (-not (Test-Path -LiteralPath $msysBash)) {
        throw "Need MSYS2 in $msys2 first: winget install MSYS2.MSYS2 (docs/building.md), then rerun with -InstallDeps."
    }
    # build.yml's setup-msys2 list (pacboy), expanded, plus its git/patch/make install line.
    $pkgs = @(
        'git', 'patch', 'make',
        'mingw-w64-clang-x86_64-toolchain', 'mingw-w64-clang-x86_64-cmake', 'mingw-w64-clang-x86_64-ninja',
        'mingw-w64-clang-x86_64-pkgconf', 'mingw-w64-clang-x86_64-python', 'mingw-w64-clang-x86_64-vulkan-headers',
        'mingw-w64-clang-x86_64-vulkan-loader', 'mingw-w64-clang-x86_64-vulkan-memory-allocator',
        'mingw-w64-clang-x86_64-glslang', 'mingw-w64-clang-x86_64-sdl3', 'mingw-w64-clang-x86_64-fmt',
        'mingw-w64-clang-x86_64-boost', 'mingw-w64-clang-x86_64-robin-map', 'mingw-w64-clang-x86_64-xxhash',
        'mingw-w64-clang-x86_64-zlib', 'mingw-w64-clang-x86_64-zydis', 'mingw-w64-clang-x86_64-nasm',
        'mingw-w64-clang-x86_64-spirv-tools', 'mingw-w64-clang-x86_64-spirv-headers',
        'mingw-w64-clang-x86_64-spirv-cross'
    )
    $env:MSYSTEM = 'CLANG64'
    $pacman = 'pacman -S --needed --noconfirm ' + ($pkgs -join ' ')
    Invoke-Checked 'pacman (the CLANG64 packages)' { & $msysBash -lc $pacman }
}

function Get-EmbedPython {
    if ($SkipPythonEmbed) { return $null }
    if ($PythonEmbed) {
        if (-not (Test-Path -LiteralPath $PythonEmbed)) { throw "-PythonEmbed not found: $PythonEmbed" }
        return (Get-Item -LiteralPath $PythonEmbed).FullName
    }
    # build.yml downloads to $RUNNER_TEMP and sha256sum -c's it; the temp folder is the local form.
    $cache = Join-Path ([IO.Path]::GetTempPath()) 'resogun-python-embed'
    New-Item -ItemType Directory -Force -Path $cache | Out-Null
    $zip = Join-Path $cache (Split-Path -Leaf $PythonEmbedUrl)
    $hash = if (Test-Path -LiteralPath $zip) { (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash } else { $null }
    if ($hash -ne $PythonEmbedSha256) {
        Invoke-WebRequest -Uri $PythonEmbedUrl -OutFile $zip
        $hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
        if ($hash -ne $PythonEmbedSha256) {
            throw "SHA-256 mismatch for $PythonEmbedUrl : got $hash, expected $PythonEmbedSha256 (build.yml)."
        }
        Write-Host "Downloaded $PythonEmbedUrl"
    } else {
        Write-Host "Reusing $zip (SHA-256 checked)."
    }
    return $zip
}

function Show-Artifacts([string[]]$names) {
    foreach ($name in $names) {
        $artifact = Join-Path 'out' $name
        if (-not (Test-Path -LiteralPath $artifact)) { throw "Packaging did not write the expected artifact: $artifact" }
        $item = Get-Item -LiteralPath $artifact
        Write-Host "$artifact ($([math]::Round($item.Length / 1MB, 1)) MiB)"
    }
}

function Invoke-LinuxBuild {
    # The workflow's linux job as a guest script (as tools/pack_ffmpeg_linux.sh runs its guest
    # steps), shared by both backends: ci-deps.sh, build.sh (with --test and the Python tests
    # when -Test) and both packages,
    # on Ubuntu 24.04, the release's glibc floor. Written to out\linux-guest-build.sh (it cds to
    # the repo root, its parent folder, itself); kept afterwards for debugging. A fresh container
    # or a root-owned distro has no deps installed, so the guest always runs ci-deps.sh.
    if ($Clean -and (Test-Path -LiteralPath out)) { Remove-Item -LiteralPath out -Recurse -Force }
    New-Item -ItemType Directory -Force -Path out | Out-Null
    $guest = @(
        '#!/usr/bin/env bash',
        'set -euo pipefail',
        'cd -- "$(dirname -- "$0")/.."',
        'grep -q ''^VERSION_ID="24.04"'' /etc/os-release || { echo "the Linux release is built on Ubuntu 24.04 (glibc 2.39); this guest is not it" >&2; exit 1; }',
        'bash .github/scripts/ci-deps.sh',
        'git config --global --add safe.directory "$(pwd)" || true',
        # A Windows build's CMake cache and FFmpeg stamp (no OS in it) must not leak into the guest.
        'grep -q "^CMAKE_HOME_DIRECTORY:INTERNAL=$(pwd)/gpu$" out/gpu/CMakeCache.txt 2>/dev/null || rm -rf out/gpu',
        'grep -q '' clang-18$'' out/ffmpeg/.stamp 2>/dev/null || rm -rf out/ffmpeg',
        'export CC=clang-18 CXX=clang++-18 SDL_AUDIO_DRIVER=dummy',
        $(if ($Test) { 'bash build.sh --test' } else { 'bash build.sh' })
    )
    if ($Test) { $guest += '(cd tests && python3 -m unittest discover -p ''test_*.py'')' }
    if (-not $SkipPackage) {
        $guest += 'python3 tools/package.py --zip', 'python3 tools/package.py --zip --debug --out dist-debug'
    }
    $guestPath = Join-Path 'out' 'linux-guest-build.sh'
    [IO.File]::WriteAllText((Join-Path (Get-Location).Path $guestPath), (($guest -join "`n") + "`n"), (New-Object Text.UTF8Encoding $false))

    $backend = $LinuxBackend
    if ($backend -eq 'Auto') {
        # WSL first (the documented Windows way to run Linux here; a default distro only);
        # Docker when there is no WSL but its daemon is running.
        $backend = $null
        if (Get-Command wsl -ErrorAction SilentlyContinue) { $backend = 'Wsl' }
        elseif (Get-Command docker -ErrorAction SilentlyContinue) {
            & docker info --format '{{.ServerVersion}}' *> $null
            if ($LASTEXITCODE -eq 0) { $backend = 'Docker' }
        }
        if (-not $backend) { throw 'Need WSL with an Ubuntu 24.04 default distro (wsl --install -d Ubuntu-24.04) or a running Docker daemon for -Linux.' }
    }
    if ($backend -eq 'Docker') {
        if (-not (Get-Command docker -ErrorAction SilentlyContinue)) { throw 'Need Docker for -LinuxBackend Docker (or -LinuxBackend Wsl with an Ubuntu 24.04 distro).' }
        Invoke-Checked 'docker run (the Linux build in ubuntu:24.04)' {
            & docker run --rm -v "${PSScriptRoot}:/w" -w /w ubuntu:24.04 bash /w/out/linux-guest-build.sh
        }
    } else {
        if (-not (Get-Command wsl -ErrorAction SilentlyContinue)) { throw 'Need WSL for -LinuxBackend Wsl (wsl --install -d Ubuntu-24.04), or -LinuxBackend Docker.' }
        if ($PSScriptRoot -notmatch '^[A-Za-z]:\\') { throw 'The WSL backend needs the repo on a local drive (D:\...), not a network path.' }
        $drive = $PSScriptRoot.Substring(0, 1).ToLowerInvariant()
        $unixRoot = "/mnt/$drive" + ($PSScriptRoot.Substring(2) -replace '\\', '/')
        Invoke-Checked 'wsl (the Linux build)' { & wsl -u root -- bash "$unixRoot/out/linux-guest-build.sh" }
    }
    if (-not $SkipPackage) {
        $release = (Get-Content -LiteralPath (Join-Path 'dist' 'release.txt') -Raw).Trim()
        Show-Artifacts @("$release-linux.tar.gz", "$release-linux-debug.tar.gz", "$release-linux-symbols.tar.gz")
    }
}

# MSYSTEM is set by build.sh itself; CHERE_INVOKING keeps an MSYS2 bash in this folder.
$env:CHERE_INVOKING = '1'

if ($Linux) { Invoke-LinuxBuild; exit 0 }

if ($onWindows) {
    $msys2 = if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { 'C:\msys64' }
    # Git Bash or MSYS2's bash; never System32's bash.exe, which is WSL.
    $bash = @(
        "$env:ProgramFiles\Git\bin\bash.exe",
        "${env:ProgramFiles(x86)}\Git\bin\bash.exe",
        "$env:LOCALAPPDATA\Programs\Git\bin\bash.exe",
        "$msys2\usr\bin\bash.exe"
    ) | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
    if (-not $bash) { throw 'Need Git for Windows or MSYS2 for bash (docs/building.md).' }
    if ($InstallDeps) { Install-WindowsDeps }
    if (-not (Test-Path -LiteralPath "$msys2\clang64\bin\clang.exe")) {
        throw "Need MSYS2's CLANG64 toolchain in $msys2 (docs/building.md; MSYS2_ROOT for another folder; -InstallDeps installs its packages)."
    }
    $python = Resolve-Python 'python'; $pythonExe = $python.Exe; $pythonPrefix = $python.Prefix
} else {
    $bashCmd = Get-Command bash -ErrorAction SilentlyContinue
    if (-not $bashCmd) { throw 'Need bash on PATH.' }
    $bash = $bashCmd.Source
    if ($InstallDeps) {
        if (-not (Get-Command apt-get -ErrorAction SilentlyContinue)) {
            throw '.github/scripts/ci-deps.sh needs apt-get (Ubuntu 24.04); on another distro install the packages in docs/building.md.'
        }
        Invoke-Checked '.github/scripts/ci-deps.sh' { & $bash '.github/scripts/ci-deps.sh' }
    }
    # The CI compiler when there is one (ci-deps.sh installs clang-18); plain clang, then clang-<version> as build_linux.sh does.
    if (-not $env:CC) {
        if (Get-Command clang-18 -ErrorAction SilentlyContinue) { $env:CC = 'clang-18'; $env:CXX = 'clang++-18' }
        elseif (Get-Command clang -ErrorAction SilentlyContinue) { $env:CC = 'clang'; $env:CXX = 'clang++' }
        else {
            foreach ($v in 20, 19, 18) {
                if (Get-Command "clang-$v" -ErrorAction SilentlyContinue) { $env:CC = "clang-$v"; $env:CXX = "clang++-$v"; break }
            }
        }
    }
    if (-not $env:CXX -and $env:CC -match '^clang(-\d+)?$') {
        $cxx = 'clang++' + $Matches[1]
        if (Get-Command $cxx -ErrorAction SilentlyContinue) { $env:CXX = $cxx }
    }
    $ccName = if ($env:CC) { $env:CC } else { 'clang' }
    if (-not (Get-Command $ccName -ErrorAction SilentlyContinue)) {
        throw "Need $ccName (docs/building.md; -InstallDeps runs .github/scripts/ci-deps.sh)."
    }
    if (-not $env:SDL_AUDIO_DRIVER) { $env:SDL_AUDIO_DRIVER = 'dummy' }
    $python = Resolve-Python 'python3'; $pythonExe = $python.Exe; $pythonPrefix = $python.Prefix
}

# A crashing test exits instead of waiting on a Windows Error Reporting dialog (build.yml); restored below.
$werKey = 'HKCU:\Software\Microsoft\Windows\Windows Error Reporting'
$werSet = $false; $werExisted = $false; $werValue = $null
if ($onWindows -and $Test) {
    $existing = Get-ItemProperty -LiteralPath $werKey -Name DontShowUI -ErrorAction SilentlyContinue
    if ($existing -and $null -ne $existing.PSObject.Properties['DontShowUI']) {
        $werExisted = $true; $werValue = $existing.DontShowUI
    }
    New-Item -Path $werKey -Force | Out-Null
    Set-ItemProperty -Path $werKey -Name DontShowUI -Value 1 -Type DWord
    $werSet = $true
}

try {
    if ($Clean -and (Test-Path -LiteralPath out)) { Remove-Item -LiteralPath out -Recurse -Force }

    if (-not (Test-Path gpu/third_party/imgui/imgui.h) -or -not (Test-Path gpu/third_party/xbyak/xbyak/xbyak.h)) {
        if (-not (Get-Command git -ErrorAction SilentlyContinue)) { throw 'Need git for the submodules (docs/building.md).' }
        Invoke-Checked 'git submodule update' { & git submodule update --init --recursive --depth 1 --jobs 4 }
    }

    $buildArgs = @('build.sh') + $(if ($Test) { @('--test') } else { @() })
    Invoke-Checked 'build.sh' { & $bash @buildArgs }

    if ($Test) {
        Push-Location tests
        try { Invoke-Checked 'The Python tests' { & $pythonExe @pythonPrefix -m unittest discover -p 'test_*.py' } }
        finally { Pop-Location }
    }

    if ($SkipPackage) {
        Write-Host 'Skipped packaging (-SkipPackage).'
    } else {
        $embed = if ($onWindows) { Get-EmbedPython } else { $null }
        $packArgs = @((Join-Path 'tools' 'package.py'))
        if ($embed) { $packArgs += @('--python', $embed) }
        $packArgs += @('--zip')
        Invoke-Checked 'tools/package.py (release)' { & $pythonExe @pythonPrefix @packArgs }
        Invoke-Checked 'tools/package.py (debug)' { & $pythonExe @pythonPrefix @($packArgs + @('--debug', '--out', 'dist-debug')) }

        $release = (Get-Content -LiteralPath (Join-Path 'dist' 'release.txt') -Raw).Trim()
        $names = if ($onWindows) {
            @("$release.zip", "$release-debug.zip", "$release-symbols.zip")
        } else {
            @("$release-linux.tar.gz", "$release-linux-debug.tar.gz", "$release-linux-symbols.tar.gz")
        }
        Show-Artifacts $names
    }
} finally {
    if ($werSet) {
        try {
            if ($werExisted) { Set-ItemProperty -Path $werKey -Name DontShowUI -Value $werValue -Type DWord }
            else { Remove-ItemProperty -LiteralPath $werKey -Name DontShowUI -ErrorAction SilentlyContinue }
        } catch { Write-Warning "Could not restore DontShowUI under ${werKey} : $_" }
    }
}

exit 0
