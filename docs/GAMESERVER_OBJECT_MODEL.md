# GameServer 객체 모델

GameServer의 주요 객체(GameSession, User, LoginManager, RoomManager, Room, Player)가
무엇을 갖고, 누가 만들고, 언제 사라지고, 어느 스레드가 소유하는지 정리한 문서다.
코드 작업시 이 문서와 `docs/THREADING_RULES.md`를 함께 확인한다.

## 1. 한눈에 보기

```
GameSession (연결, 풀에서 재사용)                         [IOCP 흐름]
  ├─(strong)─▶ User (로그인 ~ 끊김)                        [IOCP 흐름, 방 캐시 외 불변]
  │              ├─(weak)─▶ Session
  │              └─(weak)─▶ Room (현재 방 캐시)
  ├─(strong)─▶ LoginManager (accountId -> 로그인 연결)     [mutex]
  └─(strong)─▶ RoomManager (방 목록, userId -> roomId)     [Job]
                 └─(strong)─▶ Room (게임 한 판)            [Job]
                                ├─(weak)─▶ RoomManager
                                └─(strong)─▶ Player (방 안 캐릭터)  [Room Job]
                                               └─(strong)─▶ User
```

- strong = `shared_ptr` (수명을 유지), weak = `weak_ptr` (수명을 늘리지 않음)
- 순환 참조 없음. 역방향 참조는 모두 weak.

### 참조 종류를 고르는 기준

위아래(부모/자식)가 아니라 **수명 의존**으로 판단한다.

- **강한 참조**: 내가 살아 있는 동안 상대도 반드시 살아 있어야 한다 (소유, 또는 동작에 꼭 필요한 의존)
- **약한 참조**: 상대가 먼저 사라져도 된다. 쓸 때마다 `lock()`으로 살아 있는지 확인한다 (역참조, 관찰자, 캐시, 재사용되는 대상)

현재 코드의 예:

| 참조 | 종류 | 이유 |
|---|---|---|
| RoomManager → Room, Room → Player | 강 | 소유 (부모가 자식 수명 책임) |
| GameSession → User | 강 | 소유 (로그인 때 만들고 연결이 끊기면 놓는다) |
| Room → RoomManager | 약 | 역참조. 강하면 순환 |
| Player → User | 강 | 소유가 아니라 의존 (Player가 있는 동안 송신 대상 필요). 서로 다른 트리 |
| GameSession → RoomManager / LoginManager / 패킷 핸들러 | 강 | 소유가 아니라 의존 (모든 GameSession이 함께 쓰는 객체) |
| User → Session | 약 | Session은 풀에서 재사용되어 수명이 따로 논다 (+ connectionId로 세대 확인) |
| User → Room | 약 | 현재 방 캐시. 강하면 Room → Player → User → Room으로 순환 |
| 타이머 콜백 → Room, LoginManager → Session | 약 | 예약/레지스트리가 대상 수명을 늘리면 안 된다 |
| `DoAsync` Job에 담긴 owner | 강 (일시적) | 그 Job이 실행될 때까지만 대상을 살려 둔다 |
| Room → `GlobalTimer&` | 참조 | 런타임이 모든 Room보다 오래 산다는 구조상 보장 |

판단 질문:

1. 상대가 나보다 먼저 사라질 수 있나? → 없으면 강, 있으면 약.
2. 강한 참조만 따라갔을 때 원이 생기나? → 생기면 하나는 약하게.
   **객체가 멤버로 갖는 강한 참조(`shared_ptr`)는 항상 한 방향으로만 이어지고 순환하지 않는다(DAG). 반대 방향의 참조는 `weak_ptr`를 쓴다.**
   (`DoAsync` Job이 owner를 잡는 것은 예외다. Job이 실행되고 나면 풀린다.)
3. 상대가 재사용되는 객체인가(Session 등)? → 약한 참조 + 세대 식별자(`connectionId`)를 함께 확인. `weak_ptr`만으로는 재사용을 못 잡는다.
4. 구조상 수명이 보장되나? → 일반 참조/포인터로 충분.

주의:

