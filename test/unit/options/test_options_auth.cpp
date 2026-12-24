#include <boost/test/unit_test.hpp>

#include <string>
#include <tuple>
#include <vector>

#include <boost/program_options/parsers.hpp>
#include <boost/program_options/variables_map.hpp>

#include "exceptions/exception_optionparsingfailed.h"
#include "options/options_auth_options.h"

using namespace AqualinkAutomate;

namespace
{
	boost::program_options::variables_map ParseArgs(const Options::Auth::OptionsProcessor& processor, const std::vector<std::string>& args)
	{
		boost::program_options::variables_map vm;
		boost::program_options::store(boost::program_options::command_line_parser(args).options(processor.Options()).run(), vm);
		boost::program_options::notify(vm);
		return vm;
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_OptionsAuth)

BOOST_AUTO_TEST_CASE(Test_OptionsAuth_DefaultsPreserveHistoricalBehaviour)
{
	Options::Auth::OptionsProcessor processor;
	auto vm = ParseArgs(processor, {});

	processor.Validate(vm);
	const auto settings = processor.Process(vm);

	BOOST_REQUIRE(settings.has_value());
	BOOST_CHECK(!settings->auth_mode_enabled);      // Off by default — no behaviour change.
	BOOST_CHECK(settings->auth_state_dir.empty());
	BOOST_CHECK_EQUAL(settings->jwt_access_ttl_minutes, 15u);
}

BOOST_AUTO_TEST_CASE(Test_OptionsAuth_EnabledMode)
{
	Options::Auth::OptionsProcessor processor;
	auto vm = ParseArgs(processor, { "--auth-mode", "enabled", "--auth-state-dir", "C:/state/auth", "--jwt-access-ttl", "30" });

	processor.Validate(vm);
	const auto settings = processor.Process(vm);

	BOOST_REQUIRE(settings.has_value());
	BOOST_CHECK(settings->auth_mode_enabled);
	BOOST_CHECK_EQUAL(settings->auth_state_dir, "C:/state/auth");
	BOOST_CHECK_EQUAL(settings->jwt_access_ttl_minutes, 30u);
}

BOOST_AUTO_TEST_CASE(Test_OptionsAuth_InvalidModeRejected)
{
	Options::Auth::OptionsProcessor processor;
	auto vm = ParseArgs(processor, { "--auth-mode", "maybe" });

	BOOST_CHECK_THROW(std::ignore = processor.Process(vm), Exceptions::OptionParsingFailed);
}

BOOST_AUTO_TEST_CASE(Test_OptionsAuth_ZeroTtlRejected)
{
	Options::Auth::OptionsProcessor processor;
	auto vm = ParseArgs(processor, { "--jwt-access-ttl", "0" });

	BOOST_CHECK_THROW(std::ignore = processor.Process(vm), Exceptions::OptionParsingFailed);
}

BOOST_AUTO_TEST_CASE(Test_OptionsAuth_ProxySignIn)
{
	Options::Auth::OptionsProcessor processor;
	auto vm = ParseArgs(processor, {
		"--auth-mode", "enabled",
		"--auth-provider-proxy",
		"--auth-proxy-trusted-cidr", "10.0.0.5/32",
		"--auth-proxy-trusted-cidr", "fd00::/8",
		"--auth-proxy-header", "X-authentik-username",
		"--auth-proxy-id-header", "X-authentik-uid",
		"--auth-proxy-groups-header", "X-authentik-groups",
		"--auth-proxy-group-separator", "|",
		"--auth-proxy-group-map", "cn=pool,ou=groups=Pool Owners",
		"--auth-proxy-default-group", "Household" });

	const auto settings = processor.Process(vm);

	BOOST_REQUIRE(settings.has_value());
	BOOST_CHECK(settings->auth_provider_proxy);
	BOOST_CHECK_EQUAL(settings->proxy_trusted_cidrs.size(), 2u);
	BOOST_CHECK_EQUAL(settings->proxy_user_header, "X-authentik-username");
	BOOST_CHECK_EQUAL(settings->proxy_id_header, "X-authentik-uid");
	BOOST_CHECK_EQUAL(settings->proxy_groups_header, "X-authentik-groups");
	BOOST_CHECK_EQUAL(settings->proxy_group_separator, '|');
	BOOST_REQUIRE_EQUAL(settings->proxy_group_map.size(), 1u);
	BOOST_CHECK_EQUAL(settings->proxy_group_map[0].first, "cn=pool,ou=groups");
	BOOST_CHECK_EQUAL(settings->proxy_group_map[0].second, "Pool Owners");
	BOOST_CHECK_EQUAL(settings->proxy_default_group, "Household");
}

BOOST_AUTO_TEST_CASE(Test_OptionsAuth_UnsafeProxySettingsRejected)
{
	const std::vector<std::vector<std::string>> rejected{
		{ "--auth-provider-proxy", "--auth-mode", "enabled" },                             // No trusted address.
		{ "--auth-provider-proxy", "--auth-proxy-trusted-cidr", "10.0.0.5/32" },           // Identity system off.
		{ "--auth-proxy-trusted-cidr", "0.0.0.0/0" },
		{ "--auth-proxy-trusted-cidr", "::/0" },
		{ "--auth-proxy-trusted-cidr", "10.0.0.5" },
		{ "--auth-proxy-header", "" },
		{ "--auth-proxy-group-separator", "||" },
		{ "--auth-proxy-group-map", "pool-admins" },
		{ "--auth-proxy-group-map", "pool-admins=" } };

	for (const auto& args : rejected)
	{
		Options::Auth::OptionsProcessor processor;
		auto vm = ParseArgs(processor, args);

		BOOST_TEST_CONTEXT(args.front() << " " << args.back())
		{
			BOOST_CHECK_THROW(std::ignore = processor.Process(vm), Exceptions::OptionParsingFailed);
		}
	}
}

namespace
{
	std::vector<std::string> OidcArgs(const std::vector<std::string>& extra = {})
	{
		std::vector<std::string> args{
			"--auth-mode", "enabled",
			"--auth-provider-oidc",
			"--oidc-issuer", "https://idp.example.com/app/",
			"--oidc-client-id", "aqualink",
			"--oidc-redirect-uri", "http://pool.lan:8080/" };

		args.insert(args.end(), extra.begin(), extra.end());
		return args;
	}
}

BOOST_AUTO_TEST_CASE(Test_OptionsAuth_OidcSignIn)
{
	Options::Auth::OptionsProcessor processor;
	auto vm = ParseArgs(processor, OidcArgs({ "--oidc-scopes", "openid profile groups", "--oidc-group-map", "pool-admins=Administrators", "--oidc-ca-file", "/ca.pem" }));

	const auto settings = processor.Process(vm);

	BOOST_REQUIRE(settings.has_value());
	BOOST_CHECK(settings->auth_provider_oidc);
	BOOST_CHECK_EQUAL(settings->oidc_issuer, "https://idp.example.com/app/");    // Kept exactly, slash included.
	BOOST_CHECK_EQUAL(settings->oidc_scopes, "openid profile groups");
	BOOST_CHECK_EQUAL(settings->oidc_username_claim, "preferred_username");
	BOOST_CHECK_EQUAL(settings->oidc_groups_claim, "groups");
	BOOST_CHECK_EQUAL(settings->oidc_ca_file, "/ca.pem");
	BOOST_REQUIRE_EQUAL(settings->oidc_group_map.size(), 1u);
	BOOST_CHECK_EQUAL(settings->oidc_group_map[0].second, "Administrators");
}

BOOST_AUTO_TEST_CASE(Test_OptionsAuth_UnusableOidcSettingsRejected)
{
	const std::vector<std::vector<std::string>> rejected{
		{ "--auth-mode", "enabled", "--auth-provider-oidc" },
		{ "--auth-mode", "enabled", "--auth-provider-oidc", "--oidc-issuer", "http://idp.example.com", "--oidc-client-id", "a", "--oidc-redirect-uri", "https://pool.example.com/" },
		{ "--auth-mode", "enabled", "--auth-provider-oidc", "--oidc-issuer", "https://idp.example.com", "--oidc-client-id", "a", "--oidc-redirect-uri", "/callback" },
		OidcArgs({ "--oidc-scopes", "profile groups" }),
		OidcArgs({ "--oidc-group-map", "pool-admins" }) };

	for (const auto& args : rejected)
	{
		Options::Auth::OptionsProcessor processor;
		auto vm = ParseArgs(processor, args);

		BOOST_CHECK_THROW(std::ignore = processor.Process(vm), Exceptions::OptionParsingFailed);
	}
}

BOOST_AUTO_TEST_SUITE_END()
