#pragma once

#include <cstdint>

namespace ServerCore
{
	enum class ThreadRole : std::uint8_t
	{
		External,
		Main,
		IocpWorker,
		JobWorker,
		DbWorker,
		Control,
		Background
	};

	class ThreadContext
	{
		friend class IocpCore;

	public:
		static ThreadRole GetRole() noexcept { return _role; }
		static bool IsIocpWorker() noexcept { return GetRole() == ThreadRole::IocpWorker; }
		static bool IsInIocpDispatch() noexcept { return _inIocpDispatch; }

		// 명시적으로 역할을 등록하는 범위. 같은 스레드에서 역순으로 해제한다.
		class RoleScope final
		{
		public:
			explicit RoleScope(ThreadRole role) noexcept : _previous(_role) { _role = role; }
			~RoleScope() { _role = _previous; }

			RoleScope(const RoleScope&) = delete;
			RoleScope& operator=(const RoleScope&) = delete;

		private:
			const ThreadRole _previous;
		};

	private:
		class IocpDispatchScope final
		{
		public:
			IocpDispatchScope() noexcept : _previous(_inIocpDispatch) { _inIocpDispatch = true; }
			~IocpDispatchScope() { _inIocpDispatch = _previous; }

			IocpDispatchScope(const IocpDispatchScope&) = delete;
			IocpDispatchScope& operator=(const IocpDispatchScope&) = delete;

		private:
			const bool _previous;
		};

		inline static thread_local ThreadRole _role = ThreadRole::External;
		inline static thread_local bool _inIocpDispatch = false;
	};
} // namespace ServerCore