- `weak_ptr::lock()` 결과는 그 자리에서만 쓰고 멤버에 저장하지 않는다 (저장하면 강한 참조가 된다).
- 이 프로젝트의 `shared_ptr`는 "공동 소유"보다 "비동기 Job/타이머 실행 중 수명 연장" 용도가 크다. 소유자가 하나뿐이고 비동기로 넘기지 않는 객체는 `unique_ptr`를 우선 고려한다.

## 2. 객체별 정의

모든 객체를 같은 항목, 같은 순서로 적는다. 로거와 지표 핸들은 적지 않는다.

### GameSession  (`GameServer/GameSession.*`)
- **역할**: TCP 연결 하나. CoreLib `Session`을 상속하고, 받은 패킷을 처리하거나 상태의 주인에게 넘긴다.
- **소유**: `_user`(로그인 전 nullptr)
- **참조**: `RoomManagerRef`, `LoginManagerRef`, 패킷 핸들러. 모든 GameSession이 함께 쓰는 객체라 강한 참조로 의존한다.
- **수명**
  - 생성: CoreLib `SessionPool`이 관리한다.
  - 해제: 연결이 끊기면 풀로 돌아가 다른 연결에 재사용된다.
- **실행 스레드**: IOCP 워커. `OnConnected` → `OnRecv`(패킷 핸들러) → `OnDisconnected` 순서는 CoreLib가 보장한다.
  `OnDisconnected`는 마지막 I/O 처리를 끝낸 스레드에서 불리므로 Job 워커일 수도 있다. 남은 I/O가 없어 `OnRecv`와 겹치지 않는다.
- **주요 동작**
  - `HandleReqLogIn`: 검증 → `User` 생성 → `LoginManager::Register` → `ResLogIn` 전송 (IOCP에서 직접. 서버 정원 초과 여부는 `LoginManager`가 판단)
  - `HandleReqEnterRoom`: 로그인 확인(안 했으면 바로 실패 응답) → `RoomManager::RequestEnter`를 `DoAsync`
  - `HandleReqPlayerMove` / `HandleReqPlayerAttack`: `User`의 방 캐시로 Room을 찾아 `Room::OnMoveInput` / `OnAttackInput`을 `DoAsync`. 방 밖이면 무시
  - `OnDisconnected`: `_user` 해제 → `LoginManager::Unregister` → `RoomManager::Leave`를 `DoAsync`
- **주의점**: Room/Player 상태를 읽거나 방을 고르지 않는다. 방을 직접 들고 있지 않다.

### User  (`GameServer/User.*`)
- **역할**: 로그인한 사용자. 게임 상태(위치, 팀 등)는 없다.
- **소유** (모두 `const`)
  - `GetId()`: 로그인(연결)마다 새로 발급되는 id. Room/RoomManager/LoginManager가 사용자를 구분하는 키.
  - `GetAccountId()`: 계정 id. 같은 계정이 다시 접속하면 같다.
- **참조** (모두 약한 참조)
  - `weak_ptr<Session>` + `connectionId`: 송신 대상. `const`라 생성 후 바뀌지 않는다.
  - `GetRoom()`: 현재 방의 캐시(`std::atomic<std::weak_ptr<Room>>`)
- **수명**
  - 생성: `GameSession::HandleReqLogIn`에서 만든다. 로그인에 성공하면 GameSession이 갖는다.
  - 해제: 연결이 끊기면 GameSession이 놓고, 참조가 모두 사라지면 해제된다.
- **실행 스레드**: 정해진 스레드가 없다. 방 캐시를 빼면 생성 후 불변이라 어느 스레드에서 읽어도 안전하다.
  방 캐시는 Room Job이 입장/퇴장 때 쓰고, IOCP 스레드가 인게임 패킷을 넘길 때 읽는다.
- **주요 동작**
  - `Send()`: `TrySend`에 `connectionId`를 넘긴다. 송신 큐에 넣기만 한다.
  - `SendImmediately()`: `TrySendImmediately`에 `connectionId`를 넘긴다. 전송까지 시작한다.
  - 둘 다 이미 끊기고 재사용된 Session이면 보내지 않는다. 고르는 기준은 `docs/THREADING_RULES.md` 2장에 있다.
