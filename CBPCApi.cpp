#include "CBPCApi.h"

namespace CBPC
{
	ICBPCInterface001* GetInterface()
	{
		static ICBPCInterface001* iface = nullptr;
		if (iface) {
			return iface;
		}

		auto messaging = SKSE::GetMessagingInterface();
		if (!messaging) {
			return nullptr;
		}

		CBPCMessage msg;
		for (const char* receiver : { "CBPC plugin", "CBPC" }) {
			messaging->Dispatch(CBPCMessage::kMessage_GetInterface, &msg, sizeof(CBPCMessage), receiver);
			if (msg.getApiFunction) {
				break;
			}
		}

		if (msg.getApiFunction) {
			iface = static_cast<ICBPCInterface001*>(msg.getApiFunction(1));
		}

		static bool reported = false;
		if (iface) {
			logger::info("CBPC API found: version {} build {}", iface->GetVersion(), iface->getBuildNumber());
		} else if (!reported) {
			reported = true;
			logger::warn("CBPC API not found (will retry when needed)");
		}
		return iface;
	}
}
