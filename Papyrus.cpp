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
		struct Job
		{
			std::chrono::steady_clock::time_point due;
			std::string id;
			std::function<void()> fn;
		};
		std::mutex g_lock;
		std::vector<Job> g_jobs;
		std::atomic<bool> g_started{ false };

		void Worker()
		{
			while (true) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
				std::vector<Job> due;
				{
					std::lock_guard l(g_lock);
					auto now = std::chrono::steady_clock::now();
					for (auto it = g_jobs.begin(); it != g_jobs.end();) {
						if (it->due <= now) {
							due.push_back(std::move(*it));
							it = g_jobs.erase(it);
						} else {
							++it;
						}
					}
				}
				if (due.empty()) {
					continue;
				}
				if (auto task = SKSE::GetTaskInterface()) {
					for (auto& j : due) {
						auto fn = std::move(j.fn);
						auto id = j.id;
						task->AddTask([fn, id]() {
							NBCPP_TRY_BEGIN
							fn();
							NBCPP_TRY_END("scheduled job " + id)
						});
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
		auto due = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(std::max(a_delaySeconds, 0.0f) * 1000.0f));
		std::lock_guard l(g_lock);
		for (auto& j : g_jobs) {
			if (j.id == a_id) {
				j.due = std::max(j.due, due);
				j.fn = std::move(a_fn);
				return;
			}
		}
		g_jobs.push_back({ due, a_id, std::move(a_fn) });
	}
}
