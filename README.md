# IOCP 게임 서버

C++20과 Windows IOCP로 만든 6:6 매칭형 슈팅 데디케이티드 서버입니다. 봇 클라이언트로 실제 경기를 돌려 기능을 검증하고 부하를 측정합니다.

- 방마다 30Hz 고정 스텝으로 이동과 전투를 계산합니다.
- 클라이언트는 입력만 보내고, 위치는 서버가 계산합니다.
- 히트스캔 공격에 최대 0.2초의 랙 보상을 적용합니다.
- 방의 작업은 JobQueue로 직렬화해, 방 상태에 별도의 lock을 두지 않습니다.

충돌과 지형은 아직 없고, 로그인과 매칭을 맡는 플랫폼 서버와도 아직 연동하지 않았습니다.

## 구조

| 폴더 | 역할 |
|---|---|
| `CoreLib` | IOCP 네트워크 라이브러리. 세션 수명 관리와 재사용, 모아 보내기, 안전한 종료 |
| `NetRuntime` | 실행 모델. IOCP 워커, Job 워커, 타이머 |
| `GameShared` | 서버와 봇이 함께 쓰는 protobuf 패킷 |
| `GameServer` | 로그인, 방, 게임 루프, 전투 |
| `BotClient` | 로그인부터 경기 종료까지 자동으로 진행하는 봇 |
| `MetricsLib` | Prometheus 지표와 구간 시간 측정 |
| `Logging` | spdlog 기반 로그 |
| `CoreLibTests` | CoreLib 단위·통합 테스트 (GoogleTest) |

IOCP 워커는 패킷을 해석해 넘기기만 하고, 방 상태는 그 방의 Job에서만 바꿉니다. 자세한 규칙은 문서에 정리했습니다.

- [스레드와 패킷 송신 규칙](docs/THREADING_RULES.md)
- [객체 모델과 참조 규칙](docs/GAMESERVER_OBJECT_MODEL.md)

## 빌드

필요한 것:

- Windows x64
- Visual Studio 2026 (C++ 데스크톱 개발)
- CMake, Git
- [vcpkg](https://github.com/microsoft/vcpkg) (`C:\vcpkg`에 설치)
- 자동으로 설치되는 라이브러리
  - vcpkg: protobuf, prometheus-cpp, nlohmann-json
  - CMake: spdlog, GoogleTest

저장소 루트에서 실행합니다.

```powershell
cmake --preset windows-msvc
cmake --build --preset release
```

테스트는 Debug로 빌드해 실행합니다.

```powershell
cmake --build --preset debug
ctest --preset debug
```

## 실행

설정 파일을 복사한 뒤, 저장소 루트에서 서버를 켭니다. Enter를 누르면 종료합니다.

```powershell
Copy-Item config\GameServer.example.json config\GameServer.json
.\build\GameServer\Release\GameServer.exe
```

다른 터미널에서 봇 12명을 접속시키면 한 경기가 시작됩니다.

```powershell
.\build\BotClient\Release\BotClient.exe 12
```

- 봇 옵션은 `--help`로 볼 수 있습니다.
- `metrics.mode`를 `metrics`나 `profiling`으로 바꾸면 Prometheus로 지표를 수집할 수 있습니다. (기본 주소: `http://127.0.0.1:9100/metrics`)

## 최적화 사례: 틱 안의 전송 묶기

프로파일러에서 `WSASend`가 서버 CPU 샘플의 58.8%를 차지했고, 패킷마다 한 번씩 호출하고 있었습니다. 틱 안에서 생긴 공격·부활 알림은 세션의 송신 큐에만 넣고, 틱 끝의 스냅샷과 함께 보내도록 바꿨습니다(커밋 6dc2cfb).

| 방 100개 / 봇 1,200명, Job 워커 1개 | 개선 전 | 개선 후 | 변화 |
|---|---:|---:|---:|
| 보낸 패킷 (개/초) | 51,490 | 52,024 | +1% |
| WSASend 완료 (회/초) | 51,490 | 36,000 | -30% |
| 방 업데이트 평균 (ms) | 0.324 | 0.253 | -22% |
| 워커 사용률 (%) | 96 | 76 | -20%p |
| Job 대기 시간 p99, 6분 평균 (ms) | 36.6 | 3.6 | -90% |
| Job 대기 시간 p99, 6분 최대 (ms) | 45.4 | 5.4 | -88% |

측정 조건: Intel Core i7-13700KF, 메모리 32GB, Windows 11 Home. 서버와 봇을 같은 PC에서 실행하고 경기 중 6분씩 쟀습니다. p99는 1분 구간으로 계산한 값의 평균과 최대입니다. 서버는 모두 Release 빌드였고, 봇은 개선 전에는 Debug, 개선 후에는 Release 빌드였습니다.

## 참고한 자료와 AI 활용

CoreLib는 이 프로젝트보다 먼저, 서버 구조를 공부하며 만들기 시작한 개인 라이브러리입니다. 처음 구조는 [Juzdalua/exam-cpp-tcp-iocp-server](https://github.com/Juzdalua/exam-cpp-tcp-iocp-server)를 참고했습니다.

| 범위 | 작업 방식 |
|---|---|
| CoreLib | 구현은 직접 작성한 뒤 AI 에이전트에 리뷰를 맡기거나, 에이전트가 작성한 코드를 직접 확인하는 방식을 함께 썼습니다. |
| 데디케이티드 서버 | 구조와 설계는 직접 결정했고, 실행 모델에는 공부한 구조를 적용했습니다. 구현 방식은 CoreLib와 같습니다. |
| 전송 묶기 | 직접 프로파일링한 결과를 바탕으로 AI와 방향을 논의하고 직접 구현했습니다. |
| BotClient, CoreLibTests | AI에 맡겨 구현했습니다. |
