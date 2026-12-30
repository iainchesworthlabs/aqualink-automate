#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

#include "application/application_defaults.h"
#include "errors/options_errors.h"
#include "options/options_option_type.h"

namespace AqualinkAutomate::Options::Web
{

	struct SslCertificate
	{
		std::filesystem::path certificate;
		std::filesystem::path private_key;
	};

	struct tagWebSettings
	{
		static const std::string& AreaName()
		{
			static const std::string AREA_NAME{ "Web" };
			return AREA_NAME;
		}

		std::string bind_address;
		uint16_t http_port{ 80 };
		uint16_t https_port{ 443 };

		std::string doc_root;

		bool http_content_is_disabled{ false };
		bool http_server_is_enabled{ true };
		bool https_server_is_enabled{ true };

		SslCertificate ssl_certificate;
		std::optional<std::filesystem::path> ca_chain_certificate;

		// Optional API bearer token (opt-in, default UNSET => no auth, exactly as
		// before). When set, the HTTP server requires every API request (and the
		// WebSocket upgrade) to carry "Authorization: Bearer <token>"; a missing or
		// mismatched token is answered with HTTP 401. Enforcement lives in the
		// http-server-routing layer (constant-time compare; the token is never
		// logged).
		std::optional<std::string> ApiAuthToken;

		// Optional cross-site protections, off by default (backward-compatible).
		// AllowedOrigins, when non-empty, makes the routing layer reject any API
		// request / WebSocket upgrade whose Origin header is not on the list (403).
		// ApiRequireCsrfHeader, when true, makes state-changing methods require the
		// X-Requested-With header. Both were implemented in the routing layer but had
		// no option to enable them until now.
		std::vector<std::string> ApiAllowedOrigins;
		bool ApiRequireCsrfHeader{ false };

		// Operator acknowledgement that the API is intentionally exposed on a
		// non-loopback address without authentication (e.g. behind a trusted reverse
		// proxy). Does NOT change behaviour; it only downgrades the prominent
		// open-control-plane startup warning to an informational note.
		bool InsecureNoAuthAck{ false };
	};
	using WebSettings = tagWebSettings;

	class OptionsProcessor
	{
	private:
		// Default to localhost for security - use --address 0.0.0.0 to expose on all interfaces
		AppOptionPtr OPTION_INTERFACE{ make_appoption("address", "Network interface to bind to", boost::program_options::value<std::string>()->default_value("127.0.0.1")) };
		AppOptionPtr OPTION_HTTPPORT{ make_appoption("http-port", "HTTP port number to listen on", boost::program_options::value<uint16_t>()) };
		AppOptionPtr OPTION_HTTPSPORT{ make_appoption("https-port", "HTTPS port number to listen on", boost::program_options::value<uint16_t>()) };
		AppOptionPtr OPTION_NOCONTENT{ make_appoption("disable-content", "Do not serve the web pages. Enable the APIs only", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_NOHTTP{ make_appoption("disable-http", "Disable HTTP support for web services", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_NOHTTPS{ make_appoption("disable-https", "Disable HTTPS support for web services", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_TLSCERT{ make_appoption("cert", "Certificate to use (PEM format)", boost::program_options::value<std::string>()->default_value(Application::DEFAULT_CERTIFICATE)) };
		AppOptionPtr OPTION_TLSCERTKEY{ make_appoption("cert-key", "Private key of the certificate (PEM format)", boost::program_options::value<std::string>()->default_value(Application::DEFAULT_PRIVATE_KEY)) };
		AppOptionPtr OPTION_TLSCACERT{ make_appoption("cachain-cert", "File with more CA certificates to send after the server certificate (PEM format)", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_DOCROOT{ make_appoption("doc-root", "Directory that contains the HTML files", boost::program_options::value<std::string>()->default_value(Application::DOC_ROOT)) };
		// Opt-in API auth token; UNSET by default (no auth, backward-compatible). No default_value
		// so an absent flag leaves the option unset rather than producing an empty-string token.
		AppOptionPtr OPTION_APIAUTHTOKEN{ make_appoption("api-auth-token", "Require 'Authorization: Bearer <token>' on API requests and the WebSocket upgrade (default: no auth)", boost::program_options::value<std::string>()) };
		// Repeatable (composing) Origin allow-list. No default_value, so an absent flag leaves the list empty (check disabled).
		AppOptionPtr OPTION_APIALLOWEDORIGIN{ make_appoption("api-allowed-origin", "Allowed Origin for the API and the WebSocket. You can use this flag more than one time. If you set it, the app rejects all other Origins with HTTP 403", boost::program_options::value<std::vector<std::string>>()->composing()) };
		AppOptionPtr OPTION_APIREQUIRECSRF{ make_appoption("api-require-csrf-header", "Require the 'X-Requested-With' header on API requests that change state (protection against CSRF)", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_INSECURENOAUTH{ make_appoption("insecure-no-auth", "Accept an API without authentication on a non-loopback address. This stops the startup warning about open control", boost::program_options::bool_switch()->default_value(false)) };

		const std::vector<AppOptionPtr> WebOptionsCollection
		{
			OPTION_INTERFACE,
			OPTION_HTTPPORT,
			OPTION_HTTPSPORT,
			OPTION_NOCONTENT,
			OPTION_NOHTTP,
			OPTION_NOHTTPS,
			OPTION_TLSCERT,
			OPTION_TLSCERTKEY,
			OPTION_TLSCACERT,
			OPTION_DOCROOT,
			OPTION_APIAUTHTOKEN,
			OPTION_APIALLOWEDORIGIN,
			OPTION_APIREQUIRECSRF,
			OPTION_INSECURENOAUTH
		};

	public:
		using SettingsType = WebSettings;

	public:
		std::string Name() const { return SettingsType::AreaName(); }
		boost::program_options::options_description Options() const;

		void Validate(const boost::program_options::variables_map& vm) const;
		std::expected<SettingsType, ErrorCodes::Options_ErrorCodes> Process(boost::program_options::variables_map& vm) const;
	};

}
// namespace AqualinkAutomate::Options::Web
