#include "IocpCore.h"
#include "Service.h"
#include "ThreadManager.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <exception>
#include <future>
#include <stdexcept>

namespace ServerCore
{
	namespace
	{
		struct ThrowOnCopy
		{
			ThrowOnCopy() = default;
			ThrowOnCopy(ThrowOnCopy&&) = default;
			ThrowOnCopy(const ThrowOnCopy&) { throw std::runtime_error("copy failed"); }
			void operator()() const {}
		};

		class Completion final : public IocpObject
		{
		public:
			explicit Completion(std::function<void()> callback) : _callback(std::move(callback)) {}
			HANDLE GetHandle() override { return nullptr; }
			void Dispatch(IocpEvent*, DWORD, bool, DWORD) override { _callback(); }

		private:
			std::function<void()> _callback;
		};

		void InstallTerminateHandler()
		{
			std::set_terminate([] { std::_Exit(73); });
		}

		bool PostCompletion(IocpCore& core, IocpEvent& event)
		{
			return PostQueuedCompletionStatus(core.GetHandle(), 0, 0, &event) != FALSE;
		}
	} // namespace

	TEST(ThreadManagerTest, CountsOwnedThreadsThroughJoinAndCanLaunchAgain)
	{
		ThreadManager manager;
		manager.JoinAll();
		EXPECT_EQ(manager.GetThreadCount(), 0u);
		std::promise<void> ran;
		auto done = ran.get_future();
		ASSERT_TRUE(manager.Launch(ThreadRole::Background, [&] { ran.set_value(); }));
		EXPECT_EQ(done.wait_for(std::chrono::seconds(5)), std::future_status::ready);
		EXPECT_EQ(manager.GetThreadCount(), 1u);

		EXPECT_TRUE(manager.Launch(ThreadRole::Control, [] {}));
		EXPECT_EQ(manager.GetThreadCount(), 2u);
		manager.JoinAll();
		EXPECT_EQ(manager.GetThreadCount(), 0u);

		EXPECT_TRUE(manager.Launch(ThreadRole::Background, [] {}));
		manager.JoinAll();
		EXPECT_EQ(manager.GetThreadCount(), 0u);
	}

	TEST(ThreadManagerTest, ManagersAndWorkerRolesAreIndependent)
	{
		ThreadManager iocp;
		ThreadManager jobs;
		std::promise<void> exitJob;
		auto exit = exitJob.get_future();
		std::promise<ThreadRole> iocpRole;
		std::promise<ThreadRole> jobRole;
		auto iocpResult = iocpRole.get_future();
		auto jobResult = jobRole.get_future();

		const bool startedIocp = iocp.Launch(ThreadRole::IocpWorker, [&] {
			EXPECT_TRUE(ThreadContext::IsIocpWorker());
			iocpRole.set_value(ThreadContext::GetRole());
		});
		const bool startedJob = jobs.Launch(ThreadRole::JobWorker, [&] {
			EXPECT_FALSE(ThreadContext::IsIocpWorker());
			jobRole.set_value(ThreadContext::GetRole());
			exit.wait();
		});
		iocp.JoinAll();
		EXPECT_EQ(jobs.GetThreadCount(), startedJob ? 1u : 0u);
		EXPECT_EQ(ThreadContext::GetRole(), ThreadRole::External);
		exitJob.set_value();
		jobs.JoinAll();

		ASSERT_TRUE(startedIocp);
		ASSERT_TRUE(startedJob);
		EXPECT_EQ(iocpResult.get(), ThreadRole::IocpWorker);
		EXPECT_EQ(jobResult.get(), ThreadRole::JobWorker);
	}

	TEST(ThreadManagerTest, FailedLaunchPreservesPreviouslyLaunchedThread)
	{
		ThreadManager manager;
		std::promise<void> releaseWorker;
		auto release = releaseWorker.get_future();
		ASSERT_TRUE(manager.Launch(ThreadRole::Background, [&] { release.wait(); }));
		EXPECT_FALSE(manager.Launch(ThreadRole::Background, {}));

		const std::function<void()> task = ThrowOnCopy{};
		EXPECT_FALSE(manager.Launch(ThreadRole::Background, task));
		EXPECT_EQ(manager.GetThreadCount(), 1u);

		releaseWorker.set_value();
		manager.JoinAll();
		EXPECT_EQ(manager.GetThreadCount(), 0u);
	}

