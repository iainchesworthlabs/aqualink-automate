#include <chrono>
#include <source_location>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/webroute_signin_providers.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		using Pairs = std::vector<std::pair<std::string, std::string>>;

		nlohmann::json DescribeOptions(const Pairs& options)
		{
			auto described = nlohmann::json::array();

			for (const auto& [name, value] : options)
			{
				if (!value.empty())
				{
					described.push_back({ { "name", name }, { "value", value } });
				}
			}

			return described;
		}

		// An empty provider_group stands for everyone who signs in this way.
		nlohmann::json DescribeGroups(Pairs mapping, const std::string& default_group, const Auth::GroupStore& groups)
		{
			if (!default_group.empty())
			{
				mapping.insert(mapping.begin(), { std::string{}, default_group });
			}

			auto described = nlohmann::json::array();

			for (const auto& [provider_group, app_group] : mapping)
			{
				described.push_back({ { "provider_group", provider_group }, { "app_group", app_group }, { "exists", groups.Registry().Find(app_group).has_value() } });
			}

			return described;
		}
	}
	// anonymous namespace

	WebRoute_SignInProviders::WebRoute_SignInProviders(Options::Auth::AuthSettings settings, std::shared_ptr<Auth::GroupStore> groups, std::shared_ptr<Auth::OidcClient> oidc_client) :
		m_Settings(std::move(settings)),
		m_Groups(std::move(groups)),
		m_OidcClient(std::move(oidc_client))
	{
	}

	HTTP::Response WebRoute_SignInProviders::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_SignInProviders::OnRequest", std::source_location::current());

		if (boost::beast::http::verb::get != req.method())
		{
			return MakeJsonResponse(req, HTTP::Status::method_not_allowed, nlohmann::json{ { "error", "GET required" } }.dump());
		}

		Pairs proxy_options;

		for (const auto& cidr : m_Settings.proxy_trusted_cidrs)
		{
			proxy_options.emplace_back("auth-proxy-trusted-cidr", cidr);
		}

		proxy_options.emplace_back("auth-proxy-header", m_Settings.proxy_user_header);
		proxy_options.emplace_back("auth-proxy-id-header", m_Settings.proxy_id_header);
		proxy_options.emplace_back("auth-proxy-groups-header", m_Settings.proxy_groups_header);
		proxy_options.emplace_back("auth-proxy-group-separator", std::string{ m_Settings.proxy_group_separator });

		const nlohmann::json proxy{
			{ "enabled", m_Settings.auth_provider_proxy },
			{ "options", DescribeOptions(proxy_options) },
			{ "groups", DescribeGroups(m_Settings.proxy_group_map, m_Settings.proxy_default_group, *m_Groups) } };

		nlohmann::json oidc{
			{ "enabled", m_Settings.auth_provider_oidc },
			{ "options", DescribeOptions({
				{ "oidc-issuer", m_Settings.oidc_issuer },
				{ "oidc-client-id", m_Settings.oidc_client_id },
				{ "oidc-client-secret-file", m_Settings.oidc_client_secret_file },
				{ "oidc-redirect-uri", m_Settings.oidc_redirect_uri },
				{ "oidc-scopes", m_Settings.oidc_scopes },
				{ "oidc-username-claim", m_Settings.oidc_username_claim },
				{ "oidc-groups-claim", m_Settings.oidc_groups_claim },
				{ "oidc-ca-file", m_Settings.oidc_ca_file } }) },
			{ "groups", DescribeGroups(m_Settings.oidc_group_map, m_Settings.oidc_default_group, *m_Groups) },
			{ "last_failure", nullptr } };

		if ((nullptr != m_OidcClient) && m_OidcClient->LastFailure().has_value())
		{
			const auto& failure = *m_OidcClient->LastFailure();
			oidc["last_failure"] = {
				{ "reason", failure.Reason },
				{ "time_unix", std::chrono::duration_cast<std::chrono::seconds>(failure.When.time_since_epoch()).count() } };
		}

		return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "proxy", proxy }, { "oidc", oidc } }.dump());
	}

}
// namespace AqualinkAutomate::HTTP
