#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <boost/asio/buffer.hpp>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/beast/core/buffer_traits.hpp>
#include <boost/beast/core/buffers_range.hpp>
#include <boost/beast/http/parser.hpp>
#include <boost/test/unit_test.hpp>

#include <nlohmann/json.hpp>

#include "auth/audit_log.h"
#include "auth/subject.h"
#include "backup/backup_service.h"
#include "http/server/routing/routing.h"
#include "http/webroute_backup.h"
#include "utility/offload_pool.h"

using namespace AqualinkAutomate;
namespace fs = std::filesystem;

namespace
{
	using boost::beast::http::verb;
	using Status = boost::beast::http::status;

	constexpr std::string_view PASSPHRASE{ "correct horse battery" };

	struct BackupRoutesFixture
	{
		fs::path Root{ fs::temp_directory_path() / "aqualink_http_backup_tests" };
		boost::asio::io_context IoContext;
		HTTP::BackupRouteContext Context;
		bool IsAdmin{ true };

		BackupRoutesFixture()
		{
			fs::remove_all(Root);
			fs::create_directories(Root / "auth");

			Context.Paths = { .PreferencesFile = Root / "preferences.json", .AuthDirectory = Root / "auth" };
			Context.Offload = std::make_shared<Utility::OffloadPool>(1);
			Context.Executor = IoContext.get_executor();
			std::ofstream(Context.Paths.PreferencesFile) << R"({ "temperature_units": "Fahrenheit", "alert": { "webhook_url": "https://example.com/webhook-secret" } })";
			std::ofstream(Context.Paths.AuthDirectory / "groups.json") << R"({ "groups": [] })";
		}

		~BackupRoutesFixture()
		{
			HTTP::Routing::Clear();
			std::error_code ignored;
			fs::remove_all(Root, ignored);
		}

		void Install(bool auth_enabled)
		{
			Context.AuthEnabled = auth_enabled;
			Context.Audit = auth_enabled ? std::make_shared<Auth::AuditLog>(Auth::AuditLog::Config{ .JsonlFile = Root / "audit.jsonl" }) : nullptr;

			HTTP::Routing::Clear();
			HTTP::Routing::Add(std::make_unique<HTTP::WebRoute_Backup>(Context));
			HTTP::Routing::Add(std::make_unique<HTTP::WebRoute_BackupRestore>(Context));

			HTTP::Routing::SecurityConfig security;
			security.AuthModeEnabled = auth_enabled;
			HTTP::Routing::SetSecurityConfig(std::move(security));
			HTTP::Routing::SetSubjectResolver([this](const HTTP::Request&, bool)
				{
					Auth::Subject subject{ .Id = "someone", .Authenticated = true, .Provider = Auth::SubjectProvider::Local };
					subject.Entitlements = Auth::EntitlementSet::Parse({ IsAdmin ? "system.admin" : "equipment.view" });
					return subject;
				});
		}

		static HTTP::Request MakeRequest(verb method, std::string_view target, const nlohmann::json& body = {})
		{
			HTTP::Request req{ method, target, 11 };
			req.set(boost::beast::http::field::host, "localhost");
			if (!body.is_null())
			{
				req.body() = body.dump();
			}
			req.prepare_payload();
			return req;
		}

		HTTP::Response Send(verb method, std::string_view target, const nlohmann::json& body = {})
		{
			std::optional<HTTP::Message> message;
			auto guard = boost::asio::make_work_guard(IoContext);
			HTTP::Routing::HTTP_OnRequestDispatch(MakeRequest(method, target, body), "192.168.1.50", [&](HTTP::Message&& response)
				{
					message = std::move(response);
					guard.reset();
				});
			IoContext.restart();
			IoContext.run();
			BOOST_REQUIRE(message.has_value());

			std::string wire;
			boost::beast::error_code ec;
			while (!message->is_done())
			{
				const auto buffers = message->prepare(ec);
				BOOST_REQUIRE(!ec);
				for (const auto buffer : boost::beast::buffers_range_ref(buffers))
				{
					wire.append(static_cast<const char*>(buffer.data()), buffer.size());
				}
				message->consume(boost::beast::buffer_bytes(buffers));
			}

			boost::beast::http::response_parser<boost::beast::http::string_body> parser;
			parser.eager(true);
			parser.body_limit(boost::none);
			parser.put(boost::asio::buffer(wire), ec);
			BOOST_REQUIRE_MESSAGE(!ec, ec.message());
			return parser.release();
		}

