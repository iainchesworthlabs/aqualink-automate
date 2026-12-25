#pragma once

#include <cstdint>
#include <memory>

#include <boost/asio/any_io_executor.hpp>
#include <boost/beast/http/verb.hpp>

#include "auth/audit_log.h"
#include "auth/entitlement_vocabulary.h"
#include "backup/backup_service.h"
#include "interfaces/iwebroute.h"
#include "utility/offload_pool.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char BACKUP_ROUTE_URL[] = "/api/backup";
	inline constexpr char BACKUP_RESTORE_ROUTE_URL[] = "/api/backup/restore";

	// What both backup routes work with.
	struct BackupRouteContext
	{
		Backup::StatePaths Paths{};

		// Without the identity system anyone who can reach the API is anonymous: such
		// a client gets backups without secrets and cannot restore.
		bool AuthEnabled{ false };

		std::shared_ptr<Auth::AuditLog> Audit{};               // Null when AuthEnabled is false.
		std::shared_ptr<Utility::OffloadPool> Offload{};       // Files and argon2id stay off the kernel thread.
		boost::asio::any_io_executor Executor{};
	};

	// GET  -> what a restore did or will do: { secrets_allowed, restore_allowed,
	//         pending_restore, last_restore }.
	// POST -> the backup file. Body: { "passphrase"?: string }. With a passphrase the
	//         file is encrypted and contains secrets.
	//
	// POST and not GET for the file, because a passphrase must not be in a URL.
	class WebRoute_Backup : public Interfaces::IWebRoute<BACKUP_ROUTE_URL>
	{
	public:
		explicit WebRoute_Backup(BackupRouteContext context);

		bool IsAsyncRoute() const override { return true; }
		void OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete) override;
		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		BackupRouteContext m_Context;
	};

	// POST   -> check a backup, and with "confirm": true keep it for the next start.
	//           Body: { "backup": <the file>, "passphrase"?: string,
	//           "keep_schedules_enabled"?: bool, "confirm"?: bool }.
	// DELETE -> cancel the pending restore.
	class WebRoute_BackupRestore : public Interfaces::IWebRoute<BACKUP_RESTORE_ROUTE_URL>
	{
	public:
		explicit WebRoute_BackupRestore(BackupRouteContext context);

		bool IsAsyncRoute() const override { return true; }
		void OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete) override;
		HTTP::Response OnRequest(const HTTP::Request& req) final;

		std::uint64_t MaxBodyBytes() const override;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		BackupRouteContext m_Context;
	};

}
// namespace AqualinkAutomate::HTTP
