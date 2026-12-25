#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "auth/entitlement.h"
#include "auth/group.h"
#include "auth/subject.h"

namespace AqualinkAutomate::Auth
{

	//=========================================================================
	// UserStore — local user accounts (docs/auth-redesign.md §6, §9).
	//
	// Persisted to <auth-state-dir>/users.json (schema-versioned, atomic,
	// owner-only).  Every mutation persists immediately.  Usernames are
	// unique case-insensitively (ASCII).  PasswordHash holds the libsodium
	// crypto_pwhash_str encoding (argon2id) — this store never sees a
	// plaintext password.
	//
	// TokenVersion is the revocation/propagation counter (D15): bump it on
	// password change / disable / entitlement-affecting change and every
	// outstanding access token for the user becomes stale within a request.
	//
	// LAST-ADMIN PROTECTION: mutations that would leave the system with no
	// enabled subject holding system.admin (via groups or direct grants) are
	// refused — an admin cannot lock everyone out in one click.  Only LOCAL
	// accounts count, so sign-in survives an identity-provider outage.
	//=========================================================================

	// The identity-provider account a user record belongs to.  The triple is the
	// ONLY link between a sign-in and a record: a matching username never links
	// an external identity to an existing (local) account.
	struct ExternalIdentity
	{
		SubjectProvider Provider{ SubjectProvider::Anonymous };   // Oidc or Proxy.
		std::string Issuer{};                                     // Provider instance (empty when it has only one).
		std::string Subject{};                                    // Stable id at the provider.  Case-sensitive.

		bool operator==(const ExternalIdentity&) const = default;
	};

	struct UserRecord
	{
		std::string Id{};                       // Stable UUID (audit/prefs key).
		std::string Username{};
		std::string PasswordHash{};             // argon2id (crypto_pwhash_str).
		std::vector<std::string> Groups{};      // Assigned by an administrator.
		EntitlementSet DirectEntitlements{};
		std::uint32_t TokenVersion{ 1 };
		bool Disabled{ false };

		// Set for accounts that sign in through an identity provider.  These have
		// no PasswordHash and cannot use the password login.
		std::optional<ExternalIdentity> External{};

		// App groups derived from the provider's claims at the last sign-in.
		// Kept apart from Groups so a sign-in never erases an administrator's
		// assignments.
		std::vector<std::string> ProviderGroups{};

		// Union of Groups and ProviderGroups, without duplicates.  Use this, not
		// Groups, wherever entitlements or membership are resolved.
		std::vector<std::string> EffectiveGroups() const;
	};

	class UserStore
	{
	public:
		// Missing file -> empty store (first-run).  Unreadable/wrong-schema ->
		// throws (identity data must never be silently dropped).
		static UserStore Load(const std::filesystem::path& file);

		bool Empty() const noexcept { return m_Users.empty(); }
		std::size_t Size() const noexcept { return m_Users.size(); }
		const std::vector<UserRecord>& All() const noexcept { return m_Users; }

		std::optional<UserRecord> FindById(std::string_view id) const;
		std::optional<UserRecord> FindByUsername(std::string_view username) const;   // Case-insensitive.
		std::optional<UserRecord> FindByExternalIdentity(const ExternalIdentity& identity) const;

		// Create a new user (generates the Id).  Fails (false + error) on a
		// duplicate username, an empty username, or a local user without a hash.
		// An external user needs a provider and subject instead of a hash, must not
		// duplicate an existing external identity, and is refused while the store is
		// empty: first-run setup seals once any user exists, so an external sign-in
		// arriving first would leave the system without an administrator.
		bool Create(UserRecord user, std::string& error);

		// Update an existing record by Id.  Enforces username uniqueness and
		// last-admin protection (a change that disables or de-admins the final
		// enabled admin is refused).  `registry` resolves group-derived
		// entitlements for the admin check.
		bool Update(const UserRecord& user, const GroupRegistry& registry, std::string& error);

		// Remove by Id, subject to last-admin protection.
		bool Remove(std::string_view id, const GroupRegistry& registry, std::string& error);

		// Bump the revocation counter (D15) and persist.  Returns the new
		// version (0 when the user does not exist).
		std::uint32_t BumpTokenVersion(std::string_view id);

		// True when at least one ENABLED LOCAL user resolves system.admin via groups
		// or direct grants.
		bool HasEnabledAdmin(const GroupRegistry& registry) const;

	private:
		UserStore() = default;

		void Save() const;

		bool WouldLoseLastAdmin(const UserRecord* changed_or_removed, const UserRecord* replacement, const GroupRegistry& registry) const;

	private:
		std::filesystem::path m_File{};
		std::vector<UserRecord> m_Users{};
	};

}
// namespace AqualinkAutomate::Auth
