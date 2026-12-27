#include "navigation/visit_policies.h"

#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Navigation
{

	// =========================================================================
	// FullDiscoveryVisitPolicy
	// =========================================================================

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
		return !m_FollowEdge || m_FollowEdge(edge);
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
		// The equipment, set points and chlorinator output, which people use most.
		case System:
		case EquipmentOnOff:
		case SetTemperature:
		case SetAquapure:
			return 0;

		// Pages that do not change what a person sees first. The panel model and revision are on the
		// first screen that the panel sends, so they do not wait for these.
		case HelpKeys:
		case HelpService:
		case Version:
		case DiagnosticsSensors:
		case DiagnosticsRemotes:
		case DiagnosticsErrors:
		case DiagnosticsIAQStatus:
		case DiagnosticsIAQRSSI:
		case Program:
		case ProgramGroup:
		case Lockouts:
		case PasswordSettings:
			return 2;

		default:
			return 1;
		}
	}

	void FullDiscoveryVisitPolicy::OnPageReached(PageId page, const Utility::ScreenDataPage& content)
	{
		LogDebug(Channel::Scraping, std::format("FullDiscoveryVisitPolicy: Visited page {}",
			std::to_underlying(page)));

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
