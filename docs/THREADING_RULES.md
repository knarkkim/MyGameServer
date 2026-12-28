# 스레드와 패킷 송신 규칙

GameServer / BotClient에서 패킷을 처리하고 보낼 때 지키는 기준이다.
새 패킷 핸들러, Room/BotContext 로직, 송신 코드를 작성하거나 리뷰할 때 이 문서를 먼저 확인한다.

## 한 줄 요약

> **IOCP 스레드는 파싱해서 주인에게 넘기는 곳이고, 판단하고 응답하는 곳은 상태의 주인(Job)이다.**
> 받은 패킷과 내 Session만으로 만들 수 있는 응답(예: Pong)만 IOCP 스레드에서 바로 보낸다.

## 1. 실행 흐름(스레드)과 상태의 주인

| 실행 흐름 | 스레드 | 하는 일 | 소유한 상태 |
|---|---|---|---|
| IOCP 워커 | `ThreadRole::IocpWorker` (기본 2개) | Accept/Connect/Recv/Send 완료 처리, `OnConnected` / `OnRecv` / `OnDisconnected`, 패킷 파싱과 핸들러 호출 | Session 자신의 연결 상태. GameSession의 `_user` (콜백 순서가 CoreLib에서 보장됨) |
| Job 워커 | `ThreadRole::JobWorker` (기본 1개, `network.jobWorkerCount`로 1~256개) | `JobQueue`에 들어온 Job 실행. 같은 JobQueue의 Job은 한 번에 하나씩, 순서대로. 워커가 여러 개면 서로 다른 JobQueue는 동시에 실행될 수 있다 | `RoomManager`: 방 목록, 사용자 소속. `Room`: 인원, 팀(GameRule), 게임 상태, 점수, `Player`의 Transform/Stat. `BotContext`: 봇 상태 |
| 타이머 | `ThreadRole::Background` (1개) | `GlobalTimer` 예약 콜백 실행 | 없음. 콜백은 주인의 Job으로 넘기기만 한다 |
| 결과 기록 | `ThreadRole::DbWorker` (1개) | `FileGameResultRecorder`가 큐에 쌓인 경기 결과를 파일에 쓴다 | 결과 파일 |
| 메인 | `ThreadRole::Main` / External | 시작, 종료, `Service::CloseService()` | 런타임과 Service의 수명 |

- `JobQueue`(RoomManager, Room, BotContext)의 상태는 **그 JobQueue의 Job 안에서만** 읽고 쓴다. 그래서 lock이 없다.
- 다른 흐름에서 그 상태가 필요하면 `DoAsync`로 Job을 넣는다.
- `OnDisconnected`는 그 연결의 마지막 I/O 처리를 끝낸 스레드에서 불린다. 보통은 IOCP 워커지만, 예를 들어 전송을 시작하던 Job 워커가 마지막이면 Job 워커에서 불린다.
  남은 I/O가 없어 `OnRecv`와 겹치지 않으므로, `_user`에 lock 없이 접근해도 안전하다.

```cpp
room->DoAsync(&Room::Enter, user);          // 멤버 함수
room->DoAsync([room] { room->BroadcastImmediately(...); });  // 람다
```

## 2. 판단 기준: 이 패킷을 만드는 데 누구의 상태가 필요한가

| 필요한 정보 | 보내는 곳 | 예 |
|---|---|---|
| 받은 패킷 + 내 Session만 | IOCP 스레드(핸들러)에서 바로 | `Ping → Pong`, 형식이 잘못된 요청에 대한 에러 응답 |
| Room(JobQueue)이 가진 상태 | 그 Room의 Job 안에서 | `ResEnterRoom`, `NtfPlayerEnterRoom`, `NtfCountdown`, `NtfGameStart`, `NtfGameEnd` |
| 여러 Room / 전역 상태 | 그 상태 주인의 Job | 방 목록, 방 배정 (RoomManager) |

예외: `LoginManager`(로그인한 계정 목록)는 짧은 맵 조작이고 결과가 바로 필요해서 mutex로 보호한다.
IOCP 스레드에서 직접 등록하고 `ResLogIn`도 그 자리에서 보낸다.

`Session`의 전송 함수(`Send`, `TrySend`, `SendImmediately`, `TrySendImmediately`) 호출 자체는 어느 스레드에서 해도 안전하다(CoreLib 내부 lock).
문제는 **보낼 내용을 만들거나 보낼지 결정하는 데 남의 상태를 쓰는 것**이다.

### 큐에만 넣기와 바로 보내기

