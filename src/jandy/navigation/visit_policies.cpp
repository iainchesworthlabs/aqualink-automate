#include "navigation/visit_policies.h"

#include <cstddef>
#include <string>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "auxillaries/jandy_auxillary_id.h"
#include "logging/logging.h"
#include "utility/string_manipulation.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Navigation
{

	// =========================================================================
	// FullDiscoveryVisitPolicy
	// =========================================================================

	namespace
	{
		// Some panels list the names that a person gave ("Spa Jets >"), others the numbers ("Aux1 >").
		// A row can only be found by its number.
		bool ShowsNamesOnly(const Utility::ScreenDataPage& list)
		{
			bool has_row = false;
			for (std::size_t line = 1; line < list.Size(); ++line)
			{
				const auto& text = list[line].Text;
				const auto marker = text.find('>');
				if (std::string::npos == marker)
				{
					continue;
				}
				if (Auxillaries::ParseAuxId(Utility::TrimWhitespace(text.substr(0, marker))).has_value())
				{
					return false;
				}
				has_row = true;
			}
			return has_row;
		}
	}
	// unnamed namespace

	FullDiscoveryVisitPolicy::FullDiscoveryVisitPolicy(
		PageVisitCallback on_page,
		CrawlCompleteCallback on_complete,
		bool skip_label_pages,
		FollowEdgePredicate follow_edge)
		: m_OnPage(std::move(on_page))
		, m_OnComplete(std::move(on_complete))
		, m_SkipLabelPages(skip_label_pages)
		, m_FollowEdge(std::move(follow_edge))
	{
	}

	bool FullDiscoveryVisitPolicy::ShouldFollow(const MenuEdge& edge) const
	{
		return !(m_SkipLabelPages && IsLabelPage(edge.target)) && (!m_FollowEdge || m_FollowEdge(edge));
	}

	bool FullDiscoveryVisitPolicy::IsLabelPage(PageId page)
	{
		// The "Label Aux" scraping sub-tree: the aux list, the per-aux detail page
		// (multi-instance), and the label-category leaves reachable from it.
		using enum PageId;
		switch (page)
		{
		case LabelAuxList:
		case LabelAux:
		case GeneralLabels:
		case LightLabels:
		case WaterfallLabels:
		case CustomLabel:
			return true;

		default:
			return false;
		}
	}

	bool FullDiscoveryVisitPolicy::ShouldVisit(PageId page, const MenuPage& info) const
	{
		// Visit all pages except special system pages and the clock editor
		using enum PageId;

		switch (page)
		{
		case Unknown:
		case StartUp:
		case Service:
		case TimeOut:
		case EnterPassword:
		// Set Time opens as an editor, so a stray key changes the controller's clock, and the app
		// reads nothing from it.
		case SetTime:
			return false;

		default:
			break;
		}

		// When aux labels are already seeded (e.g. by a real iAqualink2 on the bus),
		// skip the slow Label Aux scrape sub-tree entirely.
		return !(m_SkipLabelPages && IsLabelPage(page));
	}

	uint32_t FullDiscoveryVisitPolicy::Order(PageId page) const
	{
		using enum PageId;
		switch (page)
		{
		// The set points and chlorinator output, which people use most.
		case System:
		case SetTemperature:
		case SetAquapure:
			return 0;

		// The panel model, which selects the rows of the Label Aux list to open. The first screen that
		// the panel sends also gives it, but the panel does not always send that screen.
		case DiagnosticsSensors:
			return 1;

		// There is no known key to leave this page: the panel does it after about 45 seconds. The app
		// also gets the equipment from other pages and devices, so read the pages above first.
		case EquipmentOnOff:
			return 2;

		// Pages that do not change what a person sees first.
		case HelpKeys:
		case HelpService:
		case Version:
		case DiagnosticsRemotes:
		case DiagnosticsErrors:
		case DiagnosticsIAQStatus:
		case DiagnosticsIAQRSSI:
		case Program:
		case ProgramGroup:
		case Lockouts:
		case PasswordSettings:
			return 4;

		default:
			return 3;
		}
	}

	void FullDiscoveryVisitPolicy::OnPageReached(PageId page, const Utility::ScreenDataPage& content)
	{
		LogDebug(Channel::Scraping, std::format("FullDiscoveryVisitPolicy: Visited page {}",
			std::to_underlying(page)));

		if ((PageId::LabelAuxList == page) && !m_SkipLabelPages && ShowsNamesOnly(content))
		{
			LogInfo(Channel::Scraping, "FullDiscoveryVisitPolicy: The Label Aux list shows names and no auxiliary numbers - skipping the label pages");
			m_SkipLabelPages = true;
		}

		if (m_OnPage)
		{
			m_OnPage(page, content);
		}
	}

	void FullDiscoveryVisitPolicy::OnCrawlComplete()
	{
		LogInfo(Channel::Scraping, "FullDiscoveryVisitPolicy: Full discovery crawl complete");

		if (m_OnComplete)
		{
			m_OnComplete();
		}
	}

	// =========================================================================
	// TargetedVisitPolicy
	// =========================================================================

	TargetedVisitPolicy::TargetedVisitPolicy(
		std::set<PageId> target_pages,
		PageVisitCallback on_page,
		CrawlCompleteCallback on_complete)
		: m_TargetPages(std::move(target_pages))
		, m_OnPage(std::move(on_page))
		, m_OnComplete(std::move(on_complete))
	{
	}

	bool TargetedVisitPolicy::ShouldVisit(PageId page, const MenuPage& info) const
	{
		return m_TargetPages.contains(page);
	}

	void TargetedVisitPolicy::OnPageReached(PageId page, const Utility::ScreenDataPage& content)
	{
		LogDebug(Channel::Scraping, std::format("TargetedVisitPolicy: Visited target page {}",
			std::to_underlying(page)));

		if (m_OnPage)
		{
			m_OnPage(page, content);
		}
	}

	void TargetedVisitPolicy::OnCrawlComplete()
	{
		LogInfo(Channel::Scraping, "TargetedVisitPolicy: All target pages visited");

		if (m_OnComplete)
		{
			m_OnComplete();
		}
	}

}
// namespace AqualinkAutomate::Navigation