- **주의점**: 계정 id를 방/로그인 키로 쓰지 않는다. 중복 로그인 시 이전 연결의 늦은 Leave가 새 연결의 상태를 지우는 문제를 막기 위해 연결마다 다른 `GetId()`를 쓴다.

### LoginManager  (`GameServer/LoginManager.*`)
- **역할**: 로그인한 계정 목록과 동시 로그인 상한을 관리한다.
- **소유**: `_accounts`(accountId → `{userId, weak Session, connectionId}`), 동시 로그인 상한
- **참조**: `_accounts`에 담긴 `weak_ptr<Session>`
- **수명**
  - 생성: 서버가 시작할 때 하나 만든다.
  - 해제: 서버가 종료될 때 해제된다.
- **실행 스레드**: 정해진 스레드가 없다. 여러 IOCP 스레드에서 호출하므로 짧은 `std::mutex`로 보호한다.
- **주요 동작**
  - `Register`: 계정을 등록한다. 이미 로그인한 계정이면 새 로그인을 받고 이전 연결 정보를 돌려준다. 호출자가 `TryDisconnect`로 기존 연결을 끊는다.
  - `Unregister(accountId, userId)`: 그 계정이 아직 이 userId로 등록돼 있을 때만 지운다.
- **주의점**: lock 안에서는 맵만 바꾼다. 연결 끊기와 전송은 호출자가 lock 밖에서 한다.

### RoomManager  (`GameServer/RoomManager.*`)
- **역할**: 방 목록과 사용자 소속(userId → roomId)을 관리하고 방을 배정한다. `Common::JobQueue` 상속.
- **소유**
  - `_rooms`: roomId → `{RoomRef, 상태 사본, 인원 사본, pendingCount(자리 예약)}`
  - `_userRooms`: userId → roomId (입장 요청을 보낸 시점부터 기록)
- **참조**: `GlobalJobQueue`(weak), `GlobalTimer&`, `GameResultRecorderRef`. 새로 만드는 Room에 넘긴다.
- **수명**
  - 생성: 서버가 시작할 때 하나 만든다.
  - 해제: 서버가 종료될 때 해제된다.
- **실행 스레드**: RoomManager Job. 모든 멤버 함수는 `DoAsync`로 호출한다. lock 없음.
- **주요 동작**
  - `RequestEnter(user, roomId)`: `roomId == 0`이면 자동 배정(Ready/Countdown + 빈자리 중 가장 많이 찬 방, 없으면 생성). 예약 증가 + 소속 기록 후 `Room::Enter`를 `DoAsync`.
  - `Leave(userId)`: 소속 방에 `Room::Leave`를 `DoAsync`.
  - `OnEnterResult(roomId, userId, accepted)`: 예약 감소. 받아들여졌으면 인원 사본 증가, 거절이면 소속 기록 삭제.
  - `OnRoomStatus(roomId, state, count)`: 사본 갱신. Finished + 인원 0 + 예약 0이면 목록에서 제거.
- **주의점**
  - 방 상태를 직접 읽지 않는다. Room이 보내는 보고(`OnEnterResult`, `OnRoomStatus`)로 만든 사본을 본다.
  - 사본은 실제 상태보다 늦을 수 있다. 자동 배정한 순간에는 Countdown이었는데 Room 도착 시 Playing이면 `GAME_IN_PROGRESS`를 받는다(드묾). 자동 배정 시 다른 방으로 재시도하도록 개선 가능.
  - 빈 Ready 방은 목록에서 지우지 않고 재사용한다.

### Room  (`GameServer/Room.*`)
- **역할**: 게임 한 판. `Common::JobQueue` 상속. 상태 머신 `Ready → Countdown → Playing → Finished` (`GameState.h`).
- **소유**: `_players`(userId → Player), `GameRule`(팀 배정/점수/판정), 상태, 이번 판 정보(gameId, 시작 시각, 도중 이탈자),
  고정 스텝 시계(`FixedTickClock`), 다음 틱에 판정할 공격 요청(`_pendingAttacks`)
