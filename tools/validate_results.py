#!/usr/bin/env python3
"""게임 결과 파일(results/game_results.jsonl) 정합성 검증.

GameServer가 한 판마다 남긴 결과 한 줄(JSON)을 읽어, 서로 맞아야 하는 값들이 맞는지 검사한다.
대량 봇 테스트 뒤에 "결과가 정상적으로 기록됐는가"를 숫자로 판정하는 용도.

사용 예 (저장소 루트에서)
    python tools/validate_results.py                      # 파일 전체 (서버 실행 단위로 나눠서)
    python tools/validate_results.py --last-run           # 마지막 서버 실행분만
    python tools/validate_results.py --last-run --expect-games 6
    python tools/validate_results.py --since-ms 1798231843187

종료 코드: 0 = 오류 없음, 1 = 오류 있음, 2 = 파일 / 인자 문제
(경고는 종료 코드에 영향을 주지 않는다. --strict면 경고도 실패로 본다)

검사 항목 (판마다)
  [E] 필드 누락 / 타입 오류, kills / deaths 음수
  [E] 팀 점수 = 그 팀 플레이어 kills 합계 (도중 이탈자 포함)
  [E] 전체 kills 합계 = 전체 deaths 합계 (같은 팀 공격이 없으므로)
  [E] 한 판 안에서 user_id / account_id 중복 없음
  [E] 종료 사유와 승패·점수가 맞음
        TargetKills : 승리 팀 점수 = 목표 킬, 진 팀 < 목표 킬
        TimeUp      : 점수가 높은 팀 승리, 같으면 무승부(None)
        Surrender   : 진 팀 전원 left_early, 승리 팀에 남은 플레이어가 있음
  [E] 시각: ended >= started, play_time_ms > 0
  [W] 인원 = --players (기본 12), 팀별 인원 = 절반
  [W] play_time_ms와 (ended - started)의 차이가 --time-tolerance-ms 이상
실행 단위 검사
  [E] 같은 실행 안에서 game_id 중복 없음
      (game_id는 서버 실행마다 1부터 다시 시작하므로, 이미 나온 id가 다시 나오면 새 실행으로 본다)
  [E] --expect-games를 주면 검사한 판 수와 같아야 함
  [W] 검사한 마지막 판이 --stale-minutes(기본 60분)보다 오래됨
      (다른 위치의 결과 파일을 읽고 있을 가능성. 서버 로그의 "Game result recorder started. path=" 확인)
"""

import argparse
import collections
import datetime
import json
import sys
import time
from pathlib import Path

TEAMS = ("Blue", "Red")
REASONS = ("TargetKills", "TimeUp", "Surrender", "Invalidated")

GAME_FIELDS = {
    "game_id": int, "room_id": int, "started_at_ms": int, "ended_at_ms": int, "play_time_ms": int,
    "winner": str, "reason": str, "blue_score": int, "red_score": int, "players": list,
}
PLAYER_FIELDS = {
    "user_id": int, "account_id": int, "team": str, "kills": int, "deaths": int, "left_early": bool,
}


class Report:
    def __init__(self, max_print):
        self.errors = []
        self.warnings = []
        self.max_print = max_print

    def error(self, where, message):
        self.errors.append(f"{where}: {message}")

    def warn(self, where, message):
        self.warnings.append(f"{where}: {message}")

    def print(self):
        for title, items in (("ERROR", self.errors), ("WARN", self.warnings)):
            if not items:
                continue
            print(f"\n[{title}] {len(items)}건")
            for item in items[: self.max_print]:
                print(f"  - {item}")
            if len(items) > self.max_print:
                print(f"  ... 외 {len(items) - self.max_print}건 (--max-print로 더 보기)")


def check_types(obj, fields, where, report):
    ok = True
    for name, expected in fields.items():
        if name not in obj:
            report.error(where, f"필드 없음: {name}")
            ok = False
        elif expected is int and (isinstance(obj[name], bool) or not isinstance(obj[name], int)):
            report.error(where, f"{name} 타입 오류: {obj[name]!r}")
            ok = False
        elif expected is not int and not isinstance(obj[name], expected):
            report.error(where, f"{name} 타입 오류: {obj[name]!r}")
            ok = False
    return ok


