#pragma once

#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <initializer_list>
#include <memory>
#include <string>

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

namespace AqualinkAutomate::Test
{

	//=========================================================================
	// Certificates for tests that need a real chain: a root, an intermediate and
	// an end certificate, each with its own key.
	//=========================================================================

	using KeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
	using CertificatePtr = std::unique_ptr<X509, decltype(&X509_free)>;
	using BioPtr = std::unique_ptr<BIO, decltype(&BIO_free_all)>;

	struct Identity
	{
		KeyPtr Key{ EVP_EC_gen("P-256"), &EVP_PKEY_free };
		CertificatePtr Certificate{ X509_new(), &X509_free };
	};

	inline void SetName(X509_NAME* name, const std::string& text)
	{
		BOOST_REQUIRE(1 == X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(text.c_str()), -1, -1, 0));
	}

	// Without an issuer, the certificate signs itself.
	inline Identity MakeIdentity(const std::string& name, bool is_ca, const Identity* issuer = nullptr)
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

	inline void WritePrivateKey(const std::filesystem::path& file, const Identity& identity)
	{
		const BioPtr bio(BIO_new_file(file.string().c_str(), "w"), &BIO_free_all);
		BOOST_REQUIRE(1 == PEM_write_bio_PrivateKey(bio.get(), identity.Key.get(), nullptr, nullptr, 0, nullptr, nullptr));
	}

	inline void WriteCertificates(const std::filesystem::path& file, std::initializer_list<const Identity*> identities)
	{
		const BioPtr bio(BIO_new_file(file.string().c_str(), "w"), &BIO_free_all);
		for (const auto* identity : identities)
		{
			BOOST_REQUIRE(1 == PEM_write_bio_X509(bio.get(), identity->Certificate.get()));
		}
	}

}
// namespace AqualinkAutomate::Test
