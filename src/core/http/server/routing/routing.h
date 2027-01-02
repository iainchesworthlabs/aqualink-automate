#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "auth/subject.h"
#include "http/server/server_types.h"
#include "http/server/static_file_handler.h"
#include "interfaces/iwebroute.h"
#include "interfaces/iwebsocket.h"

namespace AqualinkAutomate::HTTP::Routing
{

	/// Optional, opt-in security policy for the HTTP/WebSocket control plane.
	///
	/// Every knob defaults to "disabled" so a default-constructed SecurityConfig
	/// reproduces the historical behaviour exactly: no authentication, no Origin
	/// check, no CSRF requirement.  The policy is consulted by HTTP_OnRequest (for
	/// HTTP requests) and AuthorizeWebSocketUpgrade (for the WebSocket handshake).
	struct SecurityConfig
	{
		/// Shared bearer token. When unset (the default) no authentication is
		/// performed. When set, requests must carry "Authorization: Bearer <token>"
		/// and the token is compared in constant time.
		std::optional<std::string> AuthToken{ std::nullopt };

		/// Allow-list of acceptable Origin header values for cross-site protection.
		/// When empty (the default) the Origin header is not checked. When non-empty,
		/// a request/upgrade carrying an Origin not in the list is rejected.
		std::vector<std::string> AllowedOrigins{};

		/// When true, state-changing requests (POST/PUT/PATCH/DELETE) must carry a
		/// non-empty custom header (X-Requested-With) as a CSRF mitigation. Defaults
		/// to false so existing clients are unaffected.
		bool RequireCsrfHeader{ false };

		/// CIDR blocks (e.g. "10.0.0.0/8", "::1/128") of TRUSTED reverse proxies.
		/// Only when the connecting peer is inside one of these does the router
		/// honour X-Forwarded-For to derive the real client address (for the
		/// failed-auth rate limiter and audit identity).  List every proxy in the
		/// chain: the client is the last hop that is NOT in this list.  Empty (the default):
		/// XFF is ignored entirely — an untrusted client cannot spoof its way
		/// out of (or someone else into) a rate-limit bucket.
		std::vector<std::string> TrustedProxyCidrs{};

		/// When true the identity system (--auth-mode enabled) governs requests:
		/// every request is resolved to an Auth::Subject (see SetSubjectResolver)
		/// and routes declaring an AccessRequirement are gated by the
		/// Auth::PolicyEngine.  The legacy shared-token check (AuthToken above) is
		/// then SUPERSEDED — bearer credentials are interpreted by the resolver
		/// instead (the legacy token folds in as a bootstrap API key in Slice 2).
		/// Defaults to false: historical behaviour, decisions all Permit (posture).
		bool AuthModeEnabled{ false };

		/// True when any security knob is engaged. Used to early-out of the checks on
		/// the request hot path when the feature is entirely disabled (the default).
		[[nodiscard]] bool IsEnabled() const noexcept
		{
			return AuthToken.has_value() || !AllowedOrigins.empty() || RequireCsrfHeader || AuthModeEnabled;
		}
	};

	/// Resolve the credentials on a request (session JWT / API key / forwarded
	/// header / nothing) into the Auth::Subject the PolicyEngine consumes.  The
	/// providers are wired per-slice; routing only depends on this signature.
	using SubjectResolver = std::function<Auth::Subject(const HTTP::Request& req, bool is_websocket_upgrade)>;

	/// Install (or clear, by passing nullptr) the active subject resolver.  With
	/// none installed every request resolves to Auth::Subject::Anonymous().
	void SetSubjectResolver(SubjectResolver resolver);

	/// True when a request of this subject from this (effective) address comes from a
	/// locked wall panel. Such a panel can read, but each state-changing request to a
	/// route with an AccessRequirement gets 403 `panel_locked`. Applies with and
	/// without the identity system. Reset by Clear().
	using LockCheck = std::function<bool(const Auth::Subject& subject, std::string_view peer_ip)>;
	void SetLockCheck(LockCheck check);

	/// The answer of the LockCheck for the request being dispatched.
	bool CurrentRequestIsLocked();

	/// Derive the effective client address for rate-limiting/audit: the peer
	/// address, unless the peer is a trusted proxy (SecurityConfig::
	/// TrustedProxyCidrs) offering X-Forwarded-For — then the RIGHTMOST forwarded
	/// hop that is not itself a trusted proxy.  Each proxy appends the address it
	/// saw, so entries further left are client-supplied and prove nothing.
	/// Exposed for tests; HTTP_OnRequest applies it automatically.
	std::string EffectiveClientIp(const HTTP::Request& req, std::string_view peer_ip);

