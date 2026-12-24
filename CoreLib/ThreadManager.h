#pragma once

#include "ThreadContext.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

namespace ServerCore
{
	class ILogger;

	class ThreadManager final
	{
	public:
		explicit ThreadManager(std::shared_ptr<ILogger> logger = nullptr) noexcept;
		~ThreadManager();

		ThreadManager(const ThreadManager&) = delete;
		ThreadManager& operator=(const ThreadManager&) = delete;
		ThreadManager(ThreadManager&&) = delete;
		ThreadManager& operator=(ThreadManager&&) = delete;

		// 생성 스레드에서만 수명 관리 API를 호출한다.
		// 참조나 포인터로 캡처한 객체의 수명은 호출자가 보장한다.
		bool Launch(ThreadRole role, const std::function<void()>& task) noexcept;

		// 종료 신호는 호출자가 보낸다. JoinAll 완료 후 다시 Launch할 수 있다.
		void JoinAll() noexcept;

		// 실행을 끝냈지만 아직 Join하지 않은 스레드도 포함한다.
		std::size_t GetThreadCount() const noexcept;

	private:
		void CheckOwner() const noexcept;

		const std::thread::id _owner;
		const std::shared_ptr<ILogger> _logger;
		std::vector<std::thread> _threads;
	};
} // namespace ServerCore
