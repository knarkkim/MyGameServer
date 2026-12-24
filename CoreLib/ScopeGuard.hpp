#pragma once

/// <summary>
/// 블록이 끝날때 항상 실행되도록 함수형태로 등록.
/// </summary>
namespace ServerCore
{
    template<typename Func>
    class ScopeGuard
    {
    public:
        explicit ScopeGuard(Func&& func)
            : _func(std::forward<Func>(func))
        {
        }

        ~ScopeGuard()
        {
            _func();
        }

        ScopeGuard(const ScopeGuard&) = delete;
        ScopeGuard& operator=(const ScopeGuard&) = delete;

    private:
        Func _func;
    };

    template<typename Func>
    ScopeGuard(Func&&) -> ScopeGuard<Func>;
}