- `Send` / `TrySend` / `Room::Broadcast`는 송신 큐에 넣기만 하고 전송을 시작하지 않는다.
  **같은 Job 안에서 뒤따르는 `SendImmediately` 계열 전송이 있을 때만** 쓴다. (예: 틱 안의 공격·부활 알림 → 틱 끝의 스냅샷)
- 뒤따르는 전송이 보장되지 않으면 `SendImmediately` / `TrySendImmediately` / `Room::BroadcastImmediately`를 쓴다.
- 두 방식은 같은 큐를 쓰므로 넣은 순서가 유지된다. 이미 진행 중인 전송이 있거나 다른 흐름이 바로 보내면,
  큐에 넣은 패킷이 더 일찍 나갈 수도 있다.

## 3. IOCP 스레드에서 하면 안 되는 것

### 3-1. 다른 흐름이 가진 상태를 읽어서 패킷을 만들기 (데이터 레이스)

```cpp
// ❌ 핸들러(IOCP 스레드)
res.set_team(room->GetTeam(playerId));      // Room Job이 동시에 바꾸는 중일 수 있다
for (auto& [id, p] : room->Players()) ...   // 순회 중 다른 스레드의 insert -> rehash -> 크래시

// ✅ 핸들러는 넘기기만 하고, 패킷은 주인의 Job에서 만든다
room->DoAsync(&Room::Enter, user);          // Enter 안에서 ResEnterRoom 생성·전송
```

읽기만 해도 안전하지 않다. lock 없는 설계의 전제(주인만 접근)가 깨진다.

### 3-2. 확인과 행동이 떨어져 있는 코드 (check-then-act)

```cpp
// ❌ IOCP 스레드
if (room->GetState() == GameState::Ready)   // 확인한 순간에는 Ready
    SendEnterOk(session);                    // 보내는 순간에는 이미 Playing일 수 있다
```

값 하나를 atomic으로 읽어도 해결되지 않는다. **판단과 행동은 같은 Job 안에서 이어져야** 그 사이에 다른 일이 끼어들지 않는다.
(`Room::Enter`는 상태 확인 → 팀 배정 → 응답 → 인원 알림을 한 Job에서 처리한다.)

### 3-3. 순서가 중요한 패킷을 서로 다른 흐름에서 보내기

TCP는 한 연결 안에서 송신 큐에 들어간 순서를 지킨다. 하지만 **서로 다른 스레드가 보낸 것끼리는 누가 먼저 큐에 들어갈지 정해져 있지 않다.**

```
IOCP 스레드: ResEnterRoom 전송 ───────────┐
Room Job:    NtfGameStart 전송 ───────────┴─▶ 클라이언트가 GameStart를 먼저 받을 수 있다
```

같은 사건 흐름에 속한 패킷(입장 → 카운트다운 → 시작 → 종료)은 **같은 Job에서** 보낸다.

### 3-4. 오래 걸리는 작업

IOCP 워커가 오래 붙잡히면 그동안 모든 세션의 Recv/Send/Accept 완료 처리가 밀린다.

- 큰 패킷 직렬화, 많은 인원에게 반복 전송, 복잡한 게임 로직 계산은 Job으로 넘긴다.
- IOCP 스레드는 파싱 → 이벤트/Job 전달까지만 한다.

### 3-5. 블로킹 호출 (금지)

- DB 조회/저장, 파일 I/O, 다른 서버에 대한 동기 요청
- `Service::CloseService()` — CoreLib이 IOCP 워커/디스패치 안에서 호출되면 `std::terminate()`로 막는다
- 다른 스레드의 완료를 기다리기 (`future.get()`, `join`, 조건 변수 대기)

블로킹 작업은 전용 스레드로 보내고, 결과가 필요하면 다시 주인의 Job으로 돌려받는다.
(예: `FileGameResultRecorder`. Room Job은 경기 결과를 큐에 넣기만 하고, 파일 쓰기는 전용 스레드가 한다.)

### 3-6. lock을 잡은 채로 Send

RoomManager/Room/BotContext의 상태에는 lock이 없어서 해당하지 않는다. lock을 쓰는 객체는 이 규칙을 지킨다.
(예: `LoginManager`는 lock 안에서 맵만 바꾼다. 응답 전송과 기존 연결 끊기는 호출한 `GameSession`이 lock 밖에서 한다.)

```
스레드 A: Manager lock -> session->Send() -> Session lock 필요
스레드 B: Session lock 상태의 콜백 -> Manager 호출 -> Manager lock 필요   => 데드락
```

보낼 내용과 대상은 lock 안에서 복사해 두고, **lock을 푼 뒤에 보낸다.**

## 4. 타이머 콜백

