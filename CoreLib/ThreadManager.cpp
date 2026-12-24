#include "pch.h"

#include "ThreadManager.h"

#include "CoreMacro.h"

#include <exception>
#include <utility>

namespace ServerCore
{
	ThreadManager::ThreadManager(std::shared_ptr<ILogger> logger) noexcept
		: _owner(std::this_thread::get_id()), _logger(std::move(logger))
	{
	}

	ThreadManager::~ThreadManager()
	{
		CheckOwner();
		if(!_threads.empty()) {
			SERVER_LOG_FATALF(_logger, "ThreadManager must be joined before destruction.");
			std::terminate();
		}
	}

	bool ThreadManager::Launch(ThreadRole role, const std::function<void()>& task) noexcept
	{
		CheckOwner();
		if(!task) {
			return false;
		}

		try {
			// 스레드 생성 전에 callable 복사를 마친다. vector는 할당 이후 스레드를 생성하며 이동은 noexcept다.
			_threads.emplace_back([role, task = task, logger = _logger] {
				ThreadContext::RoleScope context(role);
				try {
					task();
				} catch(const std::exception& error) {
					SERVER_LOG_FATALF(logger, "Worker task threw an exception. what={}", error.what());
					std::terminate();
				} catch(...) {
					SERVER_LOG_FATALF(logger, "Worker task threw an unknown exception.");
					std::terminate();
				}
			});
			return true;
		} catch(...) {
			SERVER_LOG_ERRORF(_logger, "Failed to launch worker.");
			return false;
		}
	}

	void ThreadManager::JoinAll() noexcept
	{
		// 관리 대상 스레드는 생성 스레드와 다르므로 여기서 self-join을 차단한다.
		CheckOwner();
		try {
			for(auto& thread : _threads) {
				thread.join();
			}
			_threads.clear();
		} catch(...) {
			SERVER_LOG_FATALF(_logger, "Failed to join worker.");
			std::terminate();
		}
	}

	std::size_t ThreadManager::GetThreadCount() const noexcept
	{
		CheckOwner();
		return _threads.size();
	}

	void ThreadManager::CheckOwner() const noexcept
	{
		if(std::this_thread::get_id() != _owner) {
			SERVER_LOG_FATALF(_logger, "ThreadManager lifecycle operation requires its creating thread.");
			std::terminate();
		}
	}
} // namespace ServerCore
