#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::Factory
{

	namespace
	{
		class NoOpUnit final : public Interfaces::IProfilingUnit
		{
		public:
			NoOpUnit() :
				IProfilingUnit("")
			{
			}

			void Start() const override
			{
				// No profiler is on.
			}

			void Mark() const override
			{
				// No profiler is on.
			}

			void End() const override
			{
				// No profiler is on.
			}

			bool IsShared() const noexcept override
			{
				return true;
			}
		};

		// Zones are in the code that handles each message, so a unit without an effect must
		// not cost an allocation.
		Types::ProfilingUnitTypePtr SharedNoOpUnit()
		{
			static NoOpUnit unit;
			return Types::ProfilingUnitTypePtr{ &unit };
		}
	}
	// unnamed namespace

	ProfilingUnitFactory::ProfilingUnitFactory() = default;

	ProfilingUnitFactory& ProfilingUnitFactory::Instance()
	{
		static ProfilingUnitFactory instance;
		return instance;
	}

	bool ProfilingUnitFactory::Register(const Types::ProfilerTypes type, ProfilingUnitGenerators&& generators)
	{
		const bool is_new = m_Generators.try_emplace(type, std::move(generators)).second;
		UpdateActive();
		return is_new;
	}

	void ProfilingUnitFactory::SetDesired(Types::ProfilerTypes type)
	{
		m_DesiredProfiler = type;
		UpdateActive();
	}

	void ProfilingUnitFactory::ClearDesired()
	{
		m_DesiredProfiler.reset();
		UpdateActive();
	}

	Types::ProfilingUnitTypePtr ProfilingUnitFactory::CreateDomain(std::string_view name, const std::source_location& src_loc, Profiling::UnitColours colour)
	{
		const auto* generators = m_Active.load(std::memory_order_acquire);
		return (nullptr == generators) ? SharedNoOpUnit() : std::get<0>(*generators)(name, src_loc, colour);
	}

	Types::ProfilingUnitTypePtr ProfilingUnitFactory::CreateFrame(std::string_view name, const std::source_location& src_loc, Profiling::UnitColours colour)
	{
		const auto* generators = m_Active.load(std::memory_order_acquire);
		return (nullptr == generators) ? SharedNoOpUnit() : std::get<1>(*generators)(name, src_loc, colour);
	}

	Types::ProfilingUnitTypePtr ProfilingUnitFactory::CreateZone(std::string_view name, const std::source_location& src_loc, Profiling::UnitColours colour)
	{
		const auto* generators = m_Active.load(std::memory_order_acquire);
		return (nullptr == generators) ? SharedNoOpUnit() : std::get<2>(*generators)(name, src_loc, colour);
	}

	void ProfilingUnitFactory::UpdateActive()
	{
		const ProfilingUnitGenerators* active = nullptr;
		if (m_DesiredProfiler.has_value())
		{
			if (const auto it = m_Generators.find(*m_DesiredProfiler); m_Generators.end() != it)
			{
				active = &it->second;
			}
		}
		m_Active.store(active, std::memory_order_release);
	}

}
// namespace AqualinkAutomate::Factory
