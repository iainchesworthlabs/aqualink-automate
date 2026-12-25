#pragma once

#include <functional>

namespace AqualinkAutomate::Platform::Browser
{

	// Set the function that AqualinkDemo_RunReadyHandlers calls: it runs one event handler of
	// the application that is ready, or returns false when there is none.
	void SetMainLoop(std::function<bool()> run_ready_handler);

}
// namespace AqualinkAutomate::Platform::Browser

//
// The functions that the JavaScript side of the demo calls (tools/demo/worker.js). They
// take the place of the HTTP server: requests go directly to the same routes.
//
extern "C"
{
	// True when the application is ready for requests.
	bool AqualinkDemo_IsRunning();

	// Run the event handlers that are ready, then send the queued WebSocket messages. Returns
	// true if it stopped early, to let requests in: call it again at once.
	bool AqualinkDemo_RunReadyHandlers();

	// `data` is one HTTP/1.1 request. The response, also in the HTTP/1.1 format, goes to
	// Module.onResponse(request_id, bytes); that can be after this function returns.
	void AqualinkDemo_Request(int request_id, const char* data, int size);

	// WebSocket connections. The caller selects the socket_id. Messages for the client go to
	// Module.onSocketMessage(socket_id, text). Returns false if there is no such route.
	bool AqualinkDemo_SocketOpen(int socket_id, const char* target);
	void AqualinkDemo_SocketMessage(int socket_id, const char* data, int size);
	void AqualinkDemo_SocketClose(int socket_id);
}