	/// The Subject resolved for the request currently being dispatched.  Valid
	/// only during HTTP_OnRequest/AuthorizeWebSocketUpgrade (single-threaded
	/// cooperative model); route handlers use it for per-resource authorization
	/// refinement and subject-aware responses (/api/auth/me, preferences).
	/// ASYNC ROUTES: read it (and CurrentPeerIp) in the synchronous prefix of
	/// OnRequestAsync, BEFORE any suspension — another request may be
	/// dispatched in between.
	const Auth::Subject& CurrentSubject();

	/// The trusted-proxy-aware client address of the request currently being
	/// dispatched (see EffectiveClientIp); same validity rules as
	/// CurrentSubject.  Used for audit identity on auth flows.
	std::string_view CurrentPeerIp();

	/// True when the connecting peer of the request being dispatched is inside
	/// SecurityConfig::TrustedProxyCidrs.  Judged on the socket's address, never on
	/// X-Forwarded-For.  The precondition for believing any identity header; same
	/// validity rules as CurrentSubject.
	bool CurrentPeerIsTrustedProxy();

	void Clear();

	void Add(std::unique_ptr<Interfaces::IWebRouteBase>&& handler);
	void Add(std::unique_ptr<Interfaces::IWebSocketBase>&& handler);

	void StaticHandler(StaticFileHandler&& sf);

	/// Install (or replace) the active security policy. Reset to the disabled
	/// default by Clear(). The HttpServer wires this from the Web settings.
	void SetSecurityConfig(SecurityConfig config);
	const SecurityConfig& GetSecurityConfig();

	/// peer_ip (the connecting client's address, empty when unknown) feeds the
	/// per-source failed-auth rate limiter; pass it from the HTTP session.
	HTTP::Message HTTP_OnRequest(const HTTP::Request& req, std::string_view peer_ip = {});

	/// Completion-based dispatch (the HTTP session uses this).  Synchronous
	/// routes — every route by default — invoke `complete` inline, so the
	/// behaviour is identical to HTTP_OnRequest; a route declaring
	/// IsAsyncRoute() (deferred-response handlers such as login's off-thread
	/// argon2 verify) invokes it later on the same executor.  `complete` is
	/// called exactly once.
	using DispatchCompletion = std::function<void(HTTP::Message&&)>;
	void HTTP_OnRequestDispatch(HTTP::Request req, std::string_view peer_ip, DispatchCompletion complete);

	/// The largest request body that any route may accept (see
	/// IWebRouteBase::MaxBodyBytes).
	inline constexpr std::uint64_t MAX_BODY_BYTES{ 20 * 1024 * 1024 };

	struct BodyDecision
	{
		std::uint64_t MaxBytes{ Interfaces::IWebRouteBase::DEFAULT_MAX_BODY_BYTES };

		/// Set when the body must not be read: send this, then close the connection.
		std::optional<HTTP::Response> Refusal{ std::nullopt };
	};

	/// Decide, from the request header alone, how large a body to accept.
	/// `content_length` is empty when the client did not declare one.
	BodyDecision EvaluateRequestBody(const HTTP::Request& header, std::optional<std::uint64_t> content_length);

	Interfaces::IWebSocketBase* WS_OnAccept(const std::string_view target);

	/// Evaluate the security policy against a WebSocket upgrade request.
	/// Returns std::nullopt when the upgrade is permitted; otherwise returns the
	/// HTTP error response (401/403/429) that should be written instead of accepting.
	std::optional<HTTP::Response> AuthorizeWebSocketUpgrade(const HTTP::Request& req, std::string_view peer_ip = {});

	/// A predicate that re-checks whether a still-open WebSocket connection
	/// remains authorized: the credential re-resolves to an authenticated
	/// subject (token unexpired, not revoked via tokver, account not disabled)
	/// that still holds the socket's required entitlement.  The HTTP session
	/// polls it and closes the connection when it returns false (D15/D2 —
	/// revocation and expiry reach live sockets, not just new requests).
	using WebSocketRevalidator = std::function<bool()>;

	/// The revalidator for the upgrade AuthorizeWebSocketUpgrade just permitted
	/// (empty when auth-mode is off or the upgrade was rejected — the session
	/// then performs no revalidation).  The HTTP session must read this
	/// immediately after a successful AuthorizeWebSocketUpgrade, before another
	/// request is dispatched (same single-threaded validity rule as CurrentSubject).
	WebSocketRevalidator CurrentWebSocketRevalidator();

}
// namespace AqualinkAutomate::HTTP::Routing
