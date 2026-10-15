$ErrorActionPreference = 'Stop'

Write-Host '=== Налаштування STM32-утиліт для Windows ===' -ForegroundColor Cyan

if (-not (Get-Command make -ErrorAction SilentlyContinue)) {
    winget install -e --id ezwinports.make `
        --accept-source-agreements --accept-package-agreements

    if ($LASTEXITCODE -ne 0) {
        throw 'Помилка встановлення GNU Make.'
    }
}

if (-not (Get-Command python -ErrorAction SilentlyContinue)) {
    throw 'Python не знайдено у PATH.'
}

python -m pip install pyserial
if ($LASTEXITCODE -ne 0) {
    throw 'Помилка встановлення pyserial.'
}

$installDir = Join-Path $env:LOCALAPPDATA 'Programs\stlink-1.7.0'
$zipPath = Join-Path $env:TEMP 'stlink-1.7.0.zip'
$asset = 'stlink-1.7.0-x86_64-w64-mingw32.zip'
$url = 'https://' + 'github.com/stlink-org/stlink/releases/download/v1.7.0/' + $asset

$flashExe = Get-ChildItem $installDir -Filter st-flash.exe `
    -File -Recurse -ErrorAction SilentlyContinue |
    Select-Object -First 1

if (-not $flashExe) {
    New-Item -ItemType Directory -Path $installDir -Force | Out-Null

    try {
        Invoke-WebRequest -Uri $url -OutFile $zipPath
        Expand-Archive -Path $zipPath -DestinationPath $installDir -Force
    }
    finally {
        Remove-Item $zipPath -ErrorAction SilentlyContinue
    }

    $flashExe = Get-ChildItem $installDir -Filter st-flash.exe `
        -File -Recurse | Select-Object -First 1
}

if (-not $flashExe) {
    throw "Файл st-flash.exe відсутній у розпакованому архіві: $installDir"
}

$binPath = $flashExe.DirectoryName
$userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
$otherPaths = @($userPath -split ';' | Where-Object {
    $_ -and ($_ -ine $binPath)
})

$newPath = @($binPath) + $otherPaths
[Environment]::SetEnvironmentVariable(
    'Path', ($newPath -join ';'), 'User'
)

$env:Path = "$binPath;$env:Path"

& $flashExe.FullName --version
if ($LASTEXITCODE -ne 0) {
    throw 'Помилка запуску st-flash.exe.'
}

Write-Host "st-flash встановлено: $($flashExe.FullName)" -ForegroundColor Green
Write-Host 'Налаштування завершено. Оновлений PATH буде доступний у нових сеансах термінала.' `
    -ForegroundColor Green