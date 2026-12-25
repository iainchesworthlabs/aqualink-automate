#include <functional>
#include <utility>

#include "application/service_host.h"
#include "platform/emscripten/browser_bridge.h"

//
// A page cannot wait in a loop: the browser gives control to the module, and the module
// must give it back. The application keeps its state in the local variables of
// RunApplication, thus that function must not return while the demo runs.
//
// DriveMainLoop therefore stops the call with a WebAssembly trap. A trap is not a C++
// exception: no catch block and no destructor runs, and the stack memory of
// RunApplication stays as it is. The JavaScript side catches the trap, and then calls
// AqualinkDemo_RunReadyHandlers from a timer. Those calls use the stack below the frames
// of RunApplication.
//
// (Emscripten's own method, a JavaScript exception thrown from the main function, is not
// usable: with native WebAssembly exceptions, cleanup code catches it and destroys the
// variables.)
//

namespace AqualinkAutomate::Application
{

	int RunHosted(int argc, char** argv, const AppEntry& entry)
	{
		AppHostHooks hooks;

		hooks.DriveMainLoop = [](std::function<bool()> run_ready_handler)
		{
			Platform::Browser::SetMainLoop(std::move(run_ready_handler));
			__builtin_trap();
		};

		return entry(argc, argv, hooks);
	}

	ServiceActionResult InstallService()
	{
		return ServiceActionResult::Unsupported;
	}

	ServiceActionResult UninstallService()
	{
		return ServiceActionResult::Unsupported;
	}

}
// namespace AqualinkAutomate::Application