- **참조**: `RoomManager`(weak, 보고용), `GlobalJobQueue`(weak), `GlobalTimer&`, `GameResultRecorderRef`
- **수명**
  - 생성: `RoomManager::CreateRoom`에서 만든다.
  - 해제: RoomManager 목록에서 빠지고 남은 Job/타이머가 끝나면 해제된다.
- **실행 스레드**: Room Job. 상태를 다루는 멤버 함수는 `DoAsync`로만 호출한다. lock 없음.
- **주요 동작**
  - `Enter(UserRef)`: 검사 → 팀 배정 → Player 생성 → `Spawn` → `ResEnterRoom` / `NtfPlayerEnterRoom` 전송 → RoomManager에 보고
  - `Leave(userId)`: Player 제거 → `NtfPlayerLeaveRoom` → 상태 전이 판단 → 보고
  - 상태 진입마다 `NtfCountdown` / `NtfGameStart` / `NtfGameEnd` 브로드캐스트
  - `OnMoveInput` / `OnAttackInput`: 이동 입력은 Player에 저장하고, 공격은 모아 둔다. 둘 다 다음 틱에서 처리한다
  - `Update`(`Playing` 중, 기본 30Hz): 밀린 만큼 `SimulateTick`(부활 → 이동 → 위치 기록 → 공격 판정)을 돌리고 `NtfWorldSnapshot`을 보낸다.
    틱 안의 `NtfPlayerRespawn` / `NtfPlayerAttack`은 큐에만 넣고 스냅샷과 함께 보낸다
  - 경기가 끝나면 결과를 `IGameResultRecorder`로 넘긴다 (파일 쓰기는 전용 스레드)
  - `ReportEnterResult` / `ReportStatus`: 입장/퇴장/상태 전이 후 RoomManager에 보고한다
- **주의점**
  - 상태 타이머는 `weak_ptr<Room>` + 상태 serial로 걸고 `DoAsync(&Room::OnStateTimeout, serial)`로 들어온다.
  - 틱 타이머는 `weak_ptr<Room>`으로 걸고 `DoAsync(&Room::Update)`로 들어온다. 이전 `Update`가 아직 실행 전이면 넣지 않는다(`_updateQueued`).

### Player  (`GameServer/Player.*`)
- **역할**: 방 안의 캐릭터. 이번 방/이번 판의 상태만 갖는다.
- **소유**: `Team`, `Transform`(위치/방향), `Stat`(HP/속도), 마지막 이동 입력, 생존 여부와 부활·다음 공격 틱, 킬/데스,
  최근 32틱의 위치 기록(랙 보상용)
- **참조**: `UserRef`(송신, id). Player가 있는 동안 송신 대상이 필요해서 강한 참조로 의존한다.
- **수명**
  - 생성: `Room::Enter` 성공 시. 다른 방에 들어가면 새 Player가 만들어진다.
  - 해제: `Room::Leave` 또는 Room 해제 시.
- **실행 스레드**: 그 Player가 속한 Room의 Job에서만 읽고 쓴다.
- **주요 동작**
  - `GetId()`: `User::GetId()`와 같다.
  - `Send()` / `SendImmediately()`: `User`의 같은 함수를 부른다.
  - `AcceptMoveInput`: 순번이 이전보다 큰 이동 입력만 받아 저장한다.
  - `RecordPosition` / `PositionAt`: 틱마다 위치를 기록하고, 랙 보상 때 지난 틱의 위치를 찾는다.
- **주의점**
  - Room을 역참조하지 않는다. Player를 다루는 코드는 항상 Room Job 안이므로 Room은 `this`다. Player 동작이 방 전체에 영향을 주면 Room이 처리하거나 Room을 인자로 넘긴다.
  - 위치/능력치는 Room이 정한다 (`Room::Spawn`, `Room::SpawnAll`). Player 생성자는 값을 세팅하지 않는다.

## 3. 수명 타임라인

