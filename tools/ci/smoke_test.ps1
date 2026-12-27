# 스모크 테스트: GameServer를 띄우고 BotClient로 몇 판 돌린 뒤 결과 파일을 검증한다.
# CI(GitHub Actions)와 로컬에서 같이 쓴다. 저장소 루트를 작업 디렉터리로 실행한다.
#
#   ./tools/ci/smoke_test.ps1 -BuildConfig Release -Bots 24
#
# 종료 코드: 0 = 통과, 그 외 = 실패 (서버 시작 실패, 봇 실패, 결과 검증 실패, 서버 종료 실패)
param(
    [string]$BuildConfig = "Release",
    [int]$Bots = 24,                               # 12의 배수 (한 판 12명)
    [string]$Config = "config/GameServer.ci.json",
    [int]$TargetKills = 20,                        # $Config의 game.targetKills와 같게
    [string]$ResultPath = "results/ci_game_results.jsonl", # $Config의 gameResultPath와 같게
    [int]$Port = 7777
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot/../..").Path
Set-Location $root

$serverExe = Join-Path $root "build/GameServer/$BuildConfig/GameServer.exe"
$botExe = Join-Path $root "build/BotClient/$BuildConfig/BotClient.exe"
foreach ($exe in @($serverExe, $botExe)) {
    if (-not (Test-Path $exe)) { throw "실행 파일이 없습니다: $exe" }
}

# 이번 실행 결과만 검증하도록 이전 결과 파일을 지운다
if (Test-Path $ResultPath) { Remove-Item $ResultPath }

# ---- 서버 시작 ----
# 서버는 표준 입력에서 Enter를 받으면 정상 종료한다. CI에는 콘솔이 없으므로 표준 입력을 파이프로 잡아 두었다가
# 마지막에 줄바꿈을 보내 정상 종료시킨다 (결과 기록기가 남은 기록을 다 쓰고 끝나도록)
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $serverExe
$psi.Arguments = "--config=$Config"
$psi.WorkingDirectory = $root
$psi.UseShellExecute = $false
$psi.RedirectStandardInput = $true
$server = [System.Diagnostics.Process]::Start($psi)
Write-Host "GameServer started. pid=$($server.Id)"

$exitCode = 0
try {
    # 포트가 열릴 때까지 기다린다 (최대 30초)
    $deadline = (Get-Date).AddSeconds(30)
    $listening = $false
    while ((Get-Date) -lt $deadline -and -not $server.HasExited) {
        try {
            $client = New-Object System.Net.Sockets.TcpClient
            $client.Connect("127.0.0.1", $Port)
            $client.Close()
            $listening = $true
            break
        } catch {
            Start-Sleep -Milliseconds 500
        }
    }
    if (-not $listening) { throw "GameServer가 포트 $Port 에서 대기하지 않습니다 (exited=$($server.HasExited))" }

    # ---- 봇 실행 ----
    & $botExe $Bots
    $botExit = $LASTEXITCODE
    Write-Host "BotClient exit code: $botExit"
    if ($botExit -ne 0) { $exitCode = 1 }
}
finally {
    # ---- 서버 정상 종료 ----
    if (-not $server.HasExited) {
        $server.StandardInput.WriteLine("")
        $server.StandardInput.Close()
        if (-not $server.WaitForExit(30000)) {
            Write-Host "GameServer가 30초 안에 종료되지 않아 강제 종료합니다"
            $server.Kill()
            $exitCode = 1
        }
    }
    Write-Host "GameServer exit code: $($server.ExitCode)"
    if ($server.ExitCode -ne 0) { $exitCode = 1 }
}

# ---- 결과 검증 ----
$games = [int]($Bots / 12)
python tools/validate_results.py $ResultPath --last-run --expect-games $games --target-kills $TargetKills --stale-minutes 30
if ($LASTEXITCODE -ne 0) { $exitCode = 1 }

Write-Host ("Smoke test: " + $(if ($exitCode -eq 0) { "PASSED" } else { "FAILED" }))
exit $exitCode
