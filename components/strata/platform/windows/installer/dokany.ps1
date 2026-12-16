#Requires -Version 5.1
<#
.SYNOPSIS
Stage or verify the pinned Dokany bundle at build time, or chain it from an elevated installer.
.DESCRIPTION
Only Stage may use the network. Install never uninstalls, downgrades or requests elevation.
A successful return does not replace a runtime driver probe in the user's desktop session.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Stage', 'Verify', 'Install')]
    [string] $Mode,

    [string] $Package = (Join-Path $PSScriptRoot 'DokanSetup.exe')
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$expectedHash = 'bf602263a594f595b4fdd8c4e822172b103de93f07fd6a51a8ff69569bfd1460'
$release = 'https://github.com/dokan-dev/dokany/releases/download/v2.3.1.1000/DokanSetup.exe'
$minimum = [version]'2.3.1.1000'
$Package = [IO.Path]::GetFullPath($Package)

function Assert-DokanyBundle {
    param([string] $File)

    if ((Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash -ne $expectedHash) {
        throw 'Dokany bundle SHA-256 mismatch.'
    }
    $signature = Get-AuthenticodeSignature -LiteralPath $File
    if ($signature.Status -ne 'Valid' -or
        $signature.SignerCertificate.GetNameInfo(
            [Security.Cryptography.X509Certificates.X509NameType]::SimpleName, $false
        ) -ne 'LEOSAC') {
        throw 'The Dokany bundle does not have a trusted signature from the pinned publisher.'
    }
}

function Test-DokanyVersion {
    param([string] $File)

    if (-not [IO.File]::Exists($File)) {
        return $false
    }
    $info = [Diagnostics.FileVersionInfo]::GetVersionInfo($File)
    $version = [version]::new($info.FileMajorPart, $info.FileMinorPart, $info.FileBuildPart, $info.FilePrivatePart)
    return $version.Major -eq 2 -and $version -ge $minimum
}

try {
    if ($Mode -eq 'Stage' -and -not [IO.File]::Exists($Package)) {
        $temporary = Join-Path ([IO.Path]::GetDirectoryName($Package)) ([Guid]::NewGuid().ToString() + '.exe')
        try {
            Invoke-WebRequest -UseBasicParsing -Uri $release -OutFile $temporary
            Assert-DokanyBundle $temporary
            [IO.File]::Move($temporary, $Package)
        }
        finally {
            if ([IO.File]::Exists($temporary)) {
                [IO.File]::Delete($temporary)
            }
        }
    }
    if ($Mode -ne 'Install') {
        Assert-DokanyBundle $Package
        exit 0
    }

    # Always inspect the native OS directory, including from a 32-bit bootstrapper.
    $system = [Environment]::SystemDirectory
    if ([Environment]::Is64BitOperatingSystem -and -not [Environment]::Is64BitProcess) {
        $system = Join-Path $env:SystemRoot 'Sysnative'
    }
    $driver = Join-Path $system 'drivers\dokan2.sys'
    $library = Join-Path $system 'dokan2.dll'
    $service = 'HKLM:\SYSTEM\CurrentControlSet\Services\Dokan2'
    $registered = Test-Path -LiteralPath $service

    if ($registered -or [IO.File]::Exists($driver) -or [IO.File]::Exists($library)) {
        if ($registered -and (Test-DokanyVersion $driver) -and (Test-DokanyVersion $library)) {
            exit 0
        }
        [Console]::Error.WriteLine('An older or incomplete shared Dokany 2 installation requires maintenance.')
        exit 1638
    }

    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = [Security.Principal.WindowsPrincipal]::new($identity)
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        exit 740
    }

    # Run the already bundled executable from the installer's protected staging directory.
    # Deny writes and deletion between verification and process creation.
    $lock = [IO.File]::Open($Package, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
    try {
        Assert-DokanyBundle $Package
        $setup = Start-Process -FilePath $Package -ArgumentList '/install', '/quiet', '/norestart' -Wait -PassThru
        $result = $setup.ExitCode
    }
    finally {
        $lock.Dispose()
    }
    if ($result -eq 0 -and (-not (Test-DokanyVersion $driver) -or
                             -not (Test-DokanyVersion $library) -or
                             -not (Test-Path -LiteralPath $service))) {
        throw 'Dokany installer returned success but required components are missing.'
    }
    exit $result
}
catch {
    [Console]::Error.WriteLine($_.Exception.Message)
    exit 1603
}
