#include "Papyrus.h"
#include "Log.h"

namespace NBCPP::Papyrus
{
	namespace
	{
		class Callback : public RE::BSScript::IStackCallbackFunctor
		{
		public:
			explicit Callback(Fn a_fn) :
				_fn(std::move(a_fn)) {}

			void operator()(RE::BSScript::Variable a_result) override
			{
				NBCPP_TRY_BEGIN
				if (_fn) {
					_fn(a_result);
				}
				NBCPP_TRY_END("Papyrus callback")
			}
			bool CanSave() const override { return false; }
			void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

		private:
			Fn _fn;
		};
	}

	bool Call(const char* a_class, const char* a_function, RE::BSScript::IFunctionArguments* a_args, Fn a_cb)
	{
		auto vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
		if (!vm) {
			Log::Issue(Log::Code::E010_VMUnavailable, std::format("{}.{}", a_class, a_function));
			return false;
		}
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> functor(new Callback(std::move(a_cb)));
		const bool ok = vm->DispatchStaticCall(a_class, a_function, a_args, functor);
		if (!ok) {
			Log::Debug(std::format("{}.{} could not be called", a_class, a_function));
		}
		return ok;
	}

	bool CallMethod(RE::TESForm* a_form, const char* a_script, const char* a_function, RE::BSScript::IFunctionArguments* a_args, Fn a_cb)
	{
		auto vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
		if (!vm || !a_form) {
			return false;
		}
		auto policy = vm->GetObjectHandlePolicy();
		if (!policy) {
			return false;
		}
		const auto handle = policy->GetHandleForObject(a_form->GetFormType(), a_form);
		if (handle == policy->EmptyHandle()) {
			return false;
		}
		RE::BSTSmartPointer<RE::BSScript::Object> object;
		if (!vm->FindBoundObject(handle, a_script, object) || !object) {
			return false;
		}
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> functor(new Callback(std::move(a_cb)));
		return vm->DispatchMethodCall(handle, a_script, a_function, a_args, functor);
	}
}

namespace NBCPP::Scheduler
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		struct Job
		{
			Clock::time_point due;
			std::string id;
			std::function<void()> fn;
		};
		std::mutex g_lock;
		std::vector<Job> g_jobs;   // waiting for their time
		std::deque<Job> g_ready;   // due, waiting for a main thread slot (frame budget)
		std::atomic<bool> g_started{ false };
		std::atomic<bool> g_drainQueued{ false };
		std::atomic<float> g_budgetMs{ 0.0f };
		std::function<bool()> g_pausePredicate;  // guarded by g_lock

		std::mutex g_statLock;
		Stats g_stats;

		// background work that may wait while loading / in menus / in combat (Performance tab)
		bool Pausable(const std::string& a_id)
		{
			if (a_id.starts_with("shape:colltest") || a_id.starts_with("shape:preview") || a_id.starts_with("shape:save") || a_id.starts_with("shape:reeval")) {
				return false;
			}
			return a_id.starts_with("smp:") || a_id.starts_with("rt:") || a_id.starts_with("shape:") || a_id.starts_with("dist:auto") || a_id.starts_with("cull:");
		}

		void Drain()
		{
			g_drainQueued = false;
			const float budget = g_budgetMs.load();
			const auto start = Clock::now();
			int ran = 0;
			while (true) {
				Job job;
				{
					std::lock_guard l(g_lock);
					if (g_ready.empty()) {
						break;
					}
					if (ran > 0 && budget > 0.0f) {
						const float spent = std::chrono::duration<float, std::milli>(Clock::now() - start).count();
						if (spent >= budget) {
							std::lock_guard s(g_statLock);
							g_stats.deferred += g_ready.size();
							break;  // the rest runs in a later frame
						}
					}
					job = std::move(g_ready.front());
					g_ready.pop_front();
				}
				++ran;
				auto fn = std::move(job.fn);
				NBCPP_TRY_BEGIN
				if (fn) {
					fn();
				}
				NBCPP_TRY_END("scheduled job " + job.id)
			}
			const float ms = std::chrono::duration<float, std::milli>(Clock::now() - start).count();
			std::lock_guard s(g_statLock);
			g_stats.jobs += static_cast<std::uint64_t>(ran);
			g_stats.drains += 1;
			g_stats.lastDrainMs = ms;
			g_stats.maxDrainMs = std::max(g_stats.maxDrainMs, ms);
		}

		void Worker()
		{
			while (true) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
				bool post = false;
				{
					std::lock_guard l(g_lock);
					bool paused = false;
					if (g_pausePredicate) {
						try {
							paused = g_pausePredicate();
						} catch (...) {
							paused = false;
						}
					}
					const auto now = Clock::now();
					for (auto it = g_jobs.begin(); it != g_jobs.end();) {
						if (it->due <= now && !(paused && Pausable(it->id))) {
							g_ready.push_back(std::move(*it));
							it = g_jobs.erase(it);
						} else {
							++it;
						}
					}
					{
						std::lock_guard s(g_statLock);
						g_stats.paused = paused;
						g_stats.waiting = static_cast<int>(g_jobs.size());
						g_stats.ready = static_cast<int>(g_ready.size());
					}
					post = !g_ready.empty() && !g_drainQueued.load();
				}
				if (post) {
					if (auto task = SKSE::GetTaskInterface()) {
						g_drainQueued = true;
						task->AddTask([]() { Drain(); });
					}
				}
			}
		}
	}

	void Start()
	{
		if (!g_started.exchange(true)) {
			std::thread(Worker).detach();
		}
	}

	void Schedule(const std::string& a_id, float a_delaySeconds, std::function<void()> a_fn)
	{
		Start();
		auto due = Clock::now() + std::chrono::milliseconds(static_cast<int>(std::max(a_delaySeconds, 0.0f) * 1000.0f));
		std::lock_guard l(g_lock);
		for (auto& j : g_jobs) {
			if (j.id == a_id) {
				j.due = std::max(j.due, due);
				j.fn = std::move(a_fn);
				return;
			}
		}
		// already due and waiting for a frame: replace its work, it still runs once
		if (a_delaySeconds <= 0.0f) {
			for (auto& j : g_ready) {
				if (j.id == a_id) {
					j.fn = std::move(a_fn);
					return;
				}
			}
		}
		g_jobs.push_back({ due, a_id, std::move(a_fn) });
	}

	bool Pending(const std::string& a_id)
	{
		std::lock_guard l(g_lock);
		for (auto& j : g_jobs) {
			if (j.id == a_id) {
				return true;
			}
		}
		for (auto& j : g_ready) {
			if (j.id == a_id) {
				return true;
			}
		}
		return false;
	}

	void SetBudgetMs(float a_ms)
	{
		g_budgetMs = std::max(a_ms, 0.0f);
	}

	void SetPausePredicate(std::function<bool()> a_fn)
	{
		std::lock_guard l(g_lock);
		g_pausePredicate = std::move(a_fn);
	}

	Stats GetStats()
	{
		std::lock_guard s(g_statLock);
		auto out = g_stats;
		out.budgetMs = g_budgetMs.load();
		return out;
	}

	void ResetStats()
	{
		std::lock_guard s(g_statLock);
		g_stats.jobs = 0;
		g_stats.drains = 0;
		g_stats.deferred = 0;
		g_stats.maxDrainMs = 0.0f;
	}
}
