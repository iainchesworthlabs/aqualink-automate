#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>

#include <boost/asio/ssl/context.hpp>

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include "certificates/certificate_management.h"
#include "exceptions/exception_certificate_invalidformat.h"
#include "options/options_web_options.h"

namespace fs = std::filesystem;
using namespace AqualinkAutomate;

//=============================================================================
// The chain that a client receives. Each test does a real TLS handshake with a
// client that knows only the root, as browsers and wall panels do.
//=============================================================================

namespace
{
	using KeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
	using CertificatePtr = std::unique_ptr<X509, decltype(&X509_free)>;
	using BioPtr = std::unique_ptr<BIO, decltype(&BIO_free_all)>;
	using SslContextPtr = std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>;
	using SslPtr = std::unique_ptr<SSL, decltype(&SSL_free)>;

	struct Identity
	{
		KeyPtr Key{ EVP_EC_gen("P-256"), &EVP_PKEY_free };
		CertificatePtr Certificate{ X509_new(), &X509_free };
	};

	void SetName(X509_NAME* name, const std::string& text)
	{
		BOOST_REQUIRE(1 == X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(text.c_str()), -1, -1, 0));
	}

	// Without an issuer, the certificate signs itself.
	Identity MakeIdentity(const std::string& name, bool is_ca, const Identity* issuer = nullptr)
	{
		static long serial{ 1 };

		Identity identity;
		auto* certificate = identity.Certificate.get();
		BOOST_REQUIRE((nullptr != identity.Key) && (nullptr != certificate));

		X509_set_version(certificate, X509_VERSION_3);
		ASN1_INTEGER_set(X509_get_serialNumber(certificate), serial++);
		X509_gmtime_adj(X509_getm_notBefore(certificate), -60);
		X509_gmtime_adj(X509_getm_notAfter(certificate), 3600);
		X509_set_pubkey(certificate, identity.Key.get());

		const auto subject = std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)>(X509_NAME_new(), &X509_NAME_free);
		SetName(subject.get(), name);
		X509_set_subject_name(certificate, subject.get());
		X509_set_issuer_name(certificate, (nullptr == issuer) ? subject.get() : X509_get_subject_name(issuer->Certificate.get()));

		const auto constraints = std::unique_ptr<X509_EXTENSION, decltype(&X509_EXTENSION_free)>(
			X509V3_EXT_conf_nid(nullptr, nullptr, NID_basic_constraints, is_ca ? "critical,CA:TRUE" : "critical,CA:FALSE"), &X509_EXTENSION_free);
		X509_add_ext(certificate, constraints.get(), -1);

		BOOST_REQUIRE(0 < X509_sign(certificate, (nullptr == issuer) ? identity.Key.get() : issuer->Key.get(), EVP_sha256()));
		return identity;
	}

	struct ChainFixture
	{
		ChainFixture()
		{
			fs::remove_all(Dir);
			fs::create_directories(Dir);

			const BioPtr bio(BIO_new_file((Dir / "key.pem").string().c_str(), "w"), &BIO_free_all);
			BOOST_REQUIRE(1 == PEM_write_bio_PrivateKey(bio.get(), Server.Key.get(), nullptr, nullptr, 0, nullptr, nullptr));
		}

		~ChainFixture()
		{
			std::error_code ec;
			fs::remove_all(Dir, ec);
		}

		fs::path WriteCertificates(const std::string& name, std::initializer_list<const Identity*> identities)
		{
			const auto file = Dir / name;
			const BioPtr bio(BIO_new_file(file.string().c_str(), "w"), &BIO_free_all);
			for (const auto* identity : identities)
			{
				BOOST_REQUIRE(1 == PEM_write_bio_X509(bio.get(), identity->Certificate.get()));
			}
			return file;
		}

		void Load(const fs::path& certificate, const std::optional<fs::path>& chain)
		{
			Options::Web::WebSettings settings;
			settings.https_server_is_enabled = true;
			settings.ssl_certificate = { certificate, Dir / "key.pem" };
			settings.ca_chain_certificate = chain;
			Certificates::LoadSslCertificates(settings, ServerContext);
		}

		// The number of certificates that a client receives, or 0 if it does not trust the server.
		int TrustedChainLength()
		{
			const SslContextPtr client_context(SSL_CTX_new(TLS_client_method()), &SSL_CTX_free);
			SSL_CTX_set_verify(client_context.get(), SSL_VERIFY_PEER, nullptr);
			X509_STORE_add_cert(SSL_CTX_get_cert_store(client_context.get()), Root.Certificate.get());

			const SslPtr client(SSL_new(client_context.get()), &SSL_free);
			const SslPtr server(SSL_new(ServerContext.native_handle()), &SSL_free);

			BIO* client_bio{ nullptr };
			BIO* server_bio{ nullptr };
			BOOST_REQUIRE(1 == BIO_new_bio_pair(&client_bio, 0, &server_bio, 0));
			SSL_set_bio(client.get(), client_bio, client_bio);
			SSL_set_bio(server.get(), server_bio, server_bio);
			SSL_set_connect_state(client.get());
			SSL_set_accept_state(server.get());

			for (int step = 0; step < 10; ++step)
			{
				const bool client_ready = (1 == SSL_do_handshake(client.get()));
				const bool server_ready = (1 == SSL_do_handshake(server.get()));
				if (client_ready && server_ready)
				{
					return sk_X509_num(SSL_get_peer_cert_chain(client.get()));
				}
			}
			return 0;
		}

		fs::path Dir{ fs::temp_directory_path() / "aqualink_certificate_chain" };
		Identity Root{ MakeIdentity("Test root", true) };
		Identity Intermediate{ MakeIdentity("Test intermediate", true, &Root) };
		Identity Server{ MakeIdentity("Test server", false, &Intermediate) };
		boost::asio::ssl::context ServerContext{ boost::asio::ssl::context::tls_server };
	};
}
// unnamed namespace