		static nlohmann::json Json(const HTTP::Response& response)
		{
			return nlohmann::json::parse(response.body(), nullptr, /*allow_exceptions=*/false);
		}
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpBackup, BackupRoutesFixture)

BOOST_AUTO_TEST_CASE(EncryptedBackup_CanBeCheckedSavedAndCancelled)
{
	Install(/*auth_enabled=*/true);

	const auto created = Send(verb::post, "/api/backup", { { "passphrase", PASSPHRASE } });
	BOOST_REQUIRE(Status::ok == created.result());
	BOOST_CHECK(created[boost::beast::http::field::content_disposition].contains("aqualink-automate-backup-"));
	BOOST_CHECK(std::string::npos == created.body().find("Fahrenheit"));

	nlohmann::json request{ { "backup", Json(created) }, { "passphrase", PASSPHRASE } };
	const auto checked = Send(verb::post, "/api/backup/restore", request);
	BOOST_REQUIRE_MESSAGE(Status::ok == checked.result(), checked.body());
	BOOST_CHECK(!Json(checked)["saved"].get<bool>());
	BOOST_CHECK(Json(Send(verb::get, "/api/backup"))["pending_restore"].is_null());

	request["confirm"] = true;
	const auto saved = Send(verb::post, "/api/backup/restore", request);
	BOOST_REQUIRE(Status::ok == saved.result());
	BOOST_CHECK(Json(saved)["saved"].get<bool>());

	const auto status = Send(verb::get, "/api/backup");
	BOOST_CHECK(Json(status)["pending_restore"].is_object());
	BOOST_CHECK(std::string::npos == status.body().find("webhook-secret"));

	BOOST_CHECK(Status::no_content == Send(verb::delete_, "/api/backup/restore").result());
	BOOST_CHECK(Json(Send(verb::get, "/api/backup"))["pending_restore"].is_null());

	std::ifstream audit(Root / "audit.jsonl");
	const std::string trail{ std::istreambuf_iterator<char>(audit), {} };
	for (const auto* action : { "backup.created", "backup.restore_requested", "backup.restore_cancelled" })
	{
		BOOST_CHECK_MESSAGE(trail.contains(action), action);
	}
	BOOST_CHECK(!trail.contains(PASSPHRASE));
}

BOOST_AUTO_TEST_CASE(BadRequests_AreRefusedWithACode)
{
	Install(/*auth_enabled=*/true);
	const auto encrypted = Json(Send(verb::post, "/api/backup", { { "passphrase", PASSPHRASE } }));

	const auto expect = [this](const char* target, const nlohmann::json& body, Status status, std::string_view code)
	{
		const auto response = Send(verb::post, target, body);
		BOOST_CHECK_MESSAGE(status == response.result(), code);
		BOOST_CHECK_EQUAL(Json(response).value("code", ""), code);
	};

	expect("/api/backup", { { "passphrase", "short" } }, Status::bad_request, "backup_passphrase_weak");
	expect("/api/backup", { { "passphrase", 5 } }, Status::bad_request, "invalid_request");
	expect("/api/backup", nlohmann::json::array(), Status::bad_request, "invalid_request");
	expect("/api/backup/restore", nlohmann::json::object(), Status::bad_request, "invalid_request");
	expect("/api/backup/restore", { { "backup", encrypted }, { "confirm", "yes" } }, Status::bad_request, "invalid_request");
	expect("/api/backup/restore", { { "backup", encrypted } }, Status::unprocessable_entity, "backup_passphrase_required");
	expect("/api/backup/restore", { { "backup", encrypted }, { "passphrase", "a wrong passphrase" } }, Status::unprocessable_entity, "backup_wrong_passphrase");
	expect("/api/backup/restore", { { "backup", { { "some", "file" } } } }, Status::unprocessable_entity, "backup_invalid");
}

BOOST_AUTO_TEST_CASE(NonAdministrator_IsRefused)
{
	Install(/*auth_enabled=*/true);
	IsAdmin = false;

	BOOST_CHECK(Status::forbidden == Send(verb::get, "/api/backup").result());
	BOOST_CHECK(Status::forbidden == Send(verb::post, "/api/backup").result());
	BOOST_CHECK(Status::forbidden == Send(verb::post, "/api/backup/restore").result());
	BOOST_CHECK(Status::forbidden == Send(verb::delete_, "/api/backup/restore").result());
}

BOOST_AUTO_TEST_CASE(WithoutAuthentication_NoSecretsAndNoRestore)
{
	Install(/*auth_enabled=*/false);

	const auto created = Send(verb::post, "/api/backup");
	BOOST_REQUIRE(Status::ok == created.result());
	BOOST_CHECK(created.body().contains("Fahrenheit"));
	BOOST_CHECK(!created.body().contains("webhook-secret"));
	BOOST_CHECK(!Json(created)["sections"].contains("groups"));

	BOOST_CHECK(Status::forbidden == Send(verb::post, "/api/backup", { { "passphrase", PASSPHRASE } }).result());
	BOOST_CHECK(Status::forbidden == Send(verb::post, "/api/backup/restore", { { "backup", Json(created) } }).result());
	BOOST_CHECK(Status::forbidden == Send(verb::delete_, "/api/backup/restore").result());
}

// Only an administrator may make the server hold a large body in memory.
BOOST_AUTO_TEST_CASE(LargeBody_IsAcceptedFromAnAdministratorOnly)
{
	constexpr std::uint64_t LARGE{ 1024 * 1024 };
	const auto header = MakeRequest(verb::post, "/api/backup/restore");
	const auto evaluate = [&header](std::uint64_t length) { return HTTP::Routing::EvaluateRequestBody(header, length); };

	Install(/*auth_enabled=*/true);
	BOOST_CHECK(!evaluate(LARGE).Refusal.has_value());
	BOOST_CHECK_GE(evaluate(LARGE).MaxBytes, Backup::MAX_BACKUP_BYTES);
	const auto too_large = evaluate(HTTP::Routing::MAX_BODY_BYTES);
	BOOST_REQUIRE(too_large.Refusal.has_value());
	BOOST_CHECK(Status::payload_too_large == too_large.Refusal->result());

	IsAdmin = false;
	const auto refused = evaluate(LARGE);
	BOOST_REQUIRE(refused.Refusal.has_value());
	BOOST_CHECK(Status::forbidden == refused.Refusal->result());
	BOOST_CHECK(!refused.Refusal->keep_alive());

	Install(/*auth_enabled=*/false);
	const auto anonymous = evaluate(LARGE);
	BOOST_REQUIRE(anonymous.Refusal.has_value());
	BOOST_CHECK(Status::payload_too_large == anonymous.Refusal->result());
}

BOOST_AUTO_TEST_SUITE_END()