def check_game(game, where, args, report):
    if not check_types(game, GAME_FIELDS, where, report):
        return False

    players = game["players"]
    for i, player in enumerate(players):
        if not isinstance(player, dict) or not check_types(player, PLAYER_FIELDS, f"{where} players[{i}]", report):
            return False

    # ---- 값 범위 ----
    if game["reason"] not in REASONS:
        report.error(where, f"알 수 없는 reason: {game['reason']}")
    if game["winner"] not in TEAMS + ("None",):
        report.error(where, f"알 수 없는 winner: {game['winner']}")
    for player in players:
        if player["team"] not in TEAMS:
            report.error(where, f"user {player['user_id']}: 알 수 없는 team {player['team']}")
        if player["kills"] < 0 or player["deaths"] < 0:
            report.error(where, f"user {player['user_id']}: 음수 kills/deaths")

    # ---- 중복 ----
    for key in ("user_id", "account_id"):
        counts = collections.Counter(p[key] for p in players)
        dups = [value for value, n in counts.items() if n > 1]
        if dups:
            report.error(where, f"{key} 중복: {dups}")

    # ---- 점수 = kills 합 ----
    team_kills = {team: sum(p["kills"] for p in players if p["team"] == team) for team in TEAMS}
    scores = {"Blue": game["blue_score"], "Red": game["red_score"]}
    for team in TEAMS:
        if team_kills[team] != scores[team]:
            report.error(where, f"{team} 점수 {scores[team]} != kills 합 {team_kills[team]}")

    total_kills = sum(p["kills"] for p in players)
    total_deaths = sum(p["deaths"] for p in players)
    if total_kills != total_deaths:
        report.error(where, f"kills 합 {total_kills} != deaths 합 {total_deaths}")

    # ---- 종료 사유와 승패 ----
    reason, winner = game["reason"], game["winner"]
    if reason == "TargetKills":
        if winner not in TEAMS:
            report.error(where, "TargetKills인데 승리 팀이 없음")
        else:
            loser = "Red" if winner == "Blue" else "Blue"
            if scores[winner] != args.target_kills:
                report.error(where, f"TargetKills: 승리 팀 점수 {scores[winner]} != 목표 {args.target_kills}")
            if scores[loser] >= args.target_kills:
                report.error(where, f"TargetKills: 진 팀 점수 {scores[loser]}가 목표 이상")
    elif reason == "TimeUp":
        expected = "None" if scores["Blue"] == scores["Red"] else max(TEAMS, key=lambda t: scores[t])
        if winner != expected:
            report.error(where, f"TimeUp: winner {winner}, 점수상 {expected}")
    elif reason == "Surrender":
        if winner not in TEAMS:
            report.error(where, "Surrender인데 승리 팀이 없음")
        else:
            loser = "Red" if winner == "Blue" else "Blue"
            loser_players = [p for p in players if p["team"] == loser]
            if any(not p["left_early"] for p in loser_players):
                report.error(where, f"Surrender: 진 팀({loser})에 남아 있는 플레이어가 있음")
            if not any(not p["left_early"] for p in players if p["team"] == winner):
                report.error(where, f"Surrender: 승리 팀({winner})에 남은 플레이어가 없음")

    # ---- 시각 ----
    if game["ended_at_ms"] < game["started_at_ms"]:
        report.error(where, "ended_at_ms < started_at_ms")
    if game["play_time_ms"] <= 0:
        report.error(where, f"play_time_ms {game['play_time_ms']}")
    wall = game["ended_at_ms"] - game["started_at_ms"]
    if abs(wall - game["play_time_ms"]) >= args.time_tolerance_ms:
        report.warn(where, f"play_time_ms {game['play_time_ms']} vs 벽시계 {wall}ms")

    # ---- 인원 (테스트 설정에 따라 다를 수 있어 경고) ----
    if args.players and len(players) != args.players:
        report.warn(where, f"인원 {len(players)} (기대 {args.players})")
    if args.players:
        per_team = collections.Counter(p["team"] for p in players)
        for team in TEAMS:
            if per_team[team] != args.players // 2:
                report.warn(where, f"{team} 인원 {per_team[team]} (기대 {args.players // 2})")

    return True


def load(path, report):
    games = []
    with path.open(encoding="utf-8") as f:
        for line_no, line in enumerate(f, start=1):
            line = line.strip()
            if not line:
                continue
            try:
                game = json.loads(line)
            except json.JSONDecodeError as e:
                report.error(f"line {line_no}", f"JSON 파싱 실패: {e}")
                continue
            if not isinstance(game, dict):
                report.error(f"line {line_no}", "객체가 아님")
                continue
            games.append((line_no, game))
    return games


def split_runs(games):
    """game_id는 서버 실행마다 1부터 다시 시작한다 -> 이미 나온 id가 다시 나오면 새 실행."""
    runs, current, seen = [], [], set()
    for line_no, game in games:
        game_id = game.get("game_id")
        if game_id in seen:
            runs.append(current)
            current, seen = [], set()
        seen.add(game_id)
        current.append((line_no, game))
    if current:
        runs.append(current)
    return runs


