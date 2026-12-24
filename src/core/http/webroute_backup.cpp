#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "auth/bootstrap.h"
#include "backup/pending_restore.h"
#include "http/server/make_response.h"
#include "http/server/server_fields.h"
#include "http/server/routing/routing.h"
#include "http/webroute_admin_helpers.h"
#include "http/webroute_backup.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		// The passphrase and flags that travel with the backup in a restore request.
		constexpr std::uint64_t RESTORE_BODY_OVERHEAD_BYTES{ 64 * 1024 };

		// The parts of a request that a response needs after the request is gone.
		HTTP::Request ResponseContext(const HTTP::Request& req)
		{
			HTTP::Request context{ req.method(), req.target(), req.version() };
			context.keep_alive(req.keep_alive());
			return context;
		}

		HTTP::Response MakeBackupErrorResponse(const HTTP::Request& req, const Backup::BackupError& error)
		{
			const bool server_fault = (error.Code == "restore_write_failed") || (error.Code == "backup_source_unreadable") || (error.Code == "backup_crypto_failed");
			return MakeErrorResponse(req, server_fault ? HTTP::Status::internal_server_error : HTTP::Status::unprocessable_entity, error.Code, error.Message, { { "detail", error.Message } });
		}

		// Absent is valid; anything that is not a string is not.
		std::expected<std::optional<std::string>, Backup::BackupError> PassphraseFrom(const nlohmann::json& body)
		{
			if (!body.contains("passphrase") || body["passphrase"].is_null())
			{
				return std::optional<std::string>{};
			}
			if (!body["passphrase"].is_string())
			{
				return std::unexpected(Backup::BackupError{ "invalid_request", "'passphrase' must be a string" });
			}
			return std::optional{ body["passphrase"].get<std::string>() };
		}

		void RecordAudit(const std::shared_ptr<Auth::AuditLog>& audit, std::string_view actor_id, std::string_view peer_ip, std::string_view action, std::string_view detail)
		{
			if (nullptr != audit)
			{
				audit->Record(MakeAdminAuditEvent(actor_id, action, "backup", "", peer_ip, detail));
			}
		}

		std::expected<std::string, Backup::BackupError> CreateBackupText(const Backup::StatePaths& paths, const std::optional<std::string>& passphrase)
		{
			return Backup::CreateBackup(paths, passphrase.has_value())
				.and_then([&passphrase](const Backup::BackupContents& contents) { return Backup::SerialiseBackup(contents.Document, passphrase); });
		}

		struct RestoreRequest
		{
			std::string Body;
			Backup::StatePaths Paths;
		};

		struct RestoreAnswer
		{
			nlohmann::json Body;
			bool Saved{ false };
		};

		std::expected<RestoreAnswer, Backup::BackupError> HandleRestore(const RestoreRequest& request)
		{
			auto body = nlohmann::json::parse(request.Body, nullptr, /*allow_exceptions=*/false);
			const auto is_flag = [&body](const char* name) { return !body.contains(name) || body[name].is_boolean(); };

			if (!body.is_object() || !body.contains("backup") || !is_flag("confirm") || !is_flag("keep_schedules_enabled"))
			{
				return std::unexpected(Backup::BackupError{ "invalid_request", "expected a JSON body with 'backup' and optional 'passphrase', 'keep_schedules_enabled' and 'confirm'" });
			}

			const auto passphrase = PassphraseFrom(body);
			if (!passphrase.has_value())
			{
				return std::unexpected(passphrase.error());
			}

			const auto document = Backup::OpenBackup(std::move(body["backup"]), *passphrase);
			if (!document.has_value())
			{
				return std::unexpected(document.error());
			}

			const Backup::RestoreOptions options{ .KeepSchedulesEnabled = body.value("keep_schedules_enabled", false) };
			const auto sections = Backup::CheckRestore(*document, request.Paths, options);
			if (!sections.has_value())
			{
				return std::unexpected(sections.error());
			}

			RestoreAnswer answer{ .Body = {
				{ "saved", false },
				{ "sections", Backup::SectionsToJson(*sections) },
				{ "created_unix", document->value("created_unix", nlohmann::json(nullptr)) },
				{ "application_version", document->value("application_version", nlohmann::json(nullptr)) }
			} };

			if (body.value("confirm", false))
			{
				if (const auto saved = Backup::SavePendingRestore(*document, request.Paths, options); !saved.has_value())
				{
					return std::unexpected(saved.error());
				}
				answer.Saved = true;
				answer.Body["saved"] = true;
			}
			return answer;
		}
	}
	// unnamed namespace

	//=========================================================================
	// /api/backup
	//=========================================================================

	WebRoute_Backup::WebRoute_Backup(BackupRouteContext context) :
		m_Context(std::move(context))
	{
	}

	void WebRoute_Backup::OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Backup::OnRequestAsync", std::source_location::current());

		if (Verbs::get == req.method())
		{
			const nlohmann::json status{
				{ "secrets_allowed", m_Context.AuthEnabled },
				{ "restore_allowed", m_Context.AuthEnabled },
				{ "pending_restore", m_Context.AuthEnabled ? Backup::DescribePendingRestore(m_Context.Paths) : nlohmann::json(nullptr) },
				{ "last_restore", m_Context.AuthEnabled ? Backup::DescribeLastRestore(m_Context.Paths) : nlohmann::json(nullptr) }
			};
			complete(MakeJsonResponse(req, HTTP::Status::ok, status.dump()));
			return;
		}

		if (Verbs::post != req.method())
		{
			complete(MakeErrorResponse(req, HTTP::Status::method_not_allowed, "method_not_allowed", "Method not allowed. Use GET or POST.", { { "allowed", "GET, POST" } }));
			return;
		}

		const auto body = req.body().empty() ? nlohmann::json::object() : nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false);
		if (!body.is_object())
		{
			complete(MakeErrorResponse(req, HTTP::Status::bad_request, "invalid_request", "Expected a JSON object."));
			return;
		}

		auto passphrase = PassphraseFrom(body);
		if (!passphrase.has_value())
		{
			complete(MakeErrorResponse(req, HTTP::Status::bad_request, passphrase.error().Code, passphrase.error().Message));
			return;
		}

		if (passphrase->has_value())
		{
			if (!m_Context.AuthEnabled)
			{
				complete(MakeErrorResponse(req, HTTP::Status::forbidden, "backup_needs_authentication", "A backup with secrets needs --auth-mode enabled. Use --backup-to on the command line instead."));
				return;
			}
			if (Auth::ValidatePasswordPolicy(**passphrase).has_value())
			{
				complete(MakeErrorResponse(req, HTTP::Status::bad_request, "backup_passphrase_weak", "The passphrase must have at least 12 characters."));
				return;
			}
		}

		auto paths = m_Context.Paths;
		if (!m_Context.AuthEnabled)
		{
			// Accounts and groups from when authentication was enabled are not for
			// anonymous clients.
			paths.AuthDirectory.clear();
		}

		const bool encrypted = passphrase->has_value();
		m_Context.Offload->Run(m_Context.Executor,
			[paths = std::move(paths), passphrase = std::move(*passphrase)]() { return CreateBackupText(paths, passphrase); },
			[audit = m_Context.Audit, request = ResponseContext(req), encrypted, actor_id = std::string{ Routing::CurrentSubject().Id }, peer_ip = std::string{ Routing::CurrentPeerIp() }, complete = std::move(complete)](std::expected<std::string, Backup::BackupError> text)
			{
				if (!text.has_value())
				{
					complete(MakeBackupErrorResponse(request, text.error()));
					return;
				}

				RecordAudit(audit, actor_id, peer_ip, "backup.created", encrypted ? "encrypted, with secrets" : "without secrets");

				auto response = MakeJsonResponse(request, HTTP::Status::ok, std::move(*text));
				response.set(boost::beast::http::field::content_disposition, std::format("attachment; filename=\"aqualink-automate-backup-{:%Y%m%d-%H%M%S}.json\"",
					std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())));
				complete(std::move(response));
			});
	}

	HTTP::Response WebRoute_Backup::OnRequest(const HTTP::Request& req)
	{
		// IsAsyncRoute() means the router never dispatches here.
		return MakeErrorResponse(req, HTTP::Status::internal_server_error, "not_dispatchable", "backup is a deferred-response route");
	}

	//=========================================================================
	// /api/backup/restore
	//=========================================================================

	WebRoute_BackupRestore::WebRoute_BackupRestore(BackupRouteContext context) :
		m_Context(std::move(context))
	{
	}

	std::uint64_t WebRoute_BackupRestore::MaxBodyBytes() const
	{
		return m_Context.AuthEnabled ? (Backup::MAX_BACKUP_BYTES + RESTORE_BODY_OVERHEAD_BYTES) : DEFAULT_MAX_BODY_BYTES;
	}

	void WebRoute_BackupRestore::OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_BackupRestore::OnRequestAsync", std::source_location::current());

		if (!m_Context.AuthEnabled)
		{
			complete(MakeErrorResponse(req, HTTP::Status::forbidden, "restore_needs_authentication", "A restore through the API needs --auth-mode enabled. Use --restore-from on the command line instead."));
			return;
		}

		std::string actor_id{ Routing::CurrentSubject().Id };
		std::string peer_ip{ Routing::CurrentPeerIp() };

		if (Verbs::delete_ == req.method())
		{
			const auto cancelled = Backup::CancelPendingRestore(m_Context.Paths);
			if (!cancelled.has_value())
			{
				complete(MakeBackupErrorResponse(req, cancelled.error()));
				return;
			}
			if (*cancelled)
			{
				RecordAudit(m_Context.Audit, actor_id, peer_ip, "backup.restore_cancelled", "");
			}
			complete(MakeResponse(req, HTTP::Status::no_content, ContentTypes::APPLICATION_JSON, ""));
			return;
		}

		if (Verbs::post != req.method())
		{
			complete(MakeErrorResponse(req, HTTP::Status::method_not_allowed, "method_not_allowed", "Method not allowed. Use POST or DELETE.", { { "allowed", "POST, DELETE" } }));
			return;
		}

		m_Context.Offload->Run(m_Context.Executor,
			[request = RestoreRequest{ .Body = req.body(), .Paths = m_Context.Paths }]() { return HandleRestore(request); },
			[audit = m_Context.Audit, request = ResponseContext(req), actor_id = std::move(actor_id), peer_ip = std::move(peer_ip), complete = std::move(complete)](std::expected<RestoreAnswer, Backup::BackupError> answer)
			{
				if (!answer.has_value())
				{
					complete(("invalid_request" == answer.error().Code)
						? MakeErrorResponse(request, HTTP::Status::bad_request, answer.error().Code, answer.error().Message)
						: MakeBackupErrorResponse(request, answer.error()));
					return;
				}

				if (answer->Saved)
				{
					RecordAudit(audit, actor_id, peer_ip, "backup.restore_requested", "applied at the next start");
				}
				complete(MakeJsonResponse(request, HTTP::Status::ok, answer->Body.dump()));
			});
	}

	HTTP::Response WebRoute_BackupRestore::OnRequest(const HTTP::Request& req)
	{
		// IsAsyncRoute() means the router never dispatches here.
		return MakeErrorResponse(req, HTTP::Status::internal_server_error, "not_dispatchable", "backup restore is a deferred-response route");
	}

}
// namespace AqualinkAutomate::HTTP
