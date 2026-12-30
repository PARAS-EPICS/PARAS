#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Test PKI for the PARAS Secure PVA tests (tests/spva_test.py).

    python3 tests/spva/make_test_pki.py [--single-level] <output directory>

--single-level: one CA signs every certificate directly (root -> leaf), as
PVACMS does. Use it for PVXS SPVA clients: PVXS (george-mcintyre/pvxs tls)
does not accept a keychain whose certificate comes from an intermediate CA.
Without it: root -> issuing CA -> leaf (the PARAS tests use this, to check
the authority chain).

Writes a two-level CA (root -> issuing CA, as PVACMS deployments use) and the
certificates the tests need, following the SPVA certificate profile (spec
section 4): EC P-256 keys, subject CN/O/OU, basic constraints, key usage,
extended key usage, subject and authority key identifiers.

  root.pem                trust anchor for the Python TLS clients
  root.key, issuing.pem/.key  CA keys, for signing test OCSP responses
                          (ocsp_response() below; tests only)
  server.p12              gateway server identity, password in server.pwd
                          (key + leaf + issuing CA + root, PKCS#12 profile 4.1.1)
  server_nopw.p12         the same identity without a password
  server_status.p12       server certificate with an SPvaCertStatusURI
  server_trustonly.p12    CA certificates only (no key): not a server identity
  server_clientonly.p12   certificate with clientAuth only (no serverAuth)
  <client>.crt/.key       client certificates: leaf + issuing CA in .crt
  <client>.p12            the same as a PKCS#12 keychain (key, leaf, CA
                          certificates, no password) for PVXS clients:
                          EPICS_PVA_TLS_KEYCHAIN=<dir>/client.p12
     client               CN=operator1, O=TIFR, OU=LINAC, clientAuth
     client_status        the same with an SPvaCertStatusURI extension
     client_expired       validity ended yesterday
     client_foreign       issued by an unrelated root CA
     client_serverauth    extended key usage serverAuth only
     client_noeku         no extended key usage at all