BOOST_AUTO_TEST_SUITE(TestSuite_CertificateChain)

BOOST_FIXTURE_TEST_CASE(Test_CertificateChain_CertificateFileWithTheFullChain, ChainFixture)
{
	Load(WriteCertificates("fullchain.pem", { &Server, &Intermediate }), std::nullopt);
	BOOST_CHECK_EQUAL(TrustedChainLength(), 2);
}

BOOST_FIXTURE_TEST_CASE(Test_CertificateChain_SeparateFileWithOnlyTheCaCertificates, ChainFixture)
{
	Load(WriteCertificates("cert.pem", { &Server }), WriteCertificates("chain.pem", { &Intermediate }));
	BOOST_CHECK_EQUAL(TrustedChainLength(), 2);
}

// Installations that worked around the old behaviour give the same file two times.
BOOST_FIXTURE_TEST_CASE(Test_CertificateChain_RepeatedCertificatesAreSentOnce, ChainFixture)
{
	const auto file = WriteCertificates("fullchain.pem", { &Server, &Intermediate });
	Load(file, file);
	BOOST_CHECK_EQUAL(TrustedChainLength(), 2);
}

BOOST_FIXTURE_TEST_CASE(Test_CertificateChain_WithoutTheChainTheClientRefuses, ChainFixture)
{
	Load(WriteCertificates("cert.pem", { &Server }), std::nullopt);
	BOOST_CHECK_EQUAL(TrustedChainLength(), 0);
}

BOOST_FIXTURE_TEST_CASE(Test_CertificateChain_DamagedCertificateInTheChainThrows, ChainFixture)
{
	const auto certificate = WriteCertificates("cert.pem", { &Server });
	const auto chain = WriteCertificates("chain.pem", { &Intermediate });
	std::ofstream(chain, std::ios::app) << "-----BEGIN CERTIFICATE-----\nZGFtYWdlZA==\n-----END CERTIFICATE-----\n";

	BOOST_CHECK_THROW(Load(certificate, chain), Exceptions::Certificate_InvalidFormat);
}

BOOST_AUTO_TEST_SUITE_END()
