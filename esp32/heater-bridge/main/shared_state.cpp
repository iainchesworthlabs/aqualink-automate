#include "shared_state.h"

#include "esp_timer.h"

namespace HeaterBridge
{

	namespace
	{
		const uint64_t start_us{ static_cast<uint64_t>(esp_timer_get_time()) };

		constexpr uint32_t REPORT_HEATING{ 0x100 };
		constexpr uint32_t REPORT_OFF_LINE{ 0x200 };
		constexpr uint32_t REPORT_MAY_ANSWER{ 0x400 };
		constexpr unsigned REPORT_SOURCE_SHIFT{ 12 };
	}

	uint64_t NowUs()
	{
		return static_cast<uint64_t>(esp_timer_get_time());
	}

	uint64_t NowMs()
	{
		return ToMs(NowUs());
	}

	uint64_t ToMs(uint64_t time_us)
	{
		return (time_us - start_us) / 1'000;
	}

	SharedState& SharedState::Instance()
	{
		static SharedState instance;
		return instance;
	}

	void SharedState::PublishReport(const HeaterReport& report, bool may_answer, PanelSource source)
	{
		uint32_t word = report.faults;
		word |= report.heating ? REPORT_HEATING : 0;
		word |= report.off_line ? REPORT_OFF_LINE : 0;
		word |= may_answer ? REPORT_MAY_ANSWER : 0;
		word |= static_cast<uint32_t>(source) << REPORT_SOURCE_SHIFT;
		m_Report.store(word, std::memory_order_relaxed);
	}

	HeaterReport SharedState::Report() const
	{
		const auto word = m_Report.load(std::memory_order_relaxed);
		return { 0 != (word & REPORT_HEATING), 0 != (word & REPORT_OFF_LINE), static_cast<uint8_t>(word & 0xFF) };
	}

	bool SharedState::MayAnswer() const
	{
		return 0 != (m_Report.load(std::memory_order_relaxed) & REPORT_MAY_ANSWER);
	}

	PanelSource SharedState::Source() const
	{
		return static_cast<PanelSource>(m_Report.load(std::memory_order_relaxed) >> REPORT_SOURCE_SHIFT);
	}

	LinkSnapshot SharedState::Link()
	{
		portENTER_CRITICAL(&m_Lock);
		const auto copy = m_Link;
		portEXIT_CRITICAL(&m_Lock);
		return copy;
	}

	void SharedState::Wish(const ContactWishes& wishes)
	{
		portENTER_CRITICAL(&m_Lock);
		m_Wishes = wishes;
		portEXIT_CRITICAL(&m_Lock);
	}

	ContactWishes SharedState::Wishes()
	{
		portENTER_CRITICAL(&m_Lock);
		const auto copy = m_Wishes;
		portEXIT_CRITICAL(&m_Lock);
		return copy;
	}

	void SharedState::PublishGuard(const GuardState& state)
	{
		portENTER_CRITICAL(&m_Lock);
		m_Guard = state;
		portEXIT_CRITICAL(&m_Lock);
	}

	GuardState SharedState::Guard()
	{
		portENTER_CRITICAL(&m_Lock);
		const auto copy = m_Guard;
		portEXIT_CRITICAL(&m_Lock);
		return copy;
	}

}
// namespace HeaterBridge
