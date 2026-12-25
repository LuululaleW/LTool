param(
    [Parameter(Mandatory)][string]$Sdk,
    [string]$Jdk = $env:JAVA_HOME
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$android = Get-ChildItem -Path (Join-Path $Sdk 'platforms/android-*/android.jar') -File |
    Sort-Object { [version]($_.Directory.Name.Substring(8) + '.0') } -Descending |
    Select-Object -First 1 -ExpandProperty FullName
$d8 = Get-ChildItem -Path (Join-Path $Sdk 'build-tools/*/lib/d8.jar') -File |
    Where-Object { $_.Directory.Parent.Name -match '^\d+\.\d+\.\d+$' } |
    Sort-Object { [version]$_.Directory.Parent.Name } -Descending |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $android -or -not $d8) { throw 'Android SDK platform and build-tools are required.' }
$javac = if ($Jdk) { Join-Path $Jdk 'bin/javac.exe' } else { 'javac' }
$java = if ($Jdk) { Join-Path $Jdk 'bin/java.exe' } else { 'java' }
$output = Join-Path $root 'build/webui-labels'
$classes = Join-Path $output 'classes'
New-Item -ItemType Directory -Force -Path $classes | Out-Null
& $javac --release 8 -encoding UTF-8 -cp $android -d $classes (Join-Path $PSScriptRoot 'webui-labels/AppLabels.java')
if ($LASTEXITCODE) { throw 'AppLabels javac failed.' }
& $java -cp $d8 com.android.tools.r8.D8 --release --min-api 26 --lib $android --output $output (Join-Path $classes 'dev/libtool/webui/AppLabels.class')
if ($LASTEXITCODE) { throw 'AppLabels D8 failed.' }
Copy-Item -LiteralPath (Join-Path $output 'classes.dex') -Destination (Join-Path $root 'module/webui/app-labels.dex') -Force