	TEST(ThreadContextTest, RoleRestoresAfterNestedScopeAndException)
	{
		EXPECT_EQ(ThreadContext::GetRole(), ThreadRole::External);
		{
			ThreadContext::RoleScope main(ThreadRole::Main);
			{
				ThreadContext::RoleScope control(ThreadRole::Control);
				EXPECT_EQ(ThreadContext::GetRole(), ThreadRole::Control);
			}
			EXPECT_EQ(ThreadContext::GetRole(), ThreadRole::Main);
			EXPECT_THROW(
				{
					ThreadContext::RoleScope job(ThreadRole::JobWorker);
					throw std::runtime_error("scope");
				},
				std::runtime_error);
			EXPECT_EQ(ThreadContext::GetRole(), ThreadRole::Main);
		}
		EXPECT_EQ(ThreadContext::GetRole(), ThreadRole::External);
	}

	TEST(ThreadContextTest, DispatchScopeIsIndependentOfRoleAndRestoredAfterNestedDispatch)
	{
		IocpCore core;
		ASSERT_TRUE(core.IsValid());
		IocpEvent event(EventType::Recv);
		event.SetOwner(std::make_shared<Completion>([&] {
			EXPECT_EQ(ThreadContext::GetRole(), ThreadRole::External);
			EXPECT_TRUE(ThreadContext::IsInIocpDispatch());
			EXPECT_EQ(core.Dispatch(0), DispatchResult::Timeout);
			EXPECT_TRUE(ThreadContext::IsInIocpDispatch());
		}));

		ASSERT_TRUE(PostCompletion(core, event));
		EXPECT_EQ(core.Dispatch(0), DispatchResult::Success);
		EXPECT_FALSE(ThreadContext::IsInIocpDispatch());
		ASSERT_TRUE(core.PostShutdownPackets(1).IsSuccess());
		EXPECT_EQ(core.Dispatch(0), DispatchResult::Shutdown);
		EXPECT_FALSE(ThreadContext::IsInIocpDispatch());
	}

	TEST(ThreadManagerDeathTest, RejectsSelfJoin)
	{
		EXPECT_EXIT(
			{
				InstallTerminateHandler();
				ThreadManager manager;
				if(!manager.Launch(ThreadRole::Background, [&] {
					   InstallTerminateHandler();
					   manager.JoinAll();
				   })) {
					std::_Exit(1);
				}
				manager.JoinAll();
			},
			::testing::ExitedWithCode(73),
			"");
	}

	TEST(ThreadManagerDeathTest, RejectsLifecycleCallsFromAnotherThread)
	{
		EXPECT_EXIT(
			{
				InstallTerminateHandler();
				ThreadManager manager;
				std::thread external([&] {
					InstallTerminateHandler();
					(void)manager.GetThreadCount();
				});
				external.join();
			},
			::testing::ExitedWithCode(73),
			"");
	}

	TEST(ThreadManagerDeathTest, RequiresJoinBeforeDestruction)
	{
		EXPECT_EXIT(
			{
				InstallTerminateHandler();
				ThreadManager manager;
				if(!manager.Launch(ThreadRole::Background, [] {})) {
					std::_Exit(1);
				}
			},
			::testing::ExitedWithCode(73),
			"");
	}

	TEST(ThreadManagerDeathTest, WorkerExceptionFailsFast)
	{
		EXPECT_EXIT(
			{
				InstallTerminateHandler();
				ThreadManager manager;
				if(!manager.Launch(ThreadRole::IocpWorker, [] {
					   InstallTerminateHandler();
					   throw std::runtime_error("worker failure");
				   })) {
					std::_Exit(1);
				}
				manager.JoinAll();
			},
			::testing::ExitedWithCode(73),
			"");
	}

	TEST(ThreadContextDeathTest, RejectsListenerStopOnIocpWorker)
	{
		EXPECT_EXIT(
			{
				InstallTerminateHandler();
				ThreadContext::RoleScope role(ThreadRole::IocpWorker);
				Listener listener(nullptr);
				listener.Stop();
				std::_Exit(1);
			},
			::testing::ExitedWithCode(73),
			"");
	}

	TEST(ThreadContextDeathTest, RejectsServiceCloseDuringExternalDispatch)
	{
		EXPECT_EXIT(
			{
				InstallTerminateHandler();
				auto core = std::make_shared<IocpCore>();
				ServerService service({}, core, {}, ServerServiceOptions{});
				IocpEvent event(EventType::Recv);
				event.SetOwner(std::make_shared<Completion>([&] { service.CloseService(); }));
				if(!core->IsValid() || !PostCompletion(*core, event)) {
					std::_Exit(1);
				}
				core->Dispatch(0);
				std::_Exit(1);
			},
			::testing::ExitedWithCode(73),
			"");
	}
} // namespace ServerCore
