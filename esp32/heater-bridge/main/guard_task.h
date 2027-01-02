#pragma once

namespace HeaterBridge
{

	// Opens both contacts. Call it before anything else.
	void SetUpContacts();

	// The only code that closes a contact. It checks each 10 ms, above all other work of its core.
	void StartGuard();

}
// namespace HeaterBridge