```
연결 수락 ─▶ GameSession 사용 시작 (풀에서 꺼냄)
ReqLogIn  ─▶ User 생성, LoginManager 등록, ResLogIn
ReqEnterRoom ─▶ RoomManager가 방 선택(필요 시 Room 생성) ─▶ Room이 Player 생성 + 스폰, ResEnterRoom
              ... Countdown ─▶ Playing (SpawnAll, NtfGameStart, 틱 시작) ─▶ Finished (틱 정지, NtfGameEnd)
ReqPlayerMove / ReqPlayerAttack ─▶ Room이 다음 틱에 반영 ─▶ NtfWorldSnapshot
연결 끊김 ─▶ GameSession: User 해제, LoginManager 해제, RoomManager::Leave ─▶ Room::Leave(Player 제거)
           ─▶ GameSession은 풀로 반환
방에 아무도 없고 Finished ─▶ RoomManager 목록에서 Room 제거
```

## 4. 소유 스레드 요약

| 객체/상태 | 소유 흐름 | 접근 방법 |
|---|---|---|
| GameSession `_user` | 그 Session의 IOCP 콜백 흐름 | 해당 Session의 콜백/핸들러 안에서만 |
| User (id, 계정, 연결) | 생성 후 불변 | 어디서나 읽기 가능 |
| User `_room` (현재 방 캐시) | 쓰기는 Room Job | `atomic`. 어디서나 읽되, Room이 `_players`로 다시 확인 |
| LoginManager 맵 | mutex | 짧은 lock, lock 안에서 Send/Disconnect 금지 |
| RoomManager `_rooms`, `_userRooms` | RoomManager Job | `roomManager->DoAsync(...)` |
| Room 상태, `_players`, `GameRule` | 그 Room의 Job | `room->DoAsync(...)` |
| Player의 모든 상태 | 그 Player가 속한 Room의 Job | Room 멤버 함수 안에서만 |

## 5. 흐름 사이 통신 규칙

- GameSession → RoomManager: `RequestEnter`, `Leave` (`DoAsync`)
- GameSession → Room: `OnMoveInput`, `OnAttackInput` (`DoAsync`, RoomManager를 거치지 않음)
- RoomManager → Room: `Enter`, `Leave` (`DoAsync`). 같은 사용자에 대한 Enter와 Leave는 RoomManager가 순서대로 넣으므로 Room에서도 그 순서로 실행된다.
- Room → RoomManager: `OnEnterResult`, `OnRoomStatus` (`DoAsync`)
- 타이머 → Room: `DoAsync(&Room::OnStateTimeout, serial)`, `DoAsync(&Room::Update)`
- 응답/알림 패킷은 그 내용을 결정하는 상태의 주인이 보낸다 (모든 Ntf와 입장 처리 결과는 Room Job에서).
  `ResEnterRoom`의 실패 응답은 먼저 판단한 쪽이 보낸다: 로그인 전이면 GameSession, 이미 방에 있거나 없는 방이면 RoomManager.

## 6. 확장할 때의 기준

- **새 인게임 패킷**: 이동, 공격처럼 `User`의 방 캐시로 Room을 찾아 `room->DoAsync(&Room::OnXxx, userId, ...)`로 바로 넘긴다.
  매 패킷을 RoomManager Job으로 보내면 병목과 지연이 생긴다.
  캐시는 읽은 순간의 사본이므로, Room은 `_players`에 userId가 있는지 다시 확인하고 없으면 무시한다.
- **Player에 Room 역참조를 추가하지 않는다** (위 2장 참고).
- **새 방 기능**: Room 멤버 함수로 만들고 `DoAsync`로 호출. RoomManager가 알아야 하는 변화(인원/상태)는 `ReportStatus`로 보고.
- **방 나가기(ReqLeaveRoom)**: 아직 없음. 추가 시 GameSession → `RoomManager::Leave`(소속 삭제) → `Room::Leave` 흐름을 재사용한다. 지금은 Finished 방에 남은 사용자가 끊기 전까지 새 방에 못 들어간다(`ALREADY_IN_ROOM`).
- **id 고유성**: `User::GenerateId`, `GenerateGameId`는 프로세스 안에서만 고유하다. 서버 여러 대/재시작 대비는 Snowflake 방식 IdGenerator로 교체 예정.
