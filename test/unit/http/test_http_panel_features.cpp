#include <expected>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <boost/test/unit_test.hpp>

#include <nlohmann/json.hpp>

#include "http/webroute_panel_features.h"
#include "options/saved_settings.h"

using namespace AqualinkAutomate;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
	using boost::beast::http::verb;
	using Status = boost::beast::http::status;

	struct PanelFeaturesFixture
	{
		fs::path Root{ fs::temp_directory_path() / "aqualink_http_panel_features_tests" };
		HTTP::PanelFeaturesRouteContext Context{};

		PanelFeaturesFixture()
		{
			fs::remove_all(Root);
			Context.Saved.File = Root / "settings.conf";
			Context.Revision = []() { return std::string{ "REV R" }; };
			Context.CanSend = []() { return true; };
			Context.Evaluate = [](const Options::SettingsEntries& entries) -> std::expected<std::vector<HTTP::PanelFeatureStatus>, std::string>
				{
					const auto selected = [&entries](const char* option)
						{
							using enum Kernel::FeatureSwitch;
							const auto entry = entries.find(option);
							return (entries.end() == entry) || ("auto" == entry->second) ? Auto : (("on" == entry->second) ? On : Off);
						};
					const auto touch_panel = selected("jandy-fast-touch-panel");
					const auto setpoints = selected("jandy-one-message-setpoints");
					if ((Kernel::FeatureSwitch::Off == touch_panel) && (Kernel::FeatureSwitch::On == setpoints))
					{
						return std::unexpected(std::string{ "the set points need the panel" });
					}
					return std::vector<HTTP::PanelFeatureStatus>
					{
						{ .Id = "fast_touch_panel", .Option = "jandy-fast-touch-panel", .MinimumRevision = "Q", .Support = "supported", .Evidence = "tested", .EvidenceRevision = "T", .Selected = touch_panel, .Active = true },
						{ .Id = "direct_setpoints", .Option = "jandy-one-message-setpoints", .MinimumRevision = "T", .Support = "too_old", .Evidence = "tested", .EvidenceRevision = "T", .Selected = setpoints }
					};
				};
		}

		~PanelFeaturesFixture()
		{
			std::error_code ignored;
			fs::remove_all(Root, ignored);
		}

		HTTP::Response Send(verb method, const json& body = {}) const
		{
			HTTP::Request req{ method, HTTP::PANEL_FEATURES_ROUTE_URL, 11 };
			req.body() = body.is_null() ? std::string{} : body.dump();
			req.prepare_payload();
			return HTTP::WebRoute_PanelFeatures{ Context }.OnRequest(req);
		}

		static json Json(const HTTP::Response& response) { return json::parse(response.body()); }
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpPanelFeatures, PanelFeaturesFixture)

BOOST_AUTO_TEST_CASE(Get_ShowsTheRevisionAndEachFeature)
{
	const auto status = Json(Send(verb::get));
	BOOST_TEST(status["revision"] == "REV R");
	BOOST_TEST(status["can_send"].get<bool>());
	BOOST_TEST(status["change_blocked"].is_null());
	BOOST_TEST(!status["restart_required"].get<bool>());
	BOOST_REQUIRE(2 == status["features"].size());
	BOOST_TEST(status["features"][1] == json({ { "id", "direct_setpoints" }, { "minimum_revision", "T" }, { "support", "too_old" }, { "evidence", "tested" },
		{ "evidence_revision", "T" }, { "disturbs_iaqualink", false }, { "selected", "auto" }, { "active", false }, { "locked", false } }));

	Context.Revision = []() { return std::string{}; };
	BOOST_TEST(Json(Send(verb::get))["revision"].is_null());
}