- `GlobalTimer` 콜백은 타이머 스레드에서 실행된다. **직접 상태를 바꾸거나 패킷을 만들지 않는다.**
- 주인의 Job으로 넘기고, 주인은 `weak_ptr`로 잡는다 (타이머가 객체 수명을 늘리지 않게).
- 예약 시점의 serial을 함께 넘겨, 그 사이 상태가 바뀌었으면 무시한다.

```cpp
auto weak = std::weak_ptr(std::static_pointer_cast<Room>(shared_from_this()));
const auto serial = _stateSerial;
_timer.Schedule(delay, [weak, serial] {
    if (auto room = weak.lock())
        room->DoAsync(&Room::OnStateTimeout, serial);
});
```

예외: 반복되는 틱 타이머(`Room::StartTick`)는 콜백에서 `_updateQueued`와 건너뛴 횟수를 직접 바꾼다.
Update Job이 큐에 쌓이지 않게 하려는 것이고, 둘 다 atomic이다. serial 대신 `Room::Update`가 `Playing` 상태인지 다시 확인한다.

## 5. 보내는 대상에 대한 규칙

- **저장해 둔 대상에게 나중에 보낼 때는 `TrySend(connectionId, ...)` 또는 `TrySendImmediately(connectionId, ...)`를 쓴다.**
  Session은 풀에서 재사용되므로 예전 SessionRef가 지금은 다른 연결일 수 있다.
  (`User::Send`, `User::SendImmediately`, `GameConnection::SendImmediately`가 이렇게 되어 있다.)
- **브로드캐스트는 한 번 직렬화해서 같은 SendBuffer를 공유한다.**
  SendBuffer는 Close 뒤 변경되지 않으므로 여러 세션이 동시에 보내도 안전하다.
  수신자마다 내용이 달라지는 필드를 브로드캐스트 패킷에 넣지 않는다.
- 클라이언트가 보낸 "내가 누구인지"(player_id, account_id)는 믿지 않는다. Session에 연결된 Player를 쓴다.

## 6. 체크리스트

새 핸들러나 송신 코드를 작성할 때 순서대로 확인한다.

1. 이 패킷을 만드는 데 **받은 패킷과 내 Session 말고 다른 상태가 필요한가?** → 필요하면 그 주인의 Job으로 넘긴다 (`DoAsync`).
2. 이 패킷이 **다른 패킷과 순서가 맞아야 하는가?** → 그 패킷들과 같은 Job에서 보낸다.
3. **확인하고 행동하는 코드인가?** → 둘이 같은 Job 안에 있는지 본다.
4. **오래 걸리거나 블로킹되는 일이 있는가?** → Job 또는 전용 스레드로 보낸다.
5. **lock을 잡은 채로 Send하는가?** → lock 밖으로 뺀다.
6. **저장해 둔 대상에게 나중에 보내는가?** → `TrySend` / `TrySendImmediately`에 `connectionId`를 넘긴다.
7. **타이머 콜백에서 상태를 건드리는가?** → 주인의 Job으로 넘긴다 (weak_ptr + serial).
8. **`Send` / `Broadcast`로 큐에만 넣었는가?** → 같은 Job에서 뒤따르는 즉시 전송이 있는지 본다. 없으면 `SendImmediately` 계열을 쓴다.

## 현재 코드의 예

| 위치 | 실행 흐름 | 비고 |
|---|---|---|
| `GameServer/main.cpp` Ping 핸들러 | IOCP | 받은 패킷만으로 Pong 생성 → 바로 전송 (허용) |
| `GameSession::HandleReqLogIn` | IOCP | `LoginManager`(mutex)에 등록하고 `ResLogIn`을 바로 전송 (2장의 예외) |
| `GameSession::HandleReqEnterRoom` | IOCP | 로그인했으면 `RoomManager::RequestEnter`를 Job으로 넘김 |
| `RoomManager::RequestEnter` | RoomManager Job | 방을 고르고 `Room::Enter`를 그 방의 Job으로 넘김 |
| `Room::Enter` / `Leave` / `OnEnterState` | Room Job | 응답과 Ntf를 모두 여기서 생성·전송 |
| `Room::ScheduleStateTimeout` | 타이머 → Room Job | weak_ptr + serial |
| `Room::StartTick` | 타이머 → Room Job | weak_ptr + atomic (4장의 예외) |
| `BotSession::OnRecv` → `BotPacketRouter` | IOCP | 패킷을 해석해 `BotContext::PostToModule` / `PostLatestToModule`로 넘김 |
| 봇 모듈의 패킷 핸들러 | BotContext Job | 봇 상태 변경, 다음 패킷 전송 |
