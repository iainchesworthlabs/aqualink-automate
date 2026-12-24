#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/asio/awaitable.hpp>

namespace AqualinkAutomate::HTTP::Client
{

	struct FetchRequest
	{
		std::string Url{};

		// Sent as a form POST when set, otherwise the request is a GET.
		std::string FormBody{};

		std::vector<std::pair<std::string, std::string>> Headers{};
	};

	struct FetchResponse
	{
		unsigned Status{ 0 };
		std::string Body{};
	};

	// The seam tests replace, so that callers need no network.
	using FetchFn = std::function<boost::asio::awaitable<FetchResponse>(FetchRequest)>;

	// True for an https URL, or an http URL on this machine (localhost, 127.0.0.1,
	// ::1).  Credentials and identity must not travel over any other http URL.
	bool IsConfidentialUrl(std::string_view url);

	// A fetcher over TCP/TLS: verifies the server certificate and its host name
	// against the system trust store plus `ca_file` (when set), does not follow
	// redirects, and bounds the time and the response size.  Refuses a URL that is
	// not confidential.  Throws std::exception on any failure.
	FetchFn MakeFetch(std::string ca_file);

}
// namespace AqualinkAutomate::HTTP::Client