PARAS_SPVA_KEY=rsa: every key RSA-2048 and every certificate signed
sha256WithRSAEncryption, as PVACMS issues them (default: EC P-256).
"""
import datetime
import os
import sys

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, rsa
from cryptography.hazmat.primitives.serialization import pkcs12
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID, ObjectIdentifier

STATUS_URI_OID = ObjectIdentifier('1.3.6.1.4.1.37427.1')
NOW = datetime.datetime.now(datetime.timezone.utc)
_serial = [0x5A00]


def new_key():
    if os.environ.get('PARAS_SPVA_KEY') == 'rsa':
        return rsa.generate_private_key(public_exponent=65537, key_size=2048)
    return ec.generate_private_key(ec.SECP256R1())


def name(cn, o='TIFR', ou=None):
    parts = [x509.NameAttribute(NameOID.COUNTRY_NAME, 'IN'),
             x509.NameAttribute(NameOID.ORGANIZATION_NAME, o)]
    if ou:
        parts.append(x509.NameAttribute(NameOID.ORGANIZATIONAL_UNIT_NAME, ou))
    parts.append(x509.NameAttribute(NameOID.COMMON_NAME, cn))
    return x509.Name(parts)


def serial():
    _serial[0] += 1
    return _serial[0]


def ia5(text):
    """DER IA5String (tag 0x16), short form length."""
    data = text.encode('ascii')
    assert len(data) < 128
    return bytes([0x16, len(data)]) + data


def make_ca(cn, issuer=None, o='TIFR'):
    key = new_key()
    subject = name(cn, o)
    issuer_name, issuer_key = (subject, key) if issuer is None else (issuer[0].subject, issuer[1])
    b = (x509.CertificateBuilder()
         .subject_name(subject).issuer_name(issuer_name)
         .public_key(key.public_key()).serial_number(serial())
         .not_valid_before(NOW - datetime.timedelta(days=1))
         .not_valid_after(NOW + datetime.timedelta(days=3650))
         .add_extension(x509.BasicConstraints(ca=True, path_length=None), critical=True)
         .add_extension(x509.KeyUsage(digital_signature=False, content_commitment=False,
                                      key_encipherment=False, data_encipherment=False,
                                      key_agreement=False, key_cert_sign=True, crl_sign=True,
                                      encipher_only=False, decipher_only=False), critical=True)
         .add_extension(x509.SubjectKeyIdentifier.from_public_key(key.public_key()), critical=False))
    if issuer is not None:
        b = b.add_extension(x509.AuthorityKeyIdentifier.from_issuer_public_key(issuer_key.public_key()),
                            critical=False)
    return b.sign(issuer_key, hashes.SHA256()), key


def make_leaf(cn, issuer, eku, ou=None, status_pv=None, expired=False, server=False):
    key = new_key()
    start, end = ((NOW - datetime.timedelta(days=30), NOW - datetime.timedelta(days=1)) if expired
                  else (NOW - datetime.timedelta(days=1), NOW + datetime.timedelta(days=365)))
    b = (x509.CertificateBuilder()
         .subject_name(name(cn, ou=ou)).issuer_name(issuer[0].subject)
         .public_key(key.public_key()).serial_number(serial())
         .not_valid_before(start).not_valid_after(end)
         .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
         .add_extension(x509.KeyUsage(digital_signature=True, content_commitment=False,
                                      key_encipherment=False, data_encipherment=False,
                                      key_agreement=server, key_cert_sign=False, crl_sign=False,
                                      encipher_only=False, decipher_only=False), critical=True)
         .add_extension(x509.SubjectKeyIdentifier.from_public_key(key.public_key()), critical=False)
         .add_extension(x509.AuthorityKeyIdentifier.from_issuer_public_key(issuer[1].public_key()),
                        critical=False))
    if eku:
        b = b.add_extension(x509.ExtendedKeyUsage(eku), critical=False)
    if status_pv:
        b = b.add_extension(x509.UnrecognizedExtension(STATUS_URI_OID, ia5(status_pv)), critical=False)
    return b.sign(issuer[1], hashes.SHA256()), key


def pem(cert):
    return cert.public_bytes(serialization.Encoding.PEM)


def write(path, data):
    with open(path, 'wb') as f:
        f.write(data)


def write_client(out, stem, leaf, chain, anchors=()):
    """PEM pair (leaf + intermediates) and a PKCS#12 keychain that also holds
    the trust anchor(s), as PVXS expects."""
    cert, key = leaf
    write(os.path.join(out, stem + '.crt'), pem(cert) + b''.join(pem(c) for c in chain))
    write(os.path.join(out, stem + '.key'), key.private_bytes(
        serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    write_p12(out, stem, leaf, list(chain) + list(anchors), None)


def write_p12(out, stem, leaf, chain, password):
    cert, key = leaf if leaf else (None, None)
    enc = (serialization.BestAvailableEncryption(password) if password
           else serialization.NoEncryption())
    write(os.path.join(out, stem + '.p12'),
          pkcs12.serialize_key_and_certificates(stem.encode(), key, cert, chain, enc))


def main(out, single_level=False):
    os.makedirs(out, exist_ok=True)
    root = make_ca('PARAS Test Root CA')
    issuing = root if single_level else make_ca('PARAS Test Issuing CA', issuer=root)
    foreign_root = make_ca('Foreign Root CA', o='Elsewhere')
    write(os.path.join(out, 'foreign.pem'), pem(foreign_root[0]))
    write(os.path.join(out, 'foreign.key'), foreign_root[1].private_bytes(
        serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    chain = [root[0]] if single_level else [issuing[0], root[0]]
    # Intermediates sent with a client certificate (none for single level).
    inter = [] if single_level else [issuing[0]]
    anchors = [root[0]]

    write(os.path.join(out, 'root.pem'), pem(root[0]))
    write(os.path.join(out, 'root.key'), root[1].private_bytes(
        serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    write(os.path.join(out, 'issuing.pem'), pem(issuing[0]))
    write(os.path.join(out, 'issuing.key'), issuing[1].private_bytes(
        serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))

    both = [ExtendedKeyUsageOID.SERVER_AUTH, ExtendedKeyUsageOID.CLIENT_AUTH]
    server = make_leaf('paras-gw', issuing, both, ou='CONTROLS', server=True)
    write_p12(out, 'server', server, chain, b'paras-test')
    write(os.path.join(out, 'server.pwd'), b'paras-test\n')
    write_p12(out, 'server_nopw', server, chain, None)
    write_p12(out, 'server_status',
              make_leaf('paras-gw-st', issuing, both, server=True,
                        status_pv='CERT:STATUS:0badc0de:00000000000000000042'), chain, None)
    write_p12(out, 'server_trustonly', None, chain, None)
    write_p12(out, 'server_clientonly',
              make_leaf('paras-gw-c', issuing, [ExtendedKeyUsageOID.CLIENT_AUTH], server=True),
              chain, None)

    client = [ExtendedKeyUsageOID.CLIENT_AUTH]
    write_client(out, 'client', make_leaf('operator1', issuing, client, ou='LINAC'), inter, anchors)
    write_client(out, 'client_status',
                 make_leaf('operator2', issuing, client, ou='LINAC',
                           status_pv='CERT:STATUS:0badc0de:00000000000000000077'), inter, anchors)
    write_client(out, 'client_expired', make_leaf('operator3', issuing, client, expired=True),
                 inter, anchors)
    write_client(out, 'client_foreign', make_leaf('intruder', foreign_root, client), [],
                 [foreign_root[0]])
    write_client(out, 'client_serverauth',
                 make_leaf('operator4', issuing, [ExtendedKeyUsageOID.SERVER_AUTH]), inter, anchors)
    write_client(out, 'client_noeku', make_leaf('operator5', issuing, None), inter, anchors)
    print('test PKI written to', out, '(single-level CA)' if single_level else '(root -> issuing CA)')


def load_cert(path):
    """The first certificate in a PEM file (a .crt also holds the issuer)."""
    with open(path, 'rb') as f:
        # load_pem_x509_certificate reads the first PEM block; the plural
        # loader needs cryptography 39 or newer.
        return x509.load_pem_x509_certificate(f.read())


def load_p12_cert(path, password=None):
    with open(path, 'rb') as f:
        return pkcs12.load_key_and_certificates(f.read(), password)[1]


def ocsp_response(pki_dir, cert, status='good', minutes=30, age_minutes=0, signer='issuing',
                  for_cert=None):
    """DER of an OCSP response (RFC 6960) about `cert`, as PVACMS puts in
    ocsp_response: signed by the issuing CA (`signer`: 'issuing', 'root', or
    the path stem of another key/cert pair), current for `minutes` from
    `age_minutes` ago. `for_cert`: name another certificate instead (a
    response that does not match). status: good / revoked / unknown."""
    from cryptography.x509 import ocsp
    with open(os.path.join(pki_dir, signer + '.key'), 'rb') as f:
        key = serialization.load_pem_private_key(f.read(), None)
    issuer = load_cert(os.path.join(pki_dir, signer + '.pem'))
    subject = for_cert or cert
    now = datetime.datetime.now(datetime.timezone.utc) - datetime.timedelta(minutes=age_minutes)
    kind = {'good': ocsp.OCSPCertStatus.GOOD, 'revoked': ocsp.OCSPCertStatus.REVOKED,
            'unknown': ocsp.OCSPCertStatus.UNKNOWN}[status]
    builder = ocsp.OCSPResponseBuilder().add_response(
        cert=subject, issuer=issuer, algorithm=hashes.SHA1(), cert_status=kind,
        this_update=now, next_update=now + datetime.timedelta(minutes=minutes),
        revocation_time=now if status == 'revoked' else None,
        revocation_reason=None).responder_id(ocsp.OCSPResponderEncoding.HASH, issuer)
    return builder.sign(key, hashes.SHA256()).public_bytes(serialization.Encoding.DER)


if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if a != '--single-level']
    if len(args) != 1 or any(a.startswith('-') for a in args):
        sys.exit(__doc__)
    main(args[0], single_level='--single-level' in sys.argv[1:])