BOOST_AUTO_TEST_CASE(AFeatureForALaterRevision_NeedsAcceptance)
{
	json body{ { "features", { { "direct_setpoints", "on" } } } };
	const auto refused = Send(verb::put, body);
	BOOST_TEST(refused.result() == Status::conflict);
	BOOST_TEST(Json(refused)["code"] == "risk_not_accepted");
	BOOST_TEST(!fs::exists(Context.Saved.File));

	body["accept_risk"] = true;
	const auto saved = Send(verb::put, body);
	BOOST_TEST(saved.result() == Status::ok);
	BOOST_TEST(Json(saved)["restart_required"].get<bool>());

	const auto after = Json(Send(verb::get));
	BOOST_TEST(after["restart_required"].get<bool>());
	BOOST_TEST(after["features"][1]["selected"] == "on");
	BOOST_TEST(after["features"][0]["selected"] == "auto");

	// Already accepted, and turning it off or back to automatic has no risk.
	BOOST_TEST(Send(verb::put, { { "features", { { "direct_setpoints", "on" }, { "fast_touch_panel", "on" } } } }).result() == Status::ok);
	const auto back = Send(verb::put, { { "features", { { "direct_setpoints", "auto" }, { "fast_touch_panel", "auto" } } } });
	BOOST_TEST(back.result() == Status::ok);
	BOOST_TEST(!Json(back)["restart_required"].get<bool>());
}

BOOST_AUTO_TEST_CASE(AFeatureThatDisturbsARealIAqualink_NeedsAcceptance)
{
	Context.Evaluate = [before = Context.Evaluate](const Options::SettingsEntries& entries)
		{
			auto features = before(entries);
			features->front().DisturbsIAqualink = true;
			return features;
		};
	BOOST_TEST(Json(Send(verb::get))["features"][0]["disturbs_iaqualink"].get<bool>());

	json body{ { "features", { { "fast_touch_panel", "on" } } } };
	BOOST_TEST(Json(Send(verb::put, body))["code"] == "risk_not_accepted");
	body["accept_risk"] = true;
	BOOST_TEST(Send(verb::put, body).result() == Status::ok);
	BOOST_TEST(Send(verb::put, { { "features", { { "fast_touch_panel", "off" } } } }).result() == Status::ok);
}

BOOST_AUTO_TEST_CASE(OtherSavedSettings_Stay)
{
	BOOST_REQUIRE(Options::WriteSavedSettings(Context.Saved.File, { { "mqtt", "true" }, { "mqtt-host", "broker" } }).has_value());
	BOOST_TEST(Send(verb::put, { { "features", { { "fast_touch_panel", "off" } } } }).result() == Status::ok);

	const auto entries = Options::ReadSavedSettings(Context.Saved.File).value();
	BOOST_TEST(entries.at("mqtt-host") == "broker");
	BOOST_TEST(entries.at("jandy-fast-touch-panel") == "off");
}

BOOST_AUTO_TEST_CASE(RequestsThatAreNotPossible_AreRefused)
{
	BOOST_TEST(Send(verb::put, json::object()).result() == Status::bad_request);
	BOOST_TEST(Send(verb::put, { { "features", { { "unknown", "on" } } } }).result() == Status::bad_request);
	BOOST_TEST(Send(verb::put, { { "features", { { "fast_touch_panel", true } } } }).result() == Status::bad_request);
	BOOST_TEST(Send(verb::post).result() == Status::method_not_allowed);
	BOOST_TEST(Send(verb::put, { { "features", { { "fast_touch_panel", "off" }, { "direct_setpoints", "on" } } }, { "accept_risk", true } }).result() == Status::unprocessable_entity);
	BOOST_TEST(!fs::exists(Context.Saved.File));

	Context.Saved.CommandLineOptions.insert("jandy-change-notices");
	BOOST_TEST(Json(Send(verb::get))["features"][0]["locked"].get<bool>());
	BOOST_TEST(Send(verb::put, { { "features", { { "fast_touch_panel", "off" } } } }).result() == Status::conflict);

	Context.Saved.File.clear();
	BOOST_TEST(Json(Send(verb::get))["change_blocked"] == "no_settings_file");
	BOOST_TEST(Send(verb::put, { { "features", { { "fast_touch_panel", "off" } } } }).result() == Status::conflict);
}

BOOST_AUTO_TEST_SUITE_END()
