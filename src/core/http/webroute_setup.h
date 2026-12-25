#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string>

#include <boost/asio/any_io_executor.hpp>
#include <boost/beast/http/verb.hpp>

#include "auth/audit_log.h"
#include "auth/entitlement_vocabulary.h"
#include "interfaces/iwebroute.h"
#include "options/saved_settings.h"
#include "setup/setup_settings.h"
#include "utility/offload_pool.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char SETUP_ROUTE_URL[] = "/api/setup";
	inline constexpr char SETUP_SERIAL_PORTS_ROUTE_URL[] = "/api/setup/serial-ports";
	inline constexpr char SETUP_TEST_ROUTE_URL[] = "/api/setup/test";

	// What the setup routes work with.
	struct SetupRouteContext
	{
		struct ConnectionState
		{
			bool Open{ false };
			std::string Error{};                 // Why it is not open, if it is not.
			std::uint64_t MessagesReceived{ 0 }; // Since the application started.
		};

		// Without the identity system anyone who can reach the API is anonymous. Such a
		// client can set up a new installation, but not change one that works.
		bool AuthEnabled{ false };

		Options::SavedSettings Saved{};           // As they were at the start.
		std::function<ConnectionState()> Connection{};

		// The settings that the application would start with if these were its saved
		// settings, or why it would not start.
		std::function<std::expected<Setup::SetupSettings, std::string>(const Options::SettingsEntries&)> Evaluate{};

		std::shared_ptr<Auth::AuditLog> Audit{};          // Null when AuthEnabled is false.
		std::shared_ptr<Utility::OffloadPool> Offload{};  // Its own pool: a listen test takes seconds.
		boost::asio::any_io_executor Executor{};
		std::chrono::milliseconds ListenDuration{ std::chrono::seconds{ 10 } };
	};

	// GET -> { needed, connected, connection_error, messages_received, change_blocked,
	//        restart_required, locked, settings }.
	// PUT -> save settings for the next start. Body: the groups of `settings` to change.
	class WebRoute_Setup : public Interfaces::IWebRoute<SETUP_ROUTE_URL>
	{
	public:
		explicit WebRoute_Setup(std::shared_ptr<const SetupRouteContext> context);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		std::shared_ptr<const SetupRouteContext> m_Context;
	};

	// GET -> { ports: [ { name, description } ] }.
	class WebRoute_SetupSerialPorts : public Interfaces::IWebRoute<SETUP_SERIAL_PORTS_ROUTE_URL>
	{
	public:
		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}
	};

	// POST -> open a connection, listen for controller messages, and close it. Nothing is
	// sent to the controller. Body: the `connection` group of the settings.
	class WebRoute_SetupTest : public Interfaces::IWebRoute<SETUP_TEST_ROUTE_URL>
	{
	public:
		explicit WebRoute_SetupTest(std::shared_ptr<const SetupRouteContext> context);

		bool IsAsyncRoute() const override { return true; }
		void OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete) override;
		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		std::shared_ptr<const SetupRouteContext> m_Context;
		std::shared_ptr<bool> m_Running{ std::make_shared<bool>(false) };   // Kernel thread only.
	};

}
// namespace AqualinkAutomate::HTTP
