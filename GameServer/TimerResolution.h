#pragma once

#include <Windows.h>
#include <timeapi.h> // timeBeginPeriod / timeEndPeriod (winmm)

// 이 프로세스의 Windows 타이머 해상도를 올린다 (RAII).
//
// 기본 해상도(약 15.6ms)에서는 GlobalTimer의 대기(condition_variable::wait_until)가 늦게 깨어나
// 33ms 틱이 47ms로 튈 수 있다. 1ms로 올리면 깨어나는 시각의 지터가 줄어든다.
//
//   - Windows 10 2004부터 프로세스 단위로 적용된다 (다른 프로세스에 영향 없음, 서버가 직접 호출해야 함)
//   - Windows 11에서는 창을 가진 프로세스가 최소화/가려진 상태면 보장되지 않는다
//     (로컬에서 콘솔 창을 최소화하고 측정할 때 주의)
//   - 시작과 끝을 짝지어 호출해야 한다 -> 생성자/소멸자로 묶었다
class TimerResolutionScope
{
public:
    explicit TimerResolutionScope(UINT periodMs) : _periodMs(periodMs)
    {
        _active = (::timeBeginPeriod(_periodMs) == TIMERR_NOERROR);
    }

    ~TimerResolutionScope()
    {
        if (_active)
            ::timeEndPeriod(_periodMs);
    }

    TimerResolutionScope(const TimerResolutionScope&) = delete;
    TimerResolutionScope& operator=(const TimerResolutionScope&) = delete;

    bool IsActive() const { return _active; }
    UINT PeriodMs() const { return _periodMs; }

private:
    const UINT _periodMs;
    bool _active = false;
};
