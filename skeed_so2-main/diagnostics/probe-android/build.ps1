param(
    [Parameter(Mandatory)][string]$Ndk,
    [Parameter(Mandatory)][string]$BuildTools,
    [Parameter(Mandatory)][string]$AndroidJar,
    [Parameter(Mandatory)][string]$Jdk,
    [string]$CMake = 'cmake',
    [string]$Ninja = 'ninja',
    [string]$OutDir = (Join-Path $PSScriptRoot 'build')
)

$ErrorActionPreference = 'Stop'

function Invoke-BuildTool([string]$Tool, [string[]]$ToolArgs) {
    & $Tool @ToolArgs
    if ($LASTEXITCODE -ne 0) {
        throw "$Tool exited with code $LASTEXITCODE"
    }
}

$OutDir = [IO.Path]::GetFullPath($OutDir)
$nativeDir = Join-Path $OutDir 'native'
$classesDir = Join-Path $OutDir 'classes'
$dexDir = Join-Path $OutDir 'dex'
New-Item -ItemType Directory -Force -Path $nativeDir, $classesDir, $dexDir | Out-Null
$java = Join-Path $Jdk 'bin/java.exe'
$toolchain = Join-Path $Ndk 'build/cmake/android.toolchain.cmake'

Invoke-BuildTool $CMake @('-S', $PSScriptRoot, '-B', $nativeDir, '-G', 'Ninja',
    "-DCMAKE_MAKE_PROGRAM=$Ninja", "-DCMAKE_TOOLCHAIN_FILE=$toolchain",
    '-DCMAKE_BUILD_TYPE=Release', '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-23',
    '-DANDROID_STL=c++_static')
Invoke-BuildTool $CMake @('--build', $nativeDir)

$classArchive = Join-Path $OutDir 'classes.jar'
Invoke-BuildTool (Join-Path $Jdk 'bin/javac.exe') @('-encoding', 'UTF-8',
    '-source', '8', '-target', '8', '-bootclasspath', $AndroidJar,
    '-d', $classesDir, (Join-Path $PSScriptRoot 'ProbeActivity.java'))
Invoke-BuildTool (Join-Path $Jdk 'bin/jar.exe') @('--create', '--file', $classArchive, '-C', $classesDir, '.')
Invoke-BuildTool $java @('-cp', (Join-Path $BuildTools 'lib/d8.jar'), 'com.android.tools.r8.D8',
    '--lib', $AndroidJar, '--min-api', '23', '--output', $dexDir, $classArchive)

$unsigned = Join-Path $OutDir 'probe-unsigned.apk'
$aligned = Join-Path $OutDir 'probe-aligned.apk'
$apk = Join-Path $OutDir 'probe.apk'
Invoke-BuildTool (Join-Path $BuildTools 'aapt2.exe') @('link', '-o', $unsigned, '-I', $AndroidJar,
    '--manifest', (Join-Path $PSScriptRoot 'AndroidManifest.xml'))

Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($unsigned, [IO.Compression.ZipArchiveMode]::Update)
try {
    [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,
        (Join-Path $dexDir 'classes.dex'), 'classes.dex') | Out-Null
    [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,
        (Join-Path $nativeDir 'libprobe.so'), 'lib/arm64-v8a/libprobe.so') | Out-Null
} finally {
    $archive.Dispose()
}
Invoke-BuildTool (Join-Path $BuildTools 'zipalign.exe') @('-P', '16', '-f', '4', $unsigned, $aligned)

$keystore = Join-Path $OutDir 'probe-debug.keystore'
if (!(Test-Path -LiteralPath $keystore)) {
    Invoke-BuildTool (Join-Path $Jdk 'bin/keytool.exe') @('-genkeypair', '-keystore', $keystore,
        '-storepass', 'android', '-keypass', 'android', '-alias', 'probe',
        '-dname', 'CN=VMM Probe Debug', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '10000')
}
$signer = Join-Path $BuildTools 'lib/apksigner.jar'
Invoke-BuildTool $java @('-jar', $signer, 'sign', '--ks', $keystore, '--ks-key-alias', 'probe',
    '--ks-pass', 'pass:android', '--key-pass', 'pass:android', '--out', $apk, $aligned)
Invoke-BuildTool $java @('-jar', $signer, 'verify', '--verbose', $apk)
Write-Output $apk