def summarize(games):
    reasons = collections.Counter(g.get("reason") for _, g in games)
    winners = collections.Counter(g.get("winner") for _, g in games)
    play_times = [g["play_time_ms"] for _, g in games if isinstance(g.get("play_time_ms"), int)]
    players = sum(len(g.get("players", [])) for _, g in games)
    left = sum(1 for _, g in games for p in g.get("players", []) if isinstance(p, dict) and p.get("left_early"))
    lines = [
        f"판 수: {len(games)}  (플레이어 기록 {players}, 도중 이탈 {left})",
        "종료 사유: " + ", ".join(f"{k} {v}" for k, v in sorted(reasons.items())),
        "승리 팀: " + ", ".join(f"{k} {v}" for k, v in sorted(winners.items())),
    ]
    if play_times:
        lines.append(f"경기 시간: 평균 {sum(play_times) / len(play_times) / 1000:.1f}s, "
                     f"최소 {min(play_times) / 1000:.1f}s, 최대 {max(play_times) / 1000:.1f}s")
    return lines


def use_utf8_output():
    """출력을 UTF-8로 고정한다.

    Windows에서 출력이 콘솔이 아니라 파이프(CI, 다른 스크립트)로 가면 파이썬은 시스템 코드 페이지
    (GitHub 러너 = cp1252)로 인코딩해서 한글을 출력하다가 UnicodeEncodeError로 죽는다.
    """
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")


def main():
    use_utf8_output()
    parser = argparse.ArgumentParser(description="GameServer 결과 파일 정합성 검증")
    parser.add_argument("path", nargs="?", default="results/game_results.jsonl", help="결과 파일 경로")
    parser.add_argument("--last-run", action="store_true", help="마지막 서버 실행분만 검사")
    parser.add_argument("--since-ms", type=int, default=None, help="started_at_ms가 이 값 이상인 판만 검사 (Unix ms)")
    parser.add_argument("--expect-games", type=int, default=None, help="검사 대상 판 수가 이 값이어야 함")
    parser.add_argument("--target-kills", type=int, default=50, help="목표 킬 (서버 설정과 같게)")
    parser.add_argument("--players", type=int, default=12, help="한 판 인원 (0이면 인원 검사 안 함)")
    parser.add_argument("--time-tolerance-ms", type=int, default=1000, help="play_time과 벽시계 차이 허용치")
    parser.add_argument("--stale-minutes", type=int, default=60,
                        help="마지막 판이 이보다 오래됐으면 경고 (0이면 검사 안 함)")
    parser.add_argument("--max-print", type=int, default=20, help="종류별로 출력할 최대 건수")
    parser.add_argument("--strict", action="store_true", help="경고도 실패로 본다")
    args = parser.parse_args()

    path = Path(args.path)
    if not path.is_file():
        print(f"결과 파일이 없습니다: {path}", file=sys.stderr)
        return 2

    report = Report(args.max_print)
    runs = split_runs(load(path, report))
    if args.last_run and runs:
        runs = runs[-1:]

    checked = []
    for run_index, run in enumerate(runs, start=1):
        if args.since_ms is not None:
            run = [(n, g) for n, g in run if isinstance(g.get("started_at_ms"), int) and g["started_at_ms"] >= args.since_ms]
        for line_no, game in run:
            where = f"line {line_no} (run {run_index}, game {game.get('game_id')})"
            check_game(game, where, args, report)
        checked.extend(run)

    print(f"== 결과 검증: {path.resolve()}")
    print(f"서버 실행 수(추정): {len(runs)}{' (마지막 실행만)' if args.last_run else ''}")
    for line in summarize(checked):
        print(line)

    # 마지막 판 시각: 엉뚱한(오래된) 파일을 읽고 있지 않은지 눈으로 확인할 수 있게
    ended = [g["ended_at_ms"] for _, g in checked if isinstance(g.get("ended_at_ms"), int)]
    if ended:
        last_ms = max(ended)
        age_minutes = (time.time() * 1000 - last_ms) / 60000
        last_text = datetime.datetime.fromtimestamp(last_ms / 1000).strftime("%Y-%m-%d %H:%M:%S")
        print(f"마지막 판 종료: {last_text} ({age_minutes:.0f}분 전)")
        if args.stale_minutes > 0 and age_minutes > args.stale_minutes:
            report.warn("전체", f"마지막 판이 {age_minutes:.0f}분 전입니다. 다른 위치의 결과 파일을 읽고 있지 않은지 확인하세요 "
                              f"(서버 로그의 'Game result recorder started. path=')")

    if args.expect_games is not None and len(checked) != args.expect_games:
        report.error("전체", f"판 수 {len(checked)} != 기대 {args.expect_games}")

    report.print()

    failed = bool(report.errors) or (args.strict and bool(report.warnings))
    print(f"\n판정: {'실패' if failed else '통과'} (오류 {len(report.errors)}, 경고 {len(report.warnings)})")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
