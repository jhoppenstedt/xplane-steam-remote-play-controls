[CmdletBinding()]
param(
    [string] $SdkPath,
    [string] $Compiler,
    [string] $PluginPath = (Join-Path $PSScriptRoot '64\win.xpl'),
    [string] $CacheDirectory = (Join-Path $PSScriptRoot '.build-deps')
)

$ErrorActionPreference = 'Stop'

function Get-VerifiedArchive {
    param([string] $Url, [string] $FileName, [string] $Sha256)

    $archive = Join-Path $buildCache $FileName
    if ((Test-Path -LiteralPath $archive -PathType Leaf) -and
        (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -eq $Sha256) {
        return $archive
    }

    $partial = "$archive.$([guid]::NewGuid().ToString('N')).download"
    try {
        Write-Host "Downloading $FileName ..."
        Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile $partial -TimeoutSec 180
        if ((Get-FileHash -LiteralPath $partial -Algorithm SHA256).Hash -ne $Sha256) {
            throw "SHA-256 mismatch for $FileName. The download was discarded."
        }
        Move-Item -LiteralPath $partial -Destination $archive -Force
        return $archive
    } finally {
        if (Test-Path -LiteralPath $partial -PathType Leaf) {
            Remove-Item -LiteralPath $partial
        }
    }
}

function Install-BuildDependency {
    param(
        [string] $DirectoryName,
        [string] $RequiredFile,
        [string] $Url,
        [string] $FileName,
        [string] $Sha256,
        [string[]] $ArchiveEntries = @()
    )

    $installPath = Join-Path $buildCache $DirectoryName
    $entry = Join-Path $installPath $RequiredFile
    if (Test-Path -LiteralPath $entry -PathType Leaf) {
        return $entry
    }
    if (Test-Path -LiteralPath $installPath) {
        throw "The cached dependency at '$installPath' is incomplete. Use a fresh -CacheDirectory."
    }

    $archive = Get-VerifiedArchive -Url $Url -FileName $FileName -Sha256 $Sha256
    $tar = Get-Command tar.exe -CommandType Application
    $staging = Join-Path $buildCache ('.extract-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $staging | Out-Null
    try {
        Write-Host "Extracting $FileName ..."
        & $tar.Source -xf $archive -C $staging @ArchiveEntries
        if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath (Join-Path $staging $RequiredFile) -PathType Leaf)) {
            throw "Could not extract $FileName. Check that Windows tar.exe supports the archive."
        }
        try {
            [IO.Directory]::Move($staging, $installPath)
        } catch {
            if (!(Test-Path -LiteralPath $entry -PathType Leaf)) {
                throw
            }
        }
        return $entry
    } finally {
        if (Test-Path -LiteralPath $staging -PathType Container) {
            $stagingPath = (Resolve-Path -LiteralPath $staging).ProviderPath
            $stagingParent = [IO.Path]::GetDirectoryName($stagingPath)
            if ($stagingParent -eq $buildCache -and [IO.Path]::GetFileName($stagingPath) -match '^\.extract-[a-f0-9]{32}$') {
                Remove-Item -LiteralPath $stagingPath -Recurse -Force
            }
        }
    }
}

if (!$SdkPath -or !$Compiler) {
    $buildCache = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($CacheDirectory)
    New-Item -ItemType Directory -Path $buildCache -Force | Out-Null
    $buildCache = (Resolve-Path -LiteralPath $buildCache).ProviderPath
}

if (!$SdkPath) {
    $sdkHeader = Install-BuildDependency -DirectoryName 'xpsdk-4.2.0' `
        -RequiredFile 'SDK\CHeaders\XPLM\XPLMPlugin.h' `
        -ArchiveEntries @('SDK/CHeaders', 'SDK/Libraries/Win', 'SDK/license.txt') `
        -Url 'https://developer.x-plane.com/wp-content/plugins/code-sample-generation/sdk_zip_files/XPSDK420.zip' `
        -FileName 'XPSDK420.zip' `
        -Sha256 '42AEB0D525F2A7F8FD55541C071319F08967B6EC216EDDE197C75034EF6BCF5A'
    $SdkPath = Split-Path (Split-Path (Split-Path $sdkHeader))
}
if (!$Compiler) {
    $Compiler = Install-BuildDependency -DirectoryName 'w64devkit-2.11.0-x64' `
        -RequiredFile 'w64devkit\bin\gcc.exe' `
        -Url 'https://github.com/skeeto/w64devkit/releases/download/v2.11.0/w64devkit-x64-2.11.0.7z.exe' `
        -FileName 'w64devkit-x64-2.11.0.7z.exe' `
        -Sha256 '54C2BB9962E8A30C8270E34C5EFC3D5FEE579F53087FA7D435B95FBBA2AF7B2B'
}

$sdk = (Resolve-Path -LiteralPath $SdkPath).ProviderPath
$headers = Join-Path $sdk 'CHeaders\XPLM'
$library = Join-Path $sdk 'Libraries\Win\XPLM_64.lib'
if (!(Test-Path -LiteralPath (Join-Path $headers 'XPLMPlugin.h') -PathType Leaf) -or
    !(Test-Path -LiteralPath $library -PathType Leaf)) {
    throw "Invalid X-Plane SDK folder '$sdk'. It should contain CHeaders and Libraries."
}

$destination = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($PluginPath)
New-Item -ItemType Directory -Force (Split-Path $destination) | Out-Null

& $Compiler -shared -std=c11 -O2 -Wall -Wextra -Werror `
    -DIBM=1 -DXPLM200 -DXPLM210 -DXPLM300 -DXPLM301 "-I$headers" `
    (Join-Path $PSScriptRoot 'remote_play.c') (Join-Path $PSScriptRoot 'command_catalog.c') `
    $library -lxinput1_4 -lwinhttp -o $destination
if ($LASTEXITCODE -ne 0) {
    throw "Plugin build failed with exit code $LASTEXITCODE."
}
Write-Host "Built $destination"
