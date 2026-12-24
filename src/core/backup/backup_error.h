#pragma once

#include <string>

namespace AqualinkAutomate::Backup
{

	struct BackupError
	{
		std::string Code;      // Stable snake_case identifier (web UI catalogue key error.<code>).
		std::string Message;   // English description for logs and the command line.
	};

}
// namespace AqualinkAutomate::Backup
