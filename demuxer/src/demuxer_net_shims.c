/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_net_shims.c - what libcurl calls that AmiSSL 6.1 does not have.
 */
#include <proto/amissl.h>
#include <openssl/x509.h>
#include <openssl/evp.h>

EVP_PKEY *X509_get_pubkey(const X509 *certificate);

/**
 * X509_get_pubkey() - A certificate's public key, with a reference of the caller's: OpenSSL 4 left the
 * call out, and AmiSSL 6.1 with it; curl 8.23 still makes it.
 * @certificate: the certificate
 *
 * Return: the key, its reference the caller's to free; NULL for none.
 */
EVP_PKEY *X509_get_pubkey(const X509 *certificate)
{
	EVP_PKEY *key = X509_get0_pubkey(certificate);
	if (key != NULL)
		EVP_PKEY_up_ref(key);
	return key;
}